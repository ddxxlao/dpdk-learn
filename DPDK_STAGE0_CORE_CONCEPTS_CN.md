# DPDK 阶段 0 中文教程：Linux 环境、EAL、PMD、mbuf 与 mempool

本文面向第一次系统阅读 DPDK 26.03 文档和源码的学习者。目标不是逐句翻译官方 RST，而是把几份基础文档整理成一条能读、能跑、能继续追源码的学习路线。

对应源码文档：

- `sources/dpdk-26.03/doc/guides/linux_gsg/index.rst`
- `sources/dpdk-26.03/doc/guides/prog_guide/env_abstraction_layer.rst`
- `sources/dpdk-26.03/doc/guides/prog_guide/ethdev/ethdev.rst`
- `sources/dpdk-26.03/doc/guides/prog_guide/mbuf_lib.rst`
- `sources/dpdk-26.03/doc/guides/prog_guide/mempool_lib.rst`

注意：DPDK 26.03 源码树中没有 `sources/dpdk-26.03/doc/guides/prog_guide/poll_mode_drv.rst`。对应的 Poll Mode Driver 主文档在 `sources/dpdk-26.03/doc/guides/prog_guide/ethdev/ethdev.rst`，flow steering 和 RSS 相关扩展在 `sources/dpdk-26.03/doc/guides/prog_guide/ethdev/flow_offload.rst`。

## 1. 先建立一张图：DPDK 程序到底在做什么

一个最小 DPDK packet path 可以这样理解：

```text
Linux process
  -> rte_eal_init()
  -> reserve/map hugepage memory
  -> create mempool
  -> allocate mbufs from mempool
  -> configure Ethernet port and Rx/Tx queues
  -> poll Rx queue with rte_eth_rx_burst()
  -> process rte_mbuf packets
  -> send with rte_eth_tx_burst()
  -> free unsent or dropped mbufs
```

DPDK 的核心取舍是：用用户态轮询、CPU core 绑定、批量处理和 hugepage 内存，换取更低的 packet I/O 开销和更可预测的数据面行为。

这也意味着 DPDK 不是“自动变快”的网络库。它把很多传统内核网络栈替你处理的事情交还给应用：CPU 放置、NUMA、队列映射、mbuf 生命周期、offload 配置、错误恢复和测量。

## 2. Linux 入门环境：先能编译、再能跑

Linux Getting Started Guide 的重点是让你能在 Linux application environment 中编译并运行 DPDK 应用，而不是深入解释每个内部机制。

### 2.1 编译依赖

DPDK 26.03 构建通常需要：

- 支持 C11 和 standard atomics 的 C 编译器，推荐 GCC 8+ 或 Clang 7+。
- `pkg-config` 或 `pkgconf`。
- Python 3.6+。
- Meson 0.57+ 和 ninja。
- `pyelftools` 0.22+。
- NUMA library，例如 Debian/Ubuntu 上的 `libnuma-dev`，RHEL/Fedora 上的 `numactl-devel`。

常见构建命令：

```bash
cd sources/dpdk-26.03
meson setup build
ninja -C build
```

如果要把 DPDK 安装到系统路径：

```bash
cd sources/dpdk-26.03/build
meson install
ldconfig
```

`meson install` 和 `ldconfig` 通常需要 root 权限。学习阶段可以先不做系统安装，优先在源码树中构建 example 和 app。

### 2.2 Hugepage 是运行基础

DPDK 的 packet buffer 通常来自 hugepage-backed memory。使用 hugepage 的主要原因是减少 TLB miss，并为 DMA 和大块内存池提供更合适的内存布局。

运行时预留 2 MB hugepage 的例子：

```bash
echo 1024 > /sys/kernel/mm/hugepages/hugepages-2048kB/nr_hugepages
```

NUMA 机器上可以分别给不同 node 预留：

```bash
echo 1024 > /sys/devices/system/node/node0/hugepages/hugepages-2048kB/nr_hugepages
echo 1024 > /sys/devices/system/node/node1/hugepages/hugepages-2048kB/nr_hugepages
```

DPDK 也提供 `dpdk-hugepages.py` 管理 hugepage。若不需要 secondary process，多数场景可以使用 EAL 的 `--in-memory` 模式减少 hugetlbfs 挂载配置；若需要多进程，hugetlbfs 文件映射仍然重要。

### 2.3 构建时先看 Meson summary

`meson setup build` 结束时会打印哪些库、driver、example 被启用或禁用。学习 DPDK 时这很有用：如果某个 PMD 没有编译进来，通常不是代码神秘失踪，而是依赖库、平台能力或构建选项没满足。

常见例子：

```bash
meson setup -Dexamples=l2fwd,l3fwd build
ninja -C build
```

## 3. EAL：DPDK 应用的运行时地基

EAL 是 Environment Abstraction Layer。你可以把它记成：

```text
EAL = 启动参数解析 + CPU/lcore 管理 + hugepage 内存 + 设备/总线/中断 + 多进程基础设施
```

几乎所有 DPDK 应用都从这里开始：

```c
ret = rte_eal_init(argc, argv);
if (ret < 0)
    rte_exit(EXIT_FAILURE, "EAL init failed\n");
```

### 3.1 `rte_eal_init()` 做了什么

简化后的初始化流程：

1. 解析 EAL 参数，例如 `-l`、`--lcores`、`--iova-mode`、`--legacy-mem`。
2. 检查 CPU 是否支持当前 DPDK 构建所需的指令集能力。
3. 初始化 hugepage、memseg、memzone、malloc heap 等内存系统。
4. 初始化 bus、PCI device、interrupt、timer、log 等基础设施。
5. 创建或登记 EAL 线程，并建立 lcore 到 CPU 的亲和性关系。
6. 让应用继续创建 mempool、ring、hash、ethdev port 等对象。

退出时可以调用：

```c
rte_eal_cleanup();
```

它用于释放 EAL 初始化阶段分配的资源。

### 3.2 lcore 不是简单的 CPU 编号

DPDK 文档里的 `lcore` 指 EAL 管理的逻辑执行线程。常见情况下，一个 lcore 绑定一个 CPU core，所以你会看到 lcore ID 和 CPU ID 很像。但使用复杂 `--lcores` 映射时，二者不一定相同。

常用 API：

```c
rte_lcore_id();
rte_lcore_count();
rte_get_main_lcore();
rte_get_next_lcore();
rte_lcore_is_enabled();
rte_lcore_to_cpu_id();
rte_lcore_to_socket_id();
```

常见 EAL 参数：

```bash
-l 0-3
--lcores='1,2@(5-7),(3-5)@(0,2),(0,6),7-8'
```

学习阶段建议先用简单的 `-l 0-3`。等你能解释每个 lcore 在做什么，再研究复杂映射。

### 3.3 DPDK 内存：dynamic、legacy、IOVA

DPDK 内存管理围绕 hugepage、NUMA 和 DMA 展开。

关键术语：

| 术语 | 含义 |
| --- | --- |
| `rte_memseg` | 描述一个物理页或内存段 |
| `rte_memzone` | hugepage 内存中的命名连续区域 |
| `rte_malloc()` | 从 DPDK heap 分配内存 |
| IOVA | 设备 DMA 看到的 I/O 地址 |
| `RTE_IOVA_PA` | IOVA 使用物理地址 |
| `RTE_IOVA_VA` | IOVA 使用虚拟地址 |

Dynamic memory mode 是当前常用模式：内存可以随申请增长，也可能在释放后归还系统。Legacy memory mode 通过 `--legacy-mem` 启用，会在启动时预留内存，并尽量组织成传统的大块 IOVA 连续布局。

实际写程序时，fast path 不应频繁调用 `rte_malloc()`。高频固定大小对象应使用 mempool，packet buffer 应使用 mbuf。

### 3.4 non-EAL pthread 要小心

普通 pthread 可以调用部分 DPDK API，但未注册的线程调用 `rte_lcore_id()` 会得到 `LCORE_ID_ANY`，并且可能绕过 mempool 默认 per-lcore cache，造成性能或功能限制。

如果普通 pthread 需要更完整的 DPDK 执行上下文，应使用：

```c
rte_thread_register();
```

## 4. mempool：固定大小对象的高速池

`mempool` 是 DPDK 的固定大小对象分配器。它被 mbuf 库使用，也适合应用自己管理高频分配释放的数据面对象。

核心特点：

- 对象大小固定。
- 创建时预分配一批对象。
- 默认 handler 基于 ring 管理空闲对象。
- 支持 per-core cache，减少多个 core 对同一个 ring 的争用。
- 支持 debug cookie 和 stats。

### 4.1 为什么不直接 malloc/free

数据面 packet path 里，分配和释放发生频率极高。通用 malloc/free 的锁、元数据管理、碎片和不可预测延迟都不适合 fast path。

mempool 的优势是：

- 分配路径简单。
- 可以批量 get/put。
- per-core cache 减少共享结构上的 CAS 和锁竞争。
- 对象可按 cache line、memory channel、NUMA node 做更合适的布局。

### 4.2 per-core cache 的收益和代价

获取对象时：

```text
先从当前 core cache 取
  -> cache 不够时批量从 mempool ring 补充
```

释放对象时：

```text
先放回当前 core cache
  -> cache 太满时批量刷回 mempool ring
```

收益是显著减少共享 ring 访问。代价是对象可能短时间“停”在某个 core 的 cache 中，其他 core 看不到。cache 配太大时，可能出现总体对象够用但局部 core 取不到对象的现象。

相关 API：

```c
rte_mempool_create();
rte_mempool_create_empty();
rte_mempool_set_ops_byname();
rte_mempool_generic_get();
rte_mempool_generic_put();
rte_mempool_cache_create();
rte_mempool_cache_flush();
rte_mempool_default_cache();
```

### 4.3 mempool 和 mbuf 的关系

packet mbuf 通常来自一个 packet mbuf pool。mbuf 被释放时，会回到它原来的 mempool。

这条关系非常关键：

```text
mempool 管对象
mbuf 是对象之一
PMD Rx/Tx 用 mbuf 承载 packet
```

## 5. mbuf：DPDK packet 的身体和标签

`rte_mbuf` 是 DPDK 表示 packet buffer 的核心结构。它通常承载网络报文，也可以承载控制数据或事件。

一个 mbuf 包含两部分：

- 元数据：长度、端口、offload flags、segment 链、来源 mempool 等。
- 数据区：真正的 packet bytes。

DPDK 选择让元数据和固定大小数据 buffer 来自同一次 mempool 分配，这样分配释放成本更低。

### 5.1 新 mbuf 的默认状态

新分配的 packet mbuf 通常：

- 只有一个 segment。
- `data_len` 为 0。
- `pkt_len` 为 0。
- 数据起点前预留 `RTE_PKTMBUF_HEADROOM`。

headroom 用于后续在包头前 prepend 新协议头，例如封装、隧道或 L2 header。

### 5.2 `data_len` 和 `pkt_len` 一定要分清

多 segment packet 很常见，尤其是 jumbo frame 或 scatter/gather 场景。

```text
mbuf0 -> mbuf1 -> mbuf2 -> NULL
```

关键字段：

| 字段 | 含义 |
| --- | --- |
| `data_len` | 当前 segment 的数据长度 |
| `pkt_len` | 整个 packet 的总长度，通常只看首段 |
| `next` | 下一个 segment |
| `nb_segs` | segment 数量，通常只在首段有效 |

常见 bug 是只看 `data_len` 就以为拿到了整个 packet 长度。

### 5.3 常用 mbuf API

分配和释放：

```c
rte_pktmbuf_alloc(pool);
rte_pktmbuf_free(m);
```

数据访问和修改：

```c
rte_pktmbuf_mtod(m, type);
rte_pktmbuf_append(m, len);
rte_pktmbuf_prepend(m, len);
rte_pktmbuf_adj(m, len);
rte_pktmbuf_trim(m, len);
```

克隆和间接 mbuf：

```c
rte_pktmbuf_attach();
rte_pktmbuf_detach();
rte_pktmbuf_clone();
```

### 5.4 直接 mbuf、间接 mbuf和引用计数

直接 mbuf 自己拥有数据区。间接 mbuf 不真正持有 packet data，而是引用一个直接 mbuf 的数据区。这适合复制、分片或多路转发时避免拷贝。

注意：

- 间接 mbuf 不应 attach 到另一个间接 mbuf。
- attach 会增加直接 mbuf 的引用计数。
- detach 或释放 indirect mbuf 会减少引用计数。
- clone 后修改 packet data 前要确认是否独占底层数据。

### 5.5 offload metadata

PMD 收包时会把硬件信息写进 mbuf，例如 VLAN、RSS hash、checksum 状态、timestamp。PMD 发包时则读取应用设置的 mbuf 字段和 flags 来生成 Tx descriptor。

TX checksum/TSO 常见字段：

```c
mb->l2_len;
mb->l3_len;
mb->l4_len;
mb->outer_l2_len;
mb->outer_l3_len;
mb->ol_flags;
```

常见 flags：

```c
RTE_MBUF_F_TX_IPV4;
RTE_MBUF_F_TX_IP_CKSUM;
RTE_MBUF_F_TX_UDP_CKSUM;
RTE_MBUF_F_TX_TCP_CKSUM;
RTE_MBUF_F_TX_TCP_SEG;
RTE_MBUF_F_TX_OUTER_IPV4;
RTE_MBUF_F_TX_OUTER_IP_CKSUM;
```

offload 的坑通常不在“忘了开”，而在“开了但 mbuf 元数据没填完整”。

## 6. PMD/ethdev：用户态网卡驱动和 burst I/O

PMD 是 Poll Mode Driver。它绕过传统 kernel network stack，在用户态直接访问 NIC Rx/Tx 描述符环，通过轮询收发包。

PMD 的快路径默认按 lock-free 设计。应用必须遵守一个基本规则：不要让多个 lcore 同时 poll 同一个 Rx queue；普通 Tx queue 也不要随意被多个 lcore 共享，除非设备声明支持 `RTE_ETH_TX_OFFLOAD_MT_LOCKFREE`。

### 6.1 两种处理模型

Run-to-completion：

```text
lcore
  -> rx_burst()
  -> process packets
  -> tx_burst()
```

Pipeline：

```text
rx lcore
  -> rx_burst()
  -> enqueue ring

worker lcore
  -> dequeue ring
  -> process
  -> tx_burst()
```

前者简单、延迟路径短；后者适合把复杂处理拆给多个 core，但要额外考虑 ring queueing delay 和跨 NUMA 访问。

### 6.2 ethdev 初始化顺序

典型端口初始化：

```c
struct rte_eth_dev_info dev_info;

rte_eth_dev_info_get(port_id, &dev_info);
rte_eth_dev_configure(port_id, nb_rxq, nb_txq, &port_conf);

rte_eth_rx_queue_setup(
    port_id, rxq, nb_rxd, socket_id, &rx_conf, mbuf_pool);

rte_eth_tx_queue_setup(
    port_id, txq, nb_txd, socket_id, &tx_conf);

rte_eth_dev_start(port_id);
```

配置时重点检查：

- queue 数量是否符合设备能力。
- offload 请求是否被 `dev_info` 支持。
- mempool 是否在正确 NUMA node。
- Rx/Tx descriptor 数量和 threshold 是否合理。

### 6.3 Burst API 是快路径中心

收包：

```c
uint16_t nb_rx = rte_eth_rx_burst(port, rxq, pkts, MAX_PKT_BURST);
```

发包：

```c
uint16_t nb_tx = rte_eth_tx_burst(port, txq, pkts, nb_pkts);
```

`rte_eth_tx_burst()` 可能只发送一部分。剩下的 mbuf 必须由应用处理：

```c
nb_tx = rte_eth_tx_burst(port, txq, pkts, nb_rx);
for (i = nb_tx; i < nb_rx; i++)
    rte_pktmbuf_free(pkts[i]);
```

这是 DPDK 新手最容易漏掉的资源泄漏点之一。

### 6.4 RSS、flow 和 offload

RSS 用 hash 把流量分散到多个 Rx queue，常用于多核并行收包，并尽量保持同一 flow 落到同一队列。

配置 RSS 时要先和设备能力取交集：

```c
port_conf.rx_adv_conf.rss_conf.rss_hf &= dev_info.flow_type_rss_offloads;
```

`rte_flow` 则用于创建更明确的硬件流规则。规则一般由三部分组成：

- attributes：方向、group、priority、transfer 等。
- pattern：匹配 ETH/IP/TCP/UDP/VXLAN 等字段。
- actions：QUEUE、RSS、DROP、MARK、COUNT、JUMP 等动作。

经验规则：

- 先 `rte_flow_validate()`，再 `rte_flow_create()`。
- 保存 flow handle，退出或重配前 destroy/flush。
- 同一 group、同一 priority 下重叠规则行为可能不确定。

## 7. 把五个概念串起来读源码

建议从 `examples/skeleton/main.c` 或 `examples/l2fwd/main.c` 追一条 packet path：

1. 找到 `rte_eal_init()`，看 EAL 参数如何被消费。
2. 找到 `rte_pktmbuf_pool_create()` 或 mempool 创建逻辑。
3. 看 port 初始化：`rte_eth_dev_configure()`、`rte_eth_rx_queue_setup()`、`rte_eth_tx_queue_setup()`。
4. 看主循环：`rte_eth_rx_burst()` 收到 `rte_mbuf *` 数组。
5. 看处理逻辑如何读写 mbuf metadata 和 packet data。
6. 看 `rte_eth_tx_burst()` 返回值如何处理。
7. 看未发送、丢弃或退出路径是否调用 `rte_pktmbuf_free()`。

如果你能沿这 7 步解释一个 sample app，就已经越过了 DPDK 最初的概念门槛。

## 8. 阶段 0 检查清单

- 我能解释 `rte_eal_init()` 至少做了 CPU、内存、设备三类初始化。
- 我能说清 lcore、pthread、CPU ID、NUMA socket 的区别。
- 我知道 hugepage 为什么对 packet buffer 重要。
- 我知道 mempool 是固定大小对象池，而 mbuf 通常来自 mempool。
- 我能区分 `mbuf->data_len` 和 `mbuf->pkt_len`。
- 我知道 `rte_eth_tx_burst()` 部分发送后必须处理剩余 mbuf。
- 我知道一个 Rx queue 通常只应由一个 lcore poll。
- 我知道 offload 需要同时检查设备能力和正确填写 mbuf metadata。
- 我能指出当前版本 PMD 主文档在 `prog_guide/ethdev/ethdev.rst`。

## 9. 下一步

读完本文后，建议马上进入代码：

1. `sources/dpdk-26.03/doc/guides/sample_app_ug/hello_world.rst`
2. `sources/dpdk-26.03/examples/helloworld`
3. `sources/dpdk-26.03/doc/guides/sample_app_ug/skeleton.rst`
4. `sources/dpdk-26.03/examples/skeleton`
5. `sources/dpdk-26.03/doc/guides/sample_app_ug/l2_forward_real_virtual.rst`
6. `sources/dpdk-26.03/examples/l2fwd`

读 sample app 时不要急着优化。先把每个 packet 的生命周期讲清楚：从哪个 mempool 来、在哪个 lcore 上处理、进了哪个 Rx queue、从哪个 Tx queue 发出、失败时在哪里释放。
