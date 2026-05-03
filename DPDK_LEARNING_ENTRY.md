# DPDK Learning Entry

This workspace uses DPDK 26.03.0.

## Local Layout

- Source archive: `archives/dpdk-26.03.tar.xz`
- Source tree: `sources/dpdk-26.03`
- Official guide sources: `sources/dpdk-26.03/doc/guides`
- Optional mirrored HTML docs: `docs/html/doc.dpdk.org/guides/index.html`

Prefer `sources/dpdk-26.03/doc/guides` as the main learning material because it is shipped with the same source version.

## First Reading Path

1. `sources/dpdk-26.03/doc/guides/linux_gsg/index.rst`
2. `sources/dpdk-26.03/doc/guides/sample_app_ug/hello_world.rst`
3. `sources/dpdk-26.03/examples/helloworld`
4. `sources/dpdk-26.03/doc/guides/sample_app_ug/skeleton.rst`
5. `sources/dpdk-26.03/examples/skeleton`
6. `sources/dpdk-26.03/doc/guides/sample_app_ug/l2_forward_real_virtual.rst`
7. `sources/dpdk-26.03/examples/l2fwd`
8. `sources/dpdk-26.03/doc/guides/prog_guide/index.rst`

## Code Reading Focus

- `rte_eal_init()` for runtime initialization
- `rte_mempool` for packet buffer pools
- `rte_mbuf` for packet buffers
- `rte_eth_dev_*` for Ethernet device setup
- `rte_eth_rx_burst()` and `rte_eth_tx_burst()` for packet I/O
- `rte_lcore_*` for CPU core management

## Recommended First Exercise

Read `examples/skeleton/main.c` together with `doc/guides/sample_app_ug/skeleton.rst`.

Trace the program in this order:

1. EAL initialization
2. Mempool creation
3. Port and queue configuration
4. RX burst
5. Packet processing
6. TX burst
