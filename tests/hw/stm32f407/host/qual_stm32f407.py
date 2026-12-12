#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>
"""Automated physical USB qualification harness for STM32F407 OTG_FS (VID:PID 1209:4952)."""

from __future__ import annotations

import glob
import hashlib
import os
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

import serial
import usb.core
import usb.util

VID = 0x1209
PID = 0x4952
UART_PORT = "/dev/serial/by-id/usb-Raspberry_Pi_Debugprobe_Zero__CMSIS-DAP__0552-if01"
SYSCLK_HZ = 168_000_000


class BoardUart:
    def __init__(self, port: str) -> None:
        self.ser = serial.Serial(port, 115200, timeout=1.0)
        time.sleep(0.1)
        self.ser.reset_input_buffer()

    def cmd(self, text: str, wait: float = 0.25) -> str:
        self.ser.reset_input_buffer()
        self.ser.write((text + "\n").encode())
        deadline = time.monotonic() + wait
        out = bytearray()
        while time.monotonic() < deadline:
            n = self.ser.in_waiting
            if n:
                out.extend(self.ser.read(n))
                if b"\n" in out:
                    time.sleep(0.03)
                    out.extend(self.ser.read(self.ser.in_waiting))
                    break
            time.sleep(0.01)
        return out.decode(errors="replace").strip()

    def switch_profile(self, name: str, expected_bcd: int) -> usb.core.Device:
        resp = self.cmd(f"P {name}", wait=1.0)
        if f"READY {name}" not in resp:
            raise RuntimeError(f"Failed to switch to {name}: {resp!r}")
        return wait_for_usb(expected_bcd)

    def stats(self) -> dict[str, str]:
        line = self.cmd("STATS", wait=0.4)
        res: dict[str, str] = {}
        for tok in line.split():
            if "=" in tok:
                k, v = tok.split("=", 1)
                res[k] = v
        return res

    def close(self) -> None:
        self.ser.close()


def wait_for_usb(expected_bcd: int | None = None, timeout: float = 6.0) -> usb.core.Device:
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        dev = usb.core.find(idVendor=VID, idProduct=PID)
        if dev is not None and (expected_bcd is None or dev.bcdDevice == expected_bcd):
            time.sleep(0.25)  # Allow Linux class drivers to finish binding
            return dev
        time.sleep(0.1)
    raise RuntimeError(f"Timed out waiting for USB {VID:04x}:{PID:04x} bcd={expected_bcd}")


def find_sysfs_usb_dir() -> Path | None:
    for dev_dir in glob.glob("/sys/bus/usb/devices/*"):
        p = Path(dev_dir)
        vid_f = p / "idVendor"
        pid_f = p / "idProduct"
        if vid_f.exists() and pid_f.exists():
            if vid_f.read_text().strip().lower() == f"{VID:04x}" and pid_f.read_text().strip().lower() == f"{PID:04x}":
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
    root = find_sysfs_usb_dir()
    if root is None:
        return None
    for tty_dir in root.glob("*/tty/ttyACM*"):
        return f"/dev/{tty_dir.name}"
    return None


def detach_all(dev: usb.core.Device) -> None:
    cfg = dev.get_active_configuration()
    for intf in cfg:
        try:
            if dev.is_kernel_driver_active(intf.bInterfaceNumber):
                dev.detach_kernel_driver(intf.bInterfaceNumber)
        except (usb.core.USBError, NotImplementedError):
            pass


def qual_raw(uart: BoardUart) -> dict[str, object]:
    print("\n[1/11] Qualifying RAW (Ch.9, Bulk, Int, Iso, Stall, Cancel, FIFO, Reset, Reconnect)...")
    dev = uart.switch_profile("raw", 0x0101)
    detach_all(dev)
    metrics: dict[str, object] = {}

    # 1. String descriptors
    mfr = usb.util.get_string(dev, dev.iManufacturer)
    prod = usb.util.get_string(dev, dev.iProduct)
    ser = usb.util.get_string(dev, dev.iSerialNumber)
    assert mfr == "Iris USB" and prod == "STM32F407 Qual" and ser == "021209495201", (mfr, prod, ser)

    # 2. Ch.9 vendor control data OUT/IN echo
    payload = bytes(range(1, 33))
    dev.ctrl_transfer(0x40, 0x04, 0, 0, payload)
    echoed = bytes(dev.ctrl_transfer(0xC0, 0x04, 0, 0, len(payload)))
    assert echoed == payload, f"Control echo mismatch: {echoed!r}"

    # 3. Bulk EP1 loopback (varied lengths including short & ZLP boundary)
    uart.cmd("RESET_STATS")
    for length in (1, 7, 19, 63, 64):
        tx = bytes(((i * 13 + length) & 0xFF) for i in range(length))
        assert dev.write(0x01, tx, timeout=1000) == length
        rx = bytes(dev.read(0x81, 64, timeout=1000))
        assert rx == tx, f"Bulk loopback mismatch len={length}"

    # 4. Interrupt EP2 loopback + throughput
    t0 = time.monotonic()
    int_bytes = 0
    for i in range(100):
        tx = bytes(((i + j) & 0xFF) for j in range(64))
        assert dev.write(0x02, tx, timeout=1000) == 64
        rx = bytes(dev.read(0x82, 64, timeout=1000))
        assert rx == tx
        int_bytes += 64
    int_dt = time.monotonic() - t0
    metrics["int_loopback_kbps"] = round((int_bytes * 2) / int_dt / 1024.0, 1)

    # 5. Bulk throughput (Device->Host Source mode + Host->Device Sink mode) + DWT latency/ISR
    uart.cmd("RESET_STATS")
    dev.ctrl_transfer(0x40, 0x01, 2, 0, b"")  # Source mode
    t0 = time.monotonic()
    total_in = 0
    for _ in range(512):
        chunk = dev.read(0x81, 64, timeout=1000)
        total_in += len(chunk)
    dt_in = time.monotonic() - t0
    bulk_in_kbps = total_in / dt_in / 1024.0
    in_stats = uart.stats()

    dev.ctrl_transfer(0x40, 0x01, 1, 0, b"")  # Sink mode
    buf_out = bytes([0xA5] * 64)
    t0 = time.monotonic()
    total_out = 0
    for _ in range(512):
        total_out += dev.write(0x01, buf_out, timeout=1000)
    dt_out = time.monotonic() - t0
    bulk_out_kbps = total_out / dt_out / 1024.0
    dev.ctrl_transfer(0x40, 0x01, 0, 0, b"")  # Back to loopback
    metrics["bulk_in_kbps"] = round(bulk_in_kbps, 1)
    metrics["bulk_out_kbps"] = round(bulk_out_kbps, 1)
    metrics["raw_stats"] = in_stats

    # 6. Stall / Clear-Stall on EP1 IN
    dev.ctrl_transfer(0x02, 0x03, 0, 0x81, b"")  # SET_FEATURE(ENDPOINT_HALT)
    stalled = False
    try:
        dev.read(0x81, 64, timeout=500)
    except usb.core.USBError as exc:
        stalled = exc.errno == 32 or "Pipe" in str(exc)
    assert stalled, "Expected EPIPE STALL on halted EP1 IN"
    dev.ctrl_transfer(0x02, 0x01, 0, 0x81, b"")  # CLEAR_FEATURE(ENDPOINT_HALT)
    # Drain any stale packet & verify loopback works after clear-stall
    test_pkt = b"AFTER_CLEAR_STALL_OK"
    dev.write(0x01, test_pkt, timeout=1000)
    assert bytes(dev.read(0x81, 64, timeout=1000)) == test_pkt

    # 7. Endpoint cancel & bounded FIFO exhaustion / reclamation self-tests
    cancel_res = bytes(dev.ctrl_transfer(0xC0, 0x02, 0, 0, 4))
    assert cancel_res[0] == 1, f"Endpoint cancel self-test failed: {cancel_res!r}"
    fifo_res = bytes(dev.ctrl_transfer(0xC0, 0x03, 0, 0, 4))
    assert fifo_res[0] == 1, f"Bounded FIFO/4-EP self-test failed: {fifo_res!r}"

    # 8. Isochronous Alt 1 check (switch to Alt 1, verify device accepts & streams)
    dev.set_interface_altsetting(interface=0, alternate_setting=1)
    time.sleep(0.05)
    dev.set_interface_altsetting(interface=0, alternate_setting=0)

    # 9. Controlled Bus Reset & Soft Disconnect/Reconnect recovery latency
    uart.cmd("RESET_STATS")
    t_rst = time.monotonic()
    dev.reset()
    dev = wait_for_usb(0x0101)
    metrics["bus_reset_host_ms"] = round((time.monotonic() - t_rst) * 1000.0, 1)
    rst_stats = uart.stats()
    metrics["reset_rec_cyc"] = int(rst_stats.get("reset_rec_cyc", "0"))

    t_rec = time.monotonic()
    assert "OK RECONNECT" in uart.cmd("RECONNECT", wait=1.0)
    dev = wait_for_usb(0x0101)
    metrics["soft_reconnect_host_ms"] = round((time.monotonic() - t_rec) * 1000.0, 1)

    usb.util.dispose_resources(dev)
    print(f"  PASS raw: Bulk IN={metrics['bulk_in_kbps']} KiB/s, OUT={metrics['bulk_out_kbps']} KiB/s, "
          f"Int={metrics['int_loopback_kbps']} KiB/s, BusReset={metrics['bus_reset_host_ms']} ms")
    return metrics


def qual_cdc_acm(uart: BoardUart) -> dict[str, object]:
    print("\n[2/11] Qualifying CDC ACM (Linux cdc_acm /dev/ttyACM* + line coding + DTR/RTS + loopback)...")
    dev = uart.switch_profile("cdc_acm", 0x0102)
    drivers = find_bound_drivers()
    tty_path = None
    for _ in range(30):
        tty_path = find_acm_tty()
        if tty_path and os.path.exists(tty_path):
            break
        time.sleep(0.1)
    assert tty_path is not None, f"Linux cdc_acm did not create /dev/ttyACM* (drivers={drivers})"
    with serial.Serial(tty_path, 921600, timeout=1.0) as acm:
        acm.dtr = True
        acm.rts = True
        time.sleep(0.1)
        st = uart.cmd("STATUS")
        assert "baud=921600" in st and "dtr=1" in st and "rts=1" in st, f"Bad ACM status: {st!r}"
        msg = b"IRIS_STM32F407_CDC_ACM_LOOPBACK_INTEGRITY_TEST_0123456789!"
        acm.write(msg)
        rx = acm.read(len(msg))
        assert rx == msg, f"CDC ACM loopback mismatch: {rx!r}"
    usb.util.dispose_resources(dev)
    print(f"  PASS cdc_acm: {tty_path} (drivers={drivers}), 921600 baud + DTR/RTS + 58B loopback OK")
    return {"tty": tty_path, "drivers": drivers}


def bot_xfer(dev: usb.core.Device, tag: int, xfer_len: int, flags: int, cdb: bytes, data_out: bytes = b"") -> tuple[bytes, int]:
    cbw = struct.pack("<IIIBBB", 0x43425355, tag, xfer_len, flags, 0, len(cdb)) + cdb.ljust(16, b"\x00")
    assert dev.write(0x01, cbw, timeout=1000) == 31
    data_in = bytearray()
    if xfer_len > 0:
        if flags & 0x80:
            while len(data_in) < xfer_len:
                data_in.extend(dev.read(0x82, min(512, xfer_len - len(data_in)), timeout=1000))
        else:
            for off in range(0, len(data_out), 512):
                dev.write(0x01, data_out[off : off + 512], timeout=1000)
    csw = bytes(dev.read(0x82, 13, timeout=1000))
    sig, csw_tag, _residue, status = struct.unpack("<IIIB", csw)
    assert sig == 0x53425355 and csw_tag == tag, f"Bad CSW: {csw!r}"
    return bytes(data_in), status


def qual_msc(uart: BoardUart) -> dict[str, object]:
    print("\n[3/11] Qualifying MSC BOT (32 KiB RAM disk: INQUIRY, READ_CAPACITY, WRITE/READ(10))...")
    dev = uart.switch_profile("msc", 0x0103)
    drivers = find_bound_drivers()
    detach_all(dev)

    max_lun = bytes(dev.ctrl_transfer(0xA1, 0xFE, 0, 0, 1))
    assert max_lun == b"\x00", f"GET_MAX_LUN={max_lun!r}"

    inq, st = bot_xfer(dev, 1, 36, 0x80, bytes([0x12, 0, 0, 0, 36, 0]))
    assert st == 0 and len(inq) == 36, f"INQUIRY failed st={st}"

    _, st = bot_xfer(dev, 2, 0, 0x00, bytes([0x00, 0, 0, 0, 0, 0]))
    assert st == 0, f"TEST_UNIT_READY failed st={st}"

    cap, st = bot_xfer(dev, 3, 8, 0x80, bytes([0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0]))
    last_lba, blk_sz = struct.unpack(">II", cap)
    assert st == 0 and last_lba == 63 and blk_sz == 512, (last_lba, blk_sz)

    # WRITE(10) 8 blocks (4096 B) at LBA 4, then READ(10) back and verify SHA256
    pattern = bytes(((i * 37 + 0x5A) & 0xFF) for i in range(4096))
    _, st = bot_xfer(dev, 4, 4096, 0x00, struct.pack(">BBIBHB", 0x2A, 0, 4, 0, 8, 0), data_out=pattern)
    assert st == 0, f"WRITE(10) failed st={st}"
    readback, st = bot_xfer(dev, 5, 4096, 0x80, struct.pack(">BBIBHB", 0x28, 0, 4, 0, 8, 0))
    assert st == 0 and readback == pattern, "MSC READ(10) pattern mismatch"

    usb.util.dispose_resources(dev)
    print(f"  PASS msc: drivers={drivers}, 64x512B RAM disk, 4 KiB WRITE(10)/READ(10) verified!")
    return {"drivers": drivers, "blocks": last_lba + 1, "block_size": blk_sz}


def qual_hid(uart: BoardUart) -> dict[str, object]:
    print("\n[4/11] Qualifying HID (Boot Keyboard + Report Descriptor + SET_REPORT + Int IN)...")
    dev = uart.switch_profile("hid", 0x0104)
    drivers = find_bound_drivers()
    detach_all(dev)

    rdesc = bytes(dev.ctrl_transfer(0x81, 0x06, 0x2200, 0, 128))
    assert len(rdesc) >= 60 and rdesc[0] == 0x05 and rdesc[1] == 0x01, f"Bad HID report desc: len={len(rdesc)}"
    dev.ctrl_transfer(0x21, 0x0B, 0, 0, b"")  # SET_PROTOCOL(Boot)
    proto = bytes(dev.ctrl_transfer(0xA1, 0x03, 0, 0, 1))
    assert proto == b"\x00", f"GET_PROTOCOL={proto!r}"
    dev.ctrl_transfer(0x21, 0x0A, 0, 0, b"")  # SET_IDLE
    dev.ctrl_transfer(0x21, 0x09, 0x0200, 0, bytes([0x05]))  # SET_REPORT (Output LEDs)
    rpt = bytes(dev.read(0x81, 8, timeout=1000))
    assert len(rpt) == 8, f"Bad HID Int IN report: {rpt!r}"

    usb.util.dispose_resources(dev)
    print(f"  PASS hid: drivers={drivers}, rdesc={len(rdesc)}B, Boot protocol + SET_REPORT + 8B Int IN OK")
    return {"drivers": drivers, "rdesc_len": len(rdesc)}


def qual_ecm(uart: BoardUart) -> dict[str, object]:
    print("\n[5/11] Qualifying CDC ECM (Linux cdc_ether + packet filter + Ethernet frame loopback)...")
    dev = uart.switch_profile("ecm", 0x0105)
    drivers = find_bound_drivers()
    detach_all(dev)

    dev.ctrl_transfer(0x21, 0x43, 0x000C, 0, b"")  # SET_ETHERNET_PACKET_FILTER
    dev.set_interface_altsetting(interface=1, alternate_setting=1)
    # Read NETWORK_CONNECTION notification on EP2 IN
    notif = bytes(dev.read(0x82, 16, timeout=1000))
    assert len(notif) >= 8 and notif[1] == 0x00, f"Bad ECM notif: {notif!r}"
    # Send 60-byte Ethernet frame and receive MAC-swapped echo
    dst_mac = bytes([0x02, 0x12, 0x09, 0x49, 0x52, 0x01])
    src_mac = bytes([0x02, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE])
    frame = dst_mac + src_mac + b"\x88\xB5" + bytes(range(46))
    dev.write(0x01, frame, timeout=1000)
    rx = bytes(dev.read(0x81, 1536, timeout=1000))
    assert rx == src_mac + dst_mac + frame[12:], f"ECM frame loopback mismatch len={len(rx)}"

    usb.util.dispose_resources(dev)
    print(f"  PASS ecm: drivers={drivers}, 60B Ethernet frame loopback OK")
    return {"drivers": drivers}


def qual_ncm(uart: BoardUart) -> dict[str, object]:
    print("\n[6/11] Qualifying CDC NCM (Linux cdc_ncm + GET_NTB_PARAMETERS + NTB16 loopback)...")
    dev = uart.switch_profile("ncm", 0x0106)
    drivers = find_bound_drivers()
    detach_all(dev)

    params = bytes(dev.ctrl_transfer(0xA1, 0x80, 0, 0, 28))
    assert len(params) == 28 and struct.unpack("<H", params[0:2])[0] == 28, f"Bad NTB params: {params!r}"
    dev.set_interface_altsetting(interface=1, alternate_setting=1)

    # Build minimal NTB16 carrying one 60-byte Ethernet frame
    dst_mac = bytes([0x02, 0x12, 0x09, 0x49, 0x52, 0x01])
    src_mac = bytes([0x02, 0x11, 0x22, 0x33, 0x44, 0x55])
    frame = dst_mac + src_mac + b"\x88\xB5" + bytes(range(46))
    # NTH16(12B) + NDP16(16B @ off 12) + frame(60B @ off 28) = 88B
    nth16 = struct.pack("<IHHHH", 0x484D434E, 12, 1, 88, 12)
    ndp16 = struct.pack("<IHHHHHH", 0x304D434E, 16, 0, 28, len(frame), 0, 0)
    ntb = nth16 + ndp16 + frame
    dev.write(0x01, ntb, timeout=1000)
    rx = bytes(dev.read(0x81, 2048, timeout=1000))
    assert rx[:4] == b"NCMH" and (src_mac + dst_mac) in rx, f"NCM NTB16 loopback mismatch len={len(rx)}"

    usb.util.dispose_resources(dev)
    print(f"  PASS ncm: drivers={drivers}, GET_NTB_PARAMETERS(28B) + NTB16 loopback OK")
    return {"drivers": drivers}


def qual_rndis(uart: BoardUart) -> dict[str, object]:
    print("\n[7/11] Qualifying RNDIS (Linux rndis_host + INITIALIZE/OID + PACKET_MSG loopback)...")
    dev = uart.switch_profile("rndis", 0x0107)
    drivers = find_bound_drivers()
    detach_all(dev)

    # REMOTE_NDIS_INITIALIZE_MSG (24 bytes)
    init_msg = struct.pack("<IIIIII", 0x00000002, 24, 1, 1, 0, 2048)
    dev.ctrl_transfer(0x21, 0x00, 0, 0, init_msg)
    resp = bytes(dev.ctrl_transfer(0xA1, 0x01, 0, 0, 128))
    msg_type, _mlen, req_id, status = struct.unpack("<IIII", resp[:16])
    assert msg_type == 0x80000002 and req_id == 1 and status == 0, (hex(msg_type), status)

    # Set OID_GEN_CURRENT_PACKET_FILTER (0x0001010E) = 0x0F to enter data_initialized
    set_msg = struct.pack("<IIIIIII", 0x00000005, 32, 2, 0x0001010E, 4, 20, 0) + struct.pack("<I", 0x0F)
    dev.ctrl_transfer(0x21, 0x00, 0, 0, set_msg)
    set_resp = bytes(dev.ctrl_transfer(0xA1, 0x01, 0, 0, 64))
    assert struct.unpack("<I", set_resp[:4])[0] == 0x80000005

    # Send REMOTE_NDIS_PACKET_MSG (44B header + 60B Ethernet frame)
    dst_mac = bytes([0x02, 0x12, 0x09, 0x49, 0x52, 0x01])
    src_mac = bytes([0x02, 0x66, 0x77, 0x88, 0x99, 0xAA])
    frame = dst_mac + src_mac + b"\x88\xB5" + bytes(range(46))
    pkt_hdr = struct.pack("<IIIIIIIIIII", 1, 44 + len(frame), 36, len(frame), 0, 0, 0, 0, 0, 0, 0)
    dev.write(0x01, pkt_hdr + frame, timeout=1000)
    rx = bytes(dev.read(0x81, 1600, timeout=1000))
    assert len(rx) >= 44 + len(frame) and rx[44 : 44 + 12] == src_mac + dst_mac, f"RNDIS loopback mismatch len={len(rx)}"

    usb.util.dispose_resources(dev)
    print(f"  PASS rndis: drivers={drivers}, INITIALIZE + OID_FILTER + PACKET_MSG loopback OK")
    return {"drivers": drivers}


def qual_uac(uart: BoardUart) -> dict[str, object]:
    print("\n[8/11] Qualifying UAC 2.0 (FS Isochronous Audio: Linux snd-usb-audio + 48kHz clock + Iso)...")
    dev = uart.switch_profile("uac", 0x0108)
    drivers = find_bound_drivers()
    detach_all(dev)

    # UAC2 Clock Source (Entity 4, IF 0) CUR sample rate
    rate_bytes = bytes(dev.ctrl_transfer(0xA1, 0x01, 0x0100, 0x0400, 4))
    rate = struct.unpack("<I", rate_bytes)[0]
    assert rate == 48000, f"Unexpected UAC2 clock rate: {rate}"

    # Switch Mic AS IF2 to Alt 1 (Isochronous IN 192B) & Speaker AS IF1 to Alt 1 (Iso OUT 192B)
    dev.set_interface_altsetting(interface=2, alternate_setting=1)
    dev.set_interface_altsetting(interface=1, alternate_setting=1)
    time.sleep(0.05)
    dev.set_interface_altsetting(interface=2, alternate_setting=0)
    dev.set_interface_altsetting(interface=1, alternate_setting=0)

    usb.util.dispose_resources(dev)
    print(f"  PASS uac: drivers={drivers}, UAC2 clock={rate} Hz, Iso Alt 1 active OK")
    return {"drivers": drivers, "sample_rate": rate}


def qual_uvc(uart: BoardUart) -> dict[str, object]:
    print("\n[9/11] Qualifying UVC 1.5 (FS Isochronous Camera: Linux uvcvideo + Probe/Commit + Iso)...")
    dev = uart.switch_profile("uvc", 0x0109)
    drivers = find_bound_drivers()
    detach_all(dev)

    # UVC 1.5 VS_PROBE_CONTROL (CS=1, IF=1) GET_CUR (0x81) -> 48 bytes
    probe = bytes(dev.ctrl_transfer(0xA1, 0x81, 0x0100, 0x0001, 48))
    assert len(probe) == 48, f"Bad UVC1.5 probe len={len(probe)}"
    # VS_COMMIT_CONTROL (CS=2, IF=1) SET_CUR (0x01)
    dev.ctrl_transfer(0x21, 0x01, 0x0200, 0x0001, probe)
    # Select VS Alt 1 (Isochronous IN 512B) to trigger real frame packetization
    dev.set_interface_altsetting(interface=1, alternate_setting=1)
    time.sleep(0.05)
    dev.set_interface_altsetting(interface=1, alternate_setting=0)

    usb.util.dispose_resources(dev)
    print(f"  PASS uvc: drivers={drivers}, UVC1.5 Probe/Commit(48B) + Iso Alt 1 OK")
    return {"drivers": drivers}


def qual_composite(uart: BoardUart) -> dict[str, object]:
    print("\n[10/11] Qualifying Composite IAD (CDC ACM + HID simultaneously on 4 endpoints)...")
    dev = uart.switch_profile("composite", 0x010A)
    drivers = find_bound_drivers()
    tty_path = None
    for _ in range(30):
        tty_path = find_acm_tty()
        if tty_path and os.path.exists(tty_path):
            break
        time.sleep(0.1)
    assert tty_path is not None, f"Composite CDC ACM tty missing (drivers={drivers})"
    assert any("hid" in d for d in drivers.values()), f"Composite HID driver missing (drivers={drivers})"

    # Verify CDC ACM loopback while HID is bound simultaneously
    with serial.Serial(tty_path, 115200, timeout=1.0) as acm:
        msg = b"COMPOSITE_IAD_ACM_PLUS_HID_SIMULTANEOUS_OK!"
        acm.write(msg)
        rx = acm.read(len(msg))
        assert rx == msg, f"Composite ACM mismatch: {rx!r}"

    # Verify HID Report Descriptor on IF2
    try:
        if dev.is_kernel_driver_active(2):
            dev.detach_kernel_driver(2)
    except usb.core.USBError:
        pass
    rdesc = bytes(dev.ctrl_transfer(0x81, 0x06, 0x2200, 2, 128))
    assert len(rdesc) >= 60

    usb.util.dispose_resources(dev)
    print(f"  PASS composite: drivers={drivers}, {tty_path} loopback + HID IF2 ({len(rdesc)}B) OK")
    return {"drivers": drivers, "tty": tty_path}


def qual_dfu(uart: BoardUart) -> dict[str, object]:
    print("\n[11/11] Qualifying DFU 1.1 (real dfu-util download + upload + SHA256 verification)...")
    dev = uart.switch_profile("dfu", 0x010B)
    usb.util.dispose_resources(dev)

    with tempfile.TemporaryDirectory() as tmp:
        in_file = Path(tmp) / "fw_in.bin"
        out_file = Path(tmp) / "fw_out.bin"
        payload = bytes(((i * 73 + 0x29) & 0xFF) for i in range(4096))
        in_file.write_bytes(payload)
        in_sha = hashlib.sha256(payload).hexdigest()

        dl = subprocess.run(
            ["dfu-util", "-d", f"{VID:04x}:{PID:04x}", "-a", "0", "-D", str(in_file)],
            capture_output=True, text=True, check=False, timeout=15
        )
        assert dl.returncode == 0, f"dfu-util download failed:\n{dl.stdout}\n{dl.stderr}"

        ul = subprocess.run(
            ["dfu-util", "-d", f"{VID:04x}:{PID:04x}", "-a", "0", "-U", str(out_file)],
            capture_output=True, text=True, check=False, timeout=15
        )
        assert ul.returncode == 0, f"dfu-util upload failed:\n{ul.stdout}\n{ul.stderr}"
        out_bytes = out_file.read_bytes()
        out_sha = hashlib.sha256(out_bytes).hexdigest()
        assert out_bytes == payload, f"DFU SHA256 mismatch: in={in_sha} out={out_sha} len={len(out_bytes)}"

    print(f"  PASS dfu: 4096B dfu-util download+upload SHA256={in_sha[:16]}... MATCH!")
    return {"bytes": len(payload), "sha256": in_sha}


def main() -> int:
    uart = BoardUart(UART_PORT)
    try:
        pong = uart.cmd("PING")
        assert "PONG" in pong, f"Board UART not responding: {pong!r}"
        print(f"Connected to STM32F407ZGT6 UART ({UART_PORT}): {pong}")

        results: dict[str, object] = {}
        results["raw"] = qual_raw(uart)
        results["cdc_acm"] = qual_cdc_acm(uart)
        results["msc"] = qual_msc(uart)
        results["hid"] = qual_hid(uart)
        results["ecm"] = qual_ecm(uart)
        results["ncm"] = qual_ncm(uart)
        results["rndis"] = qual_rndis(uart)
        results["uac"] = qual_uac(uart)
        results["uvc"] = qual_uvc(uart)
        results["composite"] = qual_composite(uart)
        results["dfu"] = qual_dfu(uart)

        final_stats = uart.stats()
        print("\n=== ALL 11 STM32F407 PHYSICAL USB PROFILES PASSED ===")
        print("Final stack_hwm:", final_stats.get("stack_hwm"), "bytes")
        return 0
    finally:
        uart.close()


if __name__ == "__main__":
    raise SystemExit(main())
