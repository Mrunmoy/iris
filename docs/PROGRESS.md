# Iris Implementation Progress

Tracking milestone completion against [`docs/IMPLEMENTATION_PLAN.md`](IMPLEMENTATION_PLAN.md).

## Milestone Status

| Milestone | Scope | Status | Key Verification |
|---|---|---|---|
| **M0** | Authoritative Specification Acquisition & Audit | **Complete** | 73 verified packages (335 local files) in `references/manifest.json` & `docs/SPEC_MANIFEST.md`; 3 third-party mirror downloads removed |
| **M1** | Core Infrastructure, USB Vocabulary/CRC, PAL & Mocks | **Complete** | CMake/Nix/CI, `tools/check_no_alloc.py`, `tools/report_footprint.py`, `iris::core`, `iris::usb` (`types`, `crc`, `setup_packet`), frozen `iris::pal` + deterministic mocks |
| **M2** | Chapter 9 Device Framework & `sim_bus` | **Complete** | Bounded descriptor walker, `validate_endpoint`, `device_state`, `control_pipe`, `ch9_handler`, `device_stack`, `pal::sim::sim_bus` |
| **M3** | Host Stack, Hub, Bandwidth Scheduler, OTG 2.0 & Driver Seams | **Complete** | `host_stack` with 2 ms `SET_ADDRESS` recovery & addr-0 serialization, 90%/80% scheduler, Hub codecs/request builders/status-change tracker, OTG 2.0 A/B FSM with normative SRP/HNP timers, ChipIdea/EHCI & DWC2 seams, DD-011/DD-012 |
| **M4** | Mass Storage Class (BOT 13-Case + SCSI + UASP) | **Complete** | Side-effect-free `plan()` resolving all 13 BOT cases, multi-block streaming, invalid-CBW reset + both-halt-clear recovery, `MODE SENSE(10)`, short `REQUEST SENSE`, UASP Pipe Usage `0x24` |
| **M5** | CDC (Core/ACM/ECM/NCM/EEM), RNDIS & Network Bridge | **Complete** | Variable-length Union descriptor, ACM/ECM/NCM (NTB16+NTB32, chained NDP, `0x83..0x8A`, `NCM1` CRC), EEM (concatenated + ZLE + CRC/sentinel), RNDIS 3-state FSM + 20 OIDs + `RESPONSE_AVAILABLE`, `bridge::network_interface` |
| **M6** | HID 1.11 + HUT 1.7 & DFU 1.1 | **Complete** | Boot keyboard/mouse (unsigned Logical Max `255`), Report Parser (32-bit Size/Count, Local items, bounded Push/Pop stack), HUT 1.7 usage constants, DFU 11-state FSM (`bitWillDetach`, `dfuDNBUSY`, `dfuMANIFEST`, firmware-validity safety) |
| **M7** | Isochronous, UAC 1.0/2.0, USB-MIDI 1.0 & UVC 1.1/1.5 | **Complete** | USB packet layer (`USB-PKT-001/002/005`), HS Isoc PID sequencing, UAC1/UAC2 descriptors & controls + explicit feedback, MIDI 1.0 CIN/padding, UVC 1.1 (34 B) & 1.5 (48 B) Probe/Commit + VS Input Header + payload framing |
| **M8** | Composite / IAD, USB/IP & UsbLab | **Complete** | Atomic IAD `configuration_builder`, 16-string `descriptor_provider`, USB/IP session + pending-URB unlink server, UsbLab POSIX loopback TCP integration test wired to real `device_stack` |
| **M9** | Conformance, Fuzzing, Benchmarks, ARM Verification & Hardening | **Complete** | **1,002/1,002** tests passing (63 spec conformance tests, 8 fuzz harnesses with 17,668 mutated smoke inputs + Clang 17 libFuzzer coverage instrumentation, 7 Release benchmarks), USB 3.2/xHCI seams, **59.7 KiB** ARM Cortex-M4F Flash / **0 B** static RAM / **0** heap symbols |

## Final Quality Gate Snapshot

- **Unit + Integration + Conformance + Fuzz + Bench (`host-debug`):** `1,002 / 1,002` passed (0 failed, 0 skipped)
- **Sanitizers (`host-sanitizers`, ASan + UBSan):** `1,002 / 1,002` passed (0 failed, 0 skipped)
- **Clang 17 libFuzzer (`-DIRIS_ENABLE_LIBFUZZER=ON`):** All 8 instrumented parser harnesses build with `-Werror` and pass 40,000+ coverage-guided runs
- **Zero Allocation / Exceptions / RTTI:** Verified across all 15 static libraries on x86_64, ARM Cortex-M4F, and ARM Cortex-A9
- **Static Checks:** `clang-format --dry-run --Werror` clean, 0 relative `#include ".."`, 0 silenced `(void)` casts
