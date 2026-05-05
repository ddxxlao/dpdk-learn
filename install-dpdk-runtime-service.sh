#!/usr/bin/env bash
set -euo pipefail

SERVICE_NAME="setup-dpdk-runtime.service"
REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SERVICE_SRC="${REPO_DIR}/${SERVICE_NAME}"
SERVICE_DST="/etc/systemd/system/${SERVICE_NAME}"

if [[ "${EUID}" -ne 0 ]]; then
    echo "Please run as root, for example: sudo $0"
    exit 1
fi

if [[ ! -x "${REPO_DIR}/setup-dpdk-runtime.sh" ]]; then
    echo "Missing or non-executable: ${REPO_DIR}/setup-dpdk-runtime.sh"
    exit 1
fi

install -m 0644 "${SERVICE_SRC}" "${SERVICE_DST}"
systemctl daemon-reload
systemctl enable "${SERVICE_NAME}"

echo "Enabled ${SERVICE_NAME} for boot."
echo "Start it now with: sudo systemctl start ${SERVICE_NAME}"
echo "Check status with: sudo systemctl status ${SERVICE_NAME}"
