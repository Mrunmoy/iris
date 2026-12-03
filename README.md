# iris

[![CI](https://github.com/Mrunmoy/iris/actions/workflows/ci.yml/badge.svg)](https://github.com/Mrunmoy/iris/actions/workflows/ci.yml)
![C++20](https://img.shields.io/badge/C%2B%2B-20-blue)
![Zero Heap Alloc](https://img.shields.io/badge/heap%20alloc-0%20bytes-brightgreen)
![ARM Cortex-M4F Flash](https://img.shields.io/badge/ARM%20Cortex--M4F%20Flash-59.7%20KiB-informational)
![Sanitizers](https://img.shields.io/badge/sanitizers-ASan%20%2B%20UBSan-brightgreen)
![License: MIT](https://img.shields.io/badge/license-MIT-green)

Native modern C++20 embedded USB 2.0 host, device, and OTG protocol stack designed for bare-metal microcontrollers, RTOS environments, and hardware-free Linux host simulation.

## Design Pillars

- **Zero dynamic allocation:** No heap usage anywhere in `iris` protocol libraries, verified automatically in CI for x86_64, ARM Cortex-M4F, and ARM Cortex-A9 via ELF symbol-table inspection ([`tools/check_no_alloc.py`](tools/check_no_alloc.py)).
- **Freestanding-ready C++20:** Compiles cleanly with `-fno-exceptions`, `-fno-rtti`, and `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Werror` across GCC, Clang, and `arm-none-eabi-g++`.
- **Zero hidden globals & SOLID architecture:** Caller-owned static containers and state machines (`0 B` library `.data + .bss`), dependency-injected PAL interfaces (`device_controller`, `host_controller`, `monotonic_clock`, `critical_section`, `logger`), and explicit `[[nodiscard]]` error propagation (zero silenced `(void)` casts).
- **Specification-Driven TDD, Conformance & Fuzzing:** **1,002** automated unit, end-to-end `sim_bus` integration, POSIX TCP USB/IP loopback, specification conformance (`tests/conformance/`), benchmark smoke, and structure-aware fuzz tests running under Debug + ASan/UBSan, plus 8 Clang libFuzzer targets with parser-library coverage instrumentation.

## Performance & Footprint Snapshot

Full per-archive ARM tables, caller-owned bounds, and benchmark methodology live in **[docs/PERFORMANCE_REPORT.md](docs/PERFORMANCE_REPORT.md)**, **[docs/MEMORY_BUDGET.md](docs/MEMORY_BUDGET.md)**, and **[docs/SECURITY_REVIEW.md](docs/SECURITY_REVIEW.md)**.

| Metric | Measured Result | Notes |
| :--- | ---: | :--- |
| **ARM Cortex-M4F Flash** (`-Os`, 15 libraries) | **61,156 B (59.7 KiB)** | Measured via `arm-none-eabi-size` |
| **ARM Cortex-A9 Flash** (`-Os`, 15 libraries) | **97,384 B (95.1 KiB)** | Measured via `arm-none-eabi-size` |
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
    classes["Class Drivers (MSC BOT+SCSI, CDC ACM/ECM/NCM/EEM, RNDIS, HID+HUT, DFU 1.1, UAC 1.0/2.0+MIDI, UVC 1.1/1.5)"]
    composite["Composite / IAD Builder & Provider + USB/IP Server + Network Bridge"]
    roles["Device Stack (Ch.9 FSM + EP0 Pipe) | Host Stack (Enumerator, Hub, Scheduler) | OTG 2.0 FSM"]
    usb["USB Core (PID/Token/SOF/PING, CRC5/CRC16, SETUP, Descriptors, Isochronous, USB 3.2 Seams)"]
    drivers["Controller Seams (ChipIdea/EHCI, Synopsys DWC2, xHCI Forward-Compat)"]
    pal["PAL (device_controller, host_controller, monotonic_clock, sim_bus, mocks)"]
    core["Core (error, result, byte_order, fixed_vector, ring_buffer, object_pool, event_bus, timer_scheduler)"]

    classes --> composite --> roles --> usb --> core
    roles --> pal --> core
    drivers --> pal
```

## Quick Start

Enter the reproducible Nix dev shell (provides `gcc`, `clang`, `cmake`, `ninja`, `clang-format`, `python3`, `arm-none-eabi-g++` in `.#arm`):

```bash
nix develop
```

Build and run all **1,002** tests (Debug and ASan + UBSan):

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
./build/clang-fuzz/fuzz/fuzz_ncm_ntb -runs=50000 -max_len=512
```

## Authoritative Specification Corpus

Raw specification PDFs are kept locally in `references/` (gitignored to respect copyright and redistribution terms) and indexed in [`docs/SPEC_MANIFEST.md`](docs/SPEC_MANIFEST.md) (**73 verified packages, 335 local files**) and [`docs/SPEC_TRACEABILITY.md`](docs/SPEC_TRACEABILITY.md):

- **Core USB 2.0 & ECNs:** USB 2.0 Specification, IAD ECN, LPM ECN, Unicode ECN, TEST_MODE ECN, OTG & Embedded Host 2.0 v1.1a, USB CRC Implementation Notes.
- **Host Controllers:** Intel EHCI 1.0, Intel xHCI 1.2b (forward-compat seams).
- **Mass Storage:** USB MSC Overview 1.4, Bulk-Only Transport (BOT) 1.0, MSC Bootability 1.0, UASP 1.0 (Pipe Usage; IU codecs gated on INCITS 471), T10 SCSI Opcodes & ASC/ASCQ.
- **Networking & Serial:** USB CDC 1.20 (Core, PSTN/ACM, ECM), CDC NCM 1.0 + Errata & 1.1, CDC EEM 1.0, Microsoft MS-RNDIS.
- **Human Interface & Firmware:** USB HID 1.11, HID Usage Tables (HUT) 1.7, USB DFU 1.1.
- **Audio & Video:** USB Audio Class 1.0 & 2.0 (+ Audio Formats 1.0/2.0), USB-MIDI 1.0, USB Video Class 1.1 & 1.5 (+ Uncompressed & MJPEG payloads).
- **Tunneling & Future Seams:** Linux Kernel USB/IP Protocol, USB 3.2 Rev 1.1 (BOS/SuperSpeed companion seams).

## Documentation

- [Compliance Report](docs/COMPLIANCE_REPORT.md) & [Specification Traceability Matrix](docs/SPEC_TRACEABILITY.md)
- [Specification Manifest](docs/SPEC_MANIFEST.md)
- [Performance Report & ARM Footprint](docs/PERFORMANCE_REPORT.md) & [Static Memory Budget](docs/MEMORY_BUDGET.md)
- [Security Review & Fuzzing Coverage](docs/SECURITY_REVIEW.md)
- [Known Limitations & Normative Blockers](docs/KNOWN_LIMITATIONS.md)
- [Architecture](docs/ARCHITECTURE.md), [Design Decisions](docs/DESIGN_DECISIONS.md), & [Coding Standard](docs/CODING_STANDARD.md)
- [Implementation Plan](docs/IMPLEMENTATION_PLAN.md), [Progress](docs/PROGRESS.md), & [Test Strategy](docs/TEST_STRATEGY.md)

## License

MIT License — Copyright (c) 2026 Mrunmoy. See [LICENSE](LICENSE).
