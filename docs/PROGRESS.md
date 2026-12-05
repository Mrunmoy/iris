# Iris Implementation Progress

Tracking milestone completion against [`docs/IMPLEMENTATION_PLAN.md`](IMPLEMENTATION_PLAN.md) and [`docs/DESIGN_DECISIONS.md`](DESIGN_DECISIONS.md).

## Milestone Status

| Milestone | Scope | Status | Key Verification |
|---|---|---|---|
| **M0** | Authoritative Specification Acquisition & Audit | **Complete** | 73 verified packages (335 local files) in `references/manifest.json` & `docs/SPEC_MANIFEST.md`; 3 third-party mirror downloads removed |
| **M1** | Core Infrastructure, USB Vocabulary/CRC, PAL & Mocks | **Complete** | CMake/Nix/CI, `tools/check_no_alloc.py`, `tools/report_footprint.py`, `iris::core`, `iris::usb` (`types`, `crc`, `setup_packet`), frozen `iris::pal` + deterministic mocks |
| **M2** | Chapter 9 Device Framework & `sim_bus` | **Complete** | Bounded descriptor walker, `validate_endpoint`, `device_state`, `control_pipe`, `ch9_handler`, `device_stack`, `pal::sim::sim_bus` (including DD-015 isochronous FS & HS high-bandwidth) |
| **M3** | Host Stack, Hub, Bandwidth Scheduler, OTG 2.0 & Hardware Drivers | **Complete** | `host_stack` with DD-014 class-transfer dispatch & hub attachment, 90%/80% scheduler, full `hub_host` downstream enumeration, OTG 2.0 A/B FSM, full `chipidea_hcd`/`chipidea_dcd` and `dwc2_hcd`/`dwc2_dcd` drivers verified with register-level DMA emulation |
| **M4** | Mass Storage Class (BOT 13-Case, Full UASP, SCSI SBC Extras & `msc_host`) | **Complete** | Side-effect-free 13-case BOT matrix, all 6 UASP IUs + 4-pipe 8-tag `uasp_device` engine, SCSI VPD `0x00`/`0x80`/`0x83`, Caching Mode Page `0x08`, `READ CAPACITY(16)`/`READ(16)`/`WRITE(16)`, `UNMAP`, and `msc_host` ↔ `bot_device` `sim_bus` integration |
| **M5** | CDC (Core/ACM/ECM/NCM/EEM), RNDIS & Network Bridge (Device + Host) | **Complete** | Variable-length Union descriptor, ACM/ECM/NCM/EEM device drivers, RNDIS 3-state FSM + 20 OIDs, `bridge::network_interface`, plus `acm_host`, `ecm_host`, `ncm_host`, and `rndis_host` verified end-to-end over `sim_bus` |
| **M6** | HID 1.11 + HUT 1.7 (Device + Host) & DFU 1.1 | **Complete** | Boot keyboard/mouse, Report Parser, HUT 1.7 usage constants, DFU 11-state FSM, plus `hid_host` verified end-to-end over `sim_bus` for keyboards + LEDs, mice, and generic HID |
| **M7** | Isochronous, UAC 1.0/2.0, USB-MIDI 1.0 & UVC 1.1/1.5 (Device + Host Streaming) | **Complete** | USB packet layer, HS Isoc PID sequencing, UAC1/UAC2 & UVC 1.1/1.5 controls/descriptors, plus full `uac_device` ↔ `uac_host` duplex PCM audio streaming and `uvc_device` ↔ `uvc_host` camera video streaming over `sim_bus` |
| **M8** | Composite / IAD, USB/IP & UsbLab | **Complete** | Atomic IAD `configuration_builder`, 16-string `descriptor_provider`, USB/IP session + pending-URB unlink server, UsbLab POSIX loopback TCP integration test wired to real `device_stack` |
| **M9** | Conformance, Fuzzing, Benchmarks, ARM & Real-World QEMU Verification | **Complete** | **1,131/1,131** tests passing (68 spec conformance tests, 8 fuzz harnesses + Clang 17 libFuzzer, 7 Release benchmarks), **5/5** bare-metal ARM QEMU silicon tests (`raspi2b` DWC2 + `xilinx-zynq-a9` ChipIdea EHCI), **8/8** real Linux 6.6.68 kernel `vhci-hcd` USB/IP interop tests (`msc`/`mkfs.vfat`, `acm`, `ecm`, `ncm`, `rndis`, `hid`, `composite`, `dfu`/`dfu-util`), **99.6 KiB** ARM Cortex-M4F Flash / **0 B** static RAM / **0** heap symbols |

## Final Quality Gate Snapshot

- **Unit + Integration + Conformance + Fuzz + Bench (`host-debug`):** `1,131 / 1,131` passed (0 failed, 0 skipped)
- **Sanitizers (`host-sanitizers`, ASan + UBSan):** `1,131 / 1,131` passed (0 failed, 0 skipped)
- **Bare-Metal QEMU ARM Silicon (`tools/run_qemu_arm_hw_tests.sh`):** `5 / 5` passed (`raspi2b` DWC2 with `usb-hub` + `usb-storage`/`usb-kbd`/`usb-mouse`/`usb-net`; `xilinx-zynq-a9` ChipIdea EHCI with `usb-storage`)
- **Real Linux 6.6.68 Kernel USB/IP (`tools/run_linux_usbip_qemu.sh`):** `8 / 8` passed (`msc` VFAT mount/drop-caches/readback, `acm` `/dev/ttyACM0`, `ecm`, `ncm`, `rndis`, `hid`, `composite` IAD ACM+HID, `dfu` `dfu-util 0.11` download+upload MD5 match; also verified under ASan + UBSan)
- **Clang 17 libFuzzer (`-DIRIS_ENABLE_LIBFUZZER=ON`):** All 8 instrumented parser harnesses build with `-Werror` and pass 65,000+ coverage-guided runs
- **Zero Allocation / Exceptions / RTTI:** Verified across all 15 static libraries on x86_64, ARM Cortex-M4F (**99.6 KiB** Flash, **0 B** RAM), and ARM Cortex-A9 (**155.9 KiB** Flash, **0 B** RAM)
- **Static Checks:** `clang-format --dry-run --Werror` clean, 0 relative `#include ".."`, 0 silenced `(void)` casts
