#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname "$0")/src"

# Local development helper: allows loopback + private LAN subnets so both
# Snow emulator (127.0.0.1) and a real 68k Mac on your Wi-Fi/LAN can connect.
# If CRISP_PROXY_KEY is set in your environment, it is enforced as well.
ALLOW_LAN="127.0.0.1/32,::1/128,10.0.0.0/8,172.16.0.0/12,192.168.0.0/16"

exec go run . --listen ":8088" --allow-ip "$ALLOW_LAN" --discover "$@"
