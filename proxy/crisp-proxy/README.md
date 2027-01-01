# Crisp Proxy

Lightweight, self-hosted HTTP/HTTPS-to-Simple-HTML proxy for **the crisp browser** on 68k Macs.

- **Low resource usage**: Compiled single Go binary (~10–20 MB RAM idle, ~2–15 ms CPU per page).
- **Minimal egress**: Strips JS/CSS/trackers and extracts clean Reader Mode (with automatic fallback to Lite HTML), shrinking 2–5 MB modern pages down to ~4–15 KB.
- **Security by default (fail-closed)**: Refuses to start unless `--key` (`CRISP_PROXY_KEY`) and/or `--allow-ip` is configured (or `--insecure-no-auth` is explicitly passed for local testing). Always blocks upstream fetches to private/metadata IPs (SSRF protection).
- **Clickable image links by default**: Replaces `<img>` tags with compact `[Image: alt]` links that downscale & convert modern JPEG/PNG/GIF/WebP into small grayscale JPEGs on demand, with a 1-click top-bar toggle for `Links / Inline / Off`.

## Local Quickstart (Mac)

```bash
cd proxy/crisp-proxy
./run-local.sh
```

On startup, `crisp-proxy` prints both:
- `127.0.0.1:8088` (for Snow emulator on this Mac)
- `<your-mac-lan-ip>:8088` (for a real 68k Mac on your Wi-Fi / LAN)

In **the crisp browser**:
1. Open **Settings → Proxy → Set Crisp Proxy...** and enter `<your-mac-lan-ip>:8088` (or `127.0.0.1:8088`).
2. Click the **Crisp Proxy** button (cloud/server icon next to the Protoweb plug button) in the tab bar to turn it ON.
3. Browse any `http://` or `https://` site, or type a search query directly into the address bar!

To test key authentication locally too:
```bash
CRISP_PROXY_KEY=my-secret ./run-local.sh
```
Then set `my-secret` in **Settings → Proxy → Set Crisp Proxy Key...** in `crisp-browser`.

## Deploying to Google Compute Engine (GCE Free Tier `e2-micro`)

1. **Cross-compile a static Linux binary from your Mac:**
   ```bash
   cd proxy/crisp-proxy
   CGO_ENABLED=0 GOOS=linux GOARCH=amd64 go build -ldflags="-s -w" -o crisp-proxy-linux-amd64 .
   ```
2. **Copy binary and systemd service to your GCE VM:**
   ```bash
   scp crisp-proxy-linux-amd64 deploy/crisp-proxy.service YOUR_VM:~/
   ```
3. **Install & configure on the GCE VM:**
   ```bash
   sudo mv ~/crisp-proxy-linux-amd64 /usr/local/bin/crisp-proxy
   sudo chmod +x /usr/local/bin/crisp-proxy
   sudo mv ~/crisp-proxy.service /etc/systemd/system/crisp-proxy.service

   # Set your shared secret key (required!):
   echo "CRISP_PROXY_KEY=$(openssl rand -hex 16)" | sudo tee /etc/crisp-proxy.env
   sudo chmod 600 /etc/crisp-proxy.env

   sudo systemctl daemon-reload
   sudo systemctl enable --now crisp-proxy
   sudo systemctl status crisp-proxy
   ```
4. **Open TCP port 8088 in GCE Firewall** (VPC Network → Firewall → Create Rule, Ingress, TCP `8088`, target tag matching your VM).
5. In **the crisp browser**, set Crisp Proxy to `<your-vm-ip-or-domain>:8088` and enter the `CRISP_PROXY_KEY` under **Settings → Proxy → Set Crisp Proxy Key...**.
