# Iris USB Specification Requirements Traceability & Conformance Matrix

Every protocol implementation and conformance test in `iris` is traceable to an authoritative specification and section from the locally verified corpus in `references/` (indexed in [`docs/SPEC_MANIFEST.md`](SPEC_MANIFEST.md) and `references/manifest.json`).

## Normative Requirement Levels

In accordance with `RFC 2119`, `RFC 8174`, and USB-IF specification conventions, requirements are classified into five explicit normative levels:

- **`MUST` (Mandatory):** Absolute requirement of the specification. An implementation is non-conformant if this requirement is not satisfied.
- **`MUST NOT` (Prohibited):** Absolute prohibition of the specification. An implementation is non-conformant if it performs the prohibited action.
- **`CONDITIONAL` (Conditional):** Requirement that is mandatory (`MUST` / `MUST NOT`) when a specified hardware capability, speed mode, role (Host / Device / OTG), or feature flag is enabled.
- **`SHOULD` (Recommended):** Recommended behaviour for interoperability or performance; deviation requires documented architectural justification.
- **`MAY` (Optional):** Truly optional feature or optimization permitted by the specification.

## Compliance Status Legend

- **Implemented & Tested:** Code implemented and verified by automated unit and conformance tests.
- **Implemented (Untested):** Code exists; automated conformance test pending.
- **Partially Implemented:** Subset implemented; gap documented.
- **Not Implemented:** Planned for upcoming milestone (pre-implementation baseline).
- **Not Applicable:** Outside the active profile or hardware configuration.
- **Blocked:** Normative external dependency gated behind membership/paywall (documented in [`docs/SPEC_MANIFEST.md`](SPEC_MANIFEST.md) §5).
- **Deferred:** Optional or Tier-2 future capability intentionally deferred.

---

## 1. Core Protocol, Framing, CRC & Packet Layer (`USB-1.1`, `USB-2.0`, `USB-CRC-WP`)

| Requirement ID | Spec ID | Section | Level | Requirement | Component | Conformance Test | Status |
|---|---|---|---|---|---|---|---|
| `USB-CRC-001` | `USB-2.0`, `USB-CRC-WP` | §8.3.5.1 | `MUST` | Compute and verify 5-bit token CRC (`G(x) = x^5 + x^2 + 1`, residual `0b01100`) over 11-bit address/endpoint or frame number fields (LSb-first wire order) | `src/core/crc.hpp` | `tests/conformance/test_usb_packet_crc.cpp` (`crc5.*`) | Not Implemented |
| `USB-CRC-002` | `USB-2.0`, `USB-CRC-WP` | §8.3.5.2 | `MUST` | Compute and verify 16-bit data payload CRC (`G(x) = x^16 + x^15 + x^2 + 1`, residual `0x800D`) over all data packet payload bytes | `src/core/crc.hpp` | `tests/conformance/test_usb_packet_crc.cpp` (`crc16.*`) | Not Implemented |
| `USB-PKT-001` | `USB-2.0` | §8.3.1 | `MUST` | Encode PID byte with 4-bit type/field (`PID[3:0]`) and 4-bit one's-complement check field (`PID[7:4] = ~PID[3:0]`); discard any packet whose PID check field is invalid | `src/core/packet.hpp` | `tests/conformance/test_usb_packet_crc.cpp` (`pid.validation`) | Not Implemented |
| `USB-PKT-002` | `USB-2.0` | §8.3.2 | `MUST` | Validate 7-bit device address (`0..127`) and 4-bit endpoint number (`0..15`) in `OUT`, `IN`, `SETUP`, and `PING` token packets | `src/core/packet.hpp` | `tests/conformance/test_usb_packet_crc.cpp` (`token.fields`) | Not Implemented |
| `USB-PKT-003` | `USB-2.0` | §8.4.3, §8.5.3 | `MUST` | Enforce `SETUP` token acceptance: a function must accept `SETUP` data (`DATA0`) and respond with `ACK` (unless corrupt); a function `MUST NOT` respond to a valid `SETUP` transaction with `STALL` or `NAK` | `src/device/control_pipe.cpp` | `tests/conformance/test_ch9_control.cpp` (`setup.never_nak_or_stall_token`) | Not Implemented |
| `USB-PKT-004` | `USB-2.0` | §8.6 | `MUST` | Maintain synchronized `DATA0`/`DATA1` data toggle sequences across transmitter and receiver; initialize to `DATA0` on configuration/interface/ClearFeature(`ENDPOINT_HALT`) events and force `DATA0` for `SETUP` stage and `DATA1` for Status stage | `src/transfers/data_toggle.hpp` | `tests/conformance/test_usb_transfers.cpp` (`toggle.*`) | Not Implemented |
| `USB-PKT-005` | `USB-2.0` | §8.5.1 | `CONDITIONAL` | Support High-Speed `PING` / `NYET` flow-control protocol on High-Speed bulk and control OUT endpoints | `src/transfers/hs_flow_control.cpp` | `tests/conformance/test_usb_transfers.cpp` (`hs_ping_nyet.*`) | Not Implemented |

---

## 2. Transfer Types: Control, Bulk, Interrupt & Isochronous (`USB-2.0` Ch. 5 & Ch. 8)

| Requirement ID | Spec ID | Section | Level | Requirement | Component | Conformance Test | Status |
|---|---|---|---|---|---|---|---|
| `USB-XFER-001` | `USB-2.0` | §5.5.3 | `MUST` | Enforce allowable Control transfer `bMaxPacketSize0` values: `8` for Low-Speed; `8, 16, 32, 64` for Full-Speed; strictly `64` for High-Speed | `src/ch9/descriptors.hpp`, `src/transfers/control.cpp` | `tests/conformance/test_ch9_descriptors.cpp` (`ep0.max_packet_size`) | Not Implemented |
| `USB-XFER-002` | `USB-2.0` | §5.5.3, §8.5.3 | `MUST` | Terminate multi-packet Control Data stage on short packet (`< wMaxPacketSize`) or exact `wLength` bytes; emit zero-length packet (ZLP) when device returns fewer bytes than `wLength` and payload size is an exact multiple of `wMaxPacketSize` | `src/transfers/control.cpp` | `tests/conformance/test_ch9_control.cpp` (`control.short_packet_and_zlp`) | Not Implemented |
| `USB-XFER-003` | `USB-2.0` | §8.5.3.1 | `MUST` | Abort any in-progress Control transfer immediately if a new `SETUP` packet arrives before the previous Control transfer completes its Status stage | `src/device/control_pipe.cpp` | `tests/conformance/test_ch9_control.cpp` (`control.premature_setup_abort`) | Not Implemented |
| `USB-XFER-004` | `USB-2.0` | §5.8.3 | `MUST` | Enforce Bulk endpoint `wMaxPacketSize` constraints (`8, 16, 32, 64` for Full-Speed; strictly `512` for High-Speed) and prohibit Bulk endpoints on Low-Speed devices (`MUST NOT`) | `src/ch9/descriptors.hpp`, `src/transfers/bulk.cpp` | `tests/conformance/test_usb_transfers.cpp` (`bulk.max_packet_and_ls_prohibition`) | Not Implemented |
| `USB-XFER-005` | `USB-2.0` | §5.7.3 | `MUST` | Enforce Interrupt endpoint `wMaxPacketSize` (`<= 8` Low-Speed, `<= 64` Full-Speed, `<= 1024` High-Speed with up to 3 transactions/microframe) and valid `bInterval` bounds (`1..255` FS/LS, `1..16` HS) | `src/ch9/descriptors.hpp`, `src/transfers/interrupt.cpp` | `tests/conformance/test_usb_transfers.cpp` (`interrupt.bounds`) | Not Implemented |
| `USB-XFER-006` | `USB-2.0` | §5.6.3, §8.5.4 | `CONDITIONAL` | Execute Isochronous transfers without handshake packets (`ACK`/`NAK`/`STALL` prohibited) and without retry; use `DATA0`/`DATA1`/`DATA2`/`MDATA` PIDs for High-Speed high-bandwidth endpoints and prohibit Isochronous endpoints on Low-Speed devices (`MUST NOT`) | `src/transfers/isochronous.cpp` | `tests/conformance/test_usb_transfers.cpp` (`isoc.*`) | Not Implemented |

---

## 3. Chapter 9 USB Device Framework, Composite/IAD & LPM (`USB-2.0` Ch. 9, `USB-2.0-ECN-IAD`, `USB-2.0-ECN-LPM`, `USB-CTS-BUNDLE-2026`)

| Requirement ID | Spec ID | Section | Level | Requirement | Component | Conformance Test | Status |
|---|---|---|---|---|---|---|---|
| `USB-CH9-001` | `USB-2.0` | §9.1.1 | `MUST` | Implement full USB device state machine (`Attached`, `Powered`, `Default`, `Addressed`, `Configured`, `Suspended`) and reject non-default requests in invalid device states | `src/device/device_state.hpp` | `tests/conformance/test_ch9_state_machine.cpp` | Not Implemented |
| `USB-CH9-002` | `USB-2.0` | §9.2.6.3, §9.4.6 | `MUST` | Apply new device address from `SET_ADDRESS` only *after* the Status stage of the `SET_ADDRESS` control transfer completes with `ACK` (within 2 ms recovery interval); `SET_ADDRESS(0)` in `Configured` state is an error (`STALL`) | `src/device/ch9_handler.cpp` | `tests/conformance/test_ch9_control.cpp` (`set_address.deferred_commit`) | Not Implemented |
| `USB-CH9-003` | `USB-2.0` | §9.4 | `MUST` | Support all mandatory Standard Device Requests (`GET_STATUS`, `CLEAR_FEATURE`, `SET_FEATURE`, `SET_ADDRESS`, `GET_DESCRIPTOR`, `SET_CONFIGURATION`, `GET_CONFIGURATION`, `GET_INTERFACE`, `SET_INTERFACE`) and return Request Error (`STALL`) on unsupported or malformed requests | `src/device/ch9_handler.cpp` | `tests/conformance/test_ch9_control.cpp` (`std_requests.*`) | Not Implemented |
| `USB-CH9-004` | `USB-2.0` | §9.4.3, §9.6 | `MUST` | Serialize and parse `DEVICE` (18 B), `CONFIGURATION` (9 B + total subtree `wTotalLength`), `INTERFACE` (9 B), `ENDPOINT` (7 B), and UTF-16LE `STRING` descriptors (`UnicodeECN.pdf`) in little-endian wire order | `src/ch9/descriptors.hpp` | `tests/conformance/test_ch9_descriptors.cpp` | Not Implemented |
| `USB-CH9-005` | `USB-2.0` | §9.4.3, §9.6.2 | `CONDITIONAL` | High-Speed capable devices `MUST` support `DEVICE_QUALIFIER` (`0x06`) and `OTHER_SPEED_CONFIGURATION` (`0x07`) descriptors; Full/Low-Speed-only devices `MUST` respond with Request Error (`STALL`) | `src/device/ch9_handler.cpp` | `tests/conformance/test_ch9_descriptors.cpp` (`hs_qualifier.*`) | Not Implemented |
| `USB-CH9-006` | `USB-2.0`, `USB-2.0-ECN-TEST-MODE` | §9.4.9, §7.1.20 | `CONDITIONAL` | High-Speed devices and hubs `MUST` support `SET_FEATURE(TEST_MODE)` with selectors `Test_J` (`0x01`), `Test_K` (`0x02`), `Test_SE0_NAK` (`0x03`), `Test_Packet` (`0x04`), and `Test_Force_Enable` (`0x05`), transitioning after the Status stage | `src/device/ch9_handler.cpp` | `tests/conformance/test_ch9_control.cpp` (`test_mode.*`) | Not Implemented |
| `USB-IAD-001` | `USB-2.0-ECN-IAD`, `USB-IAD-CLASS-1.0` | ECN §9.6.X, Use Model §3 | `MUST` | Composite devices using Interface Association Descriptors (`bDescriptorType = 0x0B`, 8 B) `MUST` declare Device `bDeviceClass = 0xEF`, `bDeviceSubClass = 0x02`, `bDeviceProtocol = 0x01`, and group contiguous interfaces (`bFirstInterface`, `bInterfaceCount`) | `src/ch9/iad.hpp` | `tests/conformance/test_ch9_descriptors.cpp` (`iad.*`) | Not Implemented |
| `USB-LPM-001` | `USB-2.0-ECN-LPM` | §4, §5 | `CONDITIONAL` | LPM-capable USB 2.0 devices `MUST` return a `BOS` descriptor (`0x0F`) containing a `USB 2.0 Extension` Device Capability descriptor (`0x10`, `bDevCapabilityType = 0x02`, `bmAttributes.LPM = 1`) and process the `EXT` + `LPM` subPID token transaction (`ACK`/`NYET`/`STALL`) | `src/lpm/lpm_handler.cpp` | `tests/conformance/test_lpm.cpp` | Not Implemented |

---

## 4. USB Hub & Transaction Translator (`USB-2.0` Ch. 11)

| Requirement ID | Spec ID | Section | Level | Requirement | Component | Conformance Test | Status |
|---|---|---|---|---|---|---|---|
| `USB-HUB-001` | `USB-2.0` | §11.23, §11.24 | `MUST` | Parse and serve Hub Descriptor (`bDescriptorType = 0x29`), Hub/Port Status (`GetHubStatus`, `GetPortStatus`), and Port Feature requests (`PORT_RESET`, `PORT_POWER`, `PORT_ENABLE`, `PORT_SUSPEND`, `C_PORT_CONNECTION`, `C_PORT_RESET`, etc.) | `src/hub/hub_driver.cpp` | `tests/conformance/test_hub.cpp` (`hub_requests.*`) | Not Implemented |
| `USB-HUB-002` | `USB-2.0` | §11.12, §11.24.2.13 | `MUST` | Report hub and per-port status change bitmap over the Status Change Interrupt IN endpoint (`bit 0` = hub change, `bit N` = port `N` change) | `src/hub/hub_driver.cpp` | `tests/conformance/test_hub.cpp` (`status_change_bitmap`) | Not Implemented |
| `USB-HUB-003` | `USB-2.0` | §11.14–§11.21 | `CONDITIONAL` | Execute High-Speed to Full/Low-Speed Split Transactions (`SSPLIT` / `CSPLIT`) through Single-TT or Multi-TT hub Transaction Translators (`ClearTTBuffer`, `ResetTT`, `GetTTState`, `StopTT`) | `src/hub/tt_scheduler.cpp` | `tests/conformance/test_hub.cpp` (`split_transactions.*`) | Not Implemented |

---

## 5. Host & Device Operation, Controllers & OTG (`USB-2.0` Ch. 10, `USB-HC-EHCI-1.0`, `USB-HC-OHCI-1.0A`, `USB-HC-UHCI-1.1`, `USB-OTG-2.0-AMEND`)

| Requirement ID | Spec ID | Section | Level | Requirement | Component | Conformance Test | Status |
|---|---|---|---|---|---|---|---|
| `USB-HOST-001` | `USB-2.0` | §9.1.2, §10.2 | `MUST` | Perform deterministic bus enumeration sequence: debounce connect (`>= 100 ms`), issue port reset (`>= 10 ms`), read first 8 bytes of Device Descriptor at address 0, assign unique address (`1..127`), read full Device & Configuration descriptors, and issue `SET_CONFIGURATION` | `src/host/enumerator.cpp` | `tests/conformance/test_host_enumeration.cpp` | Not Implemented |
| `USB-HOST-002` | `USB-2.0` | §5.11.3 | `MUST` | Enforce frame/microframe bus bandwidth budget: periodic transfers (Isochronous + Interrupt) `MUST NOT` exceed 90% of a Full-Speed 1 ms frame or 80% of a High-Speed 125 µs microframe | `src/host/bandwidth_scheduler.cpp` | `tests/conformance/test_host_scheduler.cpp` (`bandwidth_cap`) | Not Implemented |
| `USB-HC-001` | `USB-HC-EHCI-1.0`, `USB-HC-EHCI-1.1-ADD` | §3, §4 | `CONDITIONAL` | Encode and walk 32-byte aligned EHCI Queue Heads (`QH`), Queue Element Transfer Descriptors (`qTD`), Isochronous (`iTD`), and Split-Transaction Isochronous (`siTD`) descriptors without dynamic heap allocation | `src/host/hal/ehci.cpp` | `tests/conformance/test_hal_ehci.cpp` | Not Implemented |
| `USB-HC-002` | `USB-HC-OHCI-1.0A`, `USB-HC-UHCI-1.1` | OHCI §4, UHCI §3 | `CONDITIONAL` | Support Full/Low-Speed companion controller Endpoint Descriptors / Transfer Descriptors for OHCI and UHCI host abstractions | `src/host/hal/ohci.cpp`, `src/host/hal/uhci.cpp` | `tests/conformance/test_hal_ohci_uhci.cpp` | Not Implemented |
| `USB-OTG-001` | `USB-OTG-2.0-AMEND`, `USB-2.0` (OTG 2.0 v1.1a) | §5, §6, §7 | `CONDITIONAL` | Implement Session Request Protocol (SRP), Host Negotiation Protocol (HNP), OTG Descriptor (`0x09`), and `SET_FEATURE` (`b_hnp_enable`, `a_hnp_support`, `a_alt_hnp_support`) state machines | `src/otg/otg_controller.cpp` | `tests/conformance/test_otg.cpp` | Not Implemented |

---

## 6. Mass Storage Class: BOT, UASP & SCSI (`USB-MSC-OVERVIEW-1.4`, `USB-MSC-BOT-1.0`, `USB-MSC-UASP-1.0`, `T10-SCSI-OPCODES`, `T10-SCSI-ASC`)

| Requirement ID | Spec ID | Section | Level | Requirement | Component | Conformance Test | Status |
|---|---|---|---|---|---|---|---|
| `USB-BOT-001` | `USB-MSC-BOT-1.0` | §3.1, §3.2 | `MUST` | Support class-specific requests `Bulk-Only Mass Storage Reset` (`bmRequestType=0x21`, `bRequest=0xFF`, `wValue=0`, `wLength=0`) and `Get Max LUN` (`bmRequestType=0xA1`, `bRequest=0xFE`, `wLength=1`, returning `0..15` or `STALL` if single LUN) | `src/class/msc/bot.cpp` | `tests/conformance/test_msc_bot.cpp` (`class_requests.*`) | Not Implemented |
| `USB-BOT-002` | `USB-MSC-BOT-1.0` | §5.1, §6.2.1 | `MUST` | Validate Command Block Wrapper (`CBW`): exact length 31 bytes, `dCBWSignature == 0x43425355` (`"USBC"`), valid `bCBWLUN` (`0..15`), and `bCBWCBLength` (`1..16`); enter phase-error / persistent stall until Reset Recovery if CBW is invalid | `src/class/msc/bot.cpp` | `tests/conformance/test_msc_bot.cpp` (`cbw_validation_and_reset_recovery`) | Not Implemented |
| `USB-BOT-003` | `USB-MSC-BOT-1.0` | §5.2, §6.7 | `MUST` | Enforce all 13 Bulk-Only Transport host/device data-transfer matrix cases (`Hn`, `Hi`, `Ho` vs `Dn`, `Di`, `Do`), returning 13-byte Command Status Wrapper (`CSW`, `dCSWSignature == 0x53425355`, `"USBS"`, matching `dCSWTag`, accurate `dCSWDataResidue`, and `bCSWStatus` `0x00`/`0x01`/`0x02`) | `src/class/msc/bot.cpp` | `tests/conformance/test_msc_bot.cpp` (`thirteen_cases.*`) | Not Implemented |
| `USB-UASP-001` | `USB-MSC-UASP-1.0` | §5, §6 | `CONDITIONAL` | Encode and parse UAS 4-pipe Information Units (`COMMAND IU` `0x01`, `SENSE IU` `0x03`, `RESPONSE IU` `0x04`, `TASK MANAGEMENT IU` `0x05`, `READ READY IU` `0x06`, `WRITE READY IU` `0x07`) with big-endian fields per `UASP Rev 1.0` Table 6-1 andPipe Usage descriptors (`0x24`) | `src/class/msc/uasp.cpp` | `tests/conformance/test_msc_uasp.cpp` | Not Implemented |
| `USB-SCSI-001` | `T10-SCSI-OPCODES`, `T10-SCSI-ASC`, `USB-MSC-BOOT-1.0` | Boot §5, T10 Lists | `MUST` | Implement mandatory SCSI Primary & Block Commands: `TEST UNIT READY` (`0x00`), `REQUEST SENSE` (`0x03`), `INQUIRY` (`0x12`), `MODE SENSE(6)`/`(10)` (`0x1A`/`0x5A`), `START STOP UNIT` (`0x1B`), `PREVENT ALLOW MEDIUM REMOVAL` (`0x1E`), `READ FORMAT CAPACITIES` (`0x23`), `READ CAPACITY(10)` (`0x25`), `READ(10)` (`0x28`), `WRITE(10)` (`0x2A`), and `SYNCHRONIZE CACHE(10)` (`0x35`) with standard 18-byte fixed Sense Data and ASC/ASCQ codes | `src/class/msc/scsi_block.cpp` | `tests/conformance/test_scsi_commands.cpp` | Not Implemented |

---

## 7. Communications Device Class (CDC Core, ACM, ECM, NCM, EEM) & RNDIS (`USB-CDC-1.2-PACKAGE`, `USB-CDC-NCM-1.0`, `USB-CDC-NCM-1.1`, `USB-CDC-EEM-1.0`, `MS-RNDIS`)

| Requirement ID | Spec ID | Section | Level | Requirement | Component | Conformance Test | Status |
|---|---|---|---|---|---|---|---|
| `USB-CDC-001` | `USB-CDC-1.2-PACKAGE` | §5.2.3 | `MUST` | Encode and parse CDC Class-Specific Functional Descriptors (`Header` `0x00`, `Call Management` `0x01`, `ACM` `0x02`, `Union` `0x06`, `Ethernet Networking` `0x0F`, `NCM` `0x1A`) with `bDescriptorType = CS_INTERFACE (0x24)` | `src/class/cdc/descriptors.hpp` | `tests/conformance/test_cdc_descriptors.cpp` | Not Implemented |
| `USB-ACM-001` | `USB-CDC-1.2-PACKAGE` (`PSTN120.pdf`) | §6.3.10–§6.3.14, §6.5.4 | `MUST` | Implement CDC ACM requests `SET_LINE_CODING` (`0x20`, 7-byte structure), `GET_LINE_CODING` (`0x21`), `SET_CONTROL_LINE_STATE` (`0x22`, `DTR`/`RTS`), `SEND_BREAK` (`0x23`), and `SERIAL_STATE` notification (`0x20`) over Interrupt IN | `src/class/cdc/acm.cpp` | `tests/conformance/test_cdc_acm.cpp` | Not Implemented |
| `USB-ECM-001` | `USB-CDC-1.2-PACKAGE` (`ECM120.pdf`) | §3.3, §6.2, §6.3 | `CONDITIONAL` | Encapsulate IEEE 802.3 Ethernet frames (excluding FCS) across Bulk IN/OUT data interface (alternate setting 1), handle `SET_ETHERNET_PACKET_FILTER` (`0x43`), and emit `NETWORK_CONNECTION` (`0x00`) and `CONNECTION_SPEED_CHANGE` (`0x2A`) notifications | `src/class/cdc/ecm.cpp` | `tests/conformance/test_cdc_ecm.cpp` | Not Implemented |
| `USB-NCM-001` | `USB-CDC-NCM-1.0`, `USB-CDC-NCM-1.1` | §3.2, §3.3, §6.2 | `CONDITIONAL` | Frame and parse 16-bit (`NTH16` `"NCMH"` `0x484D434E` / `NDP16` `"NCM0"`/`"NCM1"`) and 32-bit (`NTH32` / `NDP32`) NCM Transfer Blocks (NTBs), enforcing `GetNtbParameters` (`0x80`) alignment and maximum size bounds | `src/class/cdc/ncm.cpp` | `tests/conformance/test_cdc_ncm.cpp` | Not Implemented |
| `USB-EEM-001` | `USB-CDC-EEM-1.0` | §5.1, §5.2 | `CONDITIONAL` | Encode and parse 2-byte little-endian EEM packet headers (`bmType`, 14-bit length/command, CRC-present vs sentinel `0xDEADBEAF`), and respond to `Echo` (`0`) EEM commands with `Echo Response` (`1`) | `src/class/cdc/eem.cpp` | `tests/conformance/test_cdc_eem.cpp` | Not Implemented |
| `USB-RNDIS-001` | `MS-RNDIS` | §2.2, §3 | `CONDITIONAL` | Implement RNDIS control channel over `SEND_ENCAPSULATED_COMMAND` (`0x00`) / `GET_ENCAPSULATED_RESPONSE` (`0x01`) + `RESPONSE_AVAILABLE` notification (`INITIALIZE_MSG`/`CMPLT`, `QUERY_MSG`/`CMPLT`, `SET_MSG`/`CMPLT`, `RESET_MSG`/`CMPLT`, `KEEPALIVE_MSG`/`CMPLT`) and 44-byte `REMOTE_NDIS_PACKET_MSG` (`0x00000001`) Bulk framing | `src/class/rndis/rndis.cpp` | `tests/conformance/test_rndis.cpp` | Not Implemented |

---

## 8. Human Interface Device (HID) & Usage Tables (`USB-HID-1.11`, `USB-HUT-1.7`)

| Requirement ID | Spec ID | Section | Level | Requirement | Component | Conformance Test | Status |
|---|---|---|---|---|---|---|---|
| `USB-HID-001` | `USB-HID-1.11` | §6.2.1, §7.1 | `MUST` | Serve `HID` (`0x21`) and `Report` (`0x22`) descriptors via `GET_DESCRIPTOR` targeting the interface, and support mandatory class requests `GET_REPORT` (`0x01`) and `SET_REPORT`/`GET_IDLE`/`SET_IDLE`/`GET_PROTOCOL`/`SET_PROTOCOL` where applicable | `src/class/hid/hid.cpp` | `tests/conformance/test_hid.cpp` (`requests_and_descriptors`) | Not Implemented |
| `USB-HID-002` | `USB-HID-1.11` | §6.2.2 | `MUST` | Parse short and long HID Report Descriptor items (Main: `Input`/`Output`/`Feature`/`Collection`/`End Collection`; Global: `Usage Page`, `Logical Min/Max`, `Report Size`, `Report Count`, `Report ID`; Local: `Usage`, `Usage Min/Max`) with bounded static stack depth | `src/class/hid/report_parser.cpp` | `tests/conformance/test_hid_report_parser.cpp` | Not Implemented |
| `USB-HID-003` | `USB-HID-1.11`, `USB-HUT-1.7` | HID App. B, HUT §4, §7, §12 | `CONDITIONAL` | Support Boot Protocol (`bInterfaceSubClass = 0x01`) fixed 8-byte Keyboard (`bInterfaceProtocol = 0x01`) and 3/4-byte Mouse (`bInterfaceProtocol = 0x02`) reports alongside full Report Protocol mode | `src/class/hid/boot_protocol.cpp` | `tests/conformance/test_hid.cpp` (`boot_keyboard_and_mouse`) | Not Implemented |

---

## 9. USB Video Class (`USB-UVC-1.1`, `USB-UVC-1.5`)

| Requirement ID | Spec ID | Section | Level | Requirement | Component | Conformance Test | Status |
|---|---|---|---|---|---|---|---|
| `USB-UVC-001` | `USB-UVC-1.5` | §3.7, §3.9 | `CONDITIONAL` | Encode and parse VideoControl (`VC`) and VideoStreaming (`VS`) interface collections grouped by an IAD (`CC_VIDEO = 0x0E`, `SC_VIDEO_INTERFACE_COLLECTION = 0x03`), including Camera Terminal (`ITT_CAMERA`), Processing Unit, Output Terminal, and Format/Frame descriptors | `src/class/uvc/descriptors.hpp` | `tests/conformance/test_uvc.cpp` (`descriptors`) | Not Implemented |
| `USB-UVC-002` | `USB-UVC-1.5` | §4.3.1.1 | `CONDITIONAL` | Implement Video Probe and Commit control negotiation (`VS_PROBE_CONTROL = 0x01`, `VS_COMMIT_CONTROL = 0x02`) with `SET_CUR`, `GET_CUR`, `GET_MIN`, `GET_MAX`, `GET_DEF`, `GET_INFO`, `GET_LEN` | `src/class/uvc/uvc_stream.cpp` | `tests/conformance/test_uvc.cpp` (`probe_commit_negotiation`) | Not Implemented |
| `USB-UVC-003` | `USB-UVC-1.5` | §2.4.3.3 | `CONDITIONAL` | Prepend valid UVC Payload Headers (`bHeaderLength >= 2`, `bmHeaderInfo` with toggling `FID`, `EOF`, `PTS`, `SCR`, `ERR`) to each Uncompressed or MJPEG payload packet/transfer | `src/class/uvc/payload.hpp` | `tests/conformance/test_uvc.cpp` (`payload_header_framing`) | Not Implemented |

---

## 10. USB Audio Class (`USB-UAC-1.0`, `USB-UAC-2.0-CONSOLIDATED-2026`, `USB-MIDI-1.0`, `USB-MIDI-2.0`)

| Requirement ID | Spec ID | Section | Level | Requirement | Component | Conformance Test | Status |
|---|---|---|---|---|---|---|---|
| `USB-UAC-001` | `USB-UAC-1.0`, `USB-UAC-2.0-CONSOLIDATED-2026` | UAC1 §4.3, UAC2 §4.7 | `CONDITIONAL` | Encode and parse AudioControl (`AC`) and AudioStreaming (`AS`) descriptors (Input Terminal, Feature Unit, Clock Source in UAC 2.0, Output Terminal, Format Type I PCM) with zero-bandwidth alternate setting 0 and active streaming alternate setting 1+ | `src/class/uac/descriptors.hpp` | `tests/conformance/test_uac.cpp` (`descriptors_and_alt_settings`) | Not Implemented |
| `USB-UAC-002` | `USB-UAC-1.0`, `USB-UAC-2.0-CONSOLIDATED-2026` | UAC1 §5.2, UAC2 §5.2 | `CONDITIONAL` | Process AudioControl requests (`CUR`, `MIN`, `MAX`, `RES` in UAC 1.0; `CUR`, `RANGE` in UAC 2.0) for Feature Unit Mute/Volume and Clock Source sampling frequency, plus asynchronous Isochronous explicit feedback (`10.14` FS / `16.16` HS format) | `src/class/uac/uac.cpp` | `tests/conformance/test_uac.cpp` (`controls_and_feedback`) | Not Implemented |
| `USB-MIDI-001` | `USB-MIDI-1.0`, `USB-MIDI-2.0` | MIDI1 §4 | `CONDITIONAL` | Encode and decode 32-bit USB-MIDI Event Packets (4-bit Cable Number + 4-bit Code Index Number + 3 MIDI bytes) over Bulk endpoints | `src/class/uac/midi.cpp` | `tests/conformance/test_uac.cpp` (`usb_midi_event_packets`) | Not Implemented |

---

## 11. USB Device Firmware Upgrade (`USB-DFU-1.1`)

| Requirement ID | Spec ID | Section | Level | Requirement | Component | Conformance Test | Status |
|---|---|---|---|---|---|---|---|
| `USB-DFU-001` | `USB-DFU-1.1` | §4.1, §4.2 | `CONDITIONAL` | Expose Runtime (`bInterfaceClass=0xFE`, `bInterfaceSubClass=0x01`, `bInterfaceProtocol=0x01`) and DFU Mode (`bInterfaceProtocol=0x02`) interfaces along with 9-byte `DFU Functional Descriptor` (`0x21`, `bmAttributes`, `wDetachTimeOut`, `wTransferSize`, `bcdDFUVersion=0x0110`) | `src/class/dfu/dfu.cpp` | `tests/conformance/test_dfu.cpp` (`descriptors`) | Not Implemented |
| `USB-DFU-002` | `USB-DFU-1.1` | §6, App. A | `CONDITIONAL` | Implement the normative 11-state DFU finite state machine (`appIDLE`, `appDETACH`, `dfuIDLE`, `dfuDNLOAD-SYNC`, `dfuDNBUSY`, `dfuDNLOAD-IDLE`, `dfuMANIFEST-SYNC`, `dfuMANIFEST`, `dfuMANIFEST-WAIT-RESET`, `dfuUPLOAD-IDLE`, `dfuERROR`) and all 7 DFU class requests (`DFU_DETACH`, `DFU_DNLOAD`, `DFU_UPLOAD`, `DFU_GETSTATUS`, `DFU_CLRSTATUS`, `DFU_GETSTATE`, `DFU_ABORT`) | `src/class/dfu/dfu.cpp` | `tests/conformance/test_dfu.cpp` (`state_machine_and_requests`) | Not Implemented |

---

## 12. USB/IP Protocol Tunneling (`LINUX-USBIP`, `USB-MAUSB-1.0A`)

| Requirement ID | Spec ID | Section | Level | Requirement | Component | Conformance Test | Status |
|---|---|---|---|---|---|---|---|
| `USB-IP-001` | `LINUX-USBIP` | `OP_REQ_DEVLIST`, `OP_REQ_IMPORT` | `CONDITIONAL` | Encode and parse big-endian USB/IP management messages (`version = 0x0111`): `OP_REQ_DEVLIST` (`0x8005`) / `OP_REP_DEVLIST` (`0x0005`) and `OP_REQ_IMPORT` (`0x8003`) / `OP_REP_IMPORT` (`0x0003`) over TCP port `3240` | `src/usbip/usbip_codec.cpp` | `tests/conformance/test_usbip.cpp` (`devlist_and_import`) | Not Implemented |
| `USB-IP-002` | `LINUX-USBIP` | `USBIP_CMD_SUBMIT`, `USBIP_CMD_UNLINK` | `CONDITIONAL` | Encode and parse 48-byte `usbip_header` URB tunneling frames (`USBIP_CMD_SUBMIT` `0x0001`, `USBIP_RET_SUBMIT` `0x0003`, `USBIP_CMD_UNLINK` `0x0002`, `USBIP_RET_UNLINK` `0x0004`), including Isochronous packet descriptor arrays, enabling hardware-free interoperability with the Linux kernel `vhci_hcd` driver | `src/usbip/usbip_server.cpp` | `tests/conformance/test_usbip.cpp` (`submit_and_unlink_urb`) | Not Implemented |
