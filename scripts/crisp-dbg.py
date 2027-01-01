#!/usr/bin/env python3
"""
scripts/crisp-dbg.py — Host remote hardware & network debugger for the crisp OS

Talks to /bin/crisp-dbg running on a Macintosh SE (over BlueSCSI v2 Wi-Fi or
Snow) using a resilient UDP control protocol (port 9999) and a dedicated TCP
benchmark endpoint (port 9998).
"""

import argparse
import json
import os
import socket
import struct
import sys
import time

CDBG_UDP_PORT = 9999
CDBG_TCP_PORT = 9998
CDBG_MAGIC = b"CDBG"
CDBG_HDR_FMT = ">4sBBHI"
CDBG_HDR_LEN = struct.calcsize(CDBG_HDR_FMT)

FLAG_RESET = 0x01
FLAG_RESP = 0x80
FLAG_ERR = 0x40

OP_DISCOVER = 0x01
OP_PING = 0x02
OP_STATS = 0x03
OP_EXEC = 0x04
OP_READFILE = 0x05
OP_UDP_BENCH = 0x06

EXEC_RUN = 0x00
EXEC_FETCH = 0x01

BENCH_START_RX = 0x01
BENCH_DATA = 0x02
BENCH_REPORT_RX = 0x03
BENCH_RUN_TX = 0x04
BENCH_REPORT_TX = 0x05

TCP_MODE_SINK = 1
TCP_MODE_SOURCE = 2
TCP_MODE_ECHO = 3

LAST_HOST_FILE = "/tmp/crisp-dbg.last_host"

EVENT_NAMES = {
    1: "SCSI_RESET",
    2: "SCSI_TIMEOUT",
    3: "SCSI_SEL_FAIL",
    4: "DP_RX_DROP",
    5: "DP_TRUNC",
    6: "DP_TX_ERR",
    7: "LWIP_PBUF_FAIL",
    8: "TCP_BACKPRESSURE",
    9: "TCP_ERR",
    10: "SOCK_TIMEOUT",
}

STAT_FIELDS = [
    "uptime_ticks",
    "reset_ticks",
    "scsi_xfer_calls",
    "scsi_select_fails",
    "scsi_phase_timeouts",
    "scsi_bus_resets",
    "scsi_bytes_in",
    "scsi_bytes_out",
    "scsi_xfer_ticks_total",
    "scsi_xfer_ticks_max",
    "dp_read6_calls",
    "dp_read6_empty",
    "dp_read6_multi",
    "dp_rx_frames",
    "dp_rx_bytes",
    "dp_rx_queue_drops",
    "dp_rx_malformed",
    "dp_tx_frames",
    "dp_tx_bytes",
    "dp_tx_errors",
    "dp_last_scsi_status",
    "net_poll_calls",
    "net_pbuf_alloc_fails",
    "net_input_drops",
    "sock_tcp_backpressure",
    "sock_tcp_tx_retries",
    "sock_tcp_err_resets",
    "sock_recv_timeouts",
    "lwip_link_xmit",
    "lwip_link_recv",
    "lwip_link_drop",
    "lwip_ip_xmit",
    "lwip_ip_recv",
    "lwip_ip_drop",
    "lwip_ip_chkerr",
    "lwip_tcp_xmit",
    "lwip_tcp_recv",
    "lwip_tcp_drop",
    "lwip_tcp_chkerr",
    "lwip_tcp_rterr",
    "lwip_tcp_memerr",
    "lwip_tcp_err",
    "lwip_udp_xmit",
    "lwip_udp_recv",
    "lwip_udp_drop",
    "lwip_udp_chkerr",
    "lwip_mem_used",
    "lwip_mem_max",
    "lwip_mem_err",
    "lwip_pbuf_used",
    "lwip_pbuf_max",
    "lwip_pbuf_err",
    "event_total",
    "event_count",
]

STATS_HDR_FMT = f">{len(STAT_FIELDS)}I"
STATS_HDR_LEN = struct.calcsize(STATS_HDR_FMT)
EVENT_FMT = ">IBBH"
EVENT_LEN = struct.calcsize(EVENT_FMT)
EVENTS_MAX = 32
PROFILE_FIELDS = [
    "scsi_sel_us",
    "scsi_data_in_us",
    "scsi_data_out_us",
    "scsi_wait_us",
    "net_rx_cpu_us",
    "net_tx_cpu_us",
]
PROFILE_FMT = f">{len(PROFILE_FIELDS)}I"
PROFILE_LEN = struct.calcsize(PROFILE_FMT)


def fmt_ip(val: int) -> str:
    return f"{(val >> 24) & 255}.{(val >> 16) & 255}.{(val >> 8) & 255}.{val & 255}"


def fmt_mac(b: bytes) -> str:
    return ":".join(f"{x:02x}" for x in b)


def pack_frame(op: int, flags: int, seq: int, payload: bytes = b"") -> bytes:
    return struct.pack(CDBG_HDR_FMT, CDBG_MAGIC, op, flags, seq & 0xFFFF, len(payload)) + payload


def unpack_frame(data: bytes):
    if len(data) < CDBG_HDR_LEN:
        return None
    magic, op, flags, seq, plen = struct.unpack(CDBG_HDR_FMT, data[:CDBG_HDR_LEN])
    if magic != CDBG_MAGIC or len(data) < CDBG_HDR_LEN + plen:
        return None
    return op, flags, seq, data[CDBG_HDR_LEN : CDBG_HDR_LEN + plen]


def parse_discover(payload: bytes) -> dict:
    fmt = ">IIIIII6sBBBBBbII64s36s"
    if len(payload) < struct.calcsize(fmt):
        raise ValueError(f"short discover payload ({len(payload)} bytes)")
    vals = struct.unpack(fmt, payload[: struct.calcsize(fmt)])
    return {
        "proto_ver": vals[0],
        "uptime_ticks": vals[1],
        "ip": fmt_ip(vals[2]),
        "netmask": fmt_ip(vals[3]),
        "gateway": fmt_ip(vals[4]),
        "dns": fmt_ip(vals[5]),
        "mac": fmt_mac(vals[6]),
        "wifi": bool(vals[7]),
        "scsi_id": vals[8],
        "cpu": "MC68020" if vals[9] else "MC68000",
        "radius": bool(vals[10]),
        "fpu": bool(vals[11]),
        "rssi": vals[12],
        "mem_total_kb": vals[13] // 1024,
        "mem_free_kb": vals[14] // 1024,
        "ssid": vals[15].split(b"\x00", 1)[0].decode("ascii", errors="replace"),
        "board": vals[16].split(b"\x00", 1)[0].decode("ascii", errors="replace"),
    }


def parse_stats(payload: bytes) -> dict:
    if len(payload) < STATS_HDR_LEN:
        raise ValueError(f"short stats payload ({len(payload)} bytes)")
    vals = struct.unpack(STATS_HDR_FMT, payload[:STATS_HDR_LEN])
    d = dict(zip(STAT_FIELDS, vals))
    events = []
    cnt = min(d["event_count"], EVENTS_MAX)
    off = STATS_HDR_LEN
    for _ in range(cnt):
        if off + EVENT_LEN > len(payload):
            break
        tick, kind, code, val = struct.unpack(EVENT_FMT, payload[off : off + EVENT_LEN])
        events.append({
            "tick": tick,
            "kind": EVENT_NAMES.get(kind, f"EV_{kind}"),
            "code": code,
            "val": val,
        })
        off += EVENT_LEN
    d["events"] = events
    prof_off = STATS_HDR_LEN + EVENTS_MAX * EVENT_LEN
    if len(payload) >= prof_off + PROFILE_LEN:
        pvals = struct.unpack(PROFILE_FMT, payload[prof_off : prof_off + PROFILE_LEN])
        for k, v in zip(PROFILE_FIELDS, pvals):
            d[k] = v
    else:
        for k in PROFILE_FIELDS:
            d[k] = 0
    return d


def diff_stats(before: dict, after: dict) -> dict:
    gauge_fields = {
        "uptime_ticks",
        "reset_ticks",
        "scsi_xfer_ticks_max",
        "dp_last_scsi_status",
        "lwip_mem_used",
        "lwip_mem_max",
        "lwip_pbuf_used",
        "lwip_pbuf_max",
        "event_count",
    }
    out = {}
    for k in STAT_FIELDS + PROFILE_FIELDS:
        if k in gauge_fields:
            out[k] = after[k]
        else:
            out[k] = after[k] - before[k]
    out["elapsed_ticks"] = after["uptime_ticks"] - before["uptime_ticks"]
    out["events"] = after["events"]
    return out


class CrispDbgClient:
    def __init__(self, host: str, port: int = CDBG_UDP_PORT, timeout: float = 1.5, retries: int = 4):
        self.host = host
        self.port = port
        self.timeout = timeout
        self.retries = retries
        self.seq = 1
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.settimeout(timeout)

    def close(self):
        self.sock.close()

    def rpc(self, op: int, flags: int = 0, payload: bytes = b"", timeout: float = None, retries: int = None):
        seq = self.seq
        self.seq = (self.seq + 1) & 0xFFFF
        pkt = pack_frame(op, flags, seq, payload)
        to = timeout if timeout is not None else self.timeout
        tries = retries if retries is not None else self.retries
        self.sock.settimeout(to)

        last_err = None
        for attempt in range(tries):
            t0 = time.monotonic()
            self.sock.sendto(pkt, (self.host, self.port))
            deadline = t0 + to
            while True:
                rem = deadline - time.monotonic()
                if rem <= 0:
                    last_err = TimeoutError(f"timeout waiting for op 0x{op:02x} (attempt {attempt + 1}/{tries})")
                    break
                self.sock.settimeout(rem)
                try:
                    data, _ = self.sock.recvfrom(4096)
                except socket.timeout:
                    last_err = TimeoutError(f"timeout waiting for op 0x{op:02x} (attempt {attempt + 1}/{tries})")
                    break
                parsed = unpack_frame(data)
                if not parsed:
                    continue
                rop, rflags, rseq, rpay = parsed
                if rop == op and rseq == seq and (rflags & FLAG_RESP):
                    if rflags & FLAG_ERR:
                        raise RuntimeError(rpay.decode("utf-8", errors="replace"))
                    return rflags, rpay, (time.monotonic() - t0) * 1000.0
        raise last_err

    def discover_info(self) -> dict:
        _, pay, _ = self.rpc(OP_DISCOVER)
        return parse_discover(pay)

    def get_stats(self, reset: bool = False) -> dict:
        _, pay, _ = self.rpc(OP_STATS, FLAG_RESET if reset else 0)
        return parse_stats(pay)

    def exec_cmd(self, cmd: str, timeout: float = 30.0) -> tuple:
        _, pay, _ = self.rpc(OP_EXEC, EXEC_RUN, cmd.encode("utf-8"), timeout=timeout, retries=1)
        if len(pay) < 12:
            raise RuntimeError("short OP_EXEC response")
        exit_code, total_len, elapsed_ticks = struct.unpack(">iII", pay[:12])
        out = bytearray(pay[12:])
        while len(out) < total_len:
            req = struct.pack(">II", len(out), 512)
            _, cpay, _ = self.rpc(OP_EXEC, EXEC_FETCH, req)
            if len(cpay) < 8:
                break
            chunk = cpay[8:]
            if not chunk:
                break
            out.extend(chunk)
        return exit_code, bytes(out[:total_len]), elapsed_ticks

    def read_file(self, remote_path: str) -> bytes:
        out = bytearray()
        path_b = remote_path.encode("utf-8")
        fsize = None
        while True:
            req = struct.pack(">II", len(out), 512) + path_b
            _, pay, _ = self.rpc(OP_READFILE, 0, req)
            if len(pay) < 8:
                raise RuntimeError("short OP_READFILE response")
            off, fsize = struct.unpack(">II", pay[:8])
            chunk = pay[8:]
            if off != len(out) or not chunk:
                break
            out.extend(chunk)
            if len(out) >= fsize:
                break
        return bytes(out)


def _lan_probe_targets() -> list:
    """Return broadcast + DaynaPORT ARP candidate IPs for reliable macOS discovery."""
    targets = ["255.255.255.255"]
    import subprocess, re
    try:
        out = subprocess.check_output(["ifconfig"], text=True, stderr=subprocess.DEVNULL, timeout=1.5)
        for m in re.finditer(r"broadcast\s+(\d+\.\d+\.\d+\.\d+)", out):
            ip = m.group(1)
            if ip not in targets:
                targets.append(ip)
    except Exception:
        pass
    try:
        out = subprocess.check_output(["arp", "-an"], text=True, stderr=subprocess.DEVNULL, timeout=1.5)
        for m in re.finditer(r"\((\d+\.\d+\.\d+\.\d+)\)\s+at\s+([0-9a-f:]+)", out, re.I):
            ip, mac = m.group(1), m.group(2).lower()
            parts = [p.zfill(2) for p in mac.split(":")]
            if len(parts) == 6 and parts[0] == "00" and parts[1] == "80" and parts[2] == "19":
                if ip not in targets:
                    targets.append(ip)
    except Exception:
        pass
    return targets


def discover_lan(timeout: float = 2.0) -> list:
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
    sock.settimeout(0.25)
    pkt = pack_frame(OP_DISCOVER, 0, 1, b"")
    targets = _lan_probe_targets()
    found = {}
    deadline = time.monotonic() + timeout
    next_send = 0.0
    while time.monotonic() < deadline:
        now = time.monotonic()
        if now >= next_send:
            for dst in targets:
                try:
                    sock.sendto(pkt, (dst, CDBG_UDP_PORT))
                except OSError:
                    pass
            next_send = now + 0.5
        try:
            data, addr = sock.recvfrom(2048)
        except socket.timeout:
            continue
        parsed = unpack_frame(data)
        if not parsed:
            continue
        rop, rflags, _, rpay = parsed
        if rop == OP_DISCOVER and (rflags & FLAG_RESP):
            try:
                info = parse_discover(rpay)
                info["src_ip"] = addr[0]
                found[addr[0]] = info
            except ValueError:
                pass
    sock.close()
    return list(found.values())


def resolve_host(explicit_host: str) -> str:
    if explicit_host:
        try:
            with open(LAST_HOST_FILE, "w", encoding="utf-8") as f:
                f.write(explicit_host.strip() + "\n")
        except OSError:
            pass
        return explicit_host

    hosts = discover_lan(timeout=1.5)
    if hosts:
        ip = hosts[0]["src_ip"]
        try:
            with open(LAST_HOST_FILE, "w", encoding="utf-8") as f:
                f.write(ip + "\n")
        except OSError:
            pass
        return ip

    if os.path.exists(LAST_HOST_FILE):
        with open(LAST_HOST_FILE, "r", encoding="utf-8") as f:
            cached = f.read().strip()
            if cached:
                return cached

    sys.stderr.write("error: no crisp-dbg agent found on LAN (pass --host <IP>)\n")
    sys.exit(1)


def print_discover_info(info: dict):
    extra = []
    if info["radius"]:
        extra.append("Radius 16")
    if info["fpu"]:
        extra.append("68881 FPU")
    hw_str = " + ".join([info["cpu"]] + extra)
    print(f"Macintosh SE ({hw_str}) @ {info['ip']}")
    print(f"  MAC    : {info['mac']}  SCSI ID {info['scsi_id']}  uptime {info['uptime_ticks'] / 60.0:.1f}s")
    print(f"  Net    : mask {info['netmask']}  gw {info['gateway']}  dns {info['dns']}")
    if info["wifi"]:
        print(f"  Wi-Fi  : '{info['ssid']}'  RSSI {info['rssi']} dBm")
    print(f"  RAM    : {info['mem_free_kb']} KB free / {info['mem_total_kb']} KB total")


def print_stats(st: dict, title: str = "Kernel Network & SCSI Telemetry"):
    print(f"\n=== {title} ===")
    avg_ms = 0.0
    if st["scsi_xfer_calls"] > 0:
        avg_ms = (st["scsi_xfer_ticks_total"] * (1000.0 / 60.0)) / st["scsi_xfer_calls"]
    print(
        f"  SCSI      : xfers={st['scsi_xfer_calls']}  in={st['scsi_bytes_in']}B  out={st['scsi_bytes_out']}B  "
        f"sel_fail={st['scsi_select_fails']}  timeouts={st['scsi_phase_timeouts']}  resets={st['scsi_bus_resets']}  "
        f"ticks={st['scsi_xfer_ticks_total']} (avg {avg_ms:.2f}ms, max {st['scsi_xfer_ticks_max']}t)"
    )
    print(
        f"  DaynaPORT : read6={st['dp_read6_calls']} (empty={st['dp_read6_empty']}, multi={st['dp_read6_multi']})  "
        f"rx={st['dp_rx_frames']} ({st['dp_rx_bytes']}B)  q_drops={st['dp_rx_queue_drops']}  malformed={st['dp_rx_malformed']}"
    )
    print(
        f"              tx={st['dp_tx_frames']} ({st['dp_tx_bytes']}B)  tx_err={st['dp_tx_errors']}  "
        f"last_scsi_st=0x{st['dp_last_scsi_status']:x}"
    )
    print(
        f"  Net/Sock  : polls={st['net_poll_calls']}  pbuf_fail={st['net_pbuf_alloc_fails']}  in_drop={st['net_input_drops']}  "
        f"tcp_bp={st['sock_tcp_backpressure']}  tcp_tx_retry={st['sock_tcp_tx_retries']}  "
        f"tcp_rst={st['sock_tcp_err_resets']}  rx_to={st['sock_recv_timeouts']}"
    )
    print(
        f"  lwIP Link : xmit={st['lwip_link_xmit']}  recv={st['lwip_link_recv']}  drop={st['lwip_link_drop']}"
    )
    print(
        f"  lwIP IP   : xmit={st['lwip_ip_xmit']}  recv={st['lwip_ip_recv']}  drop={st['lwip_ip_drop']}  chkerr={st['lwip_ip_chkerr']}"
    )
    print(
        f"  lwIP TCP  : xmit={st['lwip_tcp_xmit']}  recv={st['lwip_tcp_recv']}  drop={st['lwip_tcp_drop']}  "
        f"chkerr={st['lwip_tcp_chkerr']}  rterr={st['lwip_tcp_rterr']}  memerr={st['lwip_tcp_memerr']}  err={st['lwip_tcp_err']}"
    )
    print(
        f"  lwIP UDP  : xmit={st['lwip_udp_xmit']}  recv={st['lwip_udp_recv']}  drop={st['lwip_udp_drop']}  chkerr={st['lwip_udp_chkerr']}"
    )
    print(
        f"  lwIP Mem  : heap={st['lwip_mem_used']}B (max {st['lwip_mem_max']}B, err={st['lwip_mem_err']})  "
        f"pbuf_pool={st['lwip_pbuf_used']} (max {st['lwip_pbuf_max']}, err={st['lwip_pbuf_err']})"
    )
    prof_tot = (
        st.get("scsi_sel_us", 0)
        + st.get("scsi_data_in_us", 0)
        + st.get("scsi_data_out_us", 0)
        + st.get("scsi_wait_us", 0)
        + st.get("net_rx_cpu_us", 0)
        + st.get("net_tx_cpu_us", 0)
    )
    if prof_tot > 0:
        print(
            f"  Timing(ms): scsi_sel={st['scsi_sel_us']/1000.0:.1f}  "
            f"data_in={st['scsi_data_in_us']/1000.0:.1f}  "
            f"data_out={st['scsi_data_out_us']/1000.0:.1f}  "
            f"scsi_wait={st['scsi_wait_us']/1000.0:.1f}  "
            f"rx_cpu={st['net_rx_cpu_us']/1000.0:.1f}  "
            f"tx_cpu={st['net_tx_cpu_us']/1000.0:.1f}"
        )
    events = st.get("events", [])
    if events:
        print(f"  Events    : total={st['event_total']} (showing last {len(events)})")
        for ev in events[-10:]:
            print(f"    t={ev['tick']:8d}  {ev['kind']:16s}  code={ev['code']}  val={ev['val']}")


def run_ping(cli: CrispDbgClient, count: int, size: int):
    rtts = []
    sent = 0
    payload = bytes((i & 0xFF) for i in range(size))
    for i in range(count):
        sent += 1
        try:
            _, rpay, rtt = cli.rpc(OP_PING, 0, payload, timeout=1.5, retries=1)
            rtts.append(rtt)
            se_tick = struct.unpack(">I", rpay[:4])[0] if len(rpay) >= 4 else 0
            print(f"  seq={i + 1:3d}  bytes={len(rpay) - 4}  rtt={rtt:6.1f} ms  se_tick={se_tick}")
        except TimeoutError:
            print(f"  seq={i + 1:3d}  TIMEOUT")
        time.sleep(0.05)

    loss = ((sent - len(rtts)) / sent * 100.0) if sent else 0.0
    if rtts:
        avg = sum(rtts) / len(rtts)
        jit = sum(abs(rtts[i] - rtts[i - 1]) for i in range(1, len(rtts))) / max(1, len(rtts) - 1)
        print(
            f"Ping summary: {len(rtts)}/{sent} recv ({loss:.1f}% loss)  "
            f"min={min(rtts):.1f}ms  avg={avg:.1f}ms  max={max(rtts):.1f}ms  jitter={jit:.1f}ms"
        )
    else:
        print(f"Ping summary: 0/{sent} recv (100.0% loss)")


def run_udp_bench(cli: CrispDbgClient, direction: str, count: int, size: int, pace_ms: float):
    before = cli.get_stats(reset=False)
    print(f"\n--- UDP bench ({direction}, count={count}, size={size}B, pace={pace_ms}ms) ---")

    if direction == "rx":
        # Host -> Mac
        cli.rpc(OP_UDP_BENCH, BENCH_START_RX, struct.pack(">II", count, size))
        pad = bytes((i & 0xFF) for i in range(max(0, size - 4)))
        t0 = time.monotonic()
        for i in range(count):
            pay = struct.pack(">I", i) + pad
            pkt = pack_frame(OP_UDP_BENCH, BENCH_DATA, i & 0xFFFF, pay)
            cli.sock.sendto(pkt, (cli.host, cli.port))
            if pace_ms > 0:
                time.sleep(pace_ms / 1000.0)
        wall = time.monotonic() - t0
        time.sleep(0.25)
        _, rpay, _ = cli.rpc(OP_UDP_BENCH, BENCH_REPORT_RX)
        rx_cnt, rx_bytes, ooo, se_ticks, max_idx = struct.unpack(">IIIII", rpay[:20])
        loss = (count - rx_cnt) / max(1, count) * 100.0
        se_sec = max(se_ticks / 60.0, 0.001)
        kbps = (rx_bytes / 1024.0) / se_sec
        print(
            f"  Host->Mac: sent={count}  mac_rx={rx_cnt} ({loss:.1f}% loss, ooo={ooo}, max_idx={max_idx})  "
            f"wall={wall:.2f}s  se_ticks={se_ticks} ({se_sec:.2f}s)  rate={kbps:.1f} KB/s"
        )
    else:
        # Mac -> Host
        pace_ticks = max(0, int(round(pace_ms / 16.67)))
        seq = cli.seq
        cli.seq = (cli.seq + 1) & 0xFFFF
        req = pack_frame(OP_UDP_BENCH, BENCH_RUN_TX, seq, struct.pack(">III", count, size, pace_ticks))
        cli.sock.sendto(req, (cli.host, cli.port))

        rx_cnt = 0
        rx_bytes = 0
        ooo = 0
        max_idx = -1
        t0 = None
        t1 = None
        summary = None
        cli.sock.settimeout(2.5)
        while True:
            try:
                data, _ = cli.sock.recvfrom(2048)
            except socket.timeout:
                break
            parsed = unpack_frame(data)
            if not parsed:
                continue
            rop, rflags, _, rpay = parsed
            if rop != OP_UDP_BENCH:
                continue
            sub = rflags & ~FLAG_RESP
            if sub == BENCH_DATA:
                now = time.monotonic()
                if t0 is None:
                    t0 = now
                t1 = now
                rx_cnt += 1
                rx_bytes += len(rpay)
                if len(rpay) >= 4:
                    idx = struct.unpack(">I", rpay[:4])[0]
                    if idx <= max_idx:
                        ooo += 1
                    else:
                        max_idx = idx
            elif sub == BENCH_REPORT_TX and len(rpay) >= 12:
                summary = struct.unpack(">III", rpay[:12])
                break

        wall = max((t1 - t0) if (t0 and t1) else 0.001, 0.001)
        sent_cnt = summary[0] if summary else count
        se_ticks = summary[2] if summary else 0
        loss = (sent_cnt - rx_cnt) / max(1, sent_cnt) * 100.0
        kbps = (rx_bytes / 1024.0) / wall
        print(
            f"  Mac->Host: mac_sent={sent_cnt}  host_rx={rx_cnt} ({loss:.1f}% loss, ooo={ooo})  "
            f"wall={wall:.2f}s  se_ticks={se_ticks}  rate={kbps:.1f} KB/s"
        )

    after = cli.get_stats(reset=False)
    print_stats(diff_stats(before, after), title=f"Kernel Deltas during UDP {direction}")


def run_tcp_bench(cli: CrispDbgClient, direction: str, total_bytes: int, chunk: int, timeout: float = 15.0):
    mode_map = {"tx": TCP_MODE_SINK, "rx": TCP_MODE_SOURCE, "echo": TCP_MODE_ECHO}
    mode = mode_map[direction]
    before = cli.get_stats(reset=False)
    print(f"\n--- TCP bench ({direction}, total={total_bytes}B, chunk={chunk}B) ---")

    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.settimeout(timeout)
    t0 = time.monotonic()
    err_msg = None
    bytes_done = 0
    se_summary = None

    try:
        s.connect((cli.host, CDBG_TCP_PORT))
        s.sendall(struct.pack(">III", mode, total_bytes, chunk))
        pattern = bytes(((0xA5 ^ i) & 0xFF) for i in range(chunk))

        if mode == TCP_MODE_SINK:
            rem = total_bytes
            while rem > 0:
                n = min(rem, chunk)
                s.sendall(pattern[:n])
                bytes_done += n
                rem -= n
            res = b""
            while len(res) < 16:
                part = s.recv(16 - len(res))
                if not part:
                    break
                res += part
            if len(res) == 16:
                se_summary = struct.unpack(">IIII", res)

        elif mode == TCP_MODE_SOURCE:
            want = total_bytes + 16
            tail = bytearray()
            while bytes_done < total_bytes:
                part = s.recv(min(4096, want - bytes_done))
                if not part:
                    break
                if bytes_done + len(part) <= total_bytes:
                    bytes_done += len(part)
                else:
                    take = total_bytes - bytes_done
                    bytes_done += take
                    tail.extend(part[take:])
            while len(tail) < 16:
                part = s.recv(16 - len(tail))
                if not part:
                    break
                tail.extend(part)
            if len(tail) >= 16:
                se_summary = struct.unpack(">IIII", tail[:16])

        elif mode == TCP_MODE_ECHO:
            rem = total_bytes
            while rem > 0:
                n = min(rem, chunk)
                s.sendall(pattern[:n])
                got = 0
                while got < n:
                    part = s.recv(n - got)
                    if not part:
                        raise ConnectionError("EOF during TCP echo")
                    got += len(part)
                bytes_done += n
                rem -= n
            res = b""
            while len(res) < 16:
                part = s.recv(16 - len(res))
                if not part:
                    break
                res += part
            if len(res) == 16:
                se_summary = struct.unpack(">IIII", res)
    except Exception as exc:
        err_msg = str(exc)
    finally:
        s.close()

    wall = max(time.monotonic() - t0, 0.001)
    kbps = (bytes_done / 1024.0) / wall
    if err_msg:
        print(f"  TCP {direction} FAILED after {bytes_done}/{total_bytes}B in {wall:.2f}s: {err_msg}")
    else:
        se_str = ""
        if se_summary and se_summary[0] == 0x54435031:
            se_str = f"  se_done={se_summary[1]}B  se_ticks={se_summary[2]} ({se_summary[2] / 60.0:.2f}s)  se_err={se_summary[3]}"
        print(f"  TCP {direction}: {bytes_done}/{total_bytes}B in {wall:.2f}s ({kbps:.1f} KB/s){se_str}")

    try:
        after = cli.get_stats(reset=False)
        print_stats(diff_stats(before, after), title=f"Kernel Deltas during TCP {direction}")
    except Exception as exc:
        print(f"  (failed to fetch post-TCP UDP stats: {exc})")


def cmd_diagnose(cli: CrispDbgClient):
    print("============================================================")
    print("  the crisp OS — Real Hardware Network Diagnostic Suite")
    print("============================================================")
    info = cli.discover_info()
    print_discover_info(info)

    print("\n[1/6] Resetting kernel counters...")
    cli.get_stats(reset=True)

    print("\n[2/6] UDP Ping (10 x 64B)...")
    run_ping(cli, count=10, size=64)

    print("\n[3/6] UDP Host->Mac burst (100 x 512B, unpaced)...")
    run_udp_bench(cli, "rx", count=100, size=512, pace_ms=0.0)

    print("\n[4/6] UDP Mac->Host burst (100 x 512B, unpaced)...")
    run_udp_bench(cli, "tx", count=100, size=512, pace_ms=0.0)

    print("\n[5/6] TCP Host->Mac SINK (32 KB, 1024B chunks)...")
    run_tcp_bench(cli, "tx", total_bytes=32768, chunk=1024)

    print("\n[6/6] TCP Mac->Host SOURCE (32 KB, 1024B chunks)...")
    run_tcp_bench(cli, "rx", total_bytes=32768, chunk=1024)

    final_st = cli.get_stats(reset=False)
    print_stats(final_st, title="Cumulative Session Telemetry & Events")


def remote(cli: CrispDbgClient, cmd: str, timeout: float = 60.0, show: bool = True) -> str:
    _, out, _ = cli.exec_cmd(cmd, timeout=timeout)
    text = out.decode("utf-8", errors="replace")
    if show:
        sys.stdout.write(text)
        sys.stdout.flush()
    return text


def cmd_floppy(cli: CrispDbgClient, args):
    fd = f"fdtest -d {args.drive}"
    act = args.action
    rest = " ".join(args.rest)
    if act == "status":
        remote(cli, f"{fd} status")
    elif act == "stats":
        remote(cli, f"{fd} reset" if args.reset else f"{fd} stats")
    elif act == "test":
        remote(cli, f"{fd} reset")
        st = remote(cli, f"{fd} status")
        if "installed" not in st or "not installed" in st:
            sys.exit("No usable floppy drive.")
        remote(cli, f"{fd} sense 10 200")
        if "disk=out" in st:
            print("Drive is empty; only sensing was tested.")
        else:
            remote(cli, f"{fd} seek 79; {fd} seek 0")
            first, last = (0, 79) if args.full else (None, None)
            chunks = ([(t, t + 7) for t in range(first, last, 8)] if args.full
                      else [(t, t) for t in (0, 16, 32, 48, 64, 79)])
            ok = failed = 0
            for a, b in chunks:
                out = remote(cli, f"{fd} scan {a} {b}", timeout=300.0)
                for line in out.splitlines():
                    if line.startswith("scan:"):
                        w = line.split()
                        ok, failed = ok + int(w[1]), failed + int(w[3])
                if failed and not ok:
                    break
            remote(cli, f"{fd} stop")
            print(f"Total: {ok} tracks ok, {failed} failed")
        remote(cli, f"{fd} stats")
    elif act == "write":
        if not args.erase or len(args.rest) != 2:
            sys.exit("usage: floppy write <track> <side> --erase")
        remote(cli, f"{fd} write {rest} --erase", timeout=120.0)
    else:
        remote(cli, f"{fd} {act} {rest}".strip(), timeout=300.0)


def main():
    p = argparse.ArgumentParser(description="Host remote debugger for /bin/crisp-dbg")
    p.add_argument("--host", help="Macintosh SE IP address (auto-discovers on LAN if omitted)")
    p.add_argument("--port", type=int, default=CDBG_UDP_PORT, help="UDP port (default 9999)")
    sub = p.add_subparsers(dest="cmd", required=True)

    sub.add_parser("discover", help="Broadcast on LAN to discover crisp-dbg agents")
    sub.add_parser("status", help="Show hardware, Wi-Fi, IP, and full kernel telemetry")

    sp_stats = sub.add_parser("stats", help="Fetch kernel SCSI/DaynaPORT/lwIP counters")
    sp_stats.add_argument("--reset", action="store_true", help="Reset counters after reading")
    sp_stats.add_argument("--watch", type=float, default=0.0, help="Poll deltas every N seconds")
    sp_stats.add_argument("--json", action="store_true", help="Output raw JSON")

    sp_ping = sub.add_parser("ping", help="UDP RTT, jitter, and packet loss test")
    sp_ping.add_argument("-c", "--count", type=int, default=10)
    sp_ping.add_argument("-s", "--size", type=int, default=64)

    sp_ub = sub.add_parser("bench-udp", help="UDP burst throughput & loss benchmark")
    sp_ub.add_argument("--dir", choices=["rx", "tx"], default="rx", help="rx=Host->Mac, tx=Mac->Host")
    sp_ub.add_argument("--count", type=int, default=200)
    sp_ub.add_argument("--size", type=int, default=512)
    sp_ub.add_argument("--pace-ms", type=float, default=0.0)

    sp_tb = sub.add_parser("bench-tcp", help="TCP throughput/stall benchmark")
    sp_tb.add_argument("--dir", choices=["tx", "rx", "echo"], default="tx", help="tx=Host->Mac, rx=Mac->Host")
    sp_tb.add_argument("--bytes", type=int, default=65536)
    sp_tb.add_argument("--chunk", type=int, default=1024)
    sp_tb.add_argument("--timeout", type=float, default=15.0)

    sp_exec = sub.add_parser("exec", help="Execute a shell command on the Macintosh SE")
    sp_exec.add_argument("command", help="Command string passed to /bin/sh -c")
    sp_exec.add_argument("--timeout", type=float, default=30.0)

    sp_cat = sub.add_parser("cat", help="Print a file from the Macintosh SE")
    sp_cat.add_argument("path")

    sp_pull = sub.add_parser("pull", help="Download a file from the Macintosh SE")
    sp_pull.add_argument("remote_path")
    sp_pull.add_argument("local_path")

    sp_fd = sub.add_parser("floppy", help="Floppy drive diagnostics through fdtest")
    sp_fd.add_argument("action", choices=["status", "stats", "test", "sense", "seek", "read",
                                          "scan", "write", "eject", "stop", "auto", "mount"])
    sp_fd.add_argument("rest", nargs="*", help="Arguments passed to fdtest")
    sp_fd.add_argument("-d", "--drive", type=int, choices=[0, 1], default=0)
    sp_fd.add_argument("--reset", action="store_true", help="Clear counters (stats)")
    sp_fd.add_argument("--full", action="store_true", help="Read every track (test)")
    sp_fd.add_argument("--erase", action="store_true", help="Allow a destructive test write")

    sub.add_parser("diagnose", help="Run full automated diagnostic & benchmark suite")

    args = p.parse_args()

    if args.cmd == "discover":
        hosts = discover_lan(timeout=2.0)
        if not hosts:
            print("No crisp-dbg agents found on LAN.")
            sys.exit(1)
        for info in hosts:
            print_discover_info(info)
        return

    host = resolve_host(args.host)
    cli = CrispDbgClient(host, args.port)
    try:
        if args.cmd == "status":
            print_discover_info(cli.discover_info())
            print_stats(cli.get_stats(reset=False))
        elif args.cmd == "stats":
            if args.watch > 0:
                prev = cli.get_stats(reset=args.reset)
                print_stats(prev, title="Initial Snapshot")
                while True:
                    time.sleep(args.watch)
                    cur = cli.get_stats(reset=False)
                    d = diff_stats(prev, cur)
                    if args.json:
                        print(json.dumps(d))
                    else:
                        print_stats(d, title=f"Delta ({args.watch:.1f}s)")
                    prev = cur
            else:
                st = cli.get_stats(reset=args.reset)
                if args.json:
                    print(json.dumps(st, indent=2))
                else:
                    print_stats(st)
        elif args.cmd == "ping":
            run_ping(cli, args.count, args.size)
        elif args.cmd == "bench-udp":
            run_udp_bench(cli, args.dir, args.count, args.size, args.pace_ms)
        elif args.cmd == "bench-tcp":
            run_tcp_bench(cli, args.dir, args.bytes, args.chunk, args.timeout)
        elif args.cmd == "exec":
            rc, out, ticks = cli.exec_cmd(args.command, timeout=args.timeout)
            sys.stdout.buffer.write(out)
            if out and not out.endswith(b"\n"):
                sys.stdout.write("\n")
            print(f"[exit={rc}, {ticks} ticks / {ticks / 60.0:.2f}s]")
        elif args.cmd == "cat":
            data = cli.read_file(args.path)
            sys.stdout.buffer.write(data)
        elif args.cmd == "pull":
            data = cli.read_file(args.remote_path)
            with open(args.local_path, "wb") as f:
                f.write(data)
            print(f"Saved {len(data)} bytes to {args.local_path}")
        elif args.cmd == "floppy":
            cmd_floppy(cli, args)
        elif args.cmd == "diagnose":
            cmd_diagnose(cli)
    finally:
        cli.close()


if __name__ == "__main__":
    main()
