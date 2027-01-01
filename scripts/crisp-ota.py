#!/usr/bin/env python3
"""
scripts/crisp-ota.py — Over-the-network OS and App updater for the crisp OS.

Talks to /bin/crisp-ota running on the 68k Macintosh over UDP/TCP port 4712.
Zero external dependencies (Python 3 stdlib only).

Examples:
    python3 scripts/crisp-ota.py discover
    python3 scripts/crisp-ota.py status
    python3 scripts/crisp-ota.py app crisp-terminal --build
    python3 scripts/crisp-ota.py app mytool --bin ./mytool --dest /apps/bin
    python3 scripts/crisp-ota.py apps --build
    python3 scripts/crisp-ota.py os --build
    python3 scripts/crisp-ota.py update --build
    python3 scripts/crisp-ota.py os --kernel-only
"""
import argparse
import os
import re
import socket
import struct
import subprocess
import sys
import time
import zlib

OTA_PORT = 4712
OTA_MAGIC = b"OTA1"
OTA_HDR_FMT = ">4sHHII"
OTA_HDR_LEN = 16

CMD_INFO = 0x01
CMD_STAT_CRC = 0x02
CMD_STOP_APP = 0x03
CMD_PUT_FILE = 0x04
CMD_FLASH_BOOT = 0x05
CMD_REBOOT = 0x06
CMD_GET_FILE = 0x07
CMD_DELETE = 0x08
CMD_RELAUNCH = 0x09

OTA_MANIFEST_PATH = "/etc/ota.manifest"
OTA_APPS_MANIFEST_PATH = "/apps/etc/ota.manifest"

ST_OK = 0
ST_ENOENT = 1
ST_BAD_CRC = 2
ST_BAD_MAGIC = 3
ST_IO_ERR = 4
ST_NO_MEM = 5
ST_BAD_REQ = 6

ST_NAMES = {
    ST_OK: "OK",
    ST_ENOENT: "ENOENT",
    ST_BAD_CRC: "BAD_CRC",
    ST_BAD_MAGIC: "BAD_MAGIC",
    ST_IO_ERR: "IO_ERR",
    ST_NO_MEM: "NO_MEM",
    ST_BAD_REQ: "BAD_REQ",
}

PUT_FLAG_GUI_APP = 0x0001
PUT_FLAG_LZ4 = 0x0002
PUT_FLAG_VERIFY_DISK = 0x0004
FLASH_FLAG_REBOOT = 0x0001
FLASH_FLAG_LZ4 = 0x0002

LZ4_BLOCK_SZ = 32768

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def crc32_bytes(data: bytes) -> int:
    return zlib.crc32(data) & 0xFFFFFFFF


def lz4_compress_block(src: bytes) -> bytes:
    """Pure-Python LZ4 raw block encoder (stdlib only, fast 4K hash table)."""
    n = len(src)
    if n < 13:
        out = bytearray()
        if n < 15:
            out.append(n << 4)
        else:
            out.append(0xF0)
            rem = n - 15
            while rem >= 255:
                out.append(255)
                rem -= 255
            out.append(rem)
        out.extend(src)
        return bytes(out)

    ht = [-1] * 4096
    out = bytearray()
    anchor = 0
    i = 0
    limit = n - 12
    mflimit = n - 5
    while i < limit:
        seq = (src[i] << 24) | (src[i + 1] << 16) | (src[i + 2] << 8) | src[i + 3]
        h = ((seq * 2654435761) >> 20) & 0xFFF
        ref = ht[h]
        ht[h] = i
        if ref >= 0 and i - ref <= 65535 and src[ref:ref + 4] == src[i:i + 4]:
            lit_len = i - anchor
            ml = 4
            while i + ml < mflimit and src[ref + ml] == src[i + ml]:
                ml += 1
            ml_code = ml - 4
            out.append((min(lit_len, 15) << 4) | min(ml_code, 15))
            if lit_len >= 15:
                rem = lit_len - 15
                while rem >= 255:
                    out.append(255)
                    rem -= 255
                out.append(rem)
            if lit_len:
                out.extend(src[anchor:i])
            off = i - ref
            out.append(off & 0xFF)
            out.append((off >> 8) & 0xFF)
            if ml_code >= 15:
                rem = ml_code - 15
                while rem >= 255:
                    out.append(255)
                    rem -= 255
                out.append(rem)
            i += ml
            anchor = i
        else:
            i += 1

    lit_len = n - anchor
    out.append(min(lit_len, 15) << 4)
    if lit_len >= 15:
        rem = lit_len - 15
        while rem >= 255:
            out.append(255)
            rem -= 255
        out.append(rem)
    if lit_len:
        out.extend(src[anchor:])
    return bytes(out)


def lz4_encode_stream(data: bytes) -> bytes:
    """Encode bytes into crisp-ota v2 32 KB block-framed LZ4 stream."""
    out = bytearray(struct.pack(">I", len(data)))
    for off in range(0, len(data), LZ4_BLOCK_SZ):
        blk = data[off:off + LZ4_BLOCK_SZ]
        comp = lz4_compress_block(blk)
        if len(comp) >= (len(blk) * 92) // 100:
            out.extend(struct.pack(">II", len(blk), len(blk)))
            out.extend(blk)
        else:
            out.extend(struct.pack(">II", len(blk), len(comp)))
            out.extend(comp)
    return bytes(out)


def is_crisp_gui_binary(data: bytes) -> bool:
    if len(data) >= 32 and data[:4] == b"CRX1":
        flags = struct.unpack_from(">I", data, 28)[0]
        return flags == 1
    return False


def local_broadcast_addrs():
    """Return local subnet broadcast addresses plus DaynaPORT ARP candidates."""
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
            # DaynaPORT / BlueSCSI Wi-Fi default OUI 00:80:19
            if re.search(r"\b0?0:80:19:", line, re.IGNORECASE):
                m = re.search(r"\((\d+\.\d+\.\d+\.\d+)\)", line)
                if m:
                    targets.add(m.group(1))
    except Exception:
        pass
    return sorted(targets)


def discover_mac(host=None, port=OTA_PORT, timeout=2.0):
    """Find a Macintosh running /bin/crisp-ota via UDP discovery."""
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
    sock.settimeout(0.25)

    targets = [host] if host else local_broadcast_addrs()
    deadline = time.monotonic() + timeout
    found = {}

    try:
        while time.monotonic() < deadline:
            for t in targets:
                try:
                    sock.sendto(b"OTA?", (t, port))
                except OSError:
                    pass
            try:
                data, addr = sock.recvfrom(256)
                text = data.decode("ascii", errors="replace").strip()
                if text.startswith("OTA!"):
                    parts = text.split()
                    ip = parts[1] if len(parts) > 1 else addr[0]
                    arch = int(parts[2]) if len(parts) > 2 else 0
                    free_ram = int(parts[3]) if len(parts) > 3 else 0
                    boot_sz = int(parts[4]) if len(parts) > 4 else 0
                    found[ip] = {
                        "ip": ip,
                        "arch": arch,
                        "free_ram": free_ram,
                        "boot_size": boot_sz,
                    }
                    if host:
                        break
            except socket.timeout:
                if found:
                    break
    finally:
        sock.close()
    return list(found.values())


def resolve_host(host, port=OTA_PORT):
    if host:
        return host
    devs = discover_mac(port=port)
    if not devs:
        sys.exit(
            "ERROR: No Macintosh running /bin/crisp-ota found on LAN.\n"
            "Start 'crisp-ota' on the Mac or pass --host <IP>."
        )
    if len(devs) > 1:
        print("Multiple crisp-ota devices found; using first:", devs[0]["ip"])
    return devs[0]["ip"]


class OtaError(RuntimeError):
    def __init__(self, status, msg=""):
        self.status = status
        name = ST_NAMES.get(status, f"ERR_{status}")
        super().__init__(f"{name}: {msg}" if msg else name)


class OtaClient:
    def __init__(self, host, port=OTA_PORT, timeout=30.0):
        self.host = host
        self.port = port
        self.proto_ver = 1
        self.arch = 0
        self._info = None
        self.sock = socket.create_connection((host, port), timeout=timeout)
        self.sock.settimeout(timeout)
        try:
            self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        except OSError:
            pass

    def close(self):
        try:
            self.sock.close()
        except OSError:
            pass

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc, tb):
        self.close()

    def _recv_exact(self, n):
        buf = bytearray()
        while len(buf) < n:
            chunk = self.sock.recv(n - len(buf))
            if not chunk:
                raise ConnectionError("connection closed by Mac")
            buf.extend(chunk)
        return bytes(buf)

    def _send_stream(self, hdr, data, label=None):
        total = len(data)
        chunk_sz = 16384
        if total <= chunk_sz:
            self.sock.sendall(hdr + data if data else hdr)
            return
        sent = 0
        t0 = time.monotonic()
        first_end = min(chunk_sz, total)
        self.sock.sendall(hdr + data[:first_end])
        sent = first_end
        while sent < total:
            if label and total >= 16384:
                pct = (sent * 100) // total
                dt = max(time.monotonic() - t0, 1e-3)
                kbps = (sent / 1024.0) / dt
                sys.stdout.write(
                    f"\r  {label}: {pct:3d}% ({sent // 1024}/{total // 1024} KB, {kbps:.1f} KB/s)"
                )
                sys.stdout.flush()
            end = min(sent + chunk_sz, total)
            self.sock.sendall(data[sent:end])
            sent = end
        if label and total >= 16384:
            dt = max(time.monotonic() - t0, 1e-3)
            kbps = (sent / 1024.0) / dt
            sys.stdout.write(
                f"\r  {label}: 100% ({total // 1024}/{total // 1024} KB, {kbps:.1f} KB/s)\n"
            )
            sys.stdout.flush()

    def _request(self, cmd, payload=b"", flags=0, arg1=0, progress_label=None):
        hdr = struct.pack(OTA_HDR_FMT, OTA_MAGIC, cmd, flags, len(payload), arg1)
        self._send_stream(hdr, payload, label=progress_label)

        rhdr = self._recv_exact(OTA_HDR_LEN)
        magic, status, _res, rlen, rarg1 = struct.unpack(OTA_HDR_FMT, rhdr)
        if magic != OTA_MAGIC:
            raise RuntimeError(f"bad response magic: {magic!r}")
        rbody = self._recv_exact(rlen) if rlen else b""
        return status, rarg1, rbody

    def info(self):
        st, _arg1, body = self._request(CMD_INFO)
        if st != ST_OK or len(body) < 16:
            raise OtaError(st, "CMD_INFO failed")
        arch, free_ram, boot_size, proto_ver = struct.unpack(">IIII", body[:16])
        self.arch = arch
        self.proto_ver = proto_ver
        self._info = {
            "arch": arch,
            "free_ram": free_ram,
            "boot_size": boot_size,
            "proto_ver": proto_ver,
        }
        return self._info

    def negotiate(self):
        if self._info is None:
            return self.info()
        return self._info

    def stat_crc(self, remote_path):
        st, crc, body = self._request(CMD_STAT_CRC, remote_path.encode("ascii"))
        if st == ST_ENOENT:
            return None
        if st != ST_OK or len(body) < 4:
            raise OtaError(st, f"CMD_STAT_CRC({remote_path})")
        size = struct.unpack(">I", body[:4])[0]
        return size, crc

    def get_file(self, remote_path):
        st, crc, body = self._request(CMD_GET_FILE, remote_path.encode("ascii"))
        if st in (ST_ENOENT, ST_BAD_REQ):
            return None
        if st != ST_OK:
            raise OtaError(st, f"CMD_GET_FILE({remote_path})")
        if body and crc32_bytes(body) != crc:
            raise OtaError(ST_BAD_CRC, f"CMD_GET_FILE({remote_path})")
        return body

    def load_manifest(self, path=OTA_MANIFEST_PATH):
        raw = self.get_file(path)
        if raw is None:
            return None
        manifest = {}
        for line in raw.decode("ascii", errors="ignore").splitlines():
            parts = line.split()
            if len(parts) == 3:
                try:
                    manifest[parts[0]] = (int(parts[1]), int(parts[2], 16))
                except ValueError:
                    pass
        return manifest

    def save_manifest(self, manifest, path=OTA_MANIFEST_PATH):
        lines = [f"{p} {sz} {crc:08x}\n" for p, (sz, crc) in sorted(manifest.items())]
        data = "".join(lines).encode("ascii")
        self.put_file(path, data, verify_disk=False, compress=True)

    def stop_app(self, app_name):
        st, killed, _ = self._request(CMD_STOP_APP, app_name.encode("ascii"))
        if st != ST_OK:
            raise OtaError(st, f"CMD_STOP_APP({app_name})")
        return killed

    def put_file(self, remote_path, data, gui_app=False, progress_label=None,
                 verify_disk=False, compress=True):
        path_b = remote_path.encode("ascii")
        crc = crc32_bytes(data)
        flags = PUT_FLAG_GUI_APP if gui_app else 0
        wire_data = data
        if compress and self.proto_ver >= 2 and len(data) >= 4096:
            enc = lz4_encode_stream(data)
            if len(enc) < len(data):
                wire_data = enc
                flags |= PUT_FLAG_LZ4
        if verify_disk and self.proto_ver >= 2:
            flags |= PUT_FLAG_VERIFY_DISK
        payload = struct.pack(">H", len(path_b)) + path_b + wire_data
        st, rarg1, _ = self._request(
            CMD_PUT_FILE, payload, flags=flags, arg1=crc, progress_label=progress_label
        )
        if st != ST_OK:
            raise OtaError(st, f"CMD_PUT_FILE({remote_path}, got={rarg1:#x}, want={crc:#x})")
        if verify_disk and self.proto_ver < 2:
            remote = self.stat_crc(remote_path)
            if remote != (len(data), crc):
                raise OtaError(
                    ST_BAD_CRC,
                    f"post-write verify failed for {remote_path}: "
                    f"target={remote}, expected=({len(data)}, 0x{crc:08x})",
                )
        return crc

    def flash_boot(self, image_bytes, reboot=True, compress=True):
        if len(image_bytes) < 2048 or (len(image_bytes) % 512) != 0:
            raise ValueError(f"boot image must be >=2048 bytes and 512-byte aligned (got {len(image_bytes)})")
        if image_bytes[0:2] != b"LK" or image_bytes[1024:1026] != b"BD":
            raise ValueError("boot image failed local Mac 'LK' / HFS 'BD' magic check")
        crc = crc32_bytes(image_bytes)
        flags = FLASH_FLAG_REBOOT if reboot else 0
        wire_data = image_bytes
        if compress and self.proto_ver >= 2:
            enc = lz4_encode_stream(image_bytes)
            if len(enc) < len(image_bytes):
                wire_data = enc
                flags |= FLASH_FLAG_LZ4
        st, rarg1, _ = self._request(
            CMD_FLASH_BOOT,
            wire_data,
            flags=flags,
            arg1=crc,
            progress_label="OS boot image",
        )
        if st != ST_OK:
            raise OtaError(st, f"CMD_FLASH_BOOT(got={rarg1:#x}, want={crc:#x})")
        return crc

    def delete_file(self, remote_path):
        st, removed, _ = self._request(CMD_DELETE, remote_path.encode("ascii"))
        if st != ST_OK:
            raise OtaError(st, f"CMD_DELETE({remote_path})")
        return bool(removed)

    def reboot(self):
        st, _, _ = self._request(CMD_REBOOT)
        if st != ST_OK:
            raise OtaError(st, "CMD_REBOOT")

    def relaunch(self):
        """Ask target crisp-ota to relaunch into its newly installed binary.
        Returns True if relaunch was accepted, False if target is an older
        daemon that does not support CMD_RELAUNCH."""
        st, _, _ = self._request(CMD_RELAUNCH)
        if st == ST_BAD_REQ:
            return False
        if st != ST_OK:
            raise OtaError(st, "CMD_RELAUNCH")
        return True


def is_self_ota_path(remote_path):
    return remote_path in ("/bin/crisp-ota", "/bin020/crisp-ota")


def reconnect_after_relaunch(cli, host, port, timeout=15.0, sock_timeout=60.0):
    """Close current session (so host takes TIME_WAIT) and reconnect once the
    newly relaunched crisp-ota is listening on port 4712."""
    cli.close()
    time.sleep(0.4)
    deadline = time.monotonic() + timeout
    last_err = None
    while time.monotonic() < deadline:
        new_cli = None
        try:
            new_cli = OtaClient(host, port, timeout=min(3.0, sock_timeout))
            new_cli.sock.settimeout(sock_timeout)
            inf = new_cli.negotiate()
            print(
                f"  Reconnected to relaunched crisp-ota "
                f"(proto v{inf['proto_ver']}, free RAM {inf['free_ram'] // 1024} KB)."
            )
            return new_cli
        except (OSError, ConnectionError, OtaError) as e:
            last_err = e
            if new_cli is not None:
                new_cli.close()
            time.sleep(0.3)
    raise ConnectionError(f"timed out waiting for relaunched crisp-ota: {last_err}")


def run_make(target=None):
    cmd = ["make"] + ([target] if target else [])
    print(f"Building ({' '.join(cmd)})...")
    subprocess.check_call(cmd, cwd=REPO_ROOT)


def find_help_file(app_name):
    candidates = [
        os.path.join(REPO_ROOT, "src", "bin", app_name, "help.md"),
        os.path.join(REPO_ROOT, "src", "apps", app_name, "help.md"),
        os.path.join(REPO_ROOT, "docs", "help", f"{app_name}.md"),
    ]
    for p in candidates:
        if os.path.isfile(p):
            return p
    return None


def cmd_discover(args):
    devs = discover_mac(host=args.host, port=args.port, timeout=args.timeout)
    if not devs:
        print("No crisp-ota devices found.")
        return 1
    for d in devs:
        print(
            f"  {d['ip']:15s}  arch=680{d['arch'] % 100:02d}  "
            f"free_ram={d['free_ram'] // 1024} KB  boot={d['boot_size'] // 1024} KB"
        )
    return 0


def cmd_status(args):
    host = resolve_host(args.host, args.port)
    with OtaClient(host, args.port) as cli:
        inf = cli.info()
    print(f"Host     : {host}:{args.port}")
    print(f"Arch     : {inf['arch']}")
    print(f"Free RAM : {inf['free_ram'] // 1024} KB ({inf['free_ram']} bytes)")
    print(f"Boot dev : {inf['boot_size'] // 1024} KB ({inf['boot_size']} bytes)")
    print(f"Protocol : v{inf['proto_ver']}")
    return 0


def trim_boot_image(image_bytes):
    """Trim unused trailing zero sectors before Alt MDB (block 1598) to speed up flashing."""
    if len(image_bytes) != 819200:
        return image_bytes
    # Payload lives starting at block 32; Alt MDB sits at block 1598 (unchanged on /dev/boot).
    # Find the last non-zero 512-byte sector before block 1598.
    last = 32
    for blk in range(1597, 31, -1):
        off = blk * 512
        if any(image_bytes[off:off + 512]):
            last = blk + 1
            break
    # Round up to 4 KB boundary for clean transfers
    trimmed_len = ((last * 512) + 4095) & ~4095
    if trimmed_len < len(image_bytes) - 4096:
        return image_bytes[:trimmed_len]
    return image_bytes


def resolve_app_dest(name, args):
    if args.dest is not None:
        return args.dest.rstrip("/") or "/bin"
    for obj in ("obj_68000", "obj_68020"):
        for sub in ("apps_bin",):
            if os.path.isfile(os.path.join(REPO_ROOT, "build", obj, sub, name)):
                return "/apps/bin"
    if os.path.isdir(os.path.join(REPO_ROOT, "src", "apps", name)):
        return "/apps/bin"
    return "/bin"


def filter_files_for_arch(files, arch, all_arch=False):
    """Filter (remote_path, local_path, app_name) tuples to match target CPU arch."""
    if all_arch or arch not in (68000, 68020):
        return files
    if arch == 68000:
        return [
            f for f in files
            if not f[0].startswith("/bin020/") and not f[0].startswith("/apps/bin020/")
        ]
    # arch == 68020: skip 68000 copies when a matching 68020 binary exists
    bin020 = {f[0][8:] for f in files if f[0].startswith("/bin020/")}
    apps020 = {f[0][13:] for f in files if f[0].startswith("/apps/bin020/")}
    out = []
    for f in files:
        r = f[0]
        if r.startswith("/bin/") and r[5:] in bin020:
            continue
        if r.startswith("/apps/bin/") and r[10:] in apps020:
            continue
        out.append(f)
    return out


def load_manifests(cli, include_apps=False):
    """Load OS manifest (and optionally /apps/etc/ota.manifest) and return (orig_os, orig_apps, merged)."""
    orig_os = cli.load_manifest(OTA_MANIFEST_PATH)
    orig_apps = cli.load_manifest(OTA_APPS_MANIFEST_PATH) if include_apps else None
    if orig_os is None and orig_apps is None:
        return None, None, None
    merged = {}
    if orig_os:
        merged.update(orig_os)
    if orig_apps:
        merged.update(orig_apps)
    return orig_os, orig_apps, merged


def save_manifests(cli, orig_os, orig_apps, new_manifest, include_apps=False):
    """Persist changed OS and/or apps entries to their respective manifests."""
    os_entries = {k: v for k, v in new_manifest.items() if not k.startswith("/apps/")}
    apps_entries = {k: v for k, v in new_manifest.items() if k.startswith("/apps/")}
    if include_apps:
        if apps_entries and apps_entries != (orig_apps or {}):
            cli.save_manifest(apps_entries, OTA_APPS_MANIFEST_PATH)
        if os_entries != (orig_os or {}):
            cli.save_manifest(os_entries, OTA_MANIFEST_PATH)
    else:
        if os_entries != (orig_os or {}):
            cli.save_manifest(os_entries, OTA_MANIFEST_PATH)


def cmd_app(args):
    dest_dir = resolve_app_dest(args.name, args)
    if args.build:
        run_make("apps" if dest_dir.startswith("/apps") else "os")

    name = args.name
    is_apps_disk = dest_dir.startswith("/apps")

    host = resolve_host(args.host, args.port)
    t_total = time.monotonic()
    print(f"Updating app '{name}' on {host}:{args.port}...")
    cli = OtaClient(host, args.port)
    try:
        inf = cli.negotiate()
        arch = inf["arch"]
        compress = not args.no_compress
        verify_disk = args.verify_disk

        uploads = []
        if args.bin:
            if not os.path.isfile(args.bin):
                sys.exit(f"ERROR: binary not found: {args.bin}")
            uploads.append((f"{dest_dir}/{name}", args.bin))
        else:
            bin_dir = "apps_bin" if is_apps_disk else "bin"
            b68k = os.path.join(REPO_ROOT, "build", "obj_68000", bin_dir, name)
            b020 = os.path.join(REPO_ROOT, "build", "obj_68020", bin_dir, name)
            if not os.path.isfile(b68k) and not os.path.isfile(b020):
                sys.exit(
                    f"ERROR: built binary for '{name}' not found in build/obj_68000/{bin_dir} "
                    f"or build/obj_68020/{bin_dir}.\n"
                    "Pass --build or --bin <path>."
                )
            want_68k = args.all_arch or arch != 68020 or not os.path.isfile(b020) or args.no_68020
            want_020 = (not args.no_68020) and (args.all_arch or arch == 68020)
            if want_68k and os.path.isfile(b68k):
                uploads.append((f"{dest_dir}/{name}", b68k))
            if want_020 and dest_dir in ("/bin", "/apps/bin") and os.path.isfile(b020):
                dest020 = "/apps/bin020" if dest_dir == "/apps/bin" else "/bin020"
                uploads.append((f"{dest020}/{name}", b020))

        if not args.no_help:
            hpath = find_help_file(name)
            if hpath:
                help_dest = "/apps/etc/help" if is_apps_disk else "/etc/help"
                uploads.append((f"{help_dest}/{name}.md", hpath))

        orig_os, orig_apps, manifest = load_manifests(cli, include_apps=is_apps_disk)
        new_manifest = dict(manifest) if manifest is not None else {}

        self_uploads = [(rp, lp) for rp, lp in uploads if is_self_ota_path(rp)]
        other_uploads = [(rp, lp) for rp, lp in uploads if not is_self_ota_path(rp)]

        if self_uploads:
            for remote_path, local_path in self_uploads:
                data = open(local_path, "rb").read()
                gui = is_crisp_gui_binary(data)
                t0 = time.monotonic()
                crc = cli.put_file(
                    remote_path, data, gui_app=gui, progress_label=remote_path,
                    verify_disk=True, compress=compress,
                )
                dt = max(time.monotonic() - t0, 1e-3)
                new_manifest[remote_path] = (len(data), crc)
                print(
                    f"  -> {remote_path} ({len(data)} bytes, CRC {crc:08x}, "
                    f"{(len(data) / 1024.0) / dt:.1f} KB/s){' [GUI]' if gui else ''} [verified]"
                )
            print("  Relaunching crisp-ota into updated binary...")
            if cli.relaunch():
                cli = reconnect_after_relaunch(cli, host, args.port, sock_timeout=30.0)
            else:
                print("  Note: target crisp-ota does not support live relaunch yet; continuing.")

        if other_uploads and not self_uploads and name not in PROTECTED_APPS:
            killed = cli.stop_app(name)
            if killed:
                print(f"  Stopped {killed} running instance(s) of '{name}'.")
        for remote_path, local_path in other_uploads:
            data = open(local_path, "rb").read()
            gui = is_crisp_gui_binary(data)
            t0 = time.monotonic()
            crc = cli.put_file(
                remote_path, data, gui_app=gui, progress_label=remote_path,
                verify_disk=verify_disk, compress=compress,
            )
            dt = max(time.monotonic() - t0, 1e-3)
            new_manifest[remote_path] = (len(data), crc)
            print(
                f"  -> {remote_path} ({len(data)} bytes, CRC {crc:08x}, "
                f"{(len(data) / 1024.0) / dt:.1f} KB/s){' [GUI]' if gui else ''}"
            )
        if args.clean_shadows or manifest_has_shadows(manifest):
            cleanup_shadow_apps(cli, new_manifest)
        if not is_apps_disk:
            push_canonical_gui_apps(cli, new_manifest, compress=compress, verify_disk=verify_disk)
        if manifest is not None or new_manifest:
            save_manifests(cli, orig_os, orig_apps, new_manifest, include_apps=is_apps_disk)
    finally:
        cli.close()
    print(f"Done: '{name}' updated in {time.monotonic() - t_total:.2f}s.")
    return 0


def walk_local_files(local_root, remote_root, app_from_basename=False):
    """Return (remote_path, local_path, app_name_or_None) for every file under local_root."""
    files = []
    if not os.path.isdir(local_root):
        return files
    for dirpath, dirnames, filenames in os.walk(local_root):
        dirnames.sort()
        for name in sorted(filenames):
            full = os.path.join(dirpath, name)
            if not os.path.isfile(full):
                continue
            rel = os.path.relpath(full, local_root).replace(os.sep, "/")
            remote = remote_root.rstrip("/") + "/" + rel
            app_name = name if app_from_basename else None
            files.append((remote, full, app_name))
    return files


def build_gui_apps_index():
    """Regenerate the canonical base /etc/gui_apps index from local base binaries."""
    lines = []
    bin68k = os.path.join(REPO_ROOT, "build", "obj_68000", "bin")
    if os.path.isdir(bin68k):
        for name in sorted(os.listdir(bin68k)):
            if name == "crisp-setup":
                continue
            full = os.path.join(bin68k, name)
            if not os.path.isfile(full):
                continue
            data = open(full, "rb").read(32)
            if len(data) >= 32 and data[:4] == b"CRX1":
                flags = struct.unpack_from(">I", data, 28)[0]
                if flags == 1:
                    lines.append(f"{name} /bin/{name}\n")
    out = os.path.join(REPO_ROOT, "build", "ota_gui_apps.txt")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out, "w", encoding="ascii") as f:
        f.write("".join(lines))
    return out


def local_app_names():
    names = set()
    for obj in ("obj_68000", "obj_68020"):
        d = os.path.join(REPO_ROOT, "build", obj, "apps_bin")
        if not os.path.isdir(d):
            continue
        for fn in os.listdir(d):
            if os.path.isfile(os.path.join(d, fn)):
                names.add(fn)
    return names


def local_base_names():
    names = set()
    for obj in ("obj_68000", "obj_68020"):
        d = os.path.join(REPO_ROOT, "build", obj, "bin")
        if not os.path.isdir(d):
            continue
        for fn in os.listdir(d):
            if os.path.isfile(os.path.join(d, fn)):
                names.add(fn)
    return names


def push_canonical_gui_apps(cli, manifest, compress=True, verify_disk=False):
    """Restore /etc/gui_apps to the clean base-OS index if changed."""
    path = build_gui_apps_index()
    data = open(path, "rb").read()
    crc = crc32_bytes(data)
    if manifest is not None and manifest.get("/etc/gui_apps") == (len(data), crc):
        return
    cli.put_file("/etc/gui_apps", data, verify_disk=verify_disk, compress=compress)
    if manifest is not None:
        manifest["/etc/gui_apps"] = (len(data), crc)


def manifest_has_shadows(manifest):
    if not manifest:
        return False
    base = local_base_names()
    for name in local_app_names():
        if name in base:
            continue
        if (f"/bin/{name}" in manifest or
                f"/bin020/{name}" in manifest or
                f"/etc/help/{name}.md" in manifest):
            return True
    return False


def cleanup_shadow_apps(cli, new_manifest):
    """Remove app-disk binaries that an older OTA mistakenly installed under
    /bin on the OS rootfs. Those shadow the real /apps/bin copies and fill the
    small rootfs over time. Also prune their stale rootfs help pages."""
    base = local_base_names()
    apps = sorted(n for n in local_app_names() if n not in base)
    removed = 0
    for name in apps:
        for path in (f"/bin/{name}", f"/bin020/{name}", f"/etc/help/{name}.md"):
            if cli.delete_file(path):
                print(f"  Removed stale shadow copy {path}")
                removed += 1
            new_manifest.pop(path, None)
    if removed:
        print(f"  Cleaned {removed} stale rootfs shadow file(s).")
    return removed


def collect_os_files():
    """Return list of (remote_path, local_path, app_name_or_None) for /bin, /bin020, /etc/help."""
    files = []
    files.extend(walk_local_files(
        os.path.join(REPO_ROOT, "build", "obj_68000", "bin"), "/bin", True))
    files.extend(walk_local_files(
        os.path.join(REPO_ROOT, "build", "obj_68020", "bin"), "/bin020", True))
    files.append(("/etc/gui_apps", build_gui_apps_index(), None))

    seen_help = set()
    docs_help = os.path.join(REPO_ROOT, "docs", "help")
    if os.path.isdir(docs_help):
        for fn in sorted(os.listdir(docs_help)):
            if fn.endswith(".md"):
                full = os.path.join(docs_help, fn)
                if os.path.isfile(full):
                    files.append((f"/etc/help/{fn}", full, None))
                    seen_help.add(fn)
    src_bin = os.path.join(REPO_ROOT, "src", "bin")
    if os.path.isdir(src_bin):
        for app in sorted(os.listdir(src_bin)):
            hp = os.path.join(src_bin, app, "help.md")
            fn = f"{app}.md"
            if os.path.isfile(hp) and fn not in seen_help:
                files.append((f"/etc/help/{fn}", hp, None))
                seen_help.add(fn)
    motd_path = os.path.join(REPO_ROOT, "docs", "motd.txt")
    if os.path.isfile(motd_path):
        files.append(("/etc/motd", motd_path, None))
    return files


SSH_BIN_NAMES = {"crisp-ssh", "ssh", "sshd", "ssh-keygen"}


def ssh_in_build():
    """SSH is optional; ship it only when the apps build actually produced crisp-ssh."""
    return os.path.isfile(os.path.join(REPO_ROOT, "build", "obj_68000", "apps_bin", "crisp-ssh"))


def collect_apps_files():
    """Return apps-disk files for /apps/bin, /apps/bin020, help, and the TCC SDK."""
    files = []
    files.extend(walk_local_files(
        os.path.join(REPO_ROOT, "build", "obj_68000", "apps_bin"), "/apps/bin", True))
    files.extend(walk_local_files(
        os.path.join(REPO_ROOT, "build", "obj_68020", "apps_bin"), "/apps/bin020", True))
    if ssh_in_build():
        for obj, dest in (("obj_68000", "/apps/bin"), ("obj_68020", "/apps/bin020")):
            src = os.path.join(REPO_ROOT, "build", obj, "apps_bin", "crisp-ssh")
            if os.path.isfile(src):
                for name in ("ssh", "sshd", "ssh-keygen"):
                    files.append((f"{dest}/{name}", src, None))

    src_apps = os.path.join(REPO_ROOT, "src", "apps")
    include_ssh = ssh_in_build()
    if os.path.isdir(src_apps):
        for name in sorted(os.listdir(src_apps)):
            if name == "crisp-ssh" and not include_ssh:
                continue
            sdir = os.path.join(src_apps, name, "settings")
            if os.path.isdir(sdir):
                for fn in sorted(os.listdir(sdir)):
                    if fn.endswith(".conf"):
                        full = os.path.join(sdir, fn)
                        if os.path.isfile(full):
                            files.append((f"/apps/etc/settings/{fn}", full, None))

    seen_help = set()
    for help_root in (
        os.path.join(REPO_ROOT, "src", "apps"),
        os.path.join(REPO_ROOT, "ports"),
    ):
        if not os.path.isdir(help_root):
            continue
        for name in sorted(os.listdir(help_root)):
            if name == "crisp-ssh" and not include_ssh:
                continue
            hp = os.path.join(help_root, name, "help.md")
            fn = f"{name}.md"
            if os.path.isfile(hp) and fn not in seen_help:
                files.append((f"/apps/etc/help/{fn}", hp, None))
                seen_help.add(fn)

    sdk_root = os.path.join(REPO_ROOT, "build", "sdk_root")
    sdk_usr = os.path.join(sdk_root, "usr")
    if os.path.isdir(sdk_usr):
        files.extend(walk_local_files(sdk_usr, "/apps/usr", False))
    else:
        files.extend(walk_local_files(
            os.path.join(REPO_ROOT, "src", "api", "include"), "/apps/usr/include", False))
        tcc_inc = os.path.join(REPO_ROOT, "ports", "tcc", "include")
        files.extend(walk_local_files(tcc_inc, "/apps/usr/include", False))
        extras = [
            (os.path.join(REPO_ROOT, "src", "api", "crisp_user.h"),
             "/apps/usr/include/crisp_user.h"),
            (os.path.join(REPO_ROOT, "src", "kernel", "include", "crisp_api.h"),
             "/apps/usr/include/crisp_api.h"),
            (os.path.join(REPO_ROOT, "src", "kernel", "include", "syscall.h"),
             "/apps/usr/include/syscall.h"),
            (os.path.join(REPO_ROOT, "build", "obj_68000", "src", "api", "crt0.o"),
             "/apps/usr/lib/crt0.o"),
            (os.path.join(REPO_ROOT, "build", "obj_68000", "libcrisp.a"),
             "/apps/usr/lib/libcrisp.a"),
        ]
        for local_path, remote_path in extras:
            if os.path.isfile(local_path):
                files.append((remote_path, local_path, None))
    if not include_ssh:
        files = [f for f in files if os.path.basename(f[0]) not in SSH_BIN_NAMES]
    return files


def apps_disk_mounted(cli):
    raw = cli.get_file("/etc/mounts")
    if raw is None:
        return False
    for line in raw.decode("ascii", errors="ignore").splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split()
        if len(parts) >= 2 and parts[1] == "/apps":
            return True
    return False


def diff_files(cli, files, manifest, new_manifest, label, verify_all=False):
    """Compare local files against the target manifest (falling back to live
    CMD_STAT_CRC only for files not yet recorded in the manifest, or all files
    when verify_all=True)."""
    changed = []
    t_diff = time.monotonic()
    probed = 0
    if not verify_all and manifest is not None:
        for remote_path, local_path, app_name in files:
            data = open(local_path, "rb").read()
            local_crc = crc32_bytes(data)
            new_manifest[remote_path] = (len(data), local_crc)
            entry = manifest.get(remote_path)
            if entry is not None:
                if entry == (len(data), local_crc):
                    continue
                changed.append((remote_path, data, app_name))
            else:
                probed += 1
                remote = cli.stat_crc(remote_path)
                if remote is not None and remote[0] == len(data) and remote[1] == local_crc:
                    continue
                changed.append((remote_path, data, app_name))
        extra = f", probed {probed} uncached" if probed else ""
        print(
            f"  Checked {len(files)} {label} files via manifest in "
            f"{time.monotonic() - t_diff:.2f}s ({len(changed)} changed{extra})."
        )
    else:
        print(f"  Verifying {len(files)} {label} files on target (size + CRC32)...")
        for remote_path, local_path, app_name in files:
            data = open(local_path, "rb").read()
            local_crc = crc32_bytes(data)
            new_manifest[remote_path] = (len(data), local_crc)
            remote = cli.stat_crc(remote_path)
            if remote is not None and remote[0] == len(data) and remote[1] == local_crc:
                continue
            changed.append((remote_path, data, app_name))
        print(
            f"  Verified {len(files)} {label} files in "
            f"{time.monotonic() - t_diff:.2f}s ({len(changed)} changed)."
        )
    return changed


PROTECTED_APPS = {"init", "sh", "crisp-ota", "crisp-desktop", "desktop"}


def upload_changed(cli, changed, label, verify_disk=False, compress=True):
    if not changed:
        print(f"  All {label} files are already up to date.")
        return
    print(f"  Uploading {len(changed)} changed {label} file(s)...")
    stopped_apps = set()
    for remote_path, data, app_name in changed:
        if app_name and app_name not in stopped_apps and app_name not in PROTECTED_APPS:
            killed = cli.stop_app(app_name)
            if killed:
                print(f"  Stopped {killed} running instance(s) of '{app_name}'.")
            stopped_apps.add(app_name)
        gui = is_crisp_gui_binary(data)
        t0 = time.monotonic()
        crc = cli.put_file(
            remote_path, data, gui_app=gui, progress_label=remote_path,
            verify_disk=verify_disk, compress=compress,
        )
        dt = max(time.monotonic() - t0, 1e-3)
        print(
            f"  -> {remote_path} ({len(data)} bytes, CRC {crc:08x}, "
            f"{(len(data) / 1024.0) / dt:.1f} KB/s)"
        )


def require_apps_disk(cli, files):
    if not files:
        sys.exit("ERROR: no apps disk files found. Run 'make apps' or pass --build.")
    if not apps_disk_mounted(cli):
        sys.exit("ERROR: /apps is not mounted. Attach HD10_the_crisp_apps.hda on SCSI ID 1.")


def cmd_apps(args):
    if args.build:
        run_make("apps")
    files = collect_apps_files()
    host = resolve_host(args.host, args.port)
    t_total = time.monotonic()
    print(f"Updating apps disk on {host}:{args.port}...")
    with OtaClient(host, args.port, timeout=60.0) as cli:
        inf = cli.negotiate()
        files = filter_files_for_arch(files, inf["arch"], all_arch=args.all_arch)
        require_apps_disk(cli, files)
        orig_os, orig_apps, manifest = load_manifests(cli, include_apps=True)
        new_manifest = dict(manifest) if manifest is not None else {}
        changed = diff_files(cli, files, manifest, new_manifest, "apps", verify_all=args.verify_all)
        upload_changed(
            cli, changed, "apps",
            verify_disk=args.verify_disk, compress=not args.no_compress,
        )
        if args.clean_shadows or manifest_has_shadows(manifest):
            cleanup_shadow_apps(cli, new_manifest)
        save_manifests(cli, orig_os, orig_apps, new_manifest, include_apps=True)
    print(f"Done: apps disk updated in {time.monotonic() - t_total:.2f}s.")
    return 0


def cmd_os(args):
    include_apps = not args.kernel_only and not args.os_only
    if args.build:
        run_make(None if include_apps else "os")

    dsk_path = args.image or os.path.join(REPO_ROOT, "build", "the_crisp_os.dsk")
    if not os.path.isfile(dsk_path):
        sys.exit(f"ERROR: OS boot image not found: {dsk_path}\nRun 'make os' or pass --build.")
    full_boot_bytes = open(dsk_path, "rb").read()
    full_boot_crc = crc32_bytes(full_boot_bytes)
    boot_bytes = trim_boot_image(full_boot_bytes)

    host = resolve_host(args.host, args.port)
    t_total = time.monotonic()
    print(f"Updating the crisp OS on {host}:{args.port}...")
    cli = OtaClient(host, args.port, timeout=60.0)
    try:
        inf = cli.negotiate()
        print(
            f"  Target: 680{inf['arch'] % 100:02d}, free RAM {inf['free_ram'] // 1024} KB, "
            f"/dev/boot {inf['boot_size'] // 1024} KB, proto v{inf['proto_ver']}"
        )
        if inf["boot_size"] == 0:
            sys.exit("ERROR: Target does not expose /dev/boot (flash an image with /dev/boot support first).")

        orig_os, orig_apps, manifest = load_manifests(cli, include_apps=include_apps)
        new_manifest = dict(manifest) if manifest is not None else {}
        compress = not args.no_compress
        verify_disk = args.verify_disk

        os_changed = []
        if not args.kernel_only:
            os_files = filter_files_for_arch(
                collect_os_files(), inf["arch"], all_arch=args.all_arch
            )
            os_changed = diff_files(cli, os_files, manifest, new_manifest, "rootfs", verify_all=args.verify_all)
            self_changed = [item for item in os_changed if is_self_ota_path(item[0])]
            if self_changed:
                print("  Updating crisp-ota first (self-update & live relaunch)...")
                upload_changed(cli, self_changed, "crisp-ota", verify_disk=True, compress=compress)
                os_changed = [item for item in os_changed if not is_self_ota_path(item[0])]
                if cli.relaunch():
                    cli = reconnect_after_relaunch(cli, host, args.port, sock_timeout=60.0)
                else:
                    print("  Note: target crisp-ota does not support live relaunch yet; continuing.")

        if include_apps:
            apps_files = filter_files_for_arch(
                collect_apps_files(), inf["arch"], all_arch=args.all_arch
            )
            require_apps_disk(cli, apps_files)
            print("  Updating apps disk...")
            changed = diff_files(cli, apps_files, manifest, new_manifest, "apps", verify_all=args.verify_all)
            upload_changed(cli, changed, "apps", verify_disk=verify_disk, compress=compress)

        if not args.kernel_only:
            print("  Updating OS rootfs...")
            upload_changed(cli, os_changed, "rootfs", verify_disk=verify_disk, compress=compress)
            if args.clean_shadows or manifest_has_shadows(manifest):
                cleanup_shadow_apps(cli, new_manifest)

        boot_entry = (len(full_boot_bytes), full_boot_crc)
        need_boot = (
            args.kernel_only
            or args.force_boot
            or manifest is None
            or manifest.get("/dev/boot") != boot_entry
        )

        if need_boot:
            saved_kb = (len(full_boot_bytes) - len(boot_bytes)) // 1024
            print(
                f"  Flashing OS boot image ({len(boot_bytes) // 1024} KB"
                f"{f', trimmed {saved_kb} KB trailing zeros' if saved_kb > 0 else ''})..."
            )
            t0 = time.monotonic()
            crc = cli.flash_boot(boot_bytes, reboot=False, compress=compress)
            dt = max(time.monotonic() - t0, 1e-3)
            print(
                f"  Boot image verified & flashed (CRC {crc:08x}, {dt:.1f}s, "
                f"{(len(boot_bytes) / 1024.0) / dt:.1f} KB/s)."
            )
            new_manifest["/dev/boot"] = boot_entry
            save_manifests(cli, orig_os, orig_apps, new_manifest, include_apps=include_apps)
            if not args.no_reboot:
                cli.reboot()
                print(f"  Macintosh is rebooting into the updated OS! (total {time.monotonic() - t_total:.1f}s)")
        else:
            save_manifests(cli, orig_os, orig_apps, new_manifest, include_apps=include_apps)
            print(f"  OS boot image unchanged (skipped /dev/boot flash).")
            if not args.no_reboot:
                cli.reboot()
                print(f"  Macintosh is rebooting! (total {time.monotonic() - t_total:.1f}s)")
    finally:
        cli.close()
    return 0


def cmd_reboot(args):
    host = resolve_host(args.host, args.port)
    with OtaClient(host, args.port) as cli:
        cli.reboot()
    print(f"Reboot sent to {host}.")
    return 0


def build_parser():
    ap = argparse.ArgumentParser(
        description="Over-the-network OS and App updater for the crisp OS"
    )
    ap.add_argument("--host", default=None, help="Mac IP address (auto-discovers if omitted)")
    ap.add_argument("--port", type=int, default=OTA_PORT, help=f"OTA port (default {OTA_PORT})")
    ap.add_argument("--fast", action="store_true", help=argparse.SUPPRESS)
    ap.add_argument("--verify-all", action="store_true",
                    help="Live-verify every target file on disk (CRC32) instead of trusting manifests")
    ap.add_argument("--verify-disk", action="store_true",
                    help="Read back each written file from disk on the Mac to verify CRC32")
    ap.add_argument("--all-arch", action="store_true",
                    help="Upload both 68000 and 68020 binaries (default: target CPU only)")
    ap.add_argument("--no-compress", action="store_true",
                    help="Disable LZ4 wire compression")
    ap.add_argument("--clean-shadows", action="store_true",
                    help="Probe and delete legacy rootfs shadow copies of /apps/bin binaries")

    sub = ap.add_subparsers(dest="cmd", required=True)

    p_disc = sub.add_parser("discover", help="Find Mac running /bin/crisp-ota on LAN")
    p_disc.add_argument("--timeout", type=float, default=2.0)
    p_disc.set_defaults(func=cmd_discover)

    p_stat = sub.add_parser("status", help="Query target arch, free RAM, and /dev/boot")
    p_stat.set_defaults(func=cmd_status)

    p_app = sub.add_parser("app", help="Install or update an app (stops running instance first)")
    p_app.add_argument("name", help="App name (e.g. crisp-terminal, net, mytool)")
    p_app.add_argument("--bin", default=None, help="Custom binary file path to upload")
    p_app.add_argument("--dest", default=None,
                       help="Destination directory on Mac (default: auto /apps/bin for app-disk apps, else /bin)")
    p_app.add_argument("--build", action="store_true", help="Run 'make os' or 'make apps' before uploading")
    p_app.add_argument("--no-68020", action="store_true", help="Skip /bin020/<name> upload")
    p_app.add_argument("--no-help", action="store_true", help="Skip /etc/help/<name>.md upload")
    p_app.set_defaults(func=cmd_app)

    p_apps = sub.add_parser("apps", help="Update the apps disk (/apps) without flashing the OS")
    p_apps.add_argument("--build", action="store_true", help="Run 'make apps' before uploading")
    p_apps.set_defaults(func=cmd_apps)

    p_os = sub.add_parser("os", help="Update apps disk, then OS rootfs/boot, then reboot")
    p_os.add_argument("--kernel-only", action="store_true", help="Only flash /dev/boot, skip apps and rootfs")
    p_os.add_argument("--os-only", action="store_true", help="Skip the apps disk and update only HD00")
    p_os.add_argument("--force-boot", action="store_true", help="Always flash /dev/boot even if unchanged")
    p_os.add_argument("--image", default=None, help="Custom boot .dsk path (default build/the_crisp_os.dsk)")
    p_os.add_argument("--build", action="store_true", help="Run 'make' (or 'make os' with --os-only/--kernel-only)")
    p_os.add_argument("--no-reboot", action="store_true", help="Flash without rebooting")
    p_os.set_defaults(func=cmd_os)

    p_upd = sub.add_parser("update", help="Same as os: apps first, then OS, then reboot")
    p_upd.add_argument("--kernel-only", action="store_true", help="Only flash /dev/boot, skip apps and rootfs")
    p_upd.add_argument("--os-only", action="store_true", help="Skip the apps disk and update only HD00")
    p_upd.add_argument("--force-boot", action="store_true", help="Always flash /dev/boot even if unchanged")
    p_upd.add_argument("--image", default=None, help="Custom boot .dsk path (default build/the_crisp_os.dsk)")
    p_upd.add_argument("--build", action="store_true", help="Run 'make' (or 'make os' with --os-only/--kernel-only)")
    p_upd.add_argument("--no-reboot", action="store_true", help="Flash without rebooting")
    p_upd.set_defaults(func=cmd_os)

    p_reb = sub.add_parser("reboot", help="Reboot the Macintosh")
    p_reb.set_defaults(func=cmd_reboot)

    return ap


def main():
    ap = build_parser()
    args = ap.parse_args()
    try:
        rc = args.func(args)
    except (OtaError, ConnectionError, OSError, ValueError) as e:
        sys.stderr.write(f"ERROR: {e}\n")
        return 1
    return rc


if __name__ == "__main__":
    sys.exit(main())
