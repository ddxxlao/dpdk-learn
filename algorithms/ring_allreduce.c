#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RANKS 4
#define CHUNK_SIZE 3
#define TOTAL_COUNT (RANKS * CHUNK_SIZE)

/*
 * 这个文件演示最经典的一维 Ring AllReduce。
 *
 * AllReduce = Reduce + Broadcast:
 * - Reduce: 把所有 rank 上相同位置的数据做规约，这里用求和。
 * - Broadcast: 每个 rank 最后都拿到完整的规约结果。
 *
 * Ring AllReduce 把所有 rank 组织成一个环：
 *
 *     rank0 -> rank1 -> rank2 -> rank3
 *       ^                         |
 *       |_________________________|
 *
 * 算法分成两半：
 * 1. reduce-scatter:
 *    每个 rank 每轮只发送一个 chunk，收到前一个 rank 的 chunk 后累加。
 *    RANKS - 1 轮后，每个 rank 拿到其中一个已经完整求和的 chunk。
 *
 * 2. all-gather:
 *    每个 rank 再沿着环转发自己已拥有的最终 chunk。
 *    RANKS - 1 轮后，每个 rank 都拿到所有最终 chunk。
 *
 * 通信特点：
 * - 每轮每个 rank 只和左右邻居通信。
 * - 总共 2 * (RANKS - 1) 轮。
 * - 适合带宽利用率高、点对点链路稳定的场景。
 */

static int next_rank(int rank)
{
    return (rank + 1) % RANKS;
}

static void add_chunk(int dst[TOTAL_COUNT], const int src[TOTAL_COUNT],
                      int chunk)
{
    int start = chunk * CHUNK_SIZE;

    /* 只累加当前 chunk，不碰其它 chunk。 */
    for (int i = 0; i < CHUNK_SIZE; i++)
        dst[start + i] += src[start + i];
}

static void copy_chunk(int dst[TOTAL_COUNT], const int src[TOTAL_COUNT],
                       int chunk)
{
    int start = chunk * CHUNK_SIZE;

    /* 模拟网络发送：这里用内存拷贝代表把 chunk 发给邻居。 */
    for (int i = 0; i < CHUNK_SIZE; i++)
        dst[start + i] = src[start + i];
}

static void print_rank_data(const char *title, int data[RANKS][TOTAL_COUNT])
{
    printf("%s\n", title);
    for (int rank = 0; rank < RANKS; rank++) {
        printf("rank %d:", rank);
        for (int i = 0; i < TOTAL_COUNT; i++)
            printf(" %3d", data[rank][i]);
        printf("\n");
    }
    printf("\n");
}

static void ring_allreduce(int data[RANKS][TOTAL_COUNT])
{
    int recvbuf[RANKS][TOTAL_COUNT];

    /*
     * Reduce-scatter:
     * Each rank sends one chunk clockwise and receives one chunk from the
     * previous rank. The received chunk is added into the local buffer.
     * After RANKS - 1 steps, rank r owns the fully reduced chunk:
     * (r + 1) % RANKS.
     */
    for (int step = 0; step < RANKS - 1; step++) {
        memset(recvbuf, 0, sizeof(recvbuf));

        for (int rank = 0; rank < RANKS; rank++) {
            /*
             * 第 step 轮发送哪个 chunk 是 Ring AllReduce 的关键。
             *
             * 以 rank 0 为例：
             * - step 0 发送 chunk 0
             * - step 1 发送 chunk 3
             * - step 2 发送 chunk 2
             *
             * 这样每个 chunk 会沿环走 RANKS - 1 跳，过程中被每个 rank
             * 的本地数据累加一次。
             */
            int send_chunk = (rank - step + RANKS) % RANKS;
            int to = next_rank(rank);

            copy_chunk(recvbuf[to], data[rank], send_chunk);
        }

        for (int rank = 0; rank < RANKS; rank++) {
            /*
             * rank 收到的是前一个 rank 发来的 chunk。
             * 这个 chunk 编号正好比自己本轮发送的 chunk 再往前一段。
             */
            int recv_chunk = (rank - step - 1 + RANKS) % RANKS;

            add_chunk(data[rank], recvbuf[rank], recv_chunk);
        }

        printf("after reduce-scatter step %d\n", step + 1);
        print_rank_data("", data);
    }

    /*
     * All-gather:
     * Now every rank has one final reduced chunk. Keep forwarding reduced
     * chunks clockwise until every rank has every reduced chunk.
     */
    for (int step = 0; step < RANKS - 1; step++) {
        memset(recvbuf, 0, sizeof(recvbuf));

        for (int rank = 0; rank < RANKS; rank++) {
            /*
             * reduce-scatter 结束后，rank r 拥有最终 chunk (r + 1) % RANKS。
             * all-gather 从这个最终 chunk 开始继续沿环传播。
             */
            int send_chunk = (rank - step + 1 + RANKS) % RANKS;
            int to = next_rank(rank);

            copy_chunk(recvbuf[to], data[rank], send_chunk);
        }

        for (int rank = 0; rank < RANKS; rank++) {
            /* all-gather 阶段不再累加，只复制已经完成规约的 chunk。 */
            int recv_chunk = (rank - step + RANKS) % RANKS;

            copy_chunk(data[rank], recvbuf[rank], recv_chunk);
        }

        printf("after all-gather step %d\n", step + 1);
        print_rank_data("", data);
    }
}

static void build_input(int data[RANKS][TOTAL_COUNT])
{
    for (int rank = 0; rank < RANKS; rank++) {
        for (int i = 0; i < TOTAL_COUNT; i++)
            data[rank][i] = (rank + 1) * 10 + i;
    }
}

static void build_expected(int expected[TOTAL_COUNT])
{
    memset(expected, 0, sizeof(int) * TOTAL_COUNT);

    for (int rank = 0; rank < RANKS; rank++) {
        for (int i = 0; i < TOTAL_COUNT; i++)
            expected[i] += (rank + 1) * 10 + i;
    }
}

static int verify(int data[RANKS][TOTAL_COUNT])
{
    int expected[TOTAL_COUNT];

    build_expected(expected);

    for (int rank = 0; rank < RANKS; rank++) {
        for (int i = 0; i < TOTAL_COUNT; i++) {
            if (data[rank][i] != expected[i]) {
                fprintf(stderr,
                        "verify failed: rank %d index %d, got %d, want %d\n",
                        rank, i, data[rank][i], expected[i]);
                return 0;
            }
        }
    }

    return 1;
}

int main(void)
{
    int data[RANKS][TOTAL_COUNT];

    build_input(data);
    print_rank_data("initial data", data);

    ring_allreduce(data);

    if (!verify(data))
        return EXIT_FAILURE;

    print_rank_data("final all-reduced data", data);
    printf("verification passed\n");

    return EXIT_SUCCESS;
}
