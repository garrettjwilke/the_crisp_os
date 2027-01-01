# Crisp Proxy

Lightweight, self-hosted HTTP/HTTPS-to-Simple-HTML proxy for **the crisp browser** on 68k Macs.

- **Low resource usage**: Compiled single Go binary (~10–20 MB RAM idle, ~2–15 ms CPU per page).
- **Minimal egress**: Strips JS/CSS/trackers and extracts clean Reader Mode (with automatic fallback to Lite HTML), shrinking 2–5 MB modern pages down to ~4–15 KB.
- **Security by default (fail-closed)**: Refuses to start unless `--key` (`CRISP_PROXY_KEY`) and/or `--allow-ip` is configured (or `--insecure-no-auth` is explicitly passed for local testing). Always blocks upstream fetches to private/metadata IPs (SSRF protection).
- **Clickable image links by default**: Replaces `<img>` tags with compact `[Image: alt]` links that downscale & convert modern JPEG/PNG/GIF/WebP into small grayscale JPEGs on demand, with a 1-click top-bar toggle for `Links / Inline / Off`.

## Local Quickstart (Mac)

```bash
cd crisp-proxy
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

1. **Build the Linux bundle on your Mac:**
   ```bash
   cd crisp-proxy
   ./build-server-files.sh
   ```
   *(Pass `./build-server-files.sh arm64` if your VM is ARM.)*
2. **Copy the bundle from `dist/` to your GCE VM:**
   ```bash
   scp dist/crisp-proxy-linux.tar.gz user@YOUR_VM_IP:~/
   # or: gcloud compute scp dist/crisp-proxy-linux.tar.gz YOUR_VM_NAME:~/
   ```
3. **Extract and run the 1-command installer on your GCE VM:**
   ```bash
   tar xzf crisp-proxy-linux.tar.gz
   cd crisp-proxy
   sudo ./install.sh
   ```
   Everything stays inside `~/crisp-proxy/` (`crisp-proxy`, `crisp-proxy.env`, and `info.txt` with your server address & key for setting up other Macs). The only file written outside that folder is `/etc/systemd/system/crisp-proxy.service`.
4. **Open TCP port 8088 in GCE Firewall** (first time only: VPC Network → Firewall → Create Rule, Ingress, TCP `8088`).
5. In **the crisp browser**, enter the `<server>:8088` and key saved in `info.txt` under **Settings → Proxy → Set Crisp Proxy...** and **Set Crisp Proxy Key...**.
