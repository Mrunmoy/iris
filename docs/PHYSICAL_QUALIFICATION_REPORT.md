# Iris Physical USB Silicon Qualification Report

**Target Release:** `v0.2.0`  
**Endurance-Qualified Frozen Candidate Commit:** `c613f7557a98ec4796bb91e1cffebf3d126f24a3` (`c613f75`)  
**Production Source Equivalence:** Verified identical under `src/` (excluding unit tests) between `c613f75` and `v0.2.0`.  
**Qualification Window:** 2026-12-12 – 2026-12-13 UTC

> **Scope & Measurement Notice:** All performance metrics in this report are **observed measurements** on the tested boards and Linux host; they are **not** formal worst-case timing guarantees. Physical USB bus qualification on STM32F407 exercised **USB Device mode only** (`dwc2_dcd`); physical USB Host bus qualification was not performed. On ZedBoard, `J13` remained disconnected throughout and **no physical USB bus transfers** were executed.

---

## 1. Hardware Inventory & Qualification Scope Boundaries

| Target | Silicon / Board | Physical Qualification Scope | Explicitly Out of Scope / Not Exercised Physically |
| :--- | :--- | :--- | :--- |
| **STM32F407** | `FK407M2-ZGT6` (`STM32F407ZGT6`, Cortex-M4F r0p1, 168 MHz SYSCLK, 48.000 MHz USB PLL, 1024 KiB Flash, 128 KiB SRAM, 64 KiB CCMRAM; `DBGMCU_IDCODE=0x10076413`) | **Physical USB Device mode** on `OTG_FS` (`0x50000000`, `PA11`/`PA12`, Full-Speed 12 Mbps, 4 EPs, 320-word FIFO, Slave/FIFO mode): 11 device profiles enumerated against Ubuntu Linux xHCI (see §3.1 for per-profile verification depth), finite RTOS CDC ACM runs (FreeRTOS, ThreadX, Zephyr), and an 8-hour bare-metal CDC ACM endurance run | Physical USB Host/Hub mode, High-Speed 480 Mbps, internal DWC2 DMA (absent on STM32F407 `OTG_FS`) |
| **ZedBoard** | Digilent ZedBoard (`XC7Z020-CLG484`, dual Cortex-A9 @ 666.67 MHz, `PS_CLK=33.333333 MHz`, 512 MiB DDR3, L1 + PL310 L2 cache) | **Non-bus controller & memory silicon qualification** over JTAG/UART1 (`J13` disconnected): `SLCR`, `USB0 @ 0xE0002000`, TI `TUSB1210` ULPI registers, `chipidea_dcd` endpoint/flush FSM, `chipidea_hcd` `ASE`/`ASS` + `IAAD`/`AAI` doorbell (`PP=0`), and Cortex-A9 L1 + PL310 L2 cache coherency | Physical USB bus enumeration, physical host/device USB cable transfers, and physical bus endurance on `J13` |

---

## 2. Real Silicon Defects Found & Fixed During Qualification

1. **`dwc2_dcd` Slave/FIFO Mode & STM32F407 `OTG_FS` Bring-Up (`src/drivers/dwc2/`)**:
   - Added zero-allocation Slave/FIFO packet engine and configurable `dwc2_dcd_config` (`dma_enabled`, `fifo_words`, `rx_fifo_words`, `ep0_tx_fifo_words`, `endpoint_count`, `max_speed`) while preserving the existing DMA constructor and behavior.
   - **SET_ADDRESS latch timing (ST RM0090 §34.17.3)**: In Slave mode, `DCFG.DAD` is written in `set_address()` before Status IN ZLP so hardware latches the prior address for the pending Status IN and activates the new address upon completion.
   - **EP0 OUT `DOEPCTL0.EPDIS` read-only behavior**: `stop()` asserts `SNAK` on EP0 OUT without polling `EPDIS`; `prime_setup()` retains `SNAK` while armed for back-to-back SETUP packets.
   - **Slave-mode `SGONAK`/`EPDIS` & `USBRST` soft-reconnect fix (`c613f75`)**: Uncovered during an initial pre-fix soft-reconnect dry-run (`2675d09`) where `SET_CONFIGURATION(1)` stalled because `GOUTNAKEFF` blocked `EPDIS` while `RXFLVL` held unread status entries. Fixed by draining `RXFLVL` during `SGONAK`/`EPDIS` polling per ST RM0090 §34.17.5 and clearing `DCTL.CGONAK` + asserting `SNAK` on OUT endpoints during `USBRST`. Covered by deterministic unit regression test `dwc2_slave_device.soft_reconnect_sgonak_rxflvl_and_usbrst_recovery`.
2. **`chipidea_dcd` Multi-Endpoint Flush & dQH `Mult` Fixes (`src/drivers/chipidea/`)**:
   - **`flush()` re-trigger timeout (UG585 §15.5.4)**: Uncovered on ZedBoard silicon during 12-endpoint `disconnect()`; `flush()` previously re-wrote `ENDPTFLUSH` on every poll iteration. Fixed to write `ENDPTFLUSH` once per retry and poll `(ENDPTFLUSH & mask) == 0`.
   - **dQH `Mult` field (UG585 Table 15-4)**: Fixed `open_endpoint()` to set `Mult = 00` for non-isochronous endpoints and `1..3` only for isochronous endpoints. Covered by `ChipIdeaDevice.NonIsoMultZeroAndDelayedFlushSingleWrite`.

---

## 3. STM32F407 (`FK407M2-ZGT6`) Bare-Metal Physical USB Device Qualification

Harness: [`tests/hw/stm32f407/`](../tests/hw/stm32f407/) (`iris_stm32f407_qual.elf`, single multi-profile zero-heap binary, VID:PID `1209:4952`).

### 3.1 Physical USB Device Profile Matrix (Enumeration vs. Functional Verification Depth)

Physical enumeration of all 11 profiles is explicitly distinguished below from end-to-end physical class data qualification:

| # | Profile | `bcdDevice` | Verification Depth on Physical STM32F407 | Observed Host Evidence (Ubuntu Linux xHCI) |
| :-: | :--- | :---: | :--- | :--- |
| 1 | `cdc_acm` | `0x0102` | **End-to-end physical data & control** | `cdc_acm` -> `/dev/ttyACM*`; `921600` baud + `DTR=1`/`RTS=1` verified on MCU; 100% integrity across `1, 7, 19, 63, 64 (ZLP), 65, 256, 1024`-byte payloads; `516.9 KiB/s` aggregate loopback; 8-hour endurance (§5) |
| 2 | `msc` | `0x0103` | **End-to-end physical SCSI enumeration & read** | `usb-storage` -> disposable 32 KiB CCMRAM RAM disk (`64` sectors, `IRIS` / `VIRTUAL DISK`); Linux SCSI completed `INQUIRY`, `TEST_UNIT_READY`, `READ_CAPACITY(10)`, `READ(10)` |
| 3 | `composite` | `0x010A` | **End-to-end physical ACM loopback + HID bind** | `cdc_acm` (loopback PASS) + `usbhid` bound simultaneously across all 4 endpoints (EP0 + EP1 Bulk + EP2 Int + EP3 Int) |
| 4 | `rndis` | `0x0107` | **Physical enumeration + driver bind & OID init** | `rndis_host` bound (`MAC 02:12:09:49:52:01`); RNDIS `INITIALIZE` + OID queries completed |
| 5 | `hid` | `0x0104` | **Physical enumeration + kernel driver bind** | `usbhid` / `hid-generic` bound (`hidraw*`, USB HID v1.11 Keyboard) |
| 6 | `ecm` | `0x0105` | **Physical enumeration + kernel driver bind** | `cdc_ether` bound (`MAC 02:12:09:49:52:01`) |
| 7 | `uac` | `0x0108` | **Physical enumeration + kernel driver bind** | `snd-usb-audio` bound (ALSA playback interface, Alt 1, S16_LE, 2 ch, FS Isochronous) |
| 8 | `uvc` | `0x0109` | **Physical enumeration + kernel driver bind** | `uvcvideo` bound (V4L2 `/dev/video*`, UVC 1.50, 512 B FS Isochronous) |
| 9 | `raw` | `0x0101` | **Physical enumeration + soft-reconnect** | Vendor `FF/00/00`, EP0 + Bulk EP1 + Int EP2 + Iso EP3 (Alt 1) enumerated; direct `libusb` user-space open requires a host udev rule |
| 10 | `dfu` | `0x010B` | **Physical descriptor enumeration only** | Enumerated DFU 1.1 (`0xFE/0x01/0x02`, `wTransferSize=256`, 16 KiB CCMRAM store); direct `dfu-util` access requires a host udev rule (end-to-end `dfu-util 0.11` download/upload verified in `qemu-linux`) |
| 11 | `ncm` | `0x0106` | **Physical descriptor enumeration only** | Enumerated with valid NCM 1.0 + ECM + Union descriptors (`lsusb -v`); host `cdc_ncm` logged `bind() failure` on FS STM32F407 (end-to-end `cdc_ncm` verified in `qemu-linux`) |

### 3.2 Observed STM32F407 Performance & Resource Metrics (Not Formal Timing Bounds)

| Metric | Observed Value | Notes |
| :--- | :--- | :--- |
| **Bulk Loopback Throughput** | `516.9 KiB/s` aggregate (`258.5 KiB/s` one-way) | `cdc_acm`, 512 × 63 B round-trip |
| **Completion Latency (DWT @ 168 MHz)** | `min 69.8 µs` / `p50 95.8 µs` / `p95 133.9 µs` / `p99 157.5 µs` / `max 199.5 µs` | 256 Bulk IN completions |
| **ISR Overhead (`OTG_FS_IRQHandler`)** | `min 2.63 µs` / `avg 9.23–10.13 µs` / `max 21.13–21.93 µs` | `8.55%–10.08%` CPU @ sustained Bulk; `0.04%` idle |
| **Endpoint & FIFO Utilisation** | `composite` 208/320 words (`65.0%`, 4/4 EPs); `uac` 208/320 (`65.0%`); `uvc` 288/320 (`90.0%`) | `GRXFSIZ=128`, `EP0 TX=32`, 160-word dynamic TX pool |
| **Firmware Footprint (`iris_stm32f407_qual.elf`)** | Flash `61,520 B` (`60.1 KiB`), SRAM `.data+.bss` `52,288 B`, CCMRAM `61,432 B` | All 11 profiles + DWC2 + BSP |
| **Stack High-Water Mark** | `2,020 / 8,192 B` (`24.7%`) across 11 profiles; `1,320 / 8,192 B` during 8h endurance | `0xA5A5A5A5` canary scan |
| **Dynamic Allocation Audit** | `0` forbidden symbols | `tools/check_no_alloc.py` across all 15 Iris archives + target objects |
| **Soft-Disconnect/Reconnect Recovery** | `794.8–898.3 ms` (pure `DCTL.SDIS`, 15/15 cycles) | Includes 200 ms SE0 detach + Linux hub debounce + re-enumeration |

---

## 4. STM32F407 Finite RTOS Physical USB Qualifications

Harnesses: [`tests/hw/stm32f407/rtos/`](../tests/hw/stm32f407/rtos/) (`qual_rtos_stm32f407.py`).

- **Distinction from Endurance:** These are **finite functional and integrity qualification runs** (256 framed bidirectional packets plus edge-case sizes and line-coding/DTR/RTS checks per RTOS), distinct from the 8-hour continuous bare-metal endurance campaign in §5.
- **Revision & Applicability Note:** The three RTOS runs were executed on commit `2675d09` (prior to the `c613f75` soft-reconnect fix). Because `c613f75` modified only the non-EP0 OUT disable (`SGONAK`/`EPDIS`) and `USBRST` teardown paths — neither of which executes during the steady-state CDC ACM packet loopback exercised by the finite RTOS tests, and which was subsequently verified across 15 soft-reconnects and 25.33M packets during the 8-hour `c613f75` campaign — the finite RTOS results remain applicable within their documented steady-state scope.

| Metric | FreeRTOS (`0x0201`) | Eclipse ThreadX (`0x0202`) | Zephyr 4.4.99 (`0x0203`) |
| :--- | :--- | :--- | :--- |
| **ISR Wake Primitive** | `vTaskNotifyGiveFromISR` (prio 6 ≥ 5) | `tx_event_flags_set` (prio 6) | `IRQ_CONNECT(67, 2)` + `k_sem_give` |
| **Linux Driver Bind** | `cdc_acm` -> `/dev/ttyACM*` | `cdc_acm` -> `/dev/ttyACM*` | `cdc_acm` -> `/dev/ttyACM*` |
| **Line Coding / DTR / RTS** | 115200 & 921600 **PASS** | 115200 & 921600 **PASS** | 115200 & 921600 **PASS** |
| **Edge Sizes (`1,63,64,65,128,256 B`)** | **PASS** | **PASS** | **PASS** |
| **256 Framed Pkts (seq+CRC32)** | **PASS** (`25,072 B`/dir, `0` err) | **PASS** (`25,072 B`/dir, `0` err) | **PASS** (`25,072 B`/dir, `0` err) |
| **Observed Bidir Throughput** | `362.99 KiB/s` | `328.44 KiB/s` | `316.55 KiB/s` |
| **Observed Host RTT `p50/p95/p99/max` (ms)** | `0.356 / 1.242 / 1.373 / 1.796` | `0.349 / 1.329 / 2.800 / 3.391` | `0.433 / 1.405 / 1.936 / 3.434` |
| **Worker Avg Cycles (@ 168 MHz)** | `2,233` (`13.3 µs`) | `2,258` (`13.4 µs`) | `2,255` (`13.4 µs`) |
| **USB Worker Stack HWM** | `360 / 4,096 B` | `380 / 4,096 B` | `352 / 4,096 B` |
| **Flash (`text+data`)** | `21,388 B` | `23,832 B` | `49,776 B` |
| **SRAM (`data+bss`)** | `76,228 B` | `76,784 B` | `80,639 B` |

---

## 5. Continuous 8-Hour Physical USB Endurance Campaign (STM32F407 Bare-Metal)

Harness: [`tests/hw/stm32f407/host/endurance_stm32f407.py`](../tests/hw/stm32f407/host/endurance_stm32f407.py)

| Parameter / Terminal Metric | Recorded Value |
| :--- | :--- |
| **Frozen Git Commit** | `c613f7557a98ec4796bb91e1cffebf3d126f24a3` |
| **Firmware Artifact** | `iris_stm32f407_qual.elf` (verified in campaign `manifest.json`) |
| **Window (UTC)** | `2026-12-12T14:06:00Z` -> `2026-12-12T22:06:01Z` |
| **Actual Monotonic Duration** | `28,800.8 s` (8h 00m 00.8s; 32 periodic checkpoints @ 15-min intervals) |
| **Total Framed Packets (64-bit seq + CRC32)** | `25,329,640` |
| **Total Bidirectional Physical USB Bytes** | `9,743,046,000 B` (`9.074 GiB`) |
| **Observed Cumulative Bidir Throughput** | `330.37 KiB/s` (window `320.1–362.5 KiB/s`) |
| **Integrity / Sequence / CRC32 Errors** | `0` |
| **Host I/O Errors** | `0` |
| **Controlled Backpressure Burst Phases** | `126,648` (`0` drops / corruption) |
| **Controlled Pure Soft-Reconnects (`DCTL.SDIS`)** | `15 / 15 PASS` (`794.8–898.3 ms` recovery latency) |
| **Total MCU `OTG_FS` ISRs Serviced** | `314,722,156` (`min 2.63 µs`, `avg 9.23 µs`, `max 21.93 µs`, `10.08%` CPU) |
| **MCU Stack High-Water Mark** | `1,320 / 8,192 B` (constant across checkpoints 2–32; zero drift/leaks) |
| **Final Verdict** | **`PASS`** |

---

## 6. ZedBoard (`XC7Z020`) Non-Bus ChipIdea Silicon Qualification & Safety Audit

Harness: [`tests/hw/zedboard/`](../tests/hw/zedboard/) (`SAFETY_AUDIT.md`, `build_and_flash.sh`, `main.cpp`).  
**Result:** **`26 / 26 PASS`** on physical ZedBoard silicon over JTAG and UART1 with **`J13` disconnected**. No physical USB bus transfers or host enumeration were executed on ZedBoard.

- **Verified Live Hardware Registers**:
  - `SLCR.USB0_CLK_CTRL (0xF8000130) = 0x00101941` (`SRCSEL=4`, untouched), `APER_CLK_CTRL.USB0_CPU_1XCLKACT = 1`, `USB_RST_CTRL = 0x0`.
  - `USB0 @ 0xE0002000`: `ID=0xe441fa05`, `DCCPARAMS=0x0000018c` (`DEN=12`, `DC=1`, `HC=1`), `PORTSC1=0x8c000004` (`PTS=2` ULPI, `PP=0`), `USBMODE=0x0000000a` (`CM=Device | SLOM=1`).
  - TI `TUSB1210` ULPI PHY (`ULPIVIEWPORT 0x170`): `VID=0x0451`, `PID=0x1507`, `OTG_CTRL=0x07` (`IDPU=1`, `DRVVBUS=0`, `DRVVBUSEXT=0`), `0` manual ULPI writes by `chipidea_dcd`.
- **On-Silicon Controller State Machines**:
  - `chipidea_dcd`: `ENDPTLISTADDR` 2 KiB-aligned, EP1–EP7 IN/OUT open/prime/busy/stall/clear-stall, `close_endpoint` flush, and 12-endpoint `disconnect()` flush clearing `ENDPTSTAT=0x00000000` with full transfer reclamation.
  - `chipidea_hcd` (`PORTSC1.PP=0`, VBUS OFF, no attached bus device): `ASE=1 -> ASS=1`, `ASE=0 -> ASS=0`, and real Zynq-7020 `IAAD -> AAI` doorbell reclamation in `428 µs`, followed by safe park in stopped Device mode (`USBCMD.RS=0`, `PP=0`, `DRVVBUS=0`).
- **Observed Cortex-A9 L1 + PL310 L2 Cache Coherency & Overhead (PMU CCNT @ 666.67 MHz, 256-iter avg)**:
  - Verified byte-for-byte against a Strongly-Ordered non-cacheable VA alias (`0x20000000 -> PA 0x00300000`):

  | Buffer Size | Coherency Verification | Observed `cache_clean` (L1 + PL310 L2) | Observed `cache_invalidate` (PL310 L2 + L1) |
  | ---: | :---: | ---: | ---: |
  | **64 B** | **PASS** | `267 cyc` (`400 ns`) | `141 cyc` (`211 ns`) |
  | **512 B** | **PASS** | `1,495 cyc` (`2,244 ns`) | `576 cyc` (`864 ns`) |
  | **4,096 B** | **PASS** | `7,456 cyc` (`11,195 ns`) | `4,048 cyc` (`6,078 ns`) |

- **Footprint & Allocation Audit**: Code+RO `36,348 B` (`35.5 KiB`), `.data` `84 B`, `.bss` `84,488 B`, SYS stack HWM `496 / 32,768 B` (`1.5%`), `0` dynamic allocation symbols.
- **ZedBoard `J13` Safety Status**: The exact cause of the previous development-PC freeze when connecting `J13` has **not** been conclusively established. Plausible contributing hardware/software hazards and a pre-connection checklist (`JP2` OPEN, `JP3` OPEN, Micro-B cable, external powered hub, UART1 verification of `PP=0`/`DRVVBUS=0`) are documented in [`tests/hw/zedboard/SAFETY_AUDIT.md`](../tests/hw/zedboard/SAFETY_AUDIT.md).

---

## 7. Canonical Iris Regression Matrix (`v0.2.0` Release Candidate)

| Layer | Result | Exact Counts / Metrics |
| :--- | :---: | :--- |
| Format & Static Hygiene (`./tools/build.sh format`) | **PASS** | `clang-format --Werror`, zero relative `#include ".."`, zero `(void)` casts |
| Host Debug (`./tools/build.sh debug`) | **PASS** | **1,146 / 1,146** tests (68 conformance, 10 examples, 8 fuzz smoke, 1 bench) |
| Host Sanitizers (`./tools/build.sh sanitizers`) | **PASS** | **1,146 / 1,146** tests under ASan + UBSan |
| Host MinSizeRel (`./tools/build.sh release`) | **PASS** | `194,297 B` Flash, `0 B` `.bss`, `0` dynamic allocs (15 archives) |
| ARM Cortex-M4F (`./tools/build.sh arm`) | **PASS** | `104,033 B` (`101.6 KiB`) Flash, `0 B` static RAM, `0` allocs (15 archives) |
| ARM Cortex-A9 (`./tools/build.sh arm`) | **PASS** | `162,685 B` (`158.9 KiB`) Flash, `0 B` static RAM, `0` allocs (15 archives) |
| Clang libFuzzer (Clang 17.0.6, 8 targets) | **PASS** | **8 / 8** targets, **400,000** runs (`-max_len=512`), `0` crashes/leaks |
| Bare-Metal ARMv7-A QEMU (`./tools/build.sh qemu-arm`) | **PASS** | **5 / 5** (`raspi2b` DWC2 Hub/MSC/Kbd/Mouse/RNDIS + `xilinx-zynq-a9` ChipIdea MSC) |
| Linux 6.6.68 USB/IP QEMU (`./tools/build.sh qemu-linux`) | **PASS** | **8 / 8** (`msc`, `acm`, `ecm`, `ncm`, `rndis`, `hid`, `composite`, `dfu`) |
| Installed-Package Consumers (`./tools/release.sh package`) | **PASS** | Standalone C++20 consumers compiled/linked against extracted `linux-x86_64`, `arm-cortex-m4`, and `arm-cortex-a9` release bundles (`0` allocs) |
