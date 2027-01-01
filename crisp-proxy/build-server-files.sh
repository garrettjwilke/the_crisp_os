#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")" && pwd)"
ARCH="${1:-amd64}"
STAGE="${ROOT}/dist/.stage"
TARBALL="${ROOT}/dist/crisp-proxy-linux.tar.gz"

rm -rf "${STAGE}"
mkdir -p "${STAGE}/crisp-proxy"

echo "Building crisp-proxy for linux/${ARCH}..."
(cd "${ROOT}/src" && CGO_ENABLED=0 GOOS=linux GOARCH="${ARCH}" go build -ldflags="-s -w" -o "${STAGE}/crisp-proxy/crisp-proxy" .)
cp "${ROOT}/src/install.sh" "${ROOT}/src/uninstall.sh" "${STAGE}/crisp-proxy/"
cp "${ROOT}/src/SERVER-README.md" "${STAGE}/crisp-proxy/readme.md"
chmod +x "${STAGE}/crisp-proxy/crisp-proxy" "${STAGE}/crisp-proxy/install.sh" "${STAGE}/crisp-proxy/uninstall.sh"

tar -czf "${TARBALL}" -C "${STAGE}" crisp-proxy
rm -rf "${STAGE}"

ls -lh "${TARBALL}"
echo ""
echo "Ready to deploy! Upload dist/crisp-proxy-linux.tar.gz to your server, then run:"
echo "  tar xzf crisp-proxy-linux.tar.gz && cd crisp-proxy && sudo ./install.sh"
