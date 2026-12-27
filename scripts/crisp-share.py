#!/usr/bin/env python3
"""
scripts/crisp-share.py — Discover a Mac running Crisp File Share on LAN and open it in a browser.
"""
import argparse
import re
import socket
import subprocess
import sys
import time
import webbrowser

SHARE_DISC_PORT = 4713


def local_broadcast_addrs():
    targets = {"255.255.255.255"}
    try:
        out = subprocess.check_output(["ifconfig"], text=True, stderr=subprocess.DEVNULL)
        for m in re.finditer(r"broadcast\s+(\d+\.\d+\.\d+\.\d+)", out):
            targets.add(m.group(1))
    except Exception:
        pass
    try:
        out = subprocess.check_output(["arp", "-an"], text=True, stderr=subprocess.DEVNULL)
        for line in out.splitlines():
            if re.search(r"\b0?0:80:19:", line, re.IGNORECASE):
                m = re.search(r"\((\d+\.\d+\.\d+\.\d+)\)", line)
                if m:
                    targets.add(m.group(1))
    except Exception:
        pass
    return sorted(targets)


def discover(host=None, timeout=3.0):
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
    sock.settimeout(0.25)
    targets = [host] if host else local_broadcast_addrs()
    deadline = time.monotonic() + timeout
    try:
        while time.monotonic() < deadline:
            for t in targets:
                try:
                    sock.sendto(b"SHR?", (t, SHARE_DISC_PORT))
                except OSError:
                    pass
            try:
                data, addr = sock.recvfrom(256)
                text = data.decode("ascii", errors="replace").strip()
                if text.startswith("SHR!"):
                    parts = text.split()
                    ip = parts[1] if len(parts) > 1 else addr[0]
                    port = int(parts[2]) if len(parts) > 2 else 8080
                    return ip, port
            except socket.timeout:
                pass
    finally:
        sock.close()
    return None


def main():
    ap = argparse.ArgumentParser(description="Find Crisp File Share on LAN and open in browser")
    ap.add_argument("--host", default=None, help="Mac IP address (auto-discovers if omitted)")
    ap.add_argument("--no-open", action="store_true", help="Print URL without opening browser")
    args = ap.parse_args()

    res = discover(host=args.host)
    if not res:
        sys.exit(
            "No Mac running Crisp File Share found on LAN.\n"
            "Launch 'crisp-share' on your 68k Mac first."
        )
    ip, port = res
    url = f"http://{ip}:{port}"
    print(f"Found Crisp File Share at {url}")
    if not args.no_open:
        webbrowser.open(url)


if __name__ == "__main__":
    main()
