# crisp-dbg

Remote hardware and network debugging agent for **the crisp OS**.

## Usage

```
crisp-dbg
```

## Overview

`crisp-dbg` listens on the DaynaPORT / BlueSCSI Wi-Fi interface so a host
machine running `scripts/crisp-dbg.py` can inspect kernel SCSI, DaynaPORT, and
lwIP telemetry, run UDP/TCP throughput benchmarks, execute commands, and read
logs from real Macintosh hardware.

- **UDP 9999**: LAN auto-discovery, ping/jitter, kernel telemetry (`SYS_NETSTATS`),
  remote command capture, chunked file read, and UDP burst benchmarks.
- **TCP 9998**: TCP sink, source, and echo throughput benchmarks.

If the interface is down on startup, `crisp-dbg` runs `net up` automatically.
Press **Ctrl-C** to stop the agent.

## Floppy diagnostics

```
python3 scripts/crisp-dbg.py floppy status
python3 scripts/crisp-dbg.py floppy stats
python3 scripts/crisp-dbg.py floppy test [--full]
python3 scripts/crisp-dbg.py floppy write 79 1 --erase
```
