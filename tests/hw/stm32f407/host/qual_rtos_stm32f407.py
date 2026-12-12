#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>
"""Physical STM32F407 RTOS USB CDC ACM qualification harness (FreeRTOS / ThreadX / Zephyr)."""

from __future__ import annotations

import argparse
import glob
import json
import os
import struct
import subprocess
import sys
import time
import zlib
from pathlib import Path

import serial
import usb.core
import usb.util

VID = 0x1209
PID = 0x4952
UART_PORT = "/dev/serial/by-id/usb-Raspberry_Pi_Debugprobe_Zero__CMSIS-DAP__0552-if01"
PROBE_SERIAL = "0552"
OOCD = "/opt/st/stm32cubeide_2.2.0/plugins/com.st.stm32cube.ide.mcu.externaltools.openocd.linux64_2.4.500.202604080855/tools/bin/openocd"
OOCD_SCR = "/opt/st/stm32cubeide_2.2.0/plugins/com.st.stm32cube.ide.mcu.debug.openocd_2.3.400.202606220929/resources/openocd/st_scripts"
ARM_SIZE = "/opt/st/stm32cubeide_2.2.0/plugins/com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.14.3.rel1.linux64_1.0.100.202602081740/tools/bin/arm-none-eabi-size"

RTOS_BCD = {
    "freertos": 0x0201,
    "threadx": 0x0202,
    "zephyr": 0x0203,
}


def flash_elf(elf_path: Path) -> None:
    cmd = [
        OOCD,
        "-s",
        OOCD_SCR,
        "-f",
        "interface/cmsis-dap.cfg",
        "-c",
        f"adapter serial {PROBE_SERIAL}",
        "-c",
        "transport select swd",
        "-c",
        "set CLOCK_FREQ 1000; set ENABLE_LOW_POWER 1",
        "-f",
        "target/stm32f4x.cfg",
        "-c",
        "reset_config srst_only srst_nogate connect_assert_srst",
        "-c",
        f"init; reset halt; flash write_image erase {elf_path}; verify_image {elf_path}; reset run; shutdown",
    ]
    res = subprocess.run(cmd, capture_output=True, text=True, check=False)
    if res.returncode != 0:
        raise RuntimeError(f"OpenOCD flash failed:\n{res.stdout}\n{res.stderr}")


def elf_footprint(elf_path: Path) -> dict[str, int]:
    res = subprocess.run([ARM_SIZE, str(elf_path)], capture_output=True, text=True, check=True)
    lines = [ln.strip() for ln in res.stdout.splitlines() if ln.strip()]
    parts = lines[-1].split()
    return {
        "text": int(parts[0]),
        "data": int(parts[1]),
        "bss": int(parts[2]),
        "dec": int(parts[3]),
    }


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


def find_bound_drivers() -> dict[str, str]:
    root = find_sysfs_usb_dir()
    if root is None:
        return {}
    drivers: dict[str, str] = {}
    for iface_dir in sorted(root.glob(f"{root.name}:*")):
        drv = iface_dir / "driver"
        if drv.is_symlink():
            drivers[iface_dir.name] = os.path.basename(os.readlink(drv))
    return drivers


def find_acm_tty() -> str | None:
    probe_real = os.path.realpath(UART_PORT) if os.path.exists(UART_PORT) else ""
    root = find_sysfs_usb_dir()
    if root is None:
        return None
    for tty_dir in root.glob("*/tty/ttyACM*"):
        candidate = f"/dev/{tty_dir.name}"
        if os.path.realpath(candidate) != probe_real:
            return candidate
    return None


def wait_for_usb(expected_bcd: int, timeout: float = 8.0) -> usb.core.Device:
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        dev = usb.core.find(idVendor=VID, idProduct=PID)
        if dev is not None and dev.bcdDevice == expected_bcd:
            time.sleep(0.3)
            return dev
        time.sleep(0.1)
    raise RuntimeError(f"Timed out waiting for {VID:04x}:{PID:04x} bcd=0x{expected_bcd:04x}")


def uart_cmd(ser: serial.Serial, cmd: str, wait: float = 0.5) -> str:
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


def read_exact(ser: serial.Serial, n: int, timeout: float = 2.0) -> bytes:
    buf = bytearray()
    deadline = time.monotonic() + timeout
    while len(buf) < n and time.monotonic() < deadline:
        chunk = ser.read(n - len(buf))
        if chunk:
            buf.extend(chunk)
    return bytes(buf)


def build_frame(seq: int, target_total_len: int) -> bytes:
    # Header: <Q H (seq: uint64, payload_len: uint16) = 10B; Trailer: <I (crc32) = 4B.
    assert target_total_len >= 14
    payload_len = target_total_len - 14
    payload = bytes(((seq * 31 + i * 17 + 0x5A) & 0xFF) for i in range(payload_len))
    body = struct.pack("<QH", seq, payload_len) + payload
    crc = zlib.crc32(body) & 0xFFFFFFFF
    return body + struct.pack("<I", crc)


def verify_frame(raw: bytes, expected_seq: int) -> None:
    if len(raw) < 14:
        raise AssertionError(f"Frame too short: {len(raw)}")
    seq, plen = struct.unpack("<QH", raw[:10])
    (rx_crc,) = struct.unpack("<I", raw[-4:])
    calc_crc = zlib.crc32(raw[:-4]) & 0xFFFFFFFF
    if seq != expected_seq or plen != len(raw) - 14 or rx_crc != calc_crc:
        raise AssertionError(
            f"Frame corruption seq={seq} (exp {expected_seq}) plen={plen} crc=0x{rx_crc:08x} (exp 0x{calc_crc:08x})"
        )


def parse_kv(line: str) -> dict[str, str]:
    out: dict[str, str] = {}
    for tok in line.split():
        if "=" in tok:
            k, v = tok.split("=", 1)
            out[k] = v
    return out


def percentile(values: list[float], p: float) -> float:
    if not values:
        return 0.0
    s = sorted(values)
    idx = min(len(s) - 1, int(len(s) * p / 100.0))
    return s[idx]


def main() -> int:
    parser = argparse.ArgumentParser(description="STM32F407 RTOS USB CDC ACM qualifier")
    parser.add_argument("--rtos", required=True, choices=sorted(RTOS_BCD.keys()))
    parser.add_argument("--elf", type=Path, required=True)
    parser.add_argument("--flash", action="store_true")
    parser.add_argument("--packets", type=int, default=256)
    args = parser.parse_args()

    expected_bcd = RTOS_BCD[args.rtos]
    footprint = elf_footprint(args.elf)

    uart_boot_log = ""
    with serial.Serial(UART_PORT, 115200, timeout=0.5) as uart:
        uart.reset_input_buffer()
        if args.flash:
            print(f"[{args.rtos}] Flashing {args.elf} ...")
            flash_elf(args.elf)
            # Collect boot banner & READY line
            deadline = time.monotonic() + 3.0
            boot_bytes = bytearray()
            while time.monotonic() < deadline:
                if uart.in_waiting:
                    boot_bytes.extend(uart.read(uart.in_waiting))
                    if f"READY {args.rtos}".encode() in boot_bytes:
                        break
                time.sleep(0.05)
            uart_boot_log = boot_bytes.decode(errors="replace").strip()

        pong = uart_cmd(uart, "PING")
        if "PONG" not in pong:
            raise RuntimeError(f"UART PING failed: {pong!r} (boot={uart_boot_log!r})")

        dev = wait_for_usb(expected_bcd)
        drivers = find_bound_drivers()
        tty_path = None
        for _ in range(40):
            tty_path = find_acm_tty()
            if tty_path and os.path.exists(tty_path):
                break
            time.sleep(0.1)
        if tty_path is None:
            raise RuntimeError(f"No /dev/ttyACM* found for {args.rtos} (drivers={drivers})")

        uart_cmd(uart, "RESET_STATS")

        with serial.Serial(tty_path, 115200, timeout=1.0) as acm:
            acm.reset_input_buffer()
            acm.dtr = True
            acm.rts = False
            time.sleep(0.08)
            st1 = uart_cmd(uart, "STATUS")
            assert "baud=115200" in st1 and "dtr=1" in st1 and "rts=0" in st1, f"Bad STATUS1: {st1!r}"

            acm.baudrate = 921600
            acm.dtr = True
            acm.rts = True
            time.sleep(0.08)
            st2 = uart_cmd(uart, "STATUS")
            assert "baud=921600" in st2 and "dtr=1" in st2 and "rts=1" in st2, f"Bad STATUS2: {st2!r}"

            # 1. Edge-case raw sizes (including 1, 63, 64 ZLP boundary, 65, 128, 256 B)
            edge_sizes = (1, 63, 64, 65, 128, 256)
            for sz in edge_sizes:
                tx = bytes(((sz * 7 + i * 13) & 0xFF) for i in range(sz))
                acm.write(tx)
                acm.flush()
                rx = read_exact(acm, sz)
                if rx != tx:
                    raise AssertionError(f"Edge loopback mismatch size={sz}: got {len(rx)}B")

            # 2. Framed bidirectional packets with 64-bit seq + CRC32
            frame_sizes = (16, 63, 64, 65, 128, 256)
            rtts_ms: list[float] = []
            total_tx_bytes = 0
            t_start = time.monotonic()
            for seq in range(args.packets):
                sz = frame_sizes[seq % len(frame_sizes)]
                frame = build_frame(seq, sz)
                t0 = time.monotonic()
                acm.write(frame)
                acm.flush()
                rx = read_exact(acm, len(frame))
                rtts_ms.append((time.monotonic() - t0) * 1000.0)
                if len(rx) != len(frame):
                    raise AssertionError(f"Short read at seq={seq}: got {len(rx)}/{len(frame)}")
                verify_frame(rx, seq)
                total_tx_bytes += len(frame)
            elapsed_s = time.monotonic() - t_start

        status_line = uart_cmd(uart, "STATUS")
        stats_line = uart_cmd(uart, "STATS")
        usb.util.dispose_resources(dev)

    throughput_kbps = (total_tx_bytes * 2.0) / elapsed_s / 1024.0
    result = {
        "rtos": args.rtos,
        "bcdDevice": f"0x{expected_bcd:04x}",
        "tty": tty_path,
        "drivers": drivers,
        "footprint": footprint,
        "edge_sizes_ok": list(edge_sizes),
        "framed_packets": args.packets,
        "framed_bytes_each_dir": total_tx_bytes,
        "crc_errors": 0,
        "elapsed_s": round(elapsed_s, 3),
        "bidir_throughput_kbps": round(throughput_kbps, 2),
        "rtt_ms": {
            "p50": round(percentile(rtts_ms, 50), 3),
            "p95": round(percentile(rtts_ms, 95), 3),
            "p99": round(percentile(rtts_ms, 99), 3),
            "max": round(max(rtts_ms), 3),
        },
        "uart_boot": uart_boot_log,
        "uart_status": parse_kv(status_line),
        "uart_stats": parse_kv(stats_line),
    }
    print(json.dumps(result, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
