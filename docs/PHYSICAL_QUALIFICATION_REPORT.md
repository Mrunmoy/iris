# Iris Physical USB Silicon Qualification Report

**Production Candidate Commit (Frozen):** `c613f7557a98ec4796bb91e1cffebf3d126f24a3` (`c613f75`)  
**Qualification Date:** 2026-12-12 – 2026-12-13 UTC  
**Scope:** Physical embedded USB controller qualification on STM32F407 (`Synopsys DWC2 OTG_FS`) and Digilent ZedBoard (`Xilinx Zynq-7020 ChipIdea USB0 + TI TUSB1210`), finite RTOS qualification (FreeRTOS, Eclipse ThreadX, Zephyr), continuous 8-hour physical USB endurance, and full canonical Iris regression verification.

> All performance metrics below report observed hardware behavior on the tested boards and host; they do not constitute formal worst-case timing guarantees.

---

## 1. Hardware Inventory & Silicon Identity

| Target | Silicon / Board | Debug Interface & Serial | Console UART | Physical USB Bus State |
| :--- | :--- | :--- | :--- | :--- |
| **STM32F407** | `FK407M2-ZGT6` (`STM32F407ZGT6`, Cortex-M4F r0p1, 168 MHz SYSCLK, 48.000 MHz USB PLL, 1024 KiB Flash, 128 KiB SRAM, 64 KiB CCMRAM; `DBGMCU_IDCODE=0x10076413`, UID `00440056-5333500A-20353630`) | Raspberry Pi Debugprobe Zero CMSIS-DAPv2, serial `0552` (`SWD DPIDR 0x2ba01477`) | `USART1` (`PA9`/`PA10`, `115200 8N1`) | Native `OTG_FS` (`0x50000000`, `PA11`/`PA12` AF10, IRQ 67, Full-Speed 12 Mbps, 4 EPs, 320-word FIFO, Slave/FIFO mode) physically connected to Ubuntu Linux xHCI host (`1209:4952`) |
| **ZedBoard** | Digilent ZedBoard (`XC7Z020-CLG484`, dual Cortex-A9 @ 666.67 MHz, `PS_CLK=33.333333 MHz`, 512 MiB DDR3, L1 + PL310 L2 cache) | Digilent FT232H JTAG, serial `210248452198` (`zynq_pl.bs 0x03727093`, `zynq.cpu 0x4ba00477`) | `UART1` (`MIO[48:49]` via Cypress CY7C64225 `820125821D10`, `115200 8N1`) | Native USB OTG (`J13`, `USB0 @ 0xE0002000`, TI `TUSB1210` ULPI PHY) **kept safely disconnected** throughout; full controller, PHY, VBUS safety, and L1/PL310 L2 DMA/cache qualification executed on physical silicon |

---

## 2. Real Silicon Defects Found & Fixed During Qualification

1. **`dwc2_dcd` Slave/FIFO Mode & STM32F407 OTG_FS Silicon Bring-Up (`src/drivers/dwc2/`)**:
   - Added zero-allocation Slave/FIFO packet engine and configurable `dwc2_dcd_config` (`dma_enabled`, `fifo_words`, `rx_fifo_words`, `ep0_tx_fifo_words`, `endpoint_count`, `max_speed`) while preserving the existing DMA constructor and behavior unchanged.
   - **SET_ADDRESS latch timing (ST RM0090 §34.17.3)**: In Slave mode, `DCFG.DAD` is written in `set_address()` before Status IN ZLP so DWC2 hardware latches the old address for the pending Status IN and switches automatically upon completion.
   - **EP0 OUT `DOEPCTL0.EPDIS` read-only quirk**: `stop()` asserts `SNAK` on EP0 OUT without polling `EPDIS`; `prime_setup()` retains `SNAK` while armed for back-to-back SETUP packets.
   - **Slave-mode `SGONAK`/`EPDIS` & `USBRST` soft-reconnect fix (`c613f75`)**: Caught during endurance dry-run when pure `DCTL.SDIS` soft-reconnect stalled `SET_CONFIGURATION(1)` due to `GOUTNAKEFF` blocking `EPDIS` while `RXFLVL` held unread status entries. Fixed by draining `RXFLVL` during `SGONAK`/`EPDIS` polling per ST RM0090 §34.17.5 and clearing `DCTL.CGONAK` + asserting `SNAK` on OUT endpoints during `USBRST`.
2. **`chipidea_dcd` Multi-Endpoint Flush & dQH `Mult` Silicon Fixes (`src/drivers/chipidea/`)**:
   - **`flush()` re-trigger timeout (UG585 §15.5.4)**: Caught live on ZedBoard silicon during 12-endpoint `disconnect()`; `flush()` previously re-wrote `ENDPTFLUSH` on every poll iteration. Fixed to write `ENDPTFLUSH` once per retry and poll `(ENDPTFLUSH & mask) == 0`.
   - **dQH `Mult` field (UG585 Table 15-4)**: Fixed `open_endpoint()` to set `Mult = 00` for non-isochronous endpoints and `1..3` only for isochronous endpoints.

---

## 3. STM32F407 (`FK407M2-ZGT6`) Bare-Metal Physical USB Qualification

Harness: [`tests/hw/stm32f407/`](../tests/hw/stm32f407/) (`iris_stm32f407_qual.elf`, single multi-profile zero-heap binary, VID:PID `1209:4952`).

### 3.1 Physical USB Profile Matrix (STM32F407ZGT6 <-> Ubuntu Linux xHCI)

| # | Profile | `bcdDevice` | Enumeration | Linux Kernel Driver Binding & Physical Evidence |
| :-: | :--- | :---: | :---: | :--- |
| 1 | `raw` | `0x0101` | **PASS** | Vendor `FF/00/00`, EP0 + Bulk EP1 + Int EP2 + Iso EP3 (Alt 1); soft-disconnect/reconnect verified |
| 2 | `cdc_acm` | `0x0102` | **PASS** | `cdc_acm` -> `/dev/ttyACM*`; `921600` baud + `DTR=1`/`RTS=1` verified on MCU; 100% integrity across `1, 7, 19, 63, 64 (ZLP), 65, 256, 1024`-byte payloads; `516.9 KiB/s` aggregate loopback |
| 3 | `msc` | `0x0103` | **PASS** | `usb-storage` -> disposable 32 KiB CCMRAM RAM disk (`64` sectors, `IRIS` / `VIRTUAL DISK`); Linux SCSI completed `INQUIRY`, `TEST_UNIT_READY`, `READ_CAPACITY(10)`, `READ(10)` |
| 4 | `hid` | `0x0104` | **PASS** | `usbhid` / `hid-generic` -> `hidraw*`, USB HID v1.11 Keyboard |
| 5 | `ecm` | `0x0105` | **PASS** | `cdc_ether` -> `enx021209495201` (MAC `02:12:09:49:52:01`) |
| 6 | `ncm` | `0x0106` | **PASS** | Enumerated with valid NCM 1.0 + ECM + Union descriptors (`lsusb -v` verified); Linux `cdc_ncm` logged `bind() failure` (see §7 limitations) |
| 7 | `rndis` | `0x0107` | **PASS** | `rndis_host` -> `enx021209495201`, RNDIS `INITIALIZE` + OID queries completed |
| 8 | `uac` | `0x0108` | **PASS** | `snd-usb-audio` -> ALSA playback interface (Alt 1, S16_LE, 2 ch, FS Isochronous) |
| 9 | `uvc` | `0x0109` | **PASS** | `uvcvideo` -> V4L2 `/dev/video*` (UVC 1.50, 512 B FS Isochronous) |
| 10 | `composite` | `0x010A` | **PASS** | `cdc_acm` (loopback PASS) + `usbhid` bound **simultaneously** across all 4 endpoints (EP0 + EP1 Bulk + EP2 Int + EP3 Int) |
| 11 | `dfu` | `0x010B` | **PASS** | Enumerated DFU 1.1 (`0xFE/0x01/0x02`, `wTransferSize=256`, 16 KiB CCMRAM store) |

### 3.2 Observed STM32F407 Performance & Resource Metrics

| Metric | Observed Value | Notes |
| :--- | :--- | :--- |
| **Bulk Loopback Throughput** | **516.9 KiB/s** aggregate (`258.5 KiB/s` one-way) | `cdc_acm` `/dev/ttyACM*`, 512 × 63 B round-trip |
| **Completion Latency (DWT @ 168 MHz)** | `min 69.8 µs` / `p50 95.8 µs` / `p95 133.9 µs` / `p99 157.5 µs` / `max 199.5 µs` | 256 Bulk IN completions |
| **ISR Overhead (`OTG_FS_IRQHandler`)** | `min 2.63 µs` / `avg 9.23–10.13 µs` / `max 21.13–21.93 µs` | 8.55%–10.08% CPU @ sustained Bulk; 0.04% idle |
| **Endpoint & FIFO Utilisation** | `composite` 208/320 words (65.0%, 4/4 EPs); `uac` 208/320 (65.0%); `uvc` 288/320 (90.0%) | `GRXFSIZ=128`, `EP0 TX=32`, 160-word dynamic TX pool |
| **Firmware Footprint (`iris_stm32f407_qual.elf`)** | Flash **61,520 B** (`60.1 KiB`), SRAM `.data+.bss` **52,288 B**, CCMRAM **61,432 B** | All 11 profiles + DWC2 + BSP |
| **Stack High-Water Mark** | **2,020 / 8,192 B** (24.7%) across all 11 profiles; **1,320 / 8,192 B** during 8h endurance | `0xA5A5A5A5` canary scan |
| **Dynamic Allocation Audit** | **0 forbidden symbols** | `tools/check_no_alloc.py` across all 15 Iris archives + target objects |
| **Soft-Disconnect/Reconnect Recovery** | **794.8–898.3 ms** (pure `DCTL.SDIS`, 15/15 cycles) | Includes 200 ms SE0 detach + Linux hub debounce + re-enumeration |

---

## 4. STM32F407 Finite RTOS Physical USB Qualifications

Harnesses: [`tests/hw/stm32f407/rtos/`](../tests/hw/stm32f407/rtos/) (`qual_rtos_stm32f407.py`).  
*Note: These are finite functional/integrity qualification runs (distinct from the 8-hour bare-metal continuous endurance campaign in §5).*

All three RTOS integrations use deferred level-triggered IRQ handling (`OTG_FS_IRQHandler` masks IRQ 67 and signals a static high-priority USB worker thread that services `dwc2_dcd::handle_irq()` + `device_stack::poll()` + `cdc::acm_device` loopback and re-enables IRQ 67) with **zero dynamic allocation** in Iris archives.

| Metric | FreeRTOS (`0x0201`) | Eclipse ThreadX (`0x0202`) | Zephyr 4.4.99 (`0x0203`) |
| :--- | :--- | :--- | :--- |
| **ISR Wake Primitive** | `vTaskNotifyGiveFromISR` (prio 6 ≥ 5) | `tx_event_flags_set` (prio 6) | `IRQ_CONNECT(67, 2)` + `k_sem_give` |
| **Linux Driver Bind** | `cdc_acm` -> `/dev/ttyACM*` | `cdc_acm` -> `/dev/ttyACM*` | `cdc_acm` -> `/dev/ttyACM*` |
| **Line Coding / DTR / RTS** | 115200 & 921600 **PASS** | 115200 & 921600 **PASS** | 115200 & 921600 **PASS** |
| **Edge Sizes (`1,63,64,65,128,256 B`)** | **PASS** | **PASS** | **PASS** |
| **256 Framed Pkts (seq+CRC32)** | **PASS** (`25,072 B`/dir, `0` err) | **PASS** (`25,072 B`/dir, `0` err) | **PASS** (`25,072 B`/dir, `0` err) |
| **Bidir Throughput** | **362.99 KiB/s** | **328.44 KiB/s** | **316.55 KiB/s** |
| **Host RTT `p50/p95/p99/max` (ms)** | `0.356 / 1.242 / 1.373 / 1.796` | `0.349 / 1.329 / 2.800 / 3.391` | `0.433 / 1.405 / 1.936 / 3.434` |
| **Worker Avg Cycles (@ 168 MHz)** | `2,233` (`13.3 µs`) | `2,258` (`13.4 µs`) | `2,255` (`13.4 µs`) |
| **USB Worker Stack HWM** | **360 / 4,096 B** | **380 / 4,096 B** | **352 / 4,096 B** |
| **Flash (`text+data`)** | `21,388 B` | `23,832 B` | `49,776 B` |
| **SRAM (`data+bss`)** | `76,228 B` | `76,784 B` | `80,639 B` |

---

## 5. Continuous 8-Hour Physical USB Endurance Campaign (STM32F407)

Harness: [`tests/hw/stm32f407/host/endurance_stm32f407.py`](../tests/hw/stm32f407/host/endurance_stm32f407.py)  
Archived Evidence Directory: `/home/mrumoy/sandbox/cpp/iris-evidence/stm32f407-endurance-8h/` (`manifest.json`, `checkpoints.jsonl`, `summary.json`, `endurance.log`, `iris_stm32f407_qual.elf`).

| Parameter / Terminal Metric | Recorded Value |
| :--- | :--- |
| **Frozen Git Commit** | `c613f7557a98ec4796bb91e1cffebf3d126f24a3` |
| **Firmware ELF SHA-256** | `616db9986aa845a3744eb9c73a6a6424725c72ddd29fbdf3a6bb99c69bac725e` |
| **Window (UTC)** | `2026-12-12T14:06:00Z` -> `2026-12-12T22:06:01Z` |
| **Actual Monotonic Duration** | **`28,800.8 s`** (8h 00m 00.8s; 32 periodic checkpoints @ 15-min intervals) |
| **Total Framed Packets (64-bit seq + CRC32)** | **`25,329,640`** |
| **Total Bidirectional Physical USB Bytes** | **`9,743,046,000 B`** (**9.074 GiB**) |
| **Cumulative Bidirectional Throughput** | **`330.37 KiB/s`** (window `320.1–362.5 KiB/s`) |
| **Integrity / Sequence / CRC32 Errors** | **`0`** |
| **Host I/O Errors** | **`0`** |
| **Controlled Backpressure Burst Phases** | **`126,648`** (`0` drops / corruption) |
| **Controlled Pure Soft-Reconnects (`DCTL.SDIS`)** | **`15 / 15 PASS`** (`794.8–898.3 ms` recovery latency) |
| **Total MCU `OTG_FS` ISRs Serviced** | **`314,722,156`** (`min 2.63 µs`, `avg 9.23 µs`, `max 21.93 µs`, `10.08%` CPU) |
| **MCU Stack High-Water Mark** | **`1,320 / 8,192 B`** (constant across checkpoints 2–32; zero drift/leaks) |
| **Final Verdict** | **`PASS`** |

---

## 6. ZedBoard (`XC7Z020`) ChipIdea USB0 Silicon Qualification & Safety Audit

Harness: [`tests/hw/zedboard/`](../tests/hw/zedboard/) (`SAFETY_AUDIT.md`, `build_and_flash.sh`, `main.cpp`).  
**Result:** **`26 / 26 PASS`** on physical ZedBoard silicon over JTAG (`210248452198`) and UART1 (`820125821D10`) with **`J13` safely disconnected**.

- **Verified Live Hardware Registers**:
  - `SLCR.USB0_CLK_CTRL (0xF8000130) = 0x00101941` (`SRCSEL=4`, untouched), `APER_CLK_CTRL.USB0_CPU_1XCLKACT = 1`, `USB_RST_CTRL = 0x0`.
  - `USB0 @ 0xE0002000`: `ID=0xe441fa05`, `DCCPARAMS=0x0000018c` (`DEN=12`, `DC=1`, `HC=1`), `PORTSC1=0x8c000004` (`PTS=2` ULPI, **`PP=0`**), `USBMODE=0x0000000a` (`CM=Device | SLOM=1`).
  - TI `TUSB1210` ULPI PHY (`ULPIVIEWPORT 0x170`): `VID=0x0451`, `PID=0x1507`, `OTG_CTRL=0x07` (`IDPU=1`, **`DRVVBUS=0`**, **`DRVVBUSEXT=0`**), `0` manual ULPI writes by `chipidea_dcd`.
- **Physical Silicon Controller Verification**:
  - `chipidea_dcd`: `ENDPTLISTADDR` 2 KiB-aligned, EP1–EP7 IN/OUT open/prime/busy/stall/clear-stall, `close_endpoint` flush, and 12-endpoint `disconnect()` flush clearing `ENDPTSTAT=0x00000000` with full transfer reclamation.
  - `chipidea_hcd` (with `PORTSC1.PP=0`, VBUS OFF): `ASE=1 -> ASS=1`, `ASE=0 -> ASS=0`, and real Zynq-7020 **`IAAD -> AAI` doorbell reclamation in `428 µs`**, followed by safe park in stopped Device mode (`USBCMD.RS=0`, `PP=0`, `DRVVBUS=0`).
- **Real Cortex-A9 L1 + PL310 L2 Cache Coherency & Overhead (PMU CCNT @ 666.67 MHz, 256-iter avg)**:
  - Verified byte-for-byte against a Strongly-Ordered non-cacheable VA alias (`0x20000000 -> PA 0x00300000`):

  | Buffer Size | Coherency Verification | `cache_clean` (L1 + PL310 L2) | `cache_invalidate` (PL310 L2 + L1) |
  | ---: | :---: | ---: | ---: |
  | **64 B** | **PASS** | `267 cyc` (`400 ns`) | `141 cyc` (`211 ns`) |
  | **512 B** | **PASS** | `1,495 cyc` (`2,244 ns`) | `576 cyc` (`864 ns`) |
  | **4,096 B** | **PASS** | `7,456 cyc` (`11,195 ns`) | `4,048 cyc` (`6,078 ns`) |

- **Footprint & Allocation Audit**: Code+RO `36,348 B` (`35.5 KiB`), `.data` `84 B`, `.bss` `84,488 B`, SYS stack HWM **`496 / 32,768 B`** (`1.5%`), **0 dynamic allocation symbols**.
- **PC-Freeze Root-Cause & Safe Reconnection Checklist**: Documented in [`tests/hw/zedboard/SAFETY_AUDIT.md`](../tests/hw/zedboard/SAFETY_AUDIT.md) (`JP2` OPEN to prevent 5V VBUS back-feed, `JP3` OPEN for `4.7 µF` Device cap instead of `>120 µF` Host cap, Micro-B data cable, disposable external powered hub, confirm `USBMODE=0x0A`/`PP=0`/`DRVVBUS=0` over UART1 before plugging `J13`).

---

## 7. Canonical Iris Regression Matrix (`c613f75`) & Known Physical Limitations

### 7.1 Canonical Regression Matrix

| Layer | Result | Exact Counts / Metrics |
| :--- | :---: | :--- |
| Format & Static Hygiene (`./tools/build.sh format`) | **PASS** | `clang-format --Werror`, zero relative `#include ".."`, zero `(void)` casts |
| Host Debug (`./tools/build.sh debug`) | **PASS** | **1,145 / 1,145** tests (68 conformance, 10 examples, 8 fuzz smoke, 1 bench) |
| Host Sanitizers (`./tools/build.sh sanitizers`) | **PASS** | **1,145 / 1,145** tests under ASan + UBSan |
| Host MinSizeRel (`./tools/build.sh release`) | **PASS** | `194,297 B` Flash, `0 B` `.bss`, `0` dynamic allocs (15 archives) |
| ARM Cortex-M4F (`./tools/build.sh arm`) | **PASS** | **`104,033 B`** (`101.6 KiB`) Flash, `0 B` static RAM, `0` allocs (15 archives) |
| ARM Cortex-A9 (`./tools/build.sh arm`) | **PASS** | **`162,685 B`** (`158.9 KiB`) Flash, `0 B` static RAM, `0` allocs (15 archives) |
| Clang libFuzzer (Clang 17.0.6, 8 targets) | **PASS** | **8 / 8** targets, **400,000** runs (`-max_len=512`), `0` crashes/leaks |
| Bare-Metal ARMv7-A QEMU (`./tools/build.sh qemu-arm`) | **PASS** | **5 / 5** (`raspi2b` DWC2 Hub/MSC/Kbd/Mouse/RNDIS + `xilinx-zynq-a9` ChipIdea MSC) |
| Linux 6.6.68 USB/IP QEMU (`./tools/build.sh qemu-linux`) | **PASS** | **8 / 8** (`msc`, `acm`, `ecm`, `ncm`, `rndis`, `hid`, `composite`, `dfu`) |
| Installed-Package Consumers (`./tools/release.sh package`) | **PASS** | Standalone C++20 consumers compiled/linked against extracted `linux-x86_64`, `arm-cortex-m4`, and `arm-cortex-a9` release bundles (`0` allocs) |

### 7.2 Honest Scope & Physical Limitations

- **ZedBoard Physical USB Bus Traffic (`J13`)**: Deliberately remained disconnected per hardware safety restriction; therefore, ZedBoard physical qualification covers on-silicon controller registers, ULPI PHY/VBUS safety, `chipidea_dcd`/`chipidea_hcd` hardware state machines, and Cortex-A9 L1+PL310 L2 cache coherency, **not** physical host-to-ZedBoard USB cable enumeration or an 8-hour ZedBoard bus endurance run.
- **STM32F407 `OTG_FS` Hardware Limits**: Full-Speed only (12 Mbps), 4 bidirectional endpoints (EP0–EP3), 320-word (1.25 KiB) FIFO, Slave/FIFO mode only (no internal DMA). High-Speed 480 Mbps and USB Host/Hub physical bus testing require a High-Speed/VBUS-capable board port.
- **Non-Root `libusb` Access on Test Host**: Without a host udev rule granting user access to `1209:4952`, direct `pyusb`/`dfu-util` open returns `EACCES`; Linux kernel-driver-accessible profiles (`cdc_acm`, `msc`, `hid`, `ecm`, `rndis`, `uac`, `uvc`, `composite`) ran end-to-end as non-root, while `raw`, `ncm`, and `dfu` were verified through descriptor enumeration (`lsusb -v`) on physical STM32F407 and full end-to-end kernel/tool execution (`cdc_ncm`, `dfu-util 0.11`) in Layer 5 (`qemu-linux`).
- **Linux `cdc_ncm` Probe Note on FS STM32F407**: `ncm` enumerated cleanly with valid NCM 1.0 + ECM + Union descriptors on STM32F407, while the host `cdc_ncm` driver logged `bind() failure`; full `cdc_ncm` binding and frame exchange remains verified in `qemu-linux`.
