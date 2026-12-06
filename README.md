# iris

[![CI](https://github.com/Mrunmoy/iris/actions/workflows/ci.yml/badge.svg)](https://github.com/Mrunmoy/iris/actions/workflows/ci.yml)
![C++20](https://img.shields.io/badge/C%2B%2B-20-blue)
![Zero Heap Alloc](https://img.shields.io/badge/heap%20alloc-0%20bytes-brightgreen)
![ARM Cortex-M4F Flash](https://img.shields.io/badge/ARM%20Cortex--M4F%20Flash-99.6%20KiB-informational)
![Sanitizers](https://img.shields.io/badge/sanitizers-ASan%20%2B%20UBSan-brightgreen)
![License: MIT](https://img.shields.io/badge/license-MIT-green)

Native modern C++20 embedded USB 2.0 host, device, and OTG protocol stack designed for bare-metal microcontrollers, RTOS environments, and hardware-free Linux host simulation.

## Design Pillars

- **Zero dynamic allocation:** No heap usage anywhere in `iris` protocol libraries, verified automatically in CI for x86_64, ARM Cortex-M4F, and ARM Cortex-A9 via ELF symbol-table inspection ([`tools/check_no_alloc.py`](tools/check_no_alloc.py)).
- **Freestanding-ready C++20:** Compiles cleanly with `-fno-exceptions`, `-fno-rtti`, and `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Werror` across GCC, Clang, and `arm-none-eabi-g++`.
- **Zero hidden globals & SOLID architecture:** Caller-owned static containers and state machines (`0 B` library `.data + .bss`), dependency-injected PAL interfaces (`device_controller`, `host_controller`, `monotonic_clock`, `critical_section`, `logger`), and explicit `[[nodiscard]]` error propagation (zero silenced `(void)` casts).
- **Specification-Driven TDD, Conformance, Fuzzing & Hardware-Free Silicon/Kernel Validation:** **1,131** automated unit, end-to-end `sim_bus` Host ↔ Device integration, register-level hardware driver DMA emulation, POSIX TCP USB/IP loopback, specification conformance (`tests/conformance/`), benchmark smoke, and structure-aware fuzz tests running under Debug + ASan/UBSan; 8 Clang libFuzzer targets with parser-library coverage instrumentation; **5** bare-metal ARMv7-A QEMU silicon tests (`raspi2b` Synopsys DWC2 + `xilinx-zynq-a9` ChipIdea EHCI against QEMU USB peripherals); and **8** unprivileged Linux 6.6.68 kernel `vhci-hcd` USB/IP interop tests inside QEMU/KVM.

## Device & Host Capability Matrix

| Peripheral / Role | Iris as USB Device | Iris as USB Host | Notes |
| :--- | :---: | :---: | :--- |
| **USB Hubs** | — | **Yes** (`hub_host`) | Hub descriptor, port power/reset, status-change Interrupt IN, downstream device enumeration (verified on QEMU `raspi2b` DWC2) |
| **Keyboards, Mice & Generic HID** | **Yes** (`hid_device`, Boot + Report) | **Yes** (`hid_host`) | Boot Keyboard + LEDs, Boot Mouse, full HID Report Parser, HUT 1.7 constants (verified vs Linux `usbhid` and QEMU `usb-kbd`/`usb-mouse`) |
| **USB Flash Drives / Mass Storage** | **Yes** (`bot_device`, `uasp_device`) | **Yes** (`msc_host`) | 13-case BOT, all 6 UASP IUs + 4-pipe 8-tag engine, SCSI SBC/VPD/LBA64/UNMAP (verified vs Linux `usb-storage`/`mkfs.vfat` and QEMU `usb-storage`) |
| **USB Ethernet Adapters** | **Yes** (`ecm`, `ncm`, `eem`, `rndis`) | **Yes** (`ecm_host`, `ncm_host`, `rndis_host`) | IEEE 802.3 framing, NTB16/NTB32, RNDIS OID/PACKET_MSG, `bridge::network_interface` (verified vs Linux `cdc_ether`/`cdc_ncm`/`rndis_host` and QEMU `usb-net`) |
| **USB Serial / Virtual COM** | **Yes** (`acm_device`) | **Yes** (`acm_host`) | Line coding, DTR/RTS, break, `SERIAL_STATE` notifications (verified vs Linux `cdc_acm` `/dev/ttyACM0`) |
| **USB Audio (Mic & Speaker)** | **Yes** (`uac_device`, UAC 1.0/2.0, MIDI 1.0) | **Yes** (`uac_host`) | Full-duplex Speaker OUT + Mic IN isochronous PCM streaming, Mute/Volume/Clock controls |
| **USB Cameras (UVC)** | **Yes** (`uvc_device`, UVC 1.1/1.5) | **Yes** (`uvc_host`) | Probe/Commit negotiation, frame packetizer (FID/EOF/PTS/SCR) ↔ isochronous frame reassembler |
| **Firmware Upgrade (DFU 1.1)** | **Yes** (`dfu_device`) | — | All 11 states & 7 requests, power-loss-safe validity tracking (verified with `dfu-util 0.11` download/upload) |
| **USB Hardware Controllers** | **ChipIdea CI13xxx**, **Synopsys DWC2** | **ChipIdea EHCI**, **Synopsys DWC2** | Full `pal::device_controller` & `pal::host_controller` drivers verified against real QEMU DWC2 (`0x3F980000`) & ChipIdea EHCI (`0xE0002000`) silicon models |
| **USB Wi-Fi Dongles** | Out of scope | Out of scope | No standard USB-IF Wi-Fi class; requires vendor protocols, 802.11 MAC/supplicant, and firmware blobs |

## Performance & Footprint Snapshot

Full per-archive ARM tables, caller-owned bounds, and benchmark methodology live in **[docs/PERFORMANCE_REPORT.md](docs/PERFORMANCE_REPORT.md)**, **[docs/MEMORY_BUDGET.md](docs/MEMORY_BUDGET.md)**, and **[docs/SECURITY_REVIEW.md](docs/SECURITY_REVIEW.md)**.

| Metric | Measured Result | Notes |
| :--- | ---: | :--- |
| **ARM Cortex-M4F Flash** (`-Os`, all 15 libraries) | **102,021 B (99.6 KiB)** | Full Device + Host + ChipIdea/DWC2 + UASP + all classes |
| **ARM Cortex-A9 Flash** (`-Os`, all 15 libraries) | **159,663 B (155.9 KiB)** | Measured via `arm-none-eabi-size` |
| **Library Static RAM** (`.data + .bss`) | **0 B** *(caller-owned)* | Verified on x86_64, Cortex-M4F, Cortex-A9 |
| **Dynamic Alloc / Exceptions / RTTI** | **0 symbols** | Verified across all 15 static archives |
| **SETUP Packet Decode** (`-O3`, x86_64) | **2.88 ns/op** | ~347 M ops/s |
| **Device Descriptor Decode** (`-O3`, x86_64) | **2.98 ns/op** | ~336 M ops/s |
| **MSC BOT CBW Decode** (`-O3`, x86_64) | **12.55 ns/op** | ~79.7 M ops/s |
| **RNDIS PACKET_MSG Parse** (`-O3`, x86_64) | **13.87 ns/op** | ~72.1 M ops/s |
| **USB/IP Submit Header Decode** (`-O3`, x86_64) | **22.42 ns/op** | ~44.6 M ops/s |
| **CDC NCM NTB16 Walk** (`-O3`, x86_64) | **79.69 ns/op** | Multi-datagram bounds + overlap check |
| **HID Report Descriptor Parse** (`-O3`, x86_64) | **114.50 ns/op** | Full Main/Global/Local + Push/Pop stack |

## Architecture Overview

```mermaid
flowchart TD
    classes["Symmetric Device & Host Class Drivers (MSC BOT+UASP+SCSI, CDC ACM/ECM/NCM/EEM, RNDIS, HID+HUT, DFU 1.1, UAC 1.0/2.0+MIDI, UVC 1.1/1.5)"]
    composite["Composite / IAD Builder & Provider + USB/IP Server + Network Bridge"]
    roles["Device Stack (Ch.9 FSM + EP0 Pipe) | Host Stack (Enumerator, Hub Host, Scheduler, DD-014 Dispatch) | OTG 2.0 FSM"]
    usb["USB Core (PID/Token/SOF/PING, CRC5/CRC16, SETUP, Descriptors, Isochronous, USB 3.2 Seams)"]
    drivers["Hardware Controller Drivers (ChipIdea EHCI/CI13xxx HCD+DCD, Synopsys DWC2 HCD+DCD, xHCI Forward-Compat)"]
    pal["PAL (device_controller, host_controller, monotonic_clock, sim_bus w/ Isochronous, mocks)"]
    core["Core (error, result, byte_order, fixed_vector, ring_buffer, object_pool, event_bus, timer_scheduler)"]

    classes --> composite --> roles --> usb --> core
    roles --> pal --> core
    drivers --> pal
```

## Using Iris in Your Project

### 1. Integrating via CMake (`FetchContent` or `add_subdirectory`)

Link only the modules you need — Iris compiles with `-ffunction-sections -fdata-sections -fno-exceptions -fno-rtti` and zero heap allocation:

```cmake
include(FetchContent)
set(IRIS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(IRIS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(IRIS_BUILD_USBLAB OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
    iris
    GIT_REPOSITORY https://github.com/Mrunmoy/iris.git
    GIT_TAG v0.1.1
)
FetchContent_MakeAvailable(iris)

add_executable(my_firmware main.cpp)
target_link_libraries(my_firmware PRIVATE
    iris::host      # or iris::device / iris::otg
    iris::dwc2      # or iris::chipidea (or your custom PAL controller)
    iris::msc       # link only the USB classes you use
)
```

Or use a **prebuilt release tarball** from [GitHub Releases](https://github.com/Mrunmoy/iris/releases) (`arm-cortex-m4`, `arm-cortex-a9`, or `linux-x86_64`), adding `-I<bundle>/include` and linking `<bundle>/lib/libiris_*.a`.

| CMake Target | Role / Contents |
| :--- | :--- |
| `iris::core`, `iris::usb`, `iris::pal` | Foundation (`error`, `result`, `ring_buffer`), USB 2.0 codecs/CRC, PAL interfaces (`device_controller`, `host_controller`, `monotonic_clock`) |
| `iris::device`, `iris::host`, `iris::otg` | Chapter 9 `device_stack`, `host_stack` + `hub_host`, OTG 2.0 A/B FSM |
| `iris::dwc2`, `iris::chipidea`, `iris::xhci` | Synopsys DWC2 HCD/DCD, ChipIdea EHCI/CI13xxx HCD/DCD, xHCI forward-compat seams |
| `iris::msc`, `iris::cdc`, `iris::rndis`, `iris::hid`, `iris::dfu`, `iris::uac`, `iris::uvc` | Symmetric USB class drivers (device and host where applicable) |
| `iris::composite`, `iris::bridge`, `iris::usbip` | Composite IAD builder/provider, Charon-compatible `network_interface`, USB/IP server |

### 2. Example: USB Host (Synopsys DWC2 + Hub + USB Flash Drive)

Provide a board MMIO adapter (`dwc2_mmio`) and 1 µs clock (`monotonic_clock`), allocate caller-owned DMA channels statically, register class drivers, and drive `hcd.handle_irq()` + `host.poll()` from a single execution context (no hidden globals, zero heap):

```cpp
#include "iris/class/msc/msc_host.hpp"
#include "iris/drivers/dwc2/dwc2_hcd.hpp"
#include "iris/host/host_stack.hpp"
#include "iris/host/hub_host.hpp"
#include "iris/pal/monotonic_clock.hpp"

#include <array>

struct board_clock final : iris::pal::monotonic_clock {
    [[nodiscard]] iris::core::timestamp_us now_us() const noexcept override { return read_hw_timer_us(); }
};

struct board_dwc2_mmio final : iris::drivers::dwc2::dwc2_mmio {
    [[nodiscard]] uint32_t read32(uint32_t off) noexcept override {
        return *reinterpret_cast<volatile uint32_t*>(k_dwc2_base + off);
    }
    void write32(uint32_t off, uint32_t val) noexcept override {
        *reinterpret_cast<volatile uint32_t*>(k_dwc2_base + off) = val;
    }
    [[nodiscard]] uint32_t to_dma(const void* ptr) noexcept override {
        return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(ptr));
    }
    void delay_us(uint32_t us) noexcept override { busy_wait_us(us); }
};

// Caller-owned DMA channel storage (place in coherent/non-cacheable RAM).
alignas(64) std::array<iris::drivers::dwc2::dwc2_channel,
                       iris::drivers::dwc2::dwc2_hcd::k_max_channels> g_channels{};
alignas(64) std::array<uint8_t, 512U> g_sector{};

void run_usb_host() noexcept {
    board_clock clock;
    board_dwc2_mmio mmio;
    iris::drivers::dwc2::dwc2_hcd hcd(mmio, g_channels, iris::usb::speed::high);
    iris::host::host_stack<4U> host(hcd, clock);

    iris::host::hub_host hub(host);
    iris::msc::msc_host msc(host);
    if (host.register_class_driver(0x09U, 0xFFU, 0xFFU, hub) != iris::core::error::ok ||
        host.register_class_driver(0x08U, 0x06U, 0x50U, msc) != iris::core::error::ok ||
        host.start() != iris::core::error::ok) {
        return;
    }

    for (;;) {
        hcd.handle_irq();
        if (host.poll() != iris::core::error::ok) {
            break;
        }
        if (msc.state() == iris::msc::msc_host_state::ready) {
            // Read LBA 0 (1 block = 512 B) asynchronously; completion fires via msc_host_listener.
            if (msc.read_blocks(0U, 1U, g_sector) == iris::core::error::ok) {
                break;
            }
        }
    }
}
```

Full working bare-metal host harnesses live in [`tests/qemu/raspi2b_dwc2/main.cpp`](tests/qemu/raspi2b_dwc2/main.cpp) (DWC2 + Hub + MSC/HID/RNDIS) and [`tests/qemu/zynq_chipidea/main.cpp`](tests/qemu/zynq_chipidea/main.cpp) (ChipIdea EHCI + MSC).

### 3. Example: USB Device (DWC2 DCD + Chapter 9 Stack + Class Handler)

Wire a `pal::device_controller` (such as `dwc2_dcd` or `chipidea_dcd`), a `descriptor_provider` (or `iris::composite::descriptor_provider`), and one or more `control_handler` class drivers (`bot_device`, `acm_device`, `ecm_device`, `ncm_device`, `rndis_device`, `hid_device`, `dfu_device`, `uac_device`, `uvc_device`):

```cpp
#include "iris/class/cdc/acm.hpp"
#include "iris/device/device_stack.hpp"
#include "iris/drivers/dwc2/dwc2_dcd.hpp"

void run_usb_device(iris::drivers::dwc2::dwc2_mmio& mmio,
                    const iris::device::descriptor_provider& descriptors) noexcept {
    iris::drivers::dwc2::dwc2_dcd dcd(mmio, iris::usb::speed::high);
    iris::device::device_stack<4U, 4U, 512U> stack(dcd, descriptors);
    iris::cdc::acm_device acm;

    if (stack.register_interface_handler(0U, acm) != iris::core::error::ok ||
        stack.register_interface_handler(1U, acm) != iris::core::error::ok ||
        stack.start() != iris::core::error::ok) {
        return;
    }

    for (;;) {
        dcd.handle_irq();
        if (stack.poll() != iris::core::error::ok) {
            break;
        }
    }
}
```

Complete runnable implementations of **8 USB device profiles** (`msc`, `acm`, `ecm`, `ncm`, `rndis`, `hid`, `composite` IAD, and `dfu`) live in [`usblab/usblab_server.cpp`](usblab/usblab_server.cpp).

### 4. Porting to a New MCU or Custom USB Controller

- **Using DWC2 (STM32F4/F7/H7, Raspberry Pi, ESP32-S2/S3) or ChipIdea (NXP i.MX RT, Zynq-7000):** Initialize your board's USB clocks, PHY, and VBUS first, then implement `iris::drivers::dwc2::dwc2_mmio` or `iris::drivers::chipidea::mmio_bus` (MMIO read/write, DMA address translation, cache clean/invalidate).
- **Using another silicon controller:** Implement `iris::pal::device_controller` and/or `iris::pal::host_controller` — the entire upper stack and all class drivers work unchanged.
- **Threading contract:** All `stack.poll()`, controller `handle_irq()`, and class driver calls must run from a single serialized context (bare-metal superloop or a dedicated USB RTOS task woken from the hardware ISR).

## Quick Start

Enter the reproducible Nix dev shell (provides `gcc`, `clang`, `cmake`, `ninja`, `clang-format`, `python3`, `arm-none-eabi-g++` in `.#arm`):

```bash
nix develop
```

### Convenience Scripts (`tools/build.sh` & `tools/release.sh`)

Run builds, tests, ARM cross-compilation, QEMU validation, and releases with one command:

```bash
# Full local verification (host-debug + host-sanitizers + MinSizeRel no-alloc + ARM Cortex-M4/A9)
./tools/build.sh

# Individual targets
./tools/build.sh debug          # Configure, build, and run all 1,131 host-debug tests
./tools/build.sh sanitizers     # Run all 1,131 tests under ASan + UBSan
./tools/build.sh release        # MinSizeRel (-DIRIS_BUILD_TESTS=OFF) + iris_verify_no_alloc + footprint
./tools/build.sh arm            # Cross-compile ARM Cortex-M4F & Cortex-A9 + no-alloc + footprint
./tools/build.sh fuzz           # Build all 8 Clang libFuzzer targets
./tools/build.sh format         # Verify clang-format and static hygiene checks
./tools/build.sh format-fix     # Format all C++ sources in place
./tools/build.sh qemu-arm       # Run 5 bare-metal QEMU ARM silicon tests (DWC2 + ChipIdea)
./tools/build.sh qemu-linux     # Run 8 unprivileged Linux 6.6.68 USB/IP tests in QEMU/KVM
./tools/build.sh clean          # Remove build/ and dist/
```

### Releases & Packaging

Every merged PR into `main` automatically runs [`.github/workflows/release.yml`](.github/workflows/release.yml), increments the SemVer patch tag (`v0.1.0` → `v0.1.1`, …), verifies zero dynamic allocation, and publishes a GitHub Release with prebuilt archives (`linux-x86_64`, `arm-cortex-m4`, `arm-cortex-a9`, `arm-baremetal-images`, and `SHA256SUMS.txt`). You can also trigger releases manually from **Actions → Release → Run workflow** or via `./tools/release.sh`:

```bash
./tools/release.sh trigger                       # Trigger GitHub Release (auto-bump patch) & watch
./tools/release.sh trigger v0.2.0                # Publish an explicit SemVer tag on GitHub
./tools/release.sh trigger v0.2.0-rc.1 --prerelease
./tools/release.sh package                       # Build all 4 release tarballs + SHA256SUMS.txt locally into dist/
./tools/release.sh next-version                  # Preview the next auto-bumped version tag
./tools/release.sh list                          # List published GitHub Releases
```

### Direct CMake / CTest Commands

Build and run all **1,131** tests (Debug and ASan + UBSan):

```bash
cmake --preset host-debug && cmake --build --preset host-debug && ctest --preset host-debug --output-on-failure
cmake --preset host-sanitizers && cmake --build --preset host-sanitizers && ctest --preset host-sanitizers --output-on-failure
```

Run only the end-to-end specification conformance suite or fuzz smoke tests:

```bash
ctest --preset host-sanitizers -L conformance --output-on-failure
ctest --preset host-sanitizers -L fuzz --output-on-failure
```

Verify zero dynamic allocation and report static footprint on host and ARM Cortex-M4F / Cortex-A9:

```bash
cmake -S . -B build/no-tests -G Ninja -DCMAKE_BUILD_TYPE=MinSizeRel -DIRIS_BUILD_TESTS=OFF
cmake --build build/no-tests --target iris_verify_no_alloc iris_report_footprint

nix develop .#arm --command bash -c '
  for p in arm-cortex-m4 arm-cortex-a9; do
    cmake --preset "$p" && cmake --build --preset "$p" --target iris_verify_no_alloc iris_report_footprint
  done'
```

Build and run coverage-guided Clang libFuzzer campaigns (all 8 untrusted wire parsers instrumented with `-fsanitize=fuzzer-no-link,address,undefined`):

```bash
cmake -S . -B build/clang-fuzz -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=Debug -DIRIS_ENABLE_LIBFUZZER=ON
cmake --build build/clang-fuzz --target fuzz_setup_packet fuzz_descriptors fuzz_bot_cbw fuzz_ncm_ntb fuzz_rndis fuzz_hid_report fuzz_uac_uvc fuzz_usbip
./build/clang-fuzz/fuzz/fuzz_bot_cbw -runs=50000 -max_len=512
```

## How Iris Is Tested

Iris is verified across **six independent layers** — from unit tests and Clang libFuzzer to bare-metal ARM silicon emulation and a real Linux 6.6.68 kernel — without requiring physical USB cables, `sudo`, or host kernel changes:

| Verification Layer | What Runs & What It Proves | Result | Command |
| :--- | :--- | :---: | :--- |
| **1. Unit & `sim_bus` Integration** | All 15 libraries under GCC/Clang Debug and **ASan + UBSan**, including Host ↔ Device end-to-end tests (MSC, CDC, RNDIS, HID, UAC duplex PCM, UVC camera streaming) and register-level DMA emulation for DWC2 & ChipIdea | **1,131 / 1,131** | `./tools/build.sh debug` & `sanitizers` |
| **2. Specification Conformance** | Requirement-mapped conformance tests (`tests/conformance/`) covering USB 2.0 Ch. 5/8/9/10/11, OTG 2.0 timers, BOT 13-case matrix, UASP 6 IUs, CDC, RNDIS, HID, DFU 11-state FSM, UAC, UVC, Composite IAD, USB/IP | **68 / 68** | `ctest --preset host-sanitizers -L conformance` |
| **3. Coverage-Guided Fuzzing** | 8 Clang libFuzzer targets (`-fsanitize=fuzzer-no-link,address,undefined`) hammering every untrusted wire parser (SETUP, descriptors, BOT CBW, NCM NTB, RNDIS, HID Report Descriptor, UAC/UVC, USB/IP) | **8 / 8** (65k+ runs) | `./tools/build.sh fuzz` |
| **4. Bare-Metal ARM Silicon (`qemu-system-arm`)** | Real freestanding ARMv7-A binaries linking `dwc2_hcd` and `chipidea_hcd`, driving QEMU's Synopsys DWC2 (`raspi2b` @ `0x3F980000`) & ChipIdea EHCI (`xilinx-zynq-a9` @ `0xE0002000`) MMIO + DMA against QEMU's independent `usb-hub`, `usb-storage`, `usb-kbd`, `usb-mouse`, and `usb-net` peripherals (including verifying `WRITE(10)` bytes in host `disk.img`) | **5 / 5** | `./tools/build.sh qemu-arm` |
| **5. Real Linux 6.6.68 Kernel Interop (QEMU/KVM)** | Disposable unprivileged Linux 6.6.68 VM attaching [`iris_usblab_server`](usblab/usblab_server.cpp) over TCP USB/IP (`vhci-hcd`): `msc` (`usb-storage` + `mkfs.vfat`/mount/cache-drop/readback), `acm` (`cdc_acm` `/dev/ttyACM0`), `ecm` (`cdc_ether`), `ncm` (`cdc_ncm`), `rndis` (`rndis_host`), `hid` (`usbhid`), `composite` (simultaneous `cdc_acm` + `usbhid` via IAD), and `dfu` (`dfu-util 0.11` download + upload MD5 match); also verified under ASan + UBSan | **8 / 8** | `./tools/build.sh qemu-linux` |
| **6. Static Embedded Gates (CI)** | ELF symbol inspection (`tools/check_no_alloc.py`), static RAM/Flash footprint (`tools/report_footprint.py`), `clang-format --Werror`, zero relative `#include ".."`, zero `(void)` casts across x86_64, ARM Cortex-M4F, and ARM Cortex-A9 on every PR | **0 alloc / 0 B RAM** | `./tools/build.sh release` & `arm` |

### What Requires Physical Hardware

QEMU and Linux `vhci-hcd` prove protocol framing, Chapter 9 state machines, class drivers, MMIO/DMA controller logic, and real Linux kernel interoperability end-to-end. Electrical PHY behavior (D+/D− pull-ups, VBUS power, signal integrity), crystal clock jitter, real ARM D-cache coherency, and board-specific silicon errata are only exercised on physical silicon — for which the release bundles include a bootable bare-metal `kernel7.img` (for Raspberry Pi 2B DWC2) and `iris_usblab_server` (attachable over LAN from any Linux board running `vhci-hcd`).

Detailed test architecture and requirement mappings live in [`docs/TEST_STRATEGY.md`](docs/TEST_STRATEGY.md), [`docs/COMPLIANCE_REPORT.md`](docs/COMPLIANCE_REPORT.md), and [`docs/SECURITY_REVIEW.md`](docs/SECURITY_REVIEW.md).

## Authoritative Specification Corpus

Raw specification PDFs are kept locally in `references/` (gitignored to respect copyright and redistribution terms) and indexed in [`docs/SPEC_MANIFEST.md`](docs/SPEC_MANIFEST.md) (**73 verified packages, 335 local files**) and [`docs/SPEC_TRACEABILITY.md`](docs/SPEC_TRACEABILITY.md):

- **Core USB 2.0 & ECNs:** USB 2.0 Specification, IAD ECN, LPM ECN, Unicode ECN, TEST_MODE ECN, OTG & Embedded Host 2.0 v1.1a, USB CRC Implementation Notes.
- **Host & Device Controllers:** Intel EHCI 1.0, Intel xHCI 1.2b (forward-compat seams); Xilinx UG585, ST RM0090/RM0433, and upstream Linux `chipidea`/`dwc2` references per [DD-016](docs/DESIGN_DECISIONS.md).
- **Mass Storage:** USB MSC Overview 1.4, Bulk-Only Transport (BOT) 1.0, MSC Bootability 1.0, UASP 1.0, T10 SCSI Opcodes & ASC/ASCQ (UASP IUs and SBC/VPD/LBA64/UNMAP extras cross-checked against upstream Linux `uas.h`/`scsi_proto.h`/`f_tcm.c`/`target_core_spc.c`/`target_core_sbc.c` per [DD-016](docs/DESIGN_DECISIONS.md)).
- **Networking & Serial:** USB CDC 1.20 (Core, PSTN/ACM, ECM), CDC NCM 1.0 + Errata & 1.1, CDC EEM 1.0, Microsoft MS-RNDIS.
- **Human Interface & Firmware:** USB HID 1.11, HID Usage Tables (HUT) 1.7, USB DFU 1.1.
- **Audio & Video:** USB Audio Class 1.0 & 2.0 (+ Audio Formats 1.0/2.0), USB-MIDI 1.0, USB Video Class 1.1 & 1.5 (+ Uncompressed & MJPEG payloads).
- **Tunneling & Future Seams:** Linux Kernel USB/IP Protocol, USB 3.2 Rev 1.1 (BOS/SuperSpeed companion seams).

## Documentation

- [Compliance Report](docs/COMPLIANCE_REPORT.md) & [Specification Traceability Matrix](docs/SPEC_TRACEABILITY.md)
- [Specification Manifest](docs/SPEC_MANIFEST.md)
- [Performance Report & ARM Footprint](docs/PERFORMANCE_REPORT.md) & [Static Memory Budget](docs/MEMORY_BUDGET.md)
- [Security Review & Fuzzing Coverage](docs/SECURITY_REVIEW.md)
- [Known Limitations & Specification Provenance](docs/KNOWN_LIMITATIONS.md)
- [Architecture](docs/ARCHITECTURE.md), [Design Decisions](docs/DESIGN_DECISIONS.md), & [Coding Standard](docs/CODING_STANDARD.md)
- [Implementation Plan](docs/IMPLEMENTATION_PLAN.md), [Progress](docs/PROGRESS.md), & [Test Strategy](docs/TEST_STRATEGY.md)
- [Contributing Guide](CONTRIBUTING.md)

## License

MIT License — Copyright (c) 2026 Mrunmoy. See [LICENSE](LICENSE).
