# DPDK 学习入口

当前 workspace 使用 DPDK 26.03.0。

## 本地目录

- 源码压缩包：`archives/dpdk-26.03.tar.xz`
- 源码目录：`sources/dpdk-26.03`
- 官方指南源码：`sources/dpdk-26.03/doc/guides`
- 可选的镜像 HTML 文档：`docs/html/doc.dpdk.org/guides/index.html`

建议优先使用 `sources/dpdk-26.03/doc/guides` 作为主要学习材料，因为它和当前源码版本完全一致。

## 第一轮阅读路径

1. `sources/dpdk-26.03/doc/guides/linux_gsg/index.rst`
2. `sources/dpdk-26.03/doc/guides/sample_app_ug/hello_world.rst`
3. `sources/dpdk-26.03/examples/helloworld`
4. `sources/dpdk-26.03/doc/guides/sample_app_ug/skeleton.rst`
5. `sources/dpdk-26.03/examples/skeleton`
6. `sources/dpdk-26.03/doc/guides/sample_app_ug/l2_forward_real_virtual.rst`
7. `sources/dpdk-26.03/examples/l2fwd`
8. `sources/dpdk-26.03/doc/guides/prog_guide/index.rst`

## 代码阅读重点

- `rte_eal_init()`：运行时初始化
- `rte_mempool`：packet buffer pool
- `rte_mbuf`：packet buffer
- `rte_eth_dev_*`：Ethernet device 配置
- `rte_eth_rx_burst()` 和 `rte_eth_tx_burst()`：packet I/O
- `rte_lcore_*`：CPU core 管理

## 推荐的第一个练习

将 `examples/skeleton/main.c` 和 `doc/guides/sample_app_ug/skeleton.rst` 放在一起阅读。

按下面的顺序追踪程序：

1. EAL initialization
2. Mempool creation
3. Port and queue configuration
4. RX burst
5. Packet processing
6. TX burst

## 面向 AI 分布式系统的学习路线

这条路线面向 distributed inference、training 和 fine-tuning 相关科研场景。目标不只是学习 DPDK API，而是理解 user-space packet I/O 什么时候能帮助 AI systems，以及它和 RDMA、NCCL、RPC frameworks、storage pipelines、cluster schedulers 分别处在什么位置。

### 阶段 0：建立心智模型

在写大量代码之前，先把 DPDK 概念映射到 AI workload bottleneck 上：

- DPDK：user-space、polling-based、batch-oriented packet I/O。
- AI inference：tail latency、request fan-out、token streaming、KV-cache traffic、load balancing。
- AI training：collective communication、parameter/gradient exchange、checkpoint traffic、data-loader pressure。
- AI fine-tuning：来自 data loading、optimizer state movement、checkpoints、evaluation、serving-like validation 的混合流量。
- 核心问题：瓶颈到底来自 kernel networking overhead、copy overhead、interrupt overhead、scheduling jitter、NIC queue placement、serialization，还是 distributed algorithm 本身？

阅读：

0. `DPDK_STAGE0_CORE_CONCEPTS_CN.md`：阶段 0 中文教程，先把 Linux 环境、EAL、PMD、mbuf、mempool 串起来
1. `sources/dpdk-26.03/doc/guides/linux_gsg/index.rst`
2. `sources/dpdk-26.03/doc/guides/prog_guide/env_abstraction_layer.rst`
3. `sources/dpdk-26.03/doc/guides/prog_guide/ethdev/ethdev.rst`（DPDK 26.03 中 Poll Mode Driver 主章节在这里）
4. `sources/dpdk-26.03/doc/guides/prog_guide/mbuf_lib.rst`
5. `sources/dpdk-26.03/doc/guides/prog_guide/mempool_lib.rst`

阶段产出：

- 能解释为什么 DPDK 用 CPU cores 换取更低的 latency 和更可预测的 packet processing。
- 能解释为什么 DPDK 适合 custom network datapath，但不会自动替代 GPU collectives 中的 RDMA/NCCL。

### 阶段 1：环境和最小 Packet Path

从最简单的 packet loop 开始。先不要急着优化。

阅读并运行：

1. `sources/dpdk-26.03/doc/guides/sample_app_ug/hello_world.rst`
2. `sources/dpdk-26.03/examples/helloworld`
3. `sources/dpdk-26.03/doc/guides/sample_app_ug/skeleton.rst`
4. `sources/dpdk-26.03/examples/skeleton`
5. `sources/dpdk-26.03/doc/guides/sample_app_ug/l2_forward_real_virtual.rst`
6. `sources/dpdk-26.03/examples/l2fwd`

练习：

- 追踪 `rte_eal_init()`、hugepage setup、lcore assignment、NIC binding、mempool creation、RX/TX queue setup 和 burst I/O。
- 修改 `examples/skeleton/main.c`，统计 packets、bytes、burst sizes 和 per-lcore throughput。
- 使用不同的 lcore masks 和 queue counts 运行，记录 throughput 和 CPU usage 如何变化。

和 AI systems 的联系：

- 把它当作构建 inference gateways、model-serving load balancers 或 telemetry agents 的 custom packet ingress layer 的基础。

### 阶段 2：Memory、Batching 和 CPU Affinity

DPDK 的大部分性能来自减少不必要的工作：allocation、copies、cache misses、cross-NUMA memory access 和 wakeups。

阅读：

1. `sources/dpdk-26.03/doc/guides/prog_guide/mempool_lib.rst`
2. `sources/dpdk-26.03/doc/guides/prog_guide/mbuf_lib.rst`
3. `sources/dpdk-26.03/doc/guides/prog_guide/ring_lib.rst`
4. `sources/dpdk-26.03/doc/guides/prog_guide/service_cores.rst`
5. `sources/dpdk-26.03/doc/guides/prog_guide/trace_lib.rst`

练习：

- 构建一个小 pipeline：RX core -> ring -> worker core -> TX core。
- 测量 burst size、ring size、mempool cache size 和 NUMA placement 的影响。
- 添加 timestamp，估计 queueing delay 和 tail latency，而不只是 average throughput。

和 AI systems 的联系：

- 在 inference serving 中，batching 能提高 GPU utilization，但可能伤害 tail latency。DPDK burst processing 也有同样的形状：它能带来 throughput 收益，但必须控制 queueing delay。
- 在 training 和 fine-tuning 中，如果 data loading、checkpointing、orchestration 与 communication work 共享 CPU cores，CPU-side networking 很容易变得 noisy。

### 阶段 3：NIC Queues、Flow Steering 和 Multi-Tenant Traffic

AI clusters 中经常混合多类 traffic：RPC control plane、inference requests、KV-cache movement、checkpoint writes、dataset reads、metrics 和 collective communication。你需要学习 DPDK 如何把 traffic 映射到 queues 和 cores。

阅读：

1. `sources/dpdk-26.03/doc/guides/prog_guide/ethdev/index.rst`
2. `sources/dpdk-26.03/doc/guides/prog_guide/rte_flow.rst`
3. `sources/dpdk-26.03/doc/guides/nics/index.rst`
4. `sources/dpdk-26.03/doc/guides/sample_app_ug/l3_forward.rst`
5. `sources/dpdk-26.03/examples/l3fwd`

练习：

- 使用多个 RX/TX queues，并将 queues 绑定到特定 lcores。
- 按 5-tuple、UDP/TCP port、DSCP 或 VLAN tag 对 packets 分类。
- 构建一个简单的 traffic splitter：把 inference request traffic 分到一组 workers，把 telemetry/checkpoint-like traffic 分到另一组 workers。
- 比较 RSS-based distribution 和显式 `rte_flow` rules 的差异。

和 AI systems 的联系：

- 这直接对应 multi-tenant inference gateways 和 training clusters：control traffic 不应该被 bulk transfer traffic 挡住。

### 阶段 4：Latency、Telemetry 和可复现实验

对于科研来说，仔细测量的能力和转发 packets 的能力同样重要。

阅读：

1. `sources/dpdk-26.03/doc/guides/howto/packet_capture_framework.rst`
2. `sources/dpdk-26.03/doc/guides/howto/telemetry.rst`
3. `sources/dpdk-26.03/doc/guides/tools/testpmd_app_ug/index.rst`
4. `sources/dpdk-26.03/app/test-pmd`
5. `sources/dpdk-26.03/app/test`

练习：

- 在信任自己的代码之前，先用 `testpmd` 做 baseline。
- 记录 p50/p95/p99 latency、throughput、CPU utilization、dropped packets、queue depth 和 burst-size distribution。
- 对同一种 traffic pattern，比较 kernel socket path、DPDK path，以及在可用时的 RDMA/NCCL behavior。
- 构建 experiment scripts，固定 core pinning、queue counts，记录 NIC/driver versions，并保存 command lines。

和 AI systems 的联系：

- Distributed training 和 inference 论文非常依赖 benchmark setup。一个 DPDK 实验如果没有 CPU pinning、NUMA notes、packet-size distribution 和 baseline comparisons，通常很难解释。

### 阶段 5：Distributed Inference 的应用模式

重点关注 request routing、load balancing 和 low-latency metadata path，而不是尝试把所有 tensor data 都搬到 DPDK 里。

可选项目：

- DPDK inference gateway：解析紧凑的 request header，并把 requests 路由到 model replicas。
- Tail-latency-aware load balancer：根据 queue depth 或近期 completion latency 进行流量调度。
- KV-cache traffic classifier：分离 control messages、cache lookup metadata 和 bulk payload flows。
- Token-streaming proxy：测量 small-packet behavior 和 batching tradeoffs。
- Telemetry sidecar：以较低 overhead 收集 per-flow 和 per-replica network statistics。

重要对比点：

- DPDK vs kernel `SO_REUSEPORT`/`io_uring`/eBPF/XDP。
- DPDK vs 面向 latency-sensitive inference 的 service-mesh sidecars。
- DPDK control-plane datapath + GPU communication libraries 负责 tensor movement。

### 阶段 6：Training 和 Fine-Tuning 的应用模式

对于 training，DPDK 往往更适合用在 training job 周边，而不是直接放进 GPU collectives 内部。

可选项目：

- Dataset prefetch datapath：分类并优先处理 sample-fetch traffic。
- Checkpoint traffic shaper：隔离 checkpoint writes 和 latency-sensitive control messages。
- Parameter-server prototype：实现一个小型 UDP-based key/value 或 gradient-shard transport，用于学习和对比，再和成熟的 RPC/RDMA designs 比较。
- Job telemetry datapath：观察 per-rank network behavior，同时尽量少扰动 workload。
- Multi-job traffic isolation：分离 fine-tuning、evaluation 和 serving validation flows。

重要对比点：

- NCCL/RDMA/InfiniBand 负责 GPU collectives。
- TCP/gRPC/RPC frameworks 负责 control 和 orchestration。
- 只有当 CPU packet processing overhead 确实是瓶颈的一部分时，才考虑 kernel bypass。

### 阶段 7：值得了解的高级 DPDK 主题

当你已经可以修改并测量 `l2fwd`、`l3fwd` 和一个小型 custom pipeline 后，再阅读这些内容：

1. `sources/dpdk-26.03/doc/guides/prog_guide/eventdev.rst`
2. `sources/dpdk-26.03/doc/guides/prog_guide/graph_lib.rst`
3. `sources/dpdk-26.03/doc/guides/prog_guide/ip_fragment_reassembly_lib.rst`
4. `sources/dpdk-26.03/doc/guides/prog_guide/hash_lib.rst`
5. `sources/dpdk-26.03/doc/guides/prog_guide/cryptodev_lib.rst`
6. `sources/dpdk-26.03/doc/guides/prog_guide/vhost_lib.rst`

使用场景：

- `eventdev`：当固定 pipeline stages 过于僵硬时，用于 dynamic scheduling。
- `graph`：用于结构化的 high-throughput packet-processing pipelines。
- `hash`：用于 flow tables、replica maps 和 connection tracking。
- `vhost`：用于 VM/container networking experiments。
- `cryptodev`：当 security cost 重要时，用于 encrypted traffic experiments。

### 建议的 8 周计划

| 周次 | 重点 | 产出 |
| --- | --- | --- |
| 1 | Linux setup、EAL、hugepages、`helloworld`、`skeleton` | 解释一个 DPDK app 完整生命周期的笔记 |
| 2 | `l2fwd`、mbuf、mempool、burst I/O | 带 counters 和 burst-size stats 的修改版 `l2fwd` |
| 3 | Rings、lcores、NUMA、pipeline split | 带 latency instrumentation 的 RX-worker-TX pipeline |
| 4 | `testpmd`、baseline measurement、reproducibility | 用于比较不同 configurations 的 benchmark template |
| 5 | Multi-queue、RSS、`rte_flow`、`l3fwd` | 面向模拟 AI traffic classes 的 traffic classifier |
| 6 | Inference gateway prototype | 简单的 DPDK-based request router/load balancer |
| 7 | Training/fine-tuning support-plane prototype | Checkpoint 或 dataset traffic shaper |
| 8 | Research comparison | 短报告：针对某个 AI communication pattern，对比 DPDK、kernel sockets、XDP、RDMA |

### 阅读和实验检查清单

- 我能否解释哪些 CPU cores 正在 polling，以及为什么？
- 我能否解释 packet memory 在哪里 allocation、reuse 和 free？
- 我能否识别每条 packet path 使用的 NIC queue、lcore、NUMA node 和 mempool？
- 我能否测量 tail latency，而不只是 throughput？
- 我能否和 kernel-networking baseline 做比较？
- 我能否说明为什么 DPDK 适合 AI system 的这一部分？
- 我能否描述哪些部分应该继续留在 NCCL/RDMA/RPC 中，而不是搬进 DPDK？
