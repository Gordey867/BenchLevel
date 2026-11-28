#!/usr/bin/env python3
"""Drive the running BenchLevel MCU through Wokwi's dedicated RFC2217 port.

This does not launch Wokwi. Run only while this project's simulation is active.
Host monotonic timestamps describe stimulus scheduling, never MCU execution time.
"""
import argparse
from datetime import datetime, timezone
import hashlib
import json
from pathlib import Path
import random
import re
import subprocess
import threading
import time

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser()
parser.add_argument("scenario", choices=["S1", "S2", "S3", "boundary", "fault", "startup"])
parser.add_argument("--seconds", type=float)
parser.add_argument("--url", default="rfc2217://127.0.0.1:43015")
parser.add_argument("--output", type=Path, required=True)
parser.add_argument("--dry-run", action="store_true")
args = parser.parse_args()
duration = args.seconds or {"S1": 180, "S2": 3600, "S3": 180, "boundary": 120, "fault": 10, "startup": 5}[args.scenario]
plan = {"scenario": args.scenario, "duration_host_seconds": duration, "seed": 351503,
        "serial": args.url, "baud": 115200,
        "timing_source": "MCU TIM3; host times are scheduling diagnostics",
        "requires": "running BenchLevel Wokwi, unchanged ELF, flat 0/0/1 g, pot 341"}
if args.dry_run:
    print(json.dumps(plan, ensure_ascii=False, indent=2))
    raise SystemExit(0)
import serial  # pyserial==3.5, see requirements-lab3.txt

if not args.output.resolve().is_relative_to(ROOT.parents[2] / "Lab03") and not args.output.resolve().is_relative_to(ROOT):
    raise SystemExit("Evidence must remain in the owner's SP folders")
args.output.mkdir(parents=True, exist_ok=False)
for name in ("firmware.elf", "firmware.hex", "firmware.bin"):
    file = ROOT / "firmware/build" / name
    plan[name + "_sha256"] = hashlib.sha256(file.read_bytes()).hexdigest()
plan["diagram_sha256"] = hashlib.sha256((ROOT / "diagram.json").read_bytes()).hexdigest()
plan["git_base"] = subprocess.check_output(["git", "-C", str(ROOT), "rev-parse", "HEAD"], text=True).strip()
plan["utc_start"] = datetime.now(timezone.utc).isoformat()
plan["build_banner"] = (ROOT / "firmware/Platform/build_id.h").read_text()
plan["runner_sha256"] = hashlib.sha256(Path(__file__).read_bytes()).hexdigest()
plan["origin"] = "live Wokwi RFC2217, no replay or host sensor model"
(args.output / "manifest.json").write_text(json.dumps(plan, ensure_ascii=False, indent=2))
port = serial.serial_for_url(args.url, baudrate=115200, timeout=0.2)
started = time.monotonic()
stop = threading.Event()
lines = []
reader_error = []
last_rx_host = [time.monotonic()]

def receive():
    pending = b""
    try:
        with (args.output / "uart.raw").open("wb") as output:
            while not stop.is_set():
                data = port.read(4096)
                if not data:
                    continue
                last_rx_host[0] = time.monotonic()
                output.write(data)
                output.flush()
                pending += data
                while b"\n" in pending:
                    line, pending = pending.split(b"\n", 1)
                    lines.append(line.decode("utf-8", errors="replace").strip())
    except Exception as exc:
        reader_error.append(repr(exc))

thread = threading.Thread(target=receive, daemon=True)
thread.start()
tx = (args.output / "stimuli.jsonl").open("w")

def send(command):
    tx.write(json.dumps({"host_seconds": time.monotonic() - started, "command": command}) + "\n")
    tx.flush()
    port.write((command + "\n").encode())
    port.flush()

def pause(seconds):
    until = time.monotonic() + seconds
    while time.monotonic() < until:
        if reader_error:
            raise RuntimeError(reader_error[0])
        if time.monotonic() - last_rx_host[0] > 5:
            raise RuntimeError("No live UART data for five seconds; MCU liveness not confirmed")
        time.sleep(min(0.2, max(0, until - time.monotonic())))

def calibrate():
    send("CAL"); pause(1.8); send("STATUS"); pause(0.3)
    if not any("state=LEVEL" in line for line in lines[-15:]):
        raise RuntimeError("Flat stable calibration not confirmed; do not continue with fictional stimuli")

def saved_sequence():
    first = len(lines)
    send("EXPORT");pause(0.15)
    matches = [re.search(r"NV available=1 seq=(\d+)", line) for line in lines[first:]]
    return next((int(m[1]) for m in reversed(matches) if m), 0)

def save_and_confirm(previous):
    send("SAVE");pause(0.08)
    seq = saved_sequence()
    if seq != previous + 1:
        raise RuntimeError(f"Flash readback did not advance sequence {previous}->{seq}; S3 erase test unavailable")
    return seq

def mcu_now():
    for line in reversed(lines):
        match = re.search(r"(?:^t=|RESOURCE t_ms=)(\d+)", line)
        if match:
            return int(match[1])
    raise RuntimeError("No MCU uptime in live serial data")

try:
    # A late TCP attachment may miss BOOT. Verify a complete live response instead.
    expected_source = re.search(r'BENCH_SOURCE_ID "([^"]+)"', plan['build_banner'])[1]
    send("VERSION");pause(1.5)
    if not any("source=" + expected_source in line for line in lines):
        raise RuntimeError("Live VERSION does not match the frozen firmware; abort before timings")
    send("STATS"); pause(0.8)
    timer = [re.search(r"STAT name=loop_period n=(\d+) min_us=(\d+).*max_us=(\d+)", s) for s in lines]
    if not any(m and int(m[1]) and int(m[3]) > 0 for m in timer):
        raise RuntimeError("No nonzero TIM3 loop measurement; check timer support before collecting timings")
    if args.scenario in ("S2", "S3", "boundary"):
        calibrate()
    send("RESET");pause(0.3);send("STATUS");pause(0.2)
    scenario_start = time.monotonic()
    scenario_mcu_start = mcu_now()
    plan["mcu_start_ms"] = scenario_mcu_start
    if args.scenario == "S3":
        # Each erase follows 32 accepted calibration saves, never a synthetic delay.
        # A command is scheduled at a seeded offset after the rollover save.
        rng = random.Random(plan["seed"])
        seq = saved_sequence()
        while seq < 64 or seq % 32:
            seq = save_and_confirm(seq)
        for event in range(30):
            send("SAVE");pause(rng.uniform(0.0001, 0.018));send("STATUS")
            pause(0.08)
            after = saved_sequence()
            if after != seq + 1:
                raise RuntimeError("Rollover did not produce a valid record")
            seq = after
            for _ in range(31):
                seq = save_and_confirm(seq)
        send("EXPORT");pause(0.3)
    elif args.scenario == "boundary":
        for rate in (1, 5, 10, 25, 50, 100, 200):
            send("RESET");pause(0.3)
            for _ in range(rate * 10):
                send("STATUS");pause(1 / rate)
            pause(2);send("STATS");pause(0.5)
    elif args.scenario == "fault":
        send("PROBE");pause(2.5);send("STATUS");pause(0.3)
    else:
        while ((mcu_now() - scenario_mcu_start) & 0xFFFFFFFF) < duration * 1000:
            if time.monotonic() - scenario_start > duration * 4 + 60:
                raise RuntimeError("MCU failed to cover requested duration before host watchdog")
            if args.scenario == "S2":
                send("STATUS")
                if ((mcu_now() - scenario_mcu_start) & 0xFFFFFFFF) % 300000 < 10000:
                    send("SAVE")
            pause(10)
    send("STATS");pause(1);send("EXPORT");pause(0.4)
    plan["mcu_end_ms"] = mcu_now()
    plan["mcu_elapsed_ms"] = (plan["mcu_end_ms"] - scenario_mcu_start) & 0xFFFFFFFF
    plan["completed"] = True
except Exception as exc:
    plan["completed"] = False
    plan["error"] = repr(exc)
    raise
finally:
    stop.set();thread.join(timeout=2);port.close();tx.close()
    plan["utc_end"] = datetime.now(timezone.utc).isoformat()
    plan["host_elapsed_seconds"] = time.monotonic() - started
    plan["uart_sha256"] = hashlib.sha256((args.output / "uart.raw").read_bytes()).hexdigest()
    (args.output / "manifest.json").write_text(json.dumps(plan, ensure_ascii=False, indent=2))
    (args.output / "uart.txt").write_text("\n".join(lines) + "\n")
