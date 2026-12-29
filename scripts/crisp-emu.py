#!/usr/bin/env python3
"""Headless Snow runner for the crisp OS.

Agents: start with

    python3 scripts/crisp-emu.py doctor
    python3 scripts/crisp-emu.py smoke

The debug kernel mirrors the console to SCC Channel A. Release images do not,
so this script always boots build/HD00_the_crisp_os_DEBUG.hda.

SCSI map used by crisp (not Nugget Linux):
  --scsi0  OS disk   HD00_the_crisp_os_DEBUG.hda
  --scsi2  home disk HD20_the_crisp_home.hda
  --scsi3  wiki disk HD30_nugwiki.hda (optional; mounted at /wiki)

Override discovery with CRISP_NUGGET, CRISP_ROM, CRISP_SNOW_APP, CRISP_TOOLCHAIN.
Artifacts land in build/emu-run/latest/.
"""
from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
DEBUG_HDA = REPO / "build" / "HD00_the_crisp_os_DEBUG.hda"
HOME_HDA = REPO / "build" / "HD20_the_crisp_home.hda"
APPS_HDA = REPO / "build" / "HD10_the_crisp_apps_DEBUG.hda"
APPS_HDA_REL = REPO / "build" / "HD10_the_crisp_apps.hda"
WIKI_HDA = REPO / "build" / "HD30_nugwiki.hda"
SNOWW_DEBUG = REPO / "emu" / "the_crisp_DEBUG.snoww"
RUN_DIR = REPO / "build" / "emu-run" / "latest"
DEFAULT_PROMPT = "homeless:~#"
SENTINEL_CMD = "echo CRISP_EMU_'OK'"
SENTINEL_OUT = "CRISP_EMU_OK"
BOOT_CYCLES = 250_000_000
RUN_CYCLES = 500_000_000
SMOKE_CYCLES = 700_000_000
EXTRA_ARGS: list[str] = []
FORCE_SHELL = False
DEFER_FLOPPY = False


def env_path(name: str) -> Path | None:
    val = os.environ.get(name)
    return Path(val).expanduser() if val else None


def first_existing(candidates: list[Path | None]) -> Path | None:
    for path in candidates:
        if path is None:
            continue
        try:
            resolved = path.expanduser().resolve()
        except OSError:
            continue
        if resolved.exists():
            return resolved
    return None


def snoww_rom() -> Path | None:
    if not SNOWW_DEBUG.is_file():
        return None
    try:
        data = json.loads(SNOWW_DEBUG.read_text())
    except (OSError, json.JSONDecodeError):
        return None
    rel = data.get("rom_path")
    if not rel:
        return None
    return (SNOWW_DEBUG.parent / rel)


def find_nugget() -> Path | None:
    which = shutil.which("nugget_debug")
    return first_existing([
        env_path("CRISP_NUGGET"),
        REPO.parent / "snow" / "target" / "release" / "nugget_debug",
        REPO.parent.parent / "snow" / "target" / "release" / "nugget_debug",
        Path(which) if which else None,
    ])


def find_rom() -> Path | None:
    return first_existing([
        env_path("CRISP_ROM"),
        snoww_rom(),
        REPO.parent / "mac68k-linux" / "roms" / "MacSE.ROM",
        REPO.parent / "roms" / "MacSE.ROM",
        Path.home() / "build" / "nugget" / "mac68k-linux" / "roms" / "MacSE.ROM",
    ])


def find_snow_app() -> Path | None:
    return first_existing([
        env_path("CRISP_SNOW_APP"),
        Path.home() / "Applications" / "Snow.app",
        Path("/Applications/Snow.app"),
    ])


def find_toolchain() -> Path | None:
    env = env_path("CRISP_TOOLCHAIN")
    home_tc = Path.home() / "build" / "m68k-gcc-toolchain"
    gcc = first_existing([
        (env / "bin" / "m68k-elf-gcc") if env else None,
        home_tc / "bin" / "m68k-elf-gcc",
        Path(shutil.which("m68k-elf-gcc") or ""),
    ])
    return gcc.parent.parent if gcc else None


def submodule_report() -> list[dict]:
    ports = []
    ports_dir = REPO / "ports"
    if not ports_dir.is_dir():
        return ports
    for port_mk in sorted(ports_dir.glob("*/port.mk")):
        name = port_mk.parent.name
        upstream = port_mk.parent / "upstream"
        present = upstream.is_dir() and any(upstream.iterdir())
        url = None
        gitmodules = REPO / ".gitmodules"
        if gitmodules.is_file():
            section = f'[submodule "ports/{name}/upstream"]'
            text = gitmodules.read_text()
            if section in text:
                after = text.split(section, 1)[1]
                for line in after.splitlines():
                    if line.startswith("["):
                        break
                    if "url" in line and "=" in line:
                        url = line.split("=", 1)[1].strip()
        ports.append({
            "name": name,
            "upstream": str(upstream.relative_to(REPO)),
            "checked_out": present,
            "url": url,
        })
    return ports


def doctor_data() -> dict:
    nugget = find_nugget()
    rom = find_rom()
    snow = find_snow_app()
    toolchain = find_toolchain()
    ports = submodule_report()
    missing = []
    if nugget is None:
        missing.append("nugget_debug (set CRISP_NUGGET or build snow/target/release/nugget_debug)")
    if rom is None:
        missing.append("MacSE.ROM (set CRISP_ROM)")
    if toolchain is None:
        missing.append("m68k-elf-gcc (set CRISP_TOOLCHAIN or run scripts/setup-toolchain.sh)")
    return {
        "repo": str(REPO),
        "nugget_debug": str(nugget) if nugget else None,
        "rom": str(rom) if rom else None,
        "snow_app": str(snow) if snow else None,
        "toolchain": str(toolchain) if toolchain else None,
        "debug_hda": str(DEBUG_HDA) if DEBUG_HDA.is_file() else None,
        "home_hda": str(HOME_HDA) if HOME_HDA.is_file() else None,
        "apps_hda": str(APPS_HDA) if APPS_HDA.is_file() else None,
        "snoww": str(SNOWW_DEBUG) if SNOWW_DEBUG.is_file() else None,
        "prompt": DEFAULT_PROMPT,
        "serial_required": "make debug (CRISP_DEBUG mirrors console to SCC A)",
        "scsi": {"0": "OS debug disk", "2": "home disk"},
        "ports": ports,
        "ok": not missing,
        "missing": missing,
        "artifacts": str(RUN_DIR),
    }


def print_doctor(data: dict) -> None:
    def row(label: str, value: str | None) -> None:
        print(f"  {label:<14} {value or 'MISSING'}")

    print("crisp-emu doctor")
    row("repo", data["repo"])
    row("nugget_debug", data["nugget_debug"])
    row("rom", data["rom"])
    row("snow_app", data["snow_app"])
    row("toolchain", data["toolchain"])
    row("debug_hda", data["debug_hda"])
    row("home_hda", data["home_hda"])
    row("snoww", data["snoww"])
    print(f"  {'prompt':<14} {data['prompt']}")
    print(f"  {'serial':<14} {data['serial_required']}")
    print(f"  {'scsi':<14} ID0=OS debug, ID2=home, ID3=wiki if HD30 exists")
    for port in data["ports"]:
        state = "checked out" if port["checked_out"] else "missing (optional)"
        print(f"  port {port['name']:<9} {state}  {port['url'] or ''}")
    if data["missing"]:
        print("missing:")
        for item in data["missing"]:
            print(f"  - {item}")
    else:
        print("ok: emulator, ROM, and toolchain found")
    print(f"artifacts: {data['artifacts']}")
    print("next: python3 scripts/crisp-emu.py smoke")


def write_json(path: Path, payload: dict) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(payload, indent=2) + "\n")


def run_make_debug() -> None:
    print("building debug image: make debug")
    subprocess.run(["make", "debug"], cwd=REPO, check=True)


def ensure_debug_image(build: bool) -> None:
    if DEBUG_HDA.is_file() and HOME_HDA.is_file() and not build:
        return
    if not build and not DEBUG_HDA.is_file():
        raise SystemExit("debug disk missing; run make debug or pass --build")
    if build or not DEBUG_HDA.is_file() or not HOME_HDA.is_file():
        run_make_debug()
    if not DEBUG_HDA.is_file():
        raise SystemExit(f"expected {DEBUG_HDA} after make debug")
    if not HOME_HDA.is_file():
        raise SystemExit(f"expected {HOME_HDA} after make debug")


def prepare_run_dir() -> None:
    if RUN_DIR.exists():
        shutil.rmtree(RUN_DIR)
    RUN_DIR.mkdir(parents=True, exist_ok=True)


def nugget_cmd(
    nugget: Path,
    rom: Path,
    cycles: int,
    serial: Path,
    screenshot: Path,
    expect: list[str],
    stop_on: str | None,
) -> list[str]:
    home = HOME_HDA
    if FORCE_SHELL:
        # Boot a copy of the home disk with the desktop turned off.
        home = RUN_DIR / "home.hda"
        home.write_bytes(HOME_HDA.read_bytes().replace(b"boot_desktop=1", b"boot_desktop=0"))
    cmd = [
        str(nugget),
        "--rom", str(rom),
        "--scsi0", str(DEBUG_HDA),
        "--scsi2", str(home),
        "--cycles", str(cycles),
        "--serial-out", str(serial),
        "--screenshot", str(screenshot),
    ]
    if APPS_HDA.is_file():
        cmd.extend(["--scsi1", str(APPS_HDA)])
    elif APPS_HDA_REL.is_file():
        cmd.extend(["--scsi1", str(APPS_HDA_REL)])
    if WIKI_HDA.is_file():
        cmd.extend(["--scsi3", str(WIKI_HDA)])
    cmd.extend(EXTRA_ARGS)
    if expect and b"--pace" in subprocess.run([str(nugget), "--help"], capture_output=True).stdout:
        cmd.extend(["--pace", "300000"])
    for item in expect:
        cmd.extend(["--expect-send", item])
    if stop_on:
        cmd.extend(["--stop-on", stop_on])
    return cmd


def run_emulator(
    commands: list[str],
    cycles: int,
    prompt: str,
    stop_on: str | None,
    build: bool,
) -> tuple[int, str]:
    data = doctor_data()
    if not data["ok"]:
        print_doctor(data)
        raise SystemExit(1)
    ensure_debug_image(build)
    nugget = Path(data["nugget_debug"])
    rom = Path(data["rom"])
    prepare_run_dir()
    serial = RUN_DIR / "serial.txt"
    screenshot = RUN_DIR / "screen.png"
    expect = []
    payload_cmds = list(commands)
    if payload_cmds:
        if payload_cmds[-1] != SENTINEL_CMD:
            payload_cmds.append(SENTINEL_CMD)
        # Send one command at a time. Dumping the whole script into SCC at
        # the first prompt overflows the 8530 FIFO while the console redraws.
        # Wait for a unique marker after each command finishes; raw command
        # text is not a safe trigger ('ps' matches 'crispfs' during boot).
        trigger = prompt
        if "--floppy" in EXTRA_ARGS and not DEFER_FLOPPY:
            expect.append(f"{trigger}=>@insert")
        last = len(payload_cmds) - 1
        for i, cmd in enumerate(payload_cmds):
            if i < last:
                marker = f"CRISP_STEP_{i}"
                if cmd == "@insert":
                    # Insert or reinsert the floppy, then carry on.
                    expect.append(f"{trigger}=>@insert")
                    cmd = "echo inserted"
                expect.append(f"{trigger}=>{cmd}\recho {marker}")
                trigger = marker
            else:
                expect.append(f"{trigger}=>{cmd}")
        if stop_on is None:
            stop_on = SENTINEL_OUT
    elif stop_on is None:
        stop_on = prompt
    cmd = nugget_cmd(nugget, rom, cycles, serial, screenshot, expect, stop_on)
    write_json(RUN_DIR / "doctor.json", data)
    (RUN_DIR / "cmd.txt").write_text(" ".join(cmd) + "\n")
    print("running:", " ".join(cmd))
    started = time.time()
    proc = subprocess.run(cmd, cwd=REPO, text=True, capture_output=True)
    elapsed = time.time() - started
    log = (proc.stdout or "") + (proc.stderr or "")
    (RUN_DIR / "nugget.log").write_text(log)
    serial_text = serial.read_text(errors="replace") if serial.is_file() else ""
    print(serial_text, end="" if serial_text.endswith("\n") else "\n")
    print(f"elapsed: {elapsed:.2f}s  serial={serial}  screenshot={screenshot}")
    if proc.returncode != 0:
        print(log)
        return proc.returncode, serial_text
    return 0, serial_text


def check_contains(serial: str, needle: str, label: str, failures: list[str]) -> None:
    if needle not in serial:
        failures.append(f"{label}: expected {needle!r} in serial output")
    else:
        print(f"  PASS  {label}")


def cmd_doctor(_args: argparse.Namespace) -> int:
    data = doctor_data()
    RUN_DIR.mkdir(parents=True, exist_ok=True)
    write_json(RUN_DIR / "doctor.json", data)
    print_doctor(data)
    return 0 if data["ok"] else 1


def cmd_build(_args: argparse.Namespace) -> int:
    run_make_debug()
    return 0


def cmd_boot(args: argparse.Namespace) -> int:
    rc, serial = run_emulator([], args.cycles or BOOT_CYCLES, args.prompt, args.stop_on, args.build)
    if rc != 0:
        return rc
    if args.prompt not in serial:
        print(f"boot failed: prompt {args.prompt!r} not seen")
        return 1
    print("boot ok")
    return 0


def cmd_run(args: argparse.Namespace) -> int:
    commands = list(args.commands)
    if not commands:
        raise SystemExit("run needs at least one shell command")
    rc, serial = run_emulator(commands, args.cycles or RUN_CYCLES, args.prompt, args.stop_on, args.build)
    if rc != 0:
        return rc
    if args.expect:
        missing = [item for item in args.expect if item not in serial]
        if missing:
            print("run failed; missing:")
            for item in missing:
                print(f"  - {item}")
            return 1
    print("run ok")
    return 0


def cmd_smoke(args: argparse.Namespace) -> int:
    data = doctor_data()
    print_doctor(data)
    if not data["ok"]:
        return 1
    kilo_present = any(p["name"] == "kilo" and p["checked_out"] for p in data["ports"])
    commands = [
        "ps",
        "ls /bin | grep sh | wc",
        "echo hi > /tmp/t",
        "cat /tmp/t",
        "sleep 1",
    ]
    if kilo_present:
        commands.extend(["crisp-help kilo", "kilo --help", "ls /apps/bin"])
    tcc_present = any(p["name"] == "tcc" and p["checked_out"] for p in data["ports"])
    if tcc_present:
        commands.extend(["tcc -v", "ls /apps/usr/lib"])
    rc, serial = run_emulator(
        commands,
        args.cycles or SMOKE_CYCLES,
        args.prompt,
        args.stop_on,
        build=not args.no_build,
    )
    failures: list[str] = []
    print("smoke checks")
    if rc != 0:
        failures.append(f"nugget_debug exited {rc}")
    check_contains(serial, args.prompt, "login prompt", failures)
    check_contains(serial, "PID NAME", "ps header", failures)
    check_contains(serial, " sh", "ps shows /bin/sh", failures)
    check_contains(serial, "hi", "redirect + cat /tmp/t", failures)
    check_contains(serial, SENTINEL_OUT, "commands finished", failures)
    if kilo_present:
        check_contains(serial, "kilo", "kilo present on /apps", failures)
        check_contains(serial, "Tiny terminal text editor", "kilo help text", failures)
    if tcc_present:
        check_contains(serial, "tcc version", "tcc runs from /apps/bin", failures)
        check_contains(serial, "libcrisp.a", "tcc SDK installed in /apps/usr/lib", failures)
    result = {
        "ok": not failures,
        "failures": failures,
        "kilo": kilo_present,
        "serial": str(RUN_DIR / "serial.txt"),
        "screenshot": str(RUN_DIR / "screen.png"),
    }
    write_json(RUN_DIR / "result.json", result)
    if failures:
        print("smoke FAILED")
        for item in failures:
            print(f"  - {item}")
        print(f"serial tail:\n{serial[-1500:]}")
        return 1
    print("smoke ok")
    print(f"CRISP_EMU serial={RUN_DIR / 'serial.txt'} screenshot={RUN_DIR / 'screen.png'} ok=1")
    return 0


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="Discover, boot, and test the crisp OS in headless Snow.",
    )
    sub = parser.add_subparsers(dest="cmd", required=True)

    sub.add_parser("doctor", help="scan emulator, ROM, disks, toolchain, ports")
    sub.add_parser("scan", help="alias for doctor")
    sub.add_parser("build", help="make debug")

    boot = sub.add_parser("boot", help="boot the debug image and wait for the shell prompt")
    boot.add_argument("--build", action="store_true", help="rebuild the debug image first")
    boot.add_argument("--cycles", type=int, default=0)
    boot.add_argument("--prompt", default=DEFAULT_PROMPT)
    boot.add_argument("--stop-on", default=None)

    run = sub.add_parser("run", help="boot, send shell commands over serial, save artifacts")
    run.add_argument("commands", nargs="+")
    run.add_argument("--build", action="store_true")
    run.add_argument("--cycles", type=int, default=0)
    run.add_argument("--prompt", default=DEFAULT_PROMPT)
    run.add_argument("--stop-on", default=None)
    run.add_argument("--expect", action="append", default=[], help="substring that must appear in serial")

    smoke = sub.add_parser("smoke", help="build debug image and run the default serial checks")
    smoke.add_argument("--no-build", action="store_true", help="reuse the existing debug image")
    smoke.add_argument("--cycles", type=int, default=0)
    smoke.add_argument("--prompt", default=DEFAULT_PROMPT)
    smoke.add_argument("--stop-on", default=None)
    for sp in (boot, run):
        sp.add_argument("--floppy", help="floppy image to insert, or 'blank'")
        sp.add_argument("--floppy-later", action="store_true",
                        help="insert the floppy at the first '@insert' command")
        sp.add_argument("--floppy-out", help="save the resulting floppy as MOOF")
        sp.add_argument("--shell", action="store_true", help="boot to the shell on a copy of the home disk")
        sp.add_argument("--radius16", action="store_true", help="emulate a Radius 16 accelerator")
    return parser


def main() -> int:
    parser = build_parser()
    args = parser.parse_args()
    if getattr(args, "floppy", None):
        floppy = args.floppy if args.floppy == "blank" else str(Path(args.floppy).resolve())
        EXTRA_ARGS.extend(["--floppy", floppy])
        # The Mac ROM ejects a non-bootable floppy, so insert it after boot.
        EXTRA_ARGS.append("--floppy-later")
        if args.floppy_out:
            EXTRA_ARGS.extend(["--floppy-out", str(Path(args.floppy_out).resolve())])
    global FORCE_SHELL, DEFER_FLOPPY
    DEFER_FLOPPY = getattr(args, "floppy_later", False)
    FORCE_SHELL = getattr(args, "shell", False)
    if getattr(args, "radius16", False):
        EXTRA_ARGS.append("--radius16")
    if args.cmd in ("doctor", "scan"):
        return cmd_doctor(args)
    if args.cmd == "build":
        return cmd_build(args)
    if args.cmd == "boot":
        return cmd_boot(args)
    if args.cmd == "run":
        return cmd_run(args)
    if args.cmd == "smoke":
        return cmd_smoke(args)
    parser.error(f"unknown command {args.cmd}")
    return 2


if __name__ == "__main__":
    sys.exit(main())
