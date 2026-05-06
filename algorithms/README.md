# AllReduce 学习代码

这个目录放算法学习用的 C 示例。

## 文件

- `ring_allreduce.c`: 一维 Ring AllReduce，包含 reduce-scatter 和 all-gather 的逐步打印。
- `allreduce_2d_compare.c`: 2D-Ring AllReduce 与 2D-Torus AllReduce 的对比实现。
- `comm_primitives.c`: broadcast、gather、all-gather、scatter、reduce、all-reduce、reduce-scatter、all-to-all 通信原语教学实现。

## 运行

```bash
gcc -Wall -Wextra -std=c11 -O2 algorithms/ring_allreduce.c -o /tmp/ring_allreduce
/tmp/ring_allreduce

gcc -Wall -Wextra -std=c11 -O2 algorithms/allreduce_2d_compare.c -o /tmp/allreduce_2d_compare
/tmp/allreduce_2d_compare

gcc -Wall -Wextra -std=c11 -O2 algorithms/comm_primitives.c -o /tmp/comm_primitives
/tmp/comm_primitives
```

## 对比

| 算法 | 拓扑理解 | 实现方式 | 通信轮数模型 | 特点 |
| --- | --- | --- | --- | --- |
| Ring AllReduce | 所有 rank 在一条环上 | reduce-scatter + all-gather | `2 * (N - 1)` | 简单、带宽利用率高，但 ring 越长延迟轮数越多 |
| 2D-Ring AllReduce | 二维网格按蛇形路径拉成一条大环 | 对蛇形 rank 序列执行一维 Ring | `2 * (ROWS * COLS - 1)` | 保留二维布局的一些邻接关系，但本质仍是长 ring |
| 2D-Torus AllReduce | 行方向是环，列方向也是环 | 先每行 Ring AllReduce，再每列 Ring AllReduce | `2 * (COLS - 1) + 2 * (ROWS - 1)` | ring 更短，行/列分组可并行，更适合二维网络 |

`allreduce_2d_compare.c` 里的 2D-Torus 是教学版维度分解算法：先得到每一行的和，再沿列方向把各行结果合并成全局和。
