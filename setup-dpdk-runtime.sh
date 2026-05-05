#!/usr/bin/env bash
set -euo pipefail

DPDK_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/sources/dpdk-26.03" && pwd)"
HUGEPAGES_TOOL="${DPDK_DIR}/usertools/dpdk-hugepages.py"
DEVBIND_TOOL="${DPDK_DIR}/usertools/dpdk-devbind.py"

IFACES=("ens34" "ens35")
PCI_DEVS=("0000:02:02.0" "0000:02:03.0")

if [[ "${EUID}" -ne 0 ]]; then
    echo "Please run as root, for example: sudo $0"
    exit 1
fi

echo "Setting up 2G hugepages with 2M pages..."
"${HUGEPAGES_TOOL}" -p 2M --setup 2G

echo "Bringing interfaces down..."
for iface in "${IFACES[@]}"; do
    ifconfig "${iface}" down
done

echo "Loading vfio-pci and enabling unsafe noiommu mode..."
modprobe vfio-pci
echo 1 > /sys/module/vfio/parameters/enable_unsafe_noiommu_mode

echo "Binding ${PCI_DEVS[*]} to vfio-pci in noiommu mode..."
"${DEVBIND_TOOL}" --force --noiommu-mode -b vfio-pci "${PCI_DEVS[@]}"

echo
echo "Hugepage status:"
"${HUGEPAGES_TOOL}" --show

echo
echo "Network device status:"
"${DEVBIND_TOOL}" --status-dev net
