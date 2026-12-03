# Iris Known Limitations & Normative Blockers

Tracked honestly across all milestones and mapped to `docs/SPEC_MANIFEST.md` and `docs/SPEC_TRACEABILITY.md`.

## 1. Normative Specification Blockers (Membership / Paywall Gated)

- **T10 / INCITS 471 (USB Attached SCSI — UAS Information Units):** The USB-IF `USB-MSC-UASP-1.0` specification delegates Information Unit wire formats (`COMMAND IU`, `SENSE IU`, `RESPONSE IU`, `TASK MANAGEMENT IU`, `READ READY IU`, `WRITE READY IU`) to ANSI/INCITS 471 (paywalled). Iris provides the Pipe Usage (`0x24`) descriptor codec (`src/class/msc/include/iris/class/msc/uasp.hpp`) and explicitly gates full UASP IU codecs behind normative access.
- **T10 / INCITS SPC & SBC Full Standards:** Full ANSI/INCITS SCSI Primary Commands and SCSI Block Commands PDFs are paywalled. Iris bases its Mass Storage SCSI command set on the official public T10 opcode/ASC/ASCQ listings (`T10-SCSI-OPCODES`, `T10-SCSI-ASC`) and the USB-IF Mass Storage Bootability Specification (`USB-MSC-BOOT-1.0`). The Caching Mode Page (`0x08`) is omitted because its layout is defined in SBC.
- **Legacy Companion Host Controllers (OHCI 1.0a, UHCI 1.1) and ULPI 1.1:** Official vendor-hosted PDFs were unavailable without third-party mirrors; mirror copies were excluded per project specification policy. OHCI/UHCI remain `Not Implemented`.
- **Synopsys DWC2 Vendor Register Manual:** The Synopsys DWC_otg 2.0 databook is NDA-restricted. `src/drivers/dwc2/` documents its register-map provenance transparently and restricts scope to a bounded, testable host-channel programming seam.
- **Linux USB/IP `iso_packet_descriptor` Wire Layout:** The upstream Linux kernel USB/IP protocol document (`LINUX-USBIP`) names the appended isochronous descriptor array without listing field widths; `src/usbip/` uses the standard 16-byte big-endian (`offset`, `length`, `actual_length`, `status`) layout from Linux `uapi`.

## 2. Scope & Deferred Hardware Integration

- **Hardware Controller Schedules:** `src/drivers/chipidea/` (EHCI QH/qTD/iTD/siTD overlays + Async Advance Doorbell) and `src/drivers/dwc2/` (host-channel programmer) provide verified register and DMA-descriptor layers rather than full IRQ-driven `pal::host_controller` / `pal::device_controller` hardware drivers.
- **Isochronous Hardware Schedule & Simulated Bus:** `src/usb/isoc.cpp` provides USB 2.0 §8.5.5 HS high-bandwidth DATA PID sequencing, wire PID mapping, and no-handshake/no-retry completion semantics; `pal::sim::sim_bus` focuses on Control, Bulk, and Interrupt transfers.
- **Hub Downstream Enumeration & Split Execution:** `src/host/hub.cpp` provides Hub Descriptor/Port Status codecs, standard Hub class request builders, Status-Change bitmap decoding, and bounded port state tracking; full recursive hub enumeration and HS Start-Split/Complete-Split HC schedule execution are deferred to hardware HCD integration.
- **USB 3.x / SuperSpeed / xHCI:** `src/usb/include/iris/usb/usb3_seams.hpp` and `src/drivers/xhci/include/iris/drivers/xhci/xhci_seams.hpp` provide forward-compatibility descriptor/register/TRB constants only (no SuperSpeed link layer or xHCI schedule execution).
- **USB-MIDI 2.0 (UMP):** `src/class/uac/midi.cpp` implements USB-MIDI 1.0 32-bit event packets; MIDI 2.0 UMP alternate settings and Group Terminal Blocks are deferred.
- **USB/IP `vhci_hcd` Live Kernel Attachment:** UsbLab verifies end-to-end `OP_REQ_DEVLIST`, `OP_REQ_IMPORT`, and real `device_stack` `CMD_SUBMIT` execution over POSIX loopback TCP (`127.0.0.1`) without requiring root privileges; attaching to Linux `vhci_hcd` requires `CAP_SYS_ADMIN` and loaded `vhci-hcd` kernel modules on a Linux host.
- **MSC WRITE(10) Block Size Cap:** Streaming `WRITE(10)` stages blocks through a caller-bounded 512-byte buffer (`bot_device`), suitable for standard 512-byte sector media. Larger logical block sizes require increasing the staging constant.
