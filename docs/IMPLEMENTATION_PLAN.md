# Iris implementation plan

| Milestone | Scope | Primary specifications (manifest IDs) |
|---|---|---|
| M1 | Scaffolding, `core` primitives, `usb` vocabulary + CRC5/CRC16, `pal` contracts and mocks | USB-2.0 Ch. 8, USB-CRC-WP |
| M2 | SETUP and descriptor codecs, device state machine, Ch9 dispatcher, control/bulk/interrupt/isochronous device transfers, virtual bus | USB-2.0 Ch. 5, 8, 9 + ECNs, USB-IAD-CLASS-1.0, MS-OS-2.0-DESC, USB-CTS-BUNDLE-2026 |
| M3 | Host enumerator, scheduler, hub driver and TT, OTG/EH, ChipIdea and DWC2 drivers | USB-2.0 Ch. 10–11, USB-2.0 (`USB_OTG_and_EH_2-0-version 1_1a.pdf`), USB-HC-EHCI-1.0, USB-HC-EHCI-1.1-ADD, USB-PHY-UTMI-1.05 |
| M4 | Mass storage: BOT, UASP, SCSI block engine | USB-MSC-*, T10-SCSI-OPCODES, T10-SCSI-ASC |
| M5 | CDC ACM/ECM/NCM/EEM, RNDIS, bridge to Charon | USB-CDC-1.2-PACKAGE, USB-CDC-NCM-1.0/1.1, USB-CDC-EEM-1.0, MS-RNDIS |
| M6 | HID 1.11 + report parser + HUT, DFU 1.1 | USB-HID-1.11, USB-HUT-1.7, USB-DFU-1.1 |
| M7 | UAC 1.0/2.0, MIDI, UVC 1.1/1.5 | USB-UAC-*, USB-MIDI-*, USB-UVC-* |
| M8 | Composite builder, USB/IP, UsbLab Linux interop | LINUX-USBIP, USB-MAUSB-1.0A |
| M9 | Fuzzing, benchmarks against TinyUSB, Tier-2 seams | All |

Each milestone ships on its own branch and pull request, with a journal entry under
`docs/journal/`, updated traceability rows, and green CI.
