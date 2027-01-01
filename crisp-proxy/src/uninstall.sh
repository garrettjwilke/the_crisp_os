#!/usr/bin/env bash
set -euo pipefail

if [ "$(id -u)" -ne 0 ]; then
    echo "Please run with sudo: sudo ./uninstall.sh"
    exit 1
fi

DIR="$(cd "$(dirname "$0")" && pwd)"
SERVICE_FILE="/etc/systemd/system/crisp-proxy.service"

echo "==> Stopping and disabling crisp-proxy service..."
systemctl disable --now crisp-proxy 2>/dev/null || true

if [ -f "${SERVICE_FILE}" ]; then
    echo "==> Removing ${SERVICE_FILE}..."
    rm -f "${SERVICE_FILE}"
fi

rm -f "${DIR}/crisp-proxy.env" "${DIR}/proxy-login-info.txt" "${DIR}/info.txt"

systemctl daemon-reload
systemctl reset-failed crisp-proxy 2>/dev/null || true

echo ""
echo "crisp-proxy uninstalled (removed systemd service, crisp-proxy.env, and proxy-login-info.txt)."
echo "Run 'sudo ./install.sh' to set it up fresh, or delete ${DIR} whenever you like."
