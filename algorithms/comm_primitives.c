#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * 通信原语 Communication Primitives 教学版实现。
 *
 * 这个文件用 C 数组模拟分布式训练、MPI、NCCL、集群通信里常见的通信原语。
 * 它不依赖 MPI，也不会真的走网络；所有“发送”和“接收”都用内存拷贝模拟。
 *
 * 为什么这样写？
 * - 真实系统里，一个 rank 通常代表一个进程、GPU、节点或 worker。
 * - 通信原语关心的是“数据从哪些 rank 流向哪些 rank”。
 * - 用数组模拟可以先把数据流学清楚，再去看 MPI/NCCL/DPDK 实现会容易很多。
 *
 * 本文件包含：
 * 1. broadcast      : 1 对多广播
 * 2. gather         : 多对 1 收集
 * 3. all-gather     : 多对多收集
 * 4. scatter        : 1 对多发散
 * 5. reduce         : 多对 1 规约
 * 6. all-reduce     : 多对多规约
 * 7. reduce-scatter : 规约 + 发散
 * 8. all-to-all     : 多对多个性化交换
 *
 * 本示例统一使用求和作为 reduce 的规约操作。
 */

#define RANKS 4
#define COUNT 3
#define TOTAL_COUNT (RANKS * COUNT)

static void print_vector(const char *label, const int *data, int count)
{
    printf("%s:", label);
    for (int i = 0; i < count; i++)
        printf(" %3d", data[i]);
    printf("\n");
}

static void print_rank_vectors(const char *title,
                               int data[RANKS][TOTAL_COUNT],
                               int count)
{
    printf("%s\n", title);
    for (int rank = 0; rank < RANKS; rank++) {
        char label[32];

        snprintf(label, sizeof(label), "rank %d", rank);
        print_vector(label, data[rank], count);
    }
    printf("\n");
}

static void print_matrix_blocks(const char *title,
                                int data[RANKS][RANKS][COUNT])
{
    printf("%s\n", title);
    for (int rank = 0; rank < RANKS; rank++) {
        printf("rank %d blocks:\n", rank);
        for (int peer = 0; peer < RANKS; peer++) {
            printf("  block[%d]:", peer);
            for (int i = 0; i < COUNT; i++)
                printf(" %3d", data[rank][peer][i]);
            printf("\n");
        }
    }
    printf("\n");
}

/*
 * 1. Broadcast: 1 对多广播
 *
 * 语义：
 * - root rank 拥有一份数据。
 * - root 把这份数据发送给所有 rank。
 * - 结束后，每个 rank 都拥有和 root 完全相同的数据。
 *
 * 数据流：
 *
 *            root
 *          /  |  \
 *       r0   r1   r2 ...
 *
 * 典型用途：
 * - 分发模型参数。
 * - 分发配置、随机种子、任务元数据。
 */
static void primitive_broadcast(const int root_data[COUNT],
                                int recv[RANKS][TOTAL_COUNT],
                                int root)
{
    (void)root;

    for (int rank = 0; rank < RANKS; rank++)
        memcpy(recv[rank], root_data, sizeof(int) * COUNT);
}

/*
 * 2. Gather: 多对 1 收集
 *
 * 语义：
 * - 每个 rank 都有一小段 sendbuf。
 * - 所有 rank 把自己的 sendbuf 发给 root。
 * - root 按 rank 顺序拼接得到完整 recvbuf。
 * - 非 root rank 通常不关心 recvbuf。
 *
 * 示例：
 * - rank0: [0 1 2]
 * - rank1: [10 11 12]
 * - rank2: [20 21 22]
 * - rank3: [30 31 32]
 *
 * root 收到：
 * [0 1 2 | 10 11 12 | 20 21 22 | 30 31 32]
 *
 * 典型用途：
 * - 把每个 worker 的统计信息收集到主节点。
 * - 把分片结果汇总到一个 rank 做保存或输出。
 */
static void primitive_gather(int send[RANKS][COUNT],
                             int root_recv[TOTAL_COUNT],
                             int root)
{
    (void)root;

    for (int rank = 0; rank < RANKS; rank++) {
        int offset = rank * COUNT;

        memcpy(&root_recv[offset], send[rank], sizeof(int) * COUNT);
    }
}

/*
 * 3. All-Gather: 多对多收集
 *
 * 语义：
 * - 每个 rank 都贡献一小段 sendbuf。
 * - 所有 rank 最终都拿到完整拼接结果。
 *
 * 可以理解为：
 * - 先 gather 到 root。
 * - 再 broadcast 给所有 rank。
 *
 * 但真实高性能实现通常不会真的先集中到 root，而会用 ring、tree、
 * recursive doubling 等算法避免 root 成为瓶颈。
 *
 * 典型用途：
 * - 分布式训练中收集每张卡上的 embedding、token 或中间结果。
 * - 每个节点都需要看到所有节点的局部信息。
 */
static void primitive_all_gather(int send[RANKS][COUNT],
                                 int recv[RANKS][TOTAL_COUNT])
{
    int gathered[TOTAL_COUNT];

    primitive_gather(send, gathered, 0);

    for (int rank = 0; rank < RANKS; rank++)
        memcpy(recv[rank], gathered, sizeof(gathered));
}

/*
 * 4. Scatter: 1 对多发散
 *
 * 语义：
 * - root 拥有一份大数据，已经按 rank 切成 RANKS 份。
 * - root 把第 i 份发送给 rank i。
 * - 每个 rank 最终只拿到属于自己的那一份。
 *
 * Scatter 和 Gather 是一对反向操作：
 * - gather  : 多份小数据 -> root 上一份大数据。
 * - scatter : root 上一份大数据 -> 多份小数据。
 *
 * 典型用途：
 * - 把大任务切片分发给多个 worker。
 * - 数据并行训练里分发 batch 分片。
 */
static void primitive_scatter(const int root_send[TOTAL_COUNT],
                              int recv[RANKS][COUNT],
                              int root)
{
    (void)root;

    for (int rank = 0; rank < RANKS; rank++) {
        int offset = rank * COUNT;

        memcpy(recv[rank], &root_send[offset], sizeof(int) * COUNT);
    }
}

/*
 * 5. Reduce: 多对 1 规约
 *
 * 语义：
 * - 每个 rank 都有同样长度的一份数据。
 * - 对所有 rank 的相同下标做规约操作。
 * - 本示例使用 SUM，因此 result[i] = sum(send[rank][i])。
 * - 最终结果只放到 root。
 *
 * 示例：
 * rank0: [1 2 3]
 * rank1: [4 5 6]
 * reduce-sum -> [5 7 9]
 *
 * 典型用途：
 * - 汇总 loss、计数器、梯度。
 * - 多个 worker 计算局部结果后，在 root 得到总结果。
 */
static void primitive_reduce_sum(int send[RANKS][COUNT],
                                 int root_recv[COUNT],
                                 int root)
{
    (void)root;

    memset(root_recv, 0, sizeof(int) * COUNT);

    for (int rank = 0; rank < RANKS; rank++) {
        for (int i = 0; i < COUNT; i++)
            root_recv[i] += send[rank][i];
    }
}

/*
 * 6. All-Reduce: 多对多规约
 *
 * 语义：
 * - 每个 rank 都有同样长度的数据。
 * - 所有 rank 的数据先做 reduce。
 * - 每个 rank 最终都拿到完整规约结果。
 *
 * 可以理解为：
 * - reduce 到 root。
 * - broadcast 给所有 rank。
 *
 * 在分布式训练里，AllReduce 非常核心：
 * - 每张 GPU 先计算本地梯度。
 * - AllReduce 对梯度求和或求平均。
 * - 每张 GPU 得到相同的全局梯度，然后各自更新模型。
 */
static void primitive_all_reduce_sum(int send[RANKS][COUNT],
                                     int recv[RANKS][TOTAL_COUNT])
{
    int reduced[COUNT];

    primitive_reduce_sum(send, reduced, 0);
    primitive_broadcast(reduced, recv, 0);
}

/*
 * 7. Reduce-Scatter: 规约 + 发散
 *
 * 语义：
 * - 每个 rank 都有一份大数据，长度是 TOTAL_COUNT。
 * - 先对所有 rank 的大数据做逐元素 reduce-sum。
 * - 再把 reduce 结果按 rank 切片，每个 rank 只拿到自己的那一片。
 *
 * 可以理解为：
 * - reduce 得到完整结果。
 * - scatter 分发不同分片。
 *
 * 它和 AllReduce 的关系很密切：
 * - AllReduce = Reduce-Scatter + All-Gather
 *
 * Ring AllReduce 的第一阶段就是 reduce-scatter。
 */
static void primitive_reduce_scatter_sum(int send[RANKS][TOTAL_COUNT],
                                         int recv[RANKS][COUNT])
{
    int reduced[TOTAL_COUNT];

    memset(reduced, 0, sizeof(reduced));

    for (int rank = 0; rank < RANKS; rank++) {
        for (int i = 0; i < TOTAL_COUNT; i++)
            reduced[i] += send[rank][i];
    }

    primitive_scatter(reduced, recv, 0);
}

/*
 * 8. All-to-All: 多对多个性化交换
 *
 * 语义：
 * - 每个 rank 都有 RANKS 个 block。
 * - send[src][dst] 表示 src 准备发给 dst 的那一块数据。
 * - 结束后，recv[dst][src] 存放 src 发给 dst 的数据。
 *
 * 注意 All-to-All 和 All-Gather 的区别：
 * - All-Gather: 每个 rank 发同一份数据给所有人，所有人拿到相同完整结果。
 * - All-to-All: 每个 rank 给不同目标发送不同 block，最后每个 rank 收到的
 *   内容通常彼此不同。
 *
 * 典型用途：
 * - MoE 模型中 token 按 expert 重新分发。
 * - 分布式排序、shuffle、矩阵转置。
 * - 网络包处理里按目标队列或目标节点重新分桶。
 */
static void primitive_all_to_all(int send[RANKS][RANKS][COUNT],
                                 int recv[RANKS][RANKS][COUNT])
{
    for (int src = 0; src < RANKS; src++) {
        for (int dst = 0; dst < RANKS; dst++) {
            memcpy(recv[dst][src], send[src][dst], sizeof(int) * COUNT);
        }
    }
}

static void build_small_rank_data(int data[RANKS][COUNT])
{
    for (int rank = 0; rank < RANKS; rank++) {
        for (int i = 0; i < COUNT; i++)
            data[rank][i] = rank * 10 + i;
    }
}

static void build_large_rank_data(int data[RANKS][TOTAL_COUNT])
{
    for (int rank = 0; rank < RANKS; rank++) {
        for (int i = 0; i < TOTAL_COUNT; i++)
            data[rank][i] = (rank + 1) * 100 + i;
    }
}

static void build_all_to_all_data(int data[RANKS][RANKS][COUNT])
{
    for (int src = 0; src < RANKS; src++) {
        for (int dst = 0; dst < RANKS; dst++) {
            for (int i = 0; i < COUNT; i++)
                data[src][dst][i] = src * 100 + dst * 10 + i;
        }
    }
}

static void demo_broadcast(void)
{
    int root = 0;
    int root_data[COUNT] = {7, 8, 9};
    int recv[RANKS][TOTAL_COUNT] = {0};

    primitive_broadcast(root_data, recv, root);

    printf("===== broadcast: 1 对多广播 =====\n");
    print_vector("root data", root_data, COUNT);
    print_rank_vectors("after broadcast", recv, COUNT);
}

static void demo_gather(void)
{
    int root = 0;
    int send[RANKS][COUNT];
    int root_recv[TOTAL_COUNT] = {0};

    build_small_rank_data(send);
    primitive_gather(send, root_recv, root);

    printf("===== gather: 多对 1 收集 =====\n");
    for (int rank = 0; rank < RANKS; rank++) {
        char label[32];

        snprintf(label, sizeof(label), "send rank %d", rank);
        print_vector(label, send[rank], COUNT);
    }
    print_vector("root recv", root_recv, TOTAL_COUNT);
    printf("\n");
}

static void demo_all_gather(void)
{
    int send[RANKS][COUNT];
    int recv[RANKS][TOTAL_COUNT] = {0};

    build_small_rank_data(send);
    primitive_all_gather(send, recv);

    printf("===== all-gather: 多对多收集 =====\n");
    print_rank_vectors("after all-gather", recv, TOTAL_COUNT);
}

static void demo_scatter(void)
{
    int root = 0;
    int root_send[TOTAL_COUNT];
    int recv[RANKS][COUNT] = {0};

    for (int i = 0; i < TOTAL_COUNT; i++)
        root_send[i] = 100 + i;

    primitive_scatter(root_send, recv, root);

    printf("===== scatter: 1 对多发散 =====\n");
    print_vector("root send", root_send, TOTAL_COUNT);
    for (int rank = 0; rank < RANKS; rank++) {
        char label[32];

        snprintf(label, sizeof(label), "recv rank %d", rank);
        print_vector(label, recv[rank], COUNT);
    }
    printf("\n");
}

static void demo_reduce(void)
{
    int root = 0;
    int send[RANKS][COUNT];
    int root_recv[COUNT] = {0};

    build_small_rank_data(send);
    primitive_reduce_sum(send, root_recv, root);

    printf("===== reduce: 多对 1 规约，SUM =====\n");
    for (int rank = 0; rank < RANKS; rank++) {
        char label[32];

        snprintf(label, sizeof(label), "send rank %d", rank);
        print_vector(label, send[rank], COUNT);
    }
    print_vector("root reduced sum", root_recv, COUNT);
    printf("\n");
}

static void demo_all_reduce(void)
{
    int send[RANKS][COUNT];
    int recv[RANKS][TOTAL_COUNT] = {0};

    build_small_rank_data(send);
    primitive_all_reduce_sum(send, recv);

    printf("===== all-reduce: 多对多规约，SUM =====\n");
    print_rank_vectors("after all-reduce", recv, COUNT);
}

static void demo_reduce_scatter(void)
{
    int send[RANKS][TOTAL_COUNT];
    int recv[RANKS][COUNT] = {0};

    build_large_rank_data(send);
    primitive_reduce_scatter_sum(send, recv);

    printf("===== reduce-scatter: 规约 + 发散，SUM =====\n");
    print_rank_vectors("large input per rank", send, TOTAL_COUNT);
    for (int rank = 0; rank < RANKS; rank++) {
        char label[32];

        snprintf(label, sizeof(label), "recv rank %d", rank);
        print_vector(label, recv[rank], COUNT);
    }
    printf("\n");
}

static void demo_all_to_all(void)
{
    int send[RANKS][RANKS][COUNT];
    int recv[RANKS][RANKS][COUNT] = {0};

    build_all_to_all_data(send);
    primitive_all_to_all(send, recv);

    printf("===== all-to-all: 多对多个性化交换 =====\n");
    print_matrix_blocks("send[src][dst]", send);
    print_matrix_blocks("recv[dst][src]", recv);
}

int main(void)
{
    demo_broadcast();
    demo_gather();
    demo_all_gather();
    demo_scatter();
    demo_reduce();
    demo_all_reduce();
    demo_reduce_scatter();
    demo_all_to_all();

    return EXIT_SUCCESS;
}
