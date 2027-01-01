#!/usr/bin/env bash
set -euo pipefail

if [ "$(id -u)" -ne 0 ]; then
    echo "Please run with sudo: sudo ./install.sh"
    exit 1
fi

DIR="$(cd "$(dirname "$0")" && pwd)"
RUN_USER="${SUDO_USER:-$(stat -c '%U' "${DIR}")}"
RUN_GROUP="$(id -gn "${RUN_USER}")"

BIN_FILE="${DIR}/crisp-proxy"
ENV_FILE="${DIR}/crisp-proxy.env"
INFO_FILE="${DIR}/info.txt"
SERVICE_FILE="/etc/systemd/system/crisp-proxy.service"

if [ ! -f "${BIN_FILE}" ]; then
    echo "ERROR: crisp-proxy binary not found in ${DIR}"
    exit 1
fi

chmod +x "${BIN_FILE}"

if [ -f "${ENV_FILE}" ]; then
    echo "==> Keeping existing ${ENV_FILE}"
else
    echo ""
    echo "Choose access key setup:"
    echo "  1) Generate short random key (8 chars, easy to type)"
    echo "  2) Enter your own passphrase"
    read -r -p "Select [1/2] (default 1): " KEY_CHOICE || KEY_CHOICE="1"
    KEY=""
    if [ "${KEY_CHOICE}" = "2" ]; then
        while [ -z "${KEY}" ]; do
            read -r -p "Enter passphrase: " KEY
            if [ -z "${KEY}" ]; then
                echo "Passphrase cannot be empty."
            fi
        done
    else
        set +o pipefail
        KEY="$(LC_ALL=C tr -dc 'abcdefghjkmnpqrstuvwxyz23456789' < /dev/urandom | head -c 8)"
        set -o pipefail
    fi
    echo "==> Writing key to ${ENV_FILE}..."
    umask 077
    cat > "${ENV_FILE}" <<EOF
CRISP_PROXY_KEY=${KEY}
# Optional: restrict to your home IP/CIDR:
# CRISP_PROXY_ALLOW_IP=1.2.3.4/32
# Optional: enable full modern web search via Brave Search API:
# BRAVE_API_KEY=
EOF
    chown "${RUN_USER}:${RUN_GROUP}" "${ENV_FILE}"
    chmod 600 "${ENV_FILE}"
fi

echo "==> Writing ${SERVICE_FILE} (pointing to ${DIR})..."
cat > "${SERVICE_FILE}" <<EOF
[Unit]
Description=Crisp Proxy (Lightweight Reader-Mode Proxy for the crisp browser)
After=network-online.target
Wants=network-online.target

[Service]
Type=simple
User=${RUN_USER}
Group=${RUN_GROUP}
WorkingDirectory=${DIR}
EnvironmentFile=${ENV_FILE}
ExecStart=${BIN_FILE} --listen :8088 --mode auto --images link
Restart=on-failure
RestartSec=3
MemoryMax=128M
NoNewPrivileges=true

[Install]
WantedBy=multi-user.target
EOF

echo "==> Starting crisp-proxy service..."
systemctl daemon-reload
systemctl enable crisp-proxy
systemctl restart crisp-proxy

sleep 0.5
if ! systemctl is-active --quiet crisp-proxy; then
    echo "ERROR: crisp-proxy failed to start. Logs:"
    journalctl -u crisp-proxy -n 20 --no-pager
    exit 1
fi

CUR_KEY="$(grep -E '^CRISP_PROXY_KEY=' "${ENV_FILE}" | head -n 1 | cut -d= -f2-)"
PUB_IP="$(curl -s -m 2 -H "Metadata-Flavor: Google" http://169.254.169.254/computeMetadata/v1/instance/network-interfaces/0/access-configs/0/external-ip 2>/dev/null || true)"
SERVER_ADDR="${PUB_IP:-<your-vm-ip-or-domain>}:8088"

cat > "${INFO_FILE}" <<EOF
Crisp Proxy Connection Info
===========================
Server : ${SERVER_ADDR}
Key    : ${CUR_KEY}

Setup on any Mac running the crisp browser:
  1. Settings -> Proxy -> Set Crisp Proxy...     -> ${SERVER_ADDR}
  2. Settings -> Proxy -> Set Crisp Proxy Key... -> ${CUR_KEY}
  3. Click the Crisp Proxy cloud button in the tab bar.

Useful commands:
  Status    : sudo systemctl status crisp-proxy
  Live logs : sudo journalctl -u crisp-proxy -f
  Restart   : sudo systemctl restart crisp-proxy
  Uninstall : sudo ${DIR}/uninstall.sh
EOF
chown "${RUN_USER}:${RUN_GROUP}" "${INFO_FILE}"
chmod 600 "${INFO_FILE}"

echo ""
cat "${INFO_FILE}"
echo ""
echo "Saved to ${INFO_FILE}"
echo "First-time GCE note: open TCP port 8088 in Google Cloud Console -> VPC network -> Firewall."
