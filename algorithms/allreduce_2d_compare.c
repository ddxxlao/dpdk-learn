#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * 2D-Ring AllReduce vs 2D-Torus AllReduce 教学版模拟。
 *
 * 这里不用 MPI，也不真的发网络包，而是用数组拷贝模拟不同 rank 之间的
 * chunk 传递。这样可以把注意力放在算法结构上。
 *
 * 网格设置：
 *
 *     2 rows x 3 cols = 6 ranks
 *
 *     row 0: rank0  rank1  rank2
 *     row 1: rank3  rank4  rank5
 *
 * 本文件实现两个算法：
 *
 * 1. 2D-Ring AllReduce
 *    把二维网格按照蛇形路径拉成一条大环，然后直接跑一维 Ring AllReduce。
 *
 *        rank0 -> rank1 -> rank2
 *                            |
 *        rank3 <- rank4 <- rank5
 *          |__________________^
 *
 *    特点：
 *    - 逻辑简单，本质仍是一条长 ring。
 *    - 每轮每个 rank 只和一个前驱、一个后继通信。
 *    - 路径较长，轮数按总 rank 数增长。
 *
 * 2. 2D-Torus AllReduce
 *    保留二维环面拓扑，先在每一行做 Ring AllReduce，再在每一列做
 *    Ring AllReduce。
 *
 *    行方向是环：
 *        rank0 <-> rank1 <-> rank2 <-> rank0
 *        rank3 <-> rank4 <-> rank5 <-> rank3
 *
 *    列方向也是环：
 *        rank0 <-> rank3 <-> rank0
 *        rank1 <-> rank4 <-> rank1
 *        rank2 <-> rank5 <-> rank2
 *
 *    为什么这样能得到全局 AllReduce？
 *    - 行 AllReduce 后，每个 rank 都有“本行所有 rank 的和”。
 *    - 列 AllReduce 再把各行的行和相加。
 *    - 最后每个 rank 都得到“所有行、所有列的总和”。
 *
 *    特点：
 *    - 行之间、列之间可以分组并行。
 *    - 每个 ring 更短，轮数按 rows 和 cols 增长，而不是按 rows * cols。
 *    - 更贴近二维 mesh/torus 网络的物理结构。
 */

#define ROWS 2
#define COLS 3
#define RANKS (ROWS * COLS)
#define TOTAL_COUNT 12
#define MAX_GROUP_SIZE RANKS

static int rank_of(int row, int col)
{
    return row * COLS + col;
}

static int snake_rank_of(int pos)
{
    int row = pos / COLS;
    int offset = pos % COLS;
    int col = (row % 2 == 0) ? offset : (COLS - 1 - offset);

    return rank_of(row, col);
}

static void add_dynamic_chunk(int dst[TOTAL_COUNT], const int src[TOTAL_COUNT],
                              int chunk, int chunk_size)
{
    int start = chunk * chunk_size;

    for (int i = 0; i < chunk_size; i++)
        dst[start + i] += src[start + i];
}

static void copy_dynamic_chunk(int dst[TOTAL_COUNT],
                               const int src[TOTAL_COUNT],
                               int chunk, int chunk_size)
{
    int start = chunk * chunk_size;

    for (int i = 0; i < chunk_size; i++)
        dst[start + i] = src[start + i];
}

static void print_data(const char *title, int data[RANKS][TOTAL_COUNT])
{
    printf("%s\n", title);
    for (int row = 0; row < ROWS; row++) {
        for (int col = 0; col < COLS; col++) {
            int rank = rank_of(row, col);

            printf("rank %d:", rank);
            for (int i = 0; i < TOTAL_COUNT; i++)
                printf(" %3d", data[rank][i]);
            printf("\n");
        }
    }
    printf("\n");
}

/*
 * 对一个“rank 子集”执行一维 Ring AllReduce。
 *
 * group[] 保存这个 ring 的 rank 顺序。例如：
 * - group = {0, 1, 2, 5, 4, 3} 表示蛇形大环。
 * - group = {0, 1, 2} 表示第 0 行的行环。
 * - group = {1, 4} 表示第 1 列的列环。
 *
 * 注意：这是一个通用教学函数，2D-Ring 和 2D-Torus 都复用它。
 */
static void ring_allreduce_group(int data[RANKS][TOTAL_COUNT],
                                 const int group[MAX_GROUP_SIZE],
                                 int group_size,
                                 const char *name,
                                 int verbose)
{
    int recvbuf[RANKS][TOTAL_COUNT];
    int chunk_size = TOTAL_COUNT / group_size;

    if (TOTAL_COUNT % group_size != 0) {
        fprintf(stderr, "%s: TOTAL_COUNT must be divisible by group_size\n",
                name);
        exit(EXIT_FAILURE);
    }

    /*
     * reduce-scatter:
     * 在这个 group 内，每个 rank 只负责其中一个逻辑位置 pos。
     * send_chunk/recv_chunk 都用 pos 计算，再映射回真实 rank。
     */
    for (int step = 0; step < group_size - 1; step++) {
        memset(recvbuf, 0, sizeof(recvbuf));

        for (int pos = 0; pos < group_size; pos++) {
            int rank = group[pos];
            int next_pos = (pos + 1) % group_size;
            int to = group[next_pos];
            int send_chunk = (pos - step + group_size) % group_size;

            copy_dynamic_chunk(recvbuf[to], data[rank], send_chunk,
                               chunk_size);
        }

        for (int pos = 0; pos < group_size; pos++) {
            int rank = group[pos];
            int recv_chunk = (pos - step - 1 + group_size) % group_size;

            add_dynamic_chunk(data[rank], recvbuf[rank], recv_chunk,
                              chunk_size);
        }

        if (verbose) {
            printf("%s reduce-scatter step %d\n", name, step + 1);
            print_data("", data);
        }
    }

    /*
     * all-gather:
     * reduce-scatter 后，每个 rank 只拥有一个已经规约完成的 chunk。
     * all-gather 沿同一个 ring 转发这些最终 chunk，直到所有 rank 集齐。
     */
    for (int step = 0; step < group_size - 1; step++) {
        memset(recvbuf, 0, sizeof(recvbuf));

        for (int pos = 0; pos < group_size; pos++) {
            int rank = group[pos];
            int next_pos = (pos + 1) % group_size;
            int to = group[next_pos];
            int send_chunk = (pos - step + 1 + group_size) % group_size;

            copy_dynamic_chunk(recvbuf[to], data[rank], send_chunk,
                               chunk_size);
        }

        for (int pos = 0; pos < group_size; pos++) {
            int rank = group[pos];
            int recv_chunk = (pos - step + group_size) % group_size;

            copy_dynamic_chunk(data[rank], recvbuf[rank], recv_chunk,
                               chunk_size);
        }

        if (verbose) {
            printf("%s all-gather step %d\n", name, step + 1);
            print_data("", data);
        }
    }
}

static void allreduce_2d_ring(int data[RANKS][TOTAL_COUNT], int verbose)
{
    int group[MAX_GROUP_SIZE];

    /*
     * 2D-Ring 的核心：把二维网格拉成一个蛇形 ring。
     * 这样相邻 rank 在二维平面中通常也是相邻的，路径比简单按 rank 编号
     * 展开更贴近网格布局。
     */
    for (int pos = 0; pos < RANKS; pos++)
        group[pos] = snake_rank_of(pos);

    ring_allreduce_group(data, group, RANKS, "2D-Ring snake ring", verbose);
}

static void allreduce_2d_torus(int data[RANKS][TOTAL_COUNT], int verbose)
{
    int group[MAX_GROUP_SIZE];

    /*
     * 第 1 维：每一行独立做 Ring AllReduce。
     * 这些 row ring 互不重叠，在真实系统里可以并行发生。
     */
    for (int row = 0; row < ROWS; row++) {
        char name[64];

        for (int col = 0; col < COLS; col++)
            group[col] = rank_of(row, col);

        snprintf(name, sizeof(name), "2D-Torus row %d", row);
        ring_allreduce_group(data, group, COLS, name, verbose);
    }

    /*
     * 第 2 维：每一列再独立做 Ring AllReduce。
     * 此时每个 rank 的数据已经是“所在行的行和”，列方向再求和后就是全局和。
     */
    for (int col = 0; col < COLS; col++) {
        char name[64];

        for (int row = 0; row < ROWS; row++)
            group[row] = rank_of(row, col);

        snprintf(name, sizeof(name), "2D-Torus col %d", col);
        ring_allreduce_group(data, group, ROWS, name, verbose);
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

static int verify(const char *name, int data[RANKS][TOTAL_COUNT])
{
    int expected[TOTAL_COUNT];

    build_expected(expected);

    for (int rank = 0; rank < RANKS; rank++) {
        for (int i = 0; i < TOTAL_COUNT; i++) {
            if (data[rank][i] != expected[i]) {
                fprintf(stderr,
                        "%s verify failed: rank %d index %d, got %d, want %d\n",
                        name, rank, i, data[rank][i], expected[i]);
                return 0;
            }
        }
    }

    printf("%s verification passed\n\n", name);
    return 1;
}

static void print_comparison(void)
{
    printf("comparison summary\n");
    printf("2D-Ring : one snake ring, rounds = 2 * (%d - 1) = %d\n",
           RANKS, 2 * (RANKS - 1));
    printf("2D-Torus: row rings + column rings, rounds = "
           "2 * (%d - 1) + 2 * (%d - 1) = %d\n",
           COLS, ROWS, 2 * (COLS - 1) + 2 * (ROWS - 1));
    printf("Both produce the same AllReduce result. Torus uses shorter rings "
           "and exposes row/column parallelism.\n\n");
}

int main(void)
{
    int ring_data[RANKS][TOTAL_COUNT];
    int torus_data[RANKS][TOTAL_COUNT];

    build_input(ring_data);
    memcpy(torus_data, ring_data, sizeof(torus_data));

    print_comparison();
    print_data("initial data", ring_data);

    printf("===== run 2D-Ring AllReduce =====\n");
    allreduce_2d_ring(ring_data, 0);
    print_data("2D-Ring final data", ring_data);
    if (!verify("2D-Ring", ring_data))
        return EXIT_FAILURE;

    printf("===== run 2D-Torus AllReduce =====\n");
    allreduce_2d_torus(torus_data, 0);
    print_data("2D-Torus final data", torus_data);
    if (!verify("2D-Torus", torus_data))
        return EXIT_FAILURE;

    return EXIT_SUCCESS;
}
