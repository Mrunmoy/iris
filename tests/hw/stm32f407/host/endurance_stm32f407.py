#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>
"""Long-duration physical USB endurance campaign harness for STM32F407 OTG_FS (1209:4952).

Runs against the bare-metal `iris_stm32f407_qual.elf` firmware in `cdc_acm` profile.
Exercises sustained bidirectional CDC ACM transfers with 64-bit sequence numbers + CRC32,
controlled backpressure bursts, periodic controlled soft-disconnect/reconnect recovery
(`RECONNECT` via UART1), and periodic MCU/host telemetry checkpoints.
"""

from __future__ import annotations

import argparse
import datetime as dt
import glob
import json
import os
import struct
import sys
import time
import zlib
from pathlib import Path

import serial
import usb.core

VID = 0x1209
PID = 0x4952
CDC_ACM_BCD = 0x0102
DEFAULT_UART = "/dev/serial/by-id/usb-Raspberry_Pi_Debugprobe_Zero__CMSIS-DAP__0552-if01"

# Varying frame lengths exercising short, 63B, 64B ZLP boundary, 65B, 256B, 512B transfers.
FRAME_SIZES = (63, 64, 65, 256, 512)
BACKPRESSURE_SIZES = (64, 65, 128, 256)


def utc_now_iso() -> str:
    return dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def find_sysfs_usb_dir() -> Path | None:
    for dev_dir in glob.glob("/sys/bus/usb/devices/*"):
        p = Path(dev_dir)
        vid_f = p / "idVendor"
        pid_f = p / "idProduct"
        if vid_f.exists() and pid_f.exists():
            if (
                vid_f.read_text().strip().lower() == f"{VID:04x}"
                and pid_f.read_text().strip().lower() == f"{PID:04x}"
            ):
                return p
    return None


def find_acm_tty(uart_port: str) -> str | None:
    probe_real = os.path.realpath(uart_port) if os.path.exists(uart_port) else ""
    root = find_sysfs_usb_dir()
    if root is None:
        return None
    for tty_dir in root.glob("*/tty/ttyACM*"):
        candidate = f"/dev/{tty_dir.name}"
        if os.path.realpath(candidate) != probe_real:
            return candidate
    return None


def wait_for_acm_tty(uart_port: str, timeout: float = 10.0) -> str:
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        dev = usb.core.find(idVendor=VID, idProduct=PID)
        if dev is not None and dev.bcdDevice == CDC_ACM_BCD:
            tty = find_acm_tty(uart_port)
            if tty and os.path.exists(tty):
                time.sleep(0.15)
                return tty
        time.sleep(0.05)
    raise RuntimeError(
        f"Timed out waiting for {VID:04x}:{PID:04x} (bcd=0x{CDC_ACM_BCD:04x}) /dev/ttyACM*"
    )


def uart_cmd(ser: serial.Serial, cmd: str, wait: float = 0.6) -> str:
    ser.reset_input_buffer()
    ser.write((cmd + "\n").encode())
    deadline = time.monotonic() + wait
    buf = bytearray()
    while time.monotonic() < deadline:
        n = ser.in_waiting
        if n:
            buf.extend(ser.read(n))
            if b"\n" in buf:
                time.sleep(0.03)
                if ser.in_waiting:
                    buf.extend(ser.read(ser.in_waiting))
                break
        time.sleep(0.01)
    return buf.decode(errors="replace").strip()


def parse_kv(line: str) -> dict[str, str]:
    out: dict[str, str] = {}
    for tok in line.split():
        if "=" in tok:
            k, v = tok.split("=", 1)
            out[k] = v
    return out


def build_frame(seq: int, total_len: int) -> bytes:
    assert total_len >= 14
    payload_len = total_len - 14
    payload = bytes(((seq * 31 + i * 17 + 0x5A) & 0xFF) for i in range(payload_len))
    body = struct.pack("<QH", seq, payload_len) + payload
    crc = zlib.crc32(body) & 0xFFFFFFFF
    return body + struct.pack("<I", crc)


def verify_frame(raw: bytes, expected_seq: int) -> tuple[bool, str]:
    if len(raw) < 14:
        return False, f"short_frame len={len(raw)}"
    seq, plen = struct.unpack("<QH", raw[:10])
    (rx_crc,) = struct.unpack("<I", raw[-4:])
    calc_crc = zlib.crc32(raw[:-4]) & 0xFFFFFFFF
    if seq != expected_seq:
        return False, f"seq_mismatch got={seq} exp={expected_seq}"
    if plen != len(raw) - 14:
        return False, f"len_mismatch got={plen} exp={len(raw) - 14}"
    if rx_crc != calc_crc:
        return False, f"crc_mismatch got=0x{rx_crc:08x} exp=0x{calc_crc:08x}"
    return True, ""


def read_exact(ser: serial.Serial, n: int, timeout: float = 3.0) -> bytes:
    buf = bytearray()
    deadline = time.monotonic() + timeout
    while len(buf) < n and time.monotonic() < deadline:
        chunk = ser.read(n - len(buf))
        if chunk:
            buf.extend(chunk)
    return bytes(buf)


def percentile(values: list[float], p: float) -> float:
    if not values:
        return 0.0
    s = sorted(values)
    idx = min(len(s) - 1, int(len(s) * p / 100.0))
    return s[idx]


def open_acm(tty_path: str) -> serial.Serial:
    ser = serial.Serial(tty_path, 921600, timeout=0.5)
    ser.dtr = True
    ser.rts = True
    time.sleep(0.05)
    ser.reset_input_buffer()
    ser.reset_output_buffer()
    return ser


def main() -> int:
    parser = argparse.ArgumentParser(description="STM32F407 physical USB endurance campaign")
    parser.add_argument("--duration-seconds", type=float, default=28800.0)
    parser.add_argument("--checkpoint-interval", type=float, default=900.0)
    parser.add_argument("--reconnect-interval", type=float, default=1800.0)
    parser.add_argument(
        "--reconnect-mode",
        choices=("profile", "soft"),
        default="profile",
        help="profile='P cdc_acm' (SDIS + 250ms SE0 + core reinit), soft='RECONNECT' (SDIS + 200ms SE0)",
    )
    parser.add_argument("--backpressure-every", type=int, default=200)
    parser.add_argument("--uart-port", type=str, default=DEFAULT_UART)
    parser.add_argument("--log-dir", type=Path, required=True)
    parser.add_argument("--git-rev", type=str, default="unknown")
    parser.add_argument("--elf-sha256", type=str, default="unknown")
    args = parser.parse_args()

    args.log_dir.mkdir(parents=True, exist_ok=True)
    manifest_path = args.log_dir / "manifest.json"
    checkpoints_path = args.log_dir / "checkpoints.jsonl"
    summary_path = args.log_dir / "summary.json"
    log_path = args.log_dir / "endurance.log"

    def log(msg: str) -> None:
        line = f"[{utc_now_iso()}] {msg}"
        print(line, flush=True)
        with log_path.open("a", encoding="utf-8") as fh:
            fh.write(line + "\n")

    uart = serial.Serial(args.uart_port, 115200, timeout=0.5)
    time.sleep(0.1)
    uart.reset_input_buffer()

    pong = uart_cmd(uart, "PING")
    if "PONG" not in pong:
        raise RuntimeError(f"STM32F407 UART PING failed: {pong!r}")

    # Ensure firmware is running cdc_acm profile (bcdDevice=0x0102).
    st = uart_cmd(uart, "STATUS")
    if "ACTIVE=cdc_acm" not in st:
        resp = uart_cmd(uart, "P cdc_acm", wait=1.5)
        if "READY cdc_acm" not in resp:
            raise RuntimeError(f"Failed to switch to cdc_acm: {resp!r}")

    tty_path = wait_for_acm_tty(args.uart_port, timeout=10.0)
    acm = open_acm(tty_path)
    uart_cmd(uart, "RESET_STATS")

    manifest = {
        "campaign": "stm32f407_usb_cdc_acm_endurance",
        "start_utc": utc_now_iso(),
        "duration_seconds": args.duration_seconds,
        "checkpoint_interval": args.checkpoint_interval,
        "reconnect_interval": args.reconnect_interval,
        "backpressure_every": args.backpressure_every,
        "uart_port": args.uart_port,
        "initial_tty": tty_path,
        "vid_pid": f"{VID:04x}:{PID:04x}",
        "bcdDevice": f"0x{CDC_ACM_BCD:04x}",
        "git_rev": args.git_rev,
        "elf_sha256": args.elf_sha256,
    }
    manifest_path.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    log(
        f"START duration={args.duration_seconds}s checkpoint={args.checkpoint_interval}s "
        f"reconnect={args.reconnect_interval}s tty={tty_path} git={args.git_rev}"
    )

    t_campaign_start = time.monotonic()
    t_deadline = t_campaign_start + args.duration_seconds
    t_next_checkpoint = t_campaign_start + args.checkpoint_interval
    t_next_reconnect = (
        t_campaign_start + args.reconnect_interval
        if args.reconnect_interval > 0
        else float("inf")
    )

    seq = 0
    total_packets = 0
    total_bytes_each_dir = 0
    crc_seq_errors = 0
    io_errors = 0
    backpressure_phases = 0
    reconnect_count = 0
    reconnect_latencies_ms: list[float] = []

    window_start = t_campaign_start
    window_packets = 0
    window_bytes = 0
    window_rtts_ms: list[float] = []
    checkpoint_idx = 0

    def emit_checkpoint(final: bool = False) -> dict[str, object]:
        nonlocal checkpoint_idx, window_start, window_packets, window_bytes, window_rtts_ms
        now = time.monotonic()
        elapsed_total = now - t_campaign_start
        window_dt = max(now - window_start, 1e-6)
        window_kbps = (window_bytes * 2.0) / window_dt / 1024.0
        total_kbps = (total_bytes_each_dir * 2.0) / max(elapsed_total, 1e-6) / 1024.0

        stats_line = uart_cmd(uart, "STATS")
        status_line = uart_cmd(uart, "STATUS")
        regs_line = uart_cmd(uart, "REGS")

        checkpoint_idx += 1
        rec: dict[str, object] = {
            "checkpoint": checkpoint_idx,
            "final": final,
            "utc": utc_now_iso(),
            "elapsed_s": round(elapsed_total, 3),
            "total_packets": total_packets,
            "total_bytes_each_dir": total_bytes_each_dir,
            "window_packets": window_packets,
            "window_bidir_kbps": round(window_kbps, 2),
            "cumulative_bidir_kbps": round(total_kbps, 2),
            "host_rtt_ms": {
                "p50": round(percentile(window_rtts_ms, 50), 3),
                "p95": round(percentile(window_rtts_ms, 95), 3),
                "p99": round(percentile(window_rtts_ms, 99), 3),
                "max": round(max(window_rtts_ms) if window_rtts_ms else 0.0, 3),
            },
            "crc_seq_errors": crc_seq_errors,
            "io_errors": io_errors,
            "backpressure_phases": backpressure_phases,
            "reconnect_count": reconnect_count,
            "reconnect_latencies_ms": [round(x, 1) for x in reconnect_latencies_ms],
            "tty": tty_path,
            "mcu_stats": parse_kv(stats_line),
            "mcu_status": parse_kv(status_line),
            "mcu_regs": parse_kv(regs_line),
        }
        with checkpoints_path.open("a", encoding="utf-8") as fh:
            fh.write(json.dumps(rec) + "\n")

        log(
            f"CP#{checkpoint_idx} elapsed={elapsed_total:.1f}s pkts={total_packets} "
            f"bytes={total_bytes_each_dir} win={window_kbps:.1f}KiB/s "
            f"rtt_p50/p99/max={rec['host_rtt_ms']['p50']}/{rec['host_rtt_ms']['p99']}/{rec['host_rtt_ms']['max']}ms "
            f"err={crc_seq_errors}/{io_errors} reconn={reconnect_count} "
            f"mcu_isr={rec['mcu_stats'].get('isr_cnt','?')} hwm={rec['mcu_stats'].get('stack_hwm','?')}"
        )

        window_start = now
        window_packets = 0
        window_bytes = 0
        window_rtts_ms = []
        return rec

    try:
        while time.monotonic() < t_deadline:
            now = time.monotonic()

            # Periodic controlled soft-disconnect / reconnect lifecycle verification
            if now >= t_next_reconnect:
                reconn_cmd = "P cdc_acm" if args.reconnect_mode == "profile" else "RECONNECT"
                reconn_ok = "READY cdc_acm" if args.reconnect_mode == "profile" else "OK RECONNECT"
                log(f"RECONNECT phase ({args.reconnect_mode}): closing ttyACM and issuing UART '{reconn_cmd}'")
                acm.close()
                time.sleep(0.05)
                t_reconn_start = time.monotonic()
                resp = uart_cmd(uart, reconn_cmd, wait=1.5)
                if reconn_ok not in resp:
                    io_errors += 1
                    log(f"ERROR reconnect response: {resp!r}")
                # Wait for host to re-enumerate and re-bind cdc_acm
                time.sleep(0.35)
                tty_path = wait_for_acm_tty(args.uart_port, timeout=12.0)
                acm = open_acm(tty_path)
                reconn_ms = (time.monotonic() - t_reconn_start) * 1000.0
                reconnect_count += 1
                reconnect_latencies_ms.append(reconn_ms)
                log(f"RECONNECT OK #{reconnect_count} tty={tty_path} recovery={reconn_ms:.1f}ms")
                t_next_reconnect = time.monotonic() + args.reconnect_interval
                continue

            # Controlled backpressure phase: burst write with delayed read
            if args.backpressure_every > 0 and seq > 0 and (seq % args.backpressure_every) == 0:
                burst_frames: list[tuple[int, bytes]] = []
                for bsz in BACKPRESSURE_SIZES:
                    frame = build_frame(seq, bsz)
                    burst_frames.append((seq, frame))
                    seq += 1
                raw_burst = b"".join(f for _, f in burst_frames)
                t0 = time.monotonic()
                acm.write(raw_burst)
                acm.flush()
                time.sleep(0.025)  # Deliberate host read backpressure
                rx_burst = read_exact(acm, len(raw_burst), timeout=4.0)
                dt_ms = (time.monotonic() - t0) * 1000.0
                window_rtts_ms.append(dt_ms)
                if len(rx_burst) != len(raw_burst):
                    crc_seq_errors += 1
                    log(
                        f"ERROR backpressure short read got={len(rx_burst)} exp={len(raw_burst)}"
                    )
                else:
                    off = 0
                    for exp_seq, f in burst_frames:
                        ok, reason = verify_frame(rx_burst[off : off + len(f)], exp_seq)
                        off += len(f)
                        if not ok:
                            crc_seq_errors += 1
                            log(f"ERROR backpressure {reason}")
                total_packets += len(burst_frames)
                window_packets += len(burst_frames)
                total_bytes_each_dir += len(raw_burst)
                window_bytes += len(raw_burst)
                backpressure_phases += 1
            else:
                sz = FRAME_SIZES[seq % len(FRAME_SIZES)]
                frame = build_frame(seq, sz)
                t0 = time.monotonic()
                acm.write(frame)
                acm.flush()
                rx = read_exact(acm, len(frame), timeout=3.0)
                dt_ms = (time.monotonic() - t0) * 1000.0
                window_rtts_ms.append(dt_ms)
                ok, reason = verify_frame(rx, seq)
                if not ok:
                    crc_seq_errors += 1
                    log(f"ERROR seq={seq} len={sz} rx_len={len(rx)} {reason}")
                seq += 1
                total_packets += 1
                window_packets += 1
                total_bytes_each_dir += len(frame)
                window_bytes += len(frame)

            if time.monotonic() >= t_next_checkpoint:
                emit_checkpoint(final=False)
                t_next_checkpoint = time.monotonic() + args.checkpoint_interval
    finally:
        final_cp = emit_checkpoint(final=True)
        acm.close()
        uart.close()

    total_elapsed = time.monotonic() - t_campaign_start
    verdict = "PASS" if (crc_seq_errors == 0 and io_errors == 0 and total_packets > 0) else "FAIL"
    summary = {
        "verdict": verdict,
        "end_utc": utc_now_iso(),
        "requested_duration_s": args.duration_seconds,
        "actual_duration_s": round(total_elapsed, 3),
        "total_packets": total_packets,
        "total_bytes_each_dir": total_bytes_each_dir,
        "total_bytes_bidir": total_bytes_each_dir * 2,
        "cumulative_bidir_kbps": round((total_bytes_each_dir * 2.0) / max(total_elapsed, 1e-6) / 1024.0, 2),
        "crc_seq_errors": crc_seq_errors,
        "io_errors": io_errors,
        "backpressure_phases": backpressure_phases,
        "reconnect_count": reconnect_count,
        "reconnect_latencies_ms": [round(x, 1) for x in reconnect_latencies_ms],
        "final_checkpoint": final_cp,
    }
    summary_path.write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    log(
        f"COMPLETE verdict={verdict} elapsed={total_elapsed:.1f}s pkts={total_packets} "
        f"bidir_bytes={total_bytes_each_dir * 2} err={crc_seq_errors}/{io_errors}"
    )
    return 0 if verdict == "PASS" else 1


if __name__ == "__main__":
    sys.exit(main())
