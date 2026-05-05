#!/usr/bin/env bash
set -euo pipefail

SERVICE_NAME="setup-dpdk-runtime.service"
SERVICE_DST="/etc/systemd/system/${SERVICE_NAME}"

if [[ "${EUID}" -ne 0 ]]; then
    echo "Please run as root, for example: sudo $0"
    exit 1
fi

systemctl disable --now "${SERVICE_NAME}" 2>/dev/null || true
rm -f "${SERVICE_DST}"
systemctl daemon-reload

echo "Removed ${SERVICE_NAME}."
