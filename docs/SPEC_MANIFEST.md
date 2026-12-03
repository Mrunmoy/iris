# Iris USB Specification Manifest

Generated: `2026-11-30T10:36:39Z` by `tools/fetch_specs.py`.

Accepted documents use official sources, except USB-1.1, which uses an archived capture of the official USB-IF URL. Provenance describes the recorded acquisition URL, not independent authentication of cached bytes. Third-party mirrors are excluded from acquisition and listed separately. Structural checks and SHA-256 checksums do not establish provenance. Revision and publication-date text describe the primary local document, not the archive release date.

> **Redistribution Notice:** Downloaded specification PDFs and archives in `references/` are subject to USB-IF, Intel, Microsoft, and T10 copyright and adopter agreement terms. They are excluded from Git tracking via `.gitignore` and kept strictly for local specification-driven development and verification.

## Corpus Summary

- **Accepted specification packages structurally verified:** **73**
  - **Tier 1 — Initial USB 2.0 Implementation Corpus:** **58** specification packages
  - **Tier 2 — Future Architectural Consideration Corpus (USB 3.x / xHCI / Type-C / PD / USB4 / UAC 3.0 & 4.0):** **15** specification packages
- **Total verified local specification files (including extracted ECNs, errata, and subclass PDFs):** **335**
- **Restricted / membership-gated external standards documented:** **7**

---

## 1. Tier 1 — Specifications Required for Initial USB 2.0 Implementation

| Spec ID | Category | Title | Revision | Pub Date | Provenance | Metadata source | Org | Components | Status | Primary Local Path |
|---|---|---|---|---|---|---|---|---|---|---|
| `USB-1.1` | Core Specification | Universal Serial Bus Specification (including USB 1.1 Cable & Connector ECN) | Revision 1.1 | September 23, 1998 | archived-official | cover p1 | USB-IF (Compaq, Intel, Microsoft, NEC) | `core`, `link`, `transfers`, `ch9`, `hub`, `host`, `device` | `downloaded_and_verified` | `references/specs/core/usb-1_1/usb11.pdf` |
| `USB-2.0` | Core Specification & ECNs | Universal Serial Bus Specification Revision 2.0 Package (Core Spec, Chapter 9 Device Framework, Chapter 11 Hub, Errata, ECNs, Link Power Management, IAD, and OTG & Embedded Host Supplement) | Revision 2.0 | April 27, 2000 | official | cover p1 | USB-IF | `core`, `link`, `transfers`, `ch9`, `composite`, `lpm`, `hub`, `otg`, `host`, `device` | `downloaded_and_verified` | `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/usb_20.pdf` |
| `USB-OTG-2.0-AMEND` | OTG & Embedded Host | On-The-Go Supplement to the USB 2.0 Specification Adopters Agreement Amendment Letter | not stated in document | May 26, 2009 | official | letter p1 (supplement revision is not a letter revision) | USB-IF | `otg`, `host`, `device`, `hub` | `downloaded_and_verified` | `references/specs/otg/USB_OTG_v2.0_Amendment_final_052609.pdf` |
| `USB-IAD-CLASS-1.0` | Composite Devices & IAD | Interface Association Descriptor Device Class Code and Use Model | Revision 1.0 | July 23, 2003 | official | cover p1 | USB-IF | `ch9`, `composite`, `host`, `device`, `uvc`, `uac`, `cdc` | `downloaded_and_verified` | `references/specs/composite/iadclasscode_r10.pdf` |
| `USB-CRC-WP` | Core Protocol & Framing | Cyclic Redundancy Checks in USB | Draft | not stated in document | official | header p1; full document has no date | USB-IF | `core`, `link` | `downloaded_and_verified` | `references/specs/core/crcdes.pdf` |
| `USB-HC-EHCI-1.0` | Host Controller | Enhanced Host Controller Interface Specification for Universal Serial Bus | 1.0 | March 12, 2002 | official | cover p1 | Intel Corporation | `host`, `hal_ehci`, `transfers`, `hub` | `downloaded_and_verified` | `references/specs/host_controller/ehci-specification-for-usb.pdf` |
| `USB-HC-EHCI-1.1-ADD` | Host Controller | Enhanced Host Controller Interface (EHCI) v1.1 Addendum | EHCI v1.1 Addendum | August 2008 | official | cover p1 | Intel Corporation | `host`, `hal_ehci`, `lpm` | `downloaded_and_verified` | `references/specs/host_controller/ehci-v1-1-addendum.pdf` |
| `USB-PHY-UTMI-1.05` | Transceiver & PHY Interface | USB 2.0 Transceiver Macrocell Interface (UTMI) Specification | Version 1.05 | 3/29/2001 | official | cover p1 | Intel Corporation | `pal`, `link`, `device`, `host` | `downloaded_and_verified` | `references/specs/phy/usb2-transceiver-macrocell-interface-specification.pdf` |
| `USB-HOST-USBDI-1.0` | Host Software Architecture | Open Universal Serial Bus Driver Interface (OpenUSBDI) Specification | Revision 1.0 | July 17, 2000 | official | cover p1 | USB-IF (Intel, Microsoft) | `host`, `usbd` | `downloaded_and_verified` | `references/specs/host_controller/usbdi10.pdf` |
| `USB-MSC-OVERVIEW-1.4` | Mass Storage Class (MSC) | Universal Serial Bus Mass Storage Class Specification Overview | Revision 1.4 | February 19, 2010 | official | cover p1 | USB-IF | `msc`, `msc_bot`, `msc_uasp`, `scsi` | `downloaded_and_verified` | `references/specs/msc/Mass_Storage_Specification_Overview_v1.4_2-19-2010.pdf` |
| `USB-MSC-BOT-1.0` | Mass Storage Class (MSC) | Universal Serial Bus Mass Storage Class Bulk-Only Transport (BOT) | Revision 1.0 | September 31, 1999 | official | cover p1 | USB-IF | `msc`, `msc_bot`, `scsi` | `downloaded_and_verified` | `references/specs/msc/usbmassbulk_10.pdf` |
| `USB-MSC-UASP-1.0` | Mass Storage Class (MSC) | Universal Serial Bus Mass Storage Class — USB Attached SCSI Protocol (UASP) | Revision 1.0 | June 24, 2009 | official | cover p1 | USB-IF | `msc`, `msc_uasp`, `scsi` | `downloaded_and_verified` | `references/specs/msc/usb-msc-uasp-1_0/uasp_1_0/UASP Rev 1.0.pdf` |
| `USB-MSC-UASP-BOOT-1.0` | Mass Storage Class (MSC) | Universal Serial Bus Mass Storage Class — USB Attached SCSI Protocol (UASP) Bootability Specification | Revision 1.0 | March 04, 2013 | official | cover p1 | USB-IF | `msc`, `msc_uasp`, `scsi` | `downloaded_and_verified` | `references/specs/msc/usb-msc-uasp-boot-1_0/UASP Bootability Rev 1_0/UASP Bootability Rev 1.0.pdf` |
| `USB-MSC-BOOT-1.0` | Mass Storage Class (MSC) | Universal Serial Bus Mass Storage Class Bootability Specification | Revision 1.0 | October 25, 2004 | official | cover p1 | USB-IF | `msc`, `msc_bot`, `scsi` | `downloaded_and_verified` | `references/specs/msc/usb_msc_boot_1.0.pdf` |
| `USB-MSC-CBI-1.1` | Mass Storage Class (MSC) | Universal Serial Bus Mass Storage Class Control/Bulk/Interrupt (CBI) Transport | Revision 1.1 | June 23, 2003 | official | cover p1 | USB-IF | `msc` | `downloaded_and_verified` | `references/specs/msc/usb_msc_cbi_1.1.pdf` |
| `USB-MSC-UFI-1.0` | Mass Storage Class (MSC) | Universal Serial Bus Mass Storage Class UFI Command Specification | Revision 1.0 | December 14, 1998 | official | cover p1 | USB-IF | `msc`, `scsi` | `downloaded_and_verified` | `references/specs/msc/usbmass-ufi10.pdf` |
| `T10-SCSI-OPCODES` | SCSI Commands (SPC / SBC) | SCSI Operation Codes — Numeric Sorted Listing (SPC / SBC Normative Opcode Table) | not stated in document | 5/26/15 | official | text header lines 1-5 | INCITS Technical Committee T10 | `scsi`, `msc_bot`, `msc_uasp` | `downloaded_and_verified` | `references/specs/scsi/t10_scsi_op_num.txt` |
| `T10-SCSI-ASC` | SCSI Commands (SPC / SBC) | SCSI Additional Sense Code (ASC/ASCQ) Assignments — Numeric Sorted Listing | not stated in document | Thu Nov 28 2024 at 17:41 | official | text header lines 1-5 | INCITS Technical Committee T10 | `scsi`, `msc_bot`, `msc_uasp` | `downloaded_and_verified` | `references/specs/scsi/t10_scsi_asc_num.txt` |
| `USB-CDC-1.2-PACKAGE` | Communications Device Class (CDC) | Universal Serial Bus Class Definitions for Communications Devices (CDC 1.2 Core with Errata & ECN through Apr 3, 2025, PSTN/ACM 1.2, ECM 1.2, ATM 1.2, ISDN 1.2, and WMC 1.1) | Revision 1.2 with Errata and ECN through April 3, 2025 | April 3, 2025 | official | cover p1 (consolidation cutoff) | USB-IF | `cdc`, `cdc_acm`, `cdc_ecm`, `composite` | `downloaded_and_verified` | `references/specs/cdc/usb-cdc-1_2-package/CDC1.2_WMC1.1_012011/CDC120_with_Errata_and_ECN_through_Apr_3_2025.pdf` |
| `USB-CDC-1.2-ERRATA-2012` | Communications Device Class (CDC) | Errata for USB Class Definitions for Communications Devices (CDC 1.2 and WMC 1.1) | Revision 1.2 | December 6, 2012 | official | cover p1 | USB-IF | `cdc`, `cdc_acm`, `cdc_ecm` | `downloaded_and_verified` | `references/specs/cdc/usb-cdc-1_2-errata-2012/2012-08-02-CDC120_errata.pdf` |
| `USB-CDC-NCM-1.0` | Communications Device Class (CDC) | Universal Serial Bus Communications Class Subclass Specification for Network Control Model Devices | Revision 1.0 (Errata 1) | November 24, 2010 | official | cover p1 | USB-IF | `cdc`, `cdc_ncm` | `downloaded_and_verified` | `references/specs/cdc/usb-cdc-ncm-1_0/NCM10_012011/NCM10/NCM10-20101124-track.pdf` |
| `USB-CDC-NCM-1.1` | Communications Device Class (CDC) | Universal Serial Bus Communications Class Subclass Specification for Network Control Model Devices (with mDNS/TCPKA Supplement) | Revision 1.1 | February 5, 2026 | official | cover p1 | USB-IF | `cdc`, `cdc_ncm` | `downloaded_and_verified` | `references/specs/cdc/usb-cdc-ncm-1_1/NCM11_20260205/NCM11_20260205.pdf` |
| `USB-CDC-EEM-1.0` | Communications Device Class (CDC) | Universal Serial Bus Communications Class Subclass Specification for Ethernet Emulation Model Devices | Revision 1.0 | February 2, 2005 | official | cover p1 | USB-IF | `cdc`, `cdc_eem` | `downloaded_and_verified` | `references/specs/cdc/CDC_EEM10.pdf` |
| `USB-CDC-MBIM-1.0` | Communications Device Class (CDC) | Universal Serial Bus Communications Class Subclass Specification for Mobile Broadband Interface Model | Revision 1.0 Errata-1 | May 1, 2013 | official | cover p1 | USB-IF | `cdc`, `cdc_ncm` | `downloaded_and_verified` | `references/specs/cdc/usb-cdc-mbim-1_0/MBIM10Errata1/MBIM v1 0 - errata-1.pdf` |
| `MS-RNDIS` | RNDIS Networking | [MS-RNDIS]: Remote Network Driver Interface Specification (RNDIS) Protocol | 5.0 | Thursday, May 1, 2014 | official | revision summary p3; release footer p1 (history lists 05/15/2014) | Microsoft Corporation | `rndis`, `cdc`, `composite` | `downloaded_and_verified` | `references/specs/rndis/MS-RNDIS.pdf` |
| `USB-HID-1.11` | Human Interface Device (HID) | Device Class Definition for Human Interface Devices (HID) | Version 1.11 | 5/27/01 | official | cover p1 (footer also states 6/27/01) | USB-IF | `hid`, `hid_report`, `hid_boot` | `downloaded_and_verified` | `references/specs/hid/hid1_11.pdf` |
| `USB-HUT-1.7` | Human Interface Device (HID) | HID Usage Tables for Universal Serial Bus (HUT) | Version 1.7 | January 26, 2026 | official | cover p1; revision history p4 | USB-IF | `hid`, `hid_report`, `hid_usages` | `downloaded_and_verified` | `references/specs/hid/hut1_7.pdf` |
| `USB-HUT-1.5` | Human Interface Device (HID) | HID Usage Tables for Universal Serial Bus (HUT) — Baseline v1.5 Snapshot | Version 1.5 | January 26, 2024 | official | cover p1; revision history p4 | USB-IF | `hid`, `hid_usages` | `downloaded_and_verified` | `references/specs/hid/hut1_5.pdf` |
| `USB-HID-PID-1.01` | Human Interface Device (HID) | Device Class Definition for Physical Interface Devices (PID) | Version 1.0 | 9/8/99 | official | cover p1 | USB-IF | `hid` | `downloaded_and_verified` | `references/specs/hid/pid1_01_0.pdf` |
| `USB-UVC-1.1` | Video Class (UVC) | Universal Serial Bus Device Class Definition for Video Devices (UVC 1.1 Core, Transport, Uncompressed, MJPEG, Frame-Based, Stream-Based, DV, MPEG-2 TS, and H.264 Payload Specifications) | Revision 1.1 | June 1, 2005 | official | cover p1 | USB-IF | `uvc`, `composite`, `transfers` | `downloaded_and_verified` | `references/specs/uvc/usb-uvc-1_1/USB Video Class 1_1/USB_Video_Class_1.1.pdf` |
| `USB-UVC-1.5` | Video Class (UVC) | Universal Serial Bus Device Class Definition for Video Devices (UVC 1.5 Core, Transport, Uncompressed, MJPEG, Frame-Based, Stream-Based, DV, MPEG-2 TS, H.264, and VP8 Payload Specifications) | Revision 1.5 | August 9, 2012 | official | cover p1 | USB-IF | `uvc`, `composite`, `transfers` | `downloaded_and_verified` | `references/specs/uvc/usb-uvc-1_5/USB Video Class 1_5/UVC 1.5 Class specification.pdf` |
| `USB-UAC-1.0` | Audio Class (UAC) | Universal Serial Bus Device Class Definition for Audio Devices | Release 1.0 | March 18, 1998 | official | cover p1 | USB-IF | `uac`, `uac1`, `transfers` | `downloaded_and_verified` | `references/specs/uac/audio10.pdf` |
| `USB-UAC-1.0-FRMTS` | Audio Class (UAC) | Universal Serial Bus Device Class Definition for Audio Data Formats | Release 1.0 | March 18, 1998 | official | cover p1 | USB-IF | `uac`, `uac1` | `downloaded_and_verified` | `references/specs/uac/frmts10.pdf` |
| `USB-UAC-1.0-TERMT` | Audio Class (UAC) | Universal Serial Bus Device Class Definition for Terminal Types | Release 1.0 | March 18, 1998 | official | cover p1 | USB-IF | `uac`, `uac1` | `downloaded_and_verified` | `references/specs/uac/termt10.pdf` |
| `USB-UAC-2.0-PACKAGE` | Audio Class (UAC) | Universal Serial Bus Device Class Definition for Audio Devices (Audio 2.0 Core, Audio Data Formats 2.0, and Terminal Types 2.0) | Release 2.0 | May 31, 2006 | official | cover p1 | USB-IF | `uac`, `uac2`, `composite`, `transfers` | `downloaded_and_verified` | `references/specs/uac/usb-uac-2_0-package/Audio2.0 final/Audio20 final.pdf` |
| `USB-UAC-2.0-CONSOLIDATED-2026` | Audio Class (UAC) | Universal Serial Bus Device Class Definition for Audio Devices Release 2.0 with Errata and ECN through September 14, 2026 | Release 2.0 with Errata and ECN through September 14, 2026 | September 2026 | official | cover p1 (cutoff September 14, 2026) | USB-IF | `uac`, `uac2`, `composite`, `transfers` | `downloaded_and_verified` | `references/specs/uac/Audio2_with_Errata_and_ECN_through_Sep_14_2026.pdf` |
| `USB-MIDI-1.0` | Audio Class (UAC) / MIDI | Universal Serial Bus Device Class Definition for MIDI Devices | Release 1.0 | Nov 1, 1999 | official | cover p1 | USB-IF | `uac`, `midi` | `downloaded_and_verified` | `references/specs/uac/midi10.pdf` |
| `USB-MIDI-2.0` | Audio Class (UAC) / MIDI | Universal Serial Bus Device Class Definition for MIDI Devices | Release 2.0 | May 5, 2020 | official | cover p1 | USB-IF | `uac`, `midi` | `downloaded_and_verified` | `references/specs/uac/USB_MIDI_v2_0.pdf` |
| `USB-DFU-1.1` | Device Firmware Upgrade (DFU) | Universal Serial Bus Device Class Specification for Device Firmware Upgrade | Version 1.1 | Aug 5, 2004 | official | cover p1 | USB-IF | `dfu`, `ch9`, `transfers` | `downloaded_and_verified` | `references/specs/dfu/DFU_1.1.pdf` |
| `LINUX-USBIP` | USB/IP & Tunneling | USB/IP Protocol Specification | not stated in document | not stated in document | official | RST header; no document revision/date (wire version is separate) | Linux Kernel Organization (kernel.org) | `usbip`, `host`, `device`, `sim` | `downloaded_and_verified` | `references/specs/tunneling/usbip_protocol.rst` |
| `USB-MAUSB-1.0A` | USB/IP & Tunneling | Media Agnostic USB (MA-USB) Specification | Release 1.0a | July 29, 2015 | official | cover p1 | USB-IF | `usbip`, `tunneling` | `downloaded_and_verified` | `references/specs/tunneling/usb-mausb-1_0a/Media Agnostic USB v1.0a/MA USB v1.0a-final.pdf` |
| `USB-CTS-BUNDLE-2026` | Compliance & Interoperability Testing | USB-IF Command Verifier & Class Compliance Test Specifications Bundle (USBCV Chapter 9, MSC 1.1a, UASP 0.9b, UVC 1.1 & 1.5, UAC 3.0 1.10, USB 3.2 CV 1.22, USB 3.2 Hub 1.21, xHCI 1.21, Billboard 1.1, Type-C Bridge 1.02) | Revision 1.42 | June 19, 2019 | official | cover p1 (running header also states 7/10/2019) | USB-IF | `conformance`, `ch9`, `hub`, `msc_bot`, `msc_uasp`, `uvc`, `uac` | `downloaded_and_verified` | `references/specs/compliance/usb-cts-bundle-2026/USBCVSpec.pdf` |
| `USB-CTS-TEST-PROC-1.3` | Compliance & Interoperability Testing | USB-IF Compliance Program Test Procedure | Revision 1.3 | February 2004 | official | cover p1 | USB-IF | `conformance`, `ch9`, `hub`, `host`, `device` | `downloaded_and_verified` | `references/specs/compliance/USB-IFTestProc1_3.pdf` |
| `USB-CTS-2.0-MATRIX` | Compliance & Interoperability Testing | USB 2.0 Compliance Test Matrix | not stated in document | not stated in document | official | entire document p1 | USB-IF | `conformance`, `ch9`, `hub`, `host`, `device` | `downloaded_and_verified` | `references/specs/compliance/USB_2.0_Test_Matrix.pdf` |
| `USB-CTS-2.0-ELEC-1.08` | Compliance & Interoperability Testing | USB 2.0 Electrical Compliance Test Specification | Version 1.08 | April 2026 | official | cover p1 | USB-IF | `conformance`, `link`, `pal` | `downloaded_and_verified` | `references/specs/compliance/USB2_Electrical_Compliance_Specification_v1.08.pdf` |
| `USB-CTS-EHSET-1.01` | Compliance & Interoperability Testing | Embedded High-Speed Host Electrical Test Procedure | Revision 1.01 | May 5, 2006 | official | cover p1 | USB-IF | `conformance`, `host`, `otg` | `downloaded_and_verified` | `references/specs/compliance/EHSET_v1.01.pdf` |
| `USB-CTS-OTGEH-1.2` | Compliance & Interoperability Testing | USB On-The-Go and Embedded Host Compliance Plan for the USB 2.0 Specification | Version 1.2 | July 27, 2012 | official | cover p1 | USB-IF | `conformance`, `otg`, `host`, `device` | `downloaded_and_verified` | `references/specs/compliance/otgeh_compliance_plan_1_2.pdf` |
| `USB-CTS-TARGETED-HOST-1.0` | Compliance & Interoperability Testing | Targeted Host Compliance Test Specification | 1.00 | Feb 27, 2019 | official | cover p1 | USB-IF | `conformance`, `host`, `otg` | `downloaded_and_verified` | `references/specs/compliance/Targeted_Host_Compliance_Test_Specification_v1.00.pdf` |
| `USB-CTS-MBIM-1.0` | Compliance & Interoperability Testing | Universal Serial Bus Communications Class MBIM Compliance Test Specification | Revision 1.0 | February 7, 2013 | official | cover p1 | USB-IF | `conformance`, `cdc`, `cdc_ncm` | `downloaded_and_verified` | `references/specs/compliance/MBIM-Compliance-1.0.pdf` |
| `RFC-2119` | Normative Requirement Keywords | Key words for use in RFCs to Indicate Requirement Levels | Request for Comments: 2119 | March 1997 | official | text header p1 | IETF | `all`, `conformance` | `downloaded_and_verified` | `references/specs/normative_keywords/rfc2119.txt` |
| `RFC-8174` | Normative Requirement Keywords | Ambiguity of Uppercase vs Lowercase in RFC 2119 Key Words | Request for Comments: 8174 | May 2017 | official | text header p1 | IETF | `all`, `conformance` | `downloaded_and_verified` | `references/specs/normative_keywords/rfc8174.txt` |
| `MS-OS-2.0-DESC` | Vendor & Platform Descriptors | Microsoft OS 2.0 Descriptors Specification | 1 | July, 2018 | official | docProps/core.xml cp:revision (package revision); document header (date) | Microsoft Corporation | `ch9`, `composite`, `rndis`, `device` | `downloaded_and_verified` | `references/specs/vendor/MS_OS_2_0_desc.docx` |
| `USB-BC-1.2` | Power & Battery Charging | Battery Charging Specification (including Errata) | Revision 1.2 | March 15, 2012 | official | cover p1 | USB-IF | `pal`, `link`, `otg` | `downloaded_and_verified` | `references/specs/power/usb-bc-1_2/BCv1.2_070312/BCv1.2_070312/BC1.2 plus errata 2012-3-15.pdf` |
| `USB-PRINTER-1.1` | Companion Device Classes | Universal Serial Bus Device Class Definition for Printing Devices | Version 1.1 | January 2000 | official | cover p1 | USB-IF | `class_printer` | `downloaded_and_verified` | `references/specs/companion_classes/usbprint11a021811.pdf` |
| `USB-CCID-1.1` | Companion Device Classes | Specification for Integrated Circuit(s) Cards Interface Devices (CCID) | Revision 1.1 | April 22rd, 2005 | official | cover p1 | USB-IF | `class_ccid` | `downloaded_and_verified` | `references/specs/companion_classes/DWG_Smart-Card_CCID_Rev110.pdf` |
| `USB-TMC-1.0` | Companion Device Classes | Universal Serial Bus Test and Measurement Class Specification (USBTMC) & USB488 Subclass | Revision 1.0 | April 14, 2003 | official | cover p1 | USB-IF | `class_tmc` | `downloaded_and_verified` | `references/specs/companion_classes/usb-tmc-1_0/USBTMC_1_00.pdf` |
| `USB-MTP-1.1` | Companion Device Classes | Universal Serial Bus Media Transfer Protocol (MTP) Specification | Revision 1.1 | April 6th, 2011 | official | cover p1 | USB-IF | `class_mtp` | `downloaded_and_verified` | `references/specs/companion_classes/usb-mtp-1_1/MTPv1_1/MTPforUSB-IFv1.1.pdf` |
| `USB-DEBUG-1.0` | Companion Device Classes | Universal Serial Bus Debug Class Specification | Revision 1.0 | July 14, 2015 | official | cover p1 | USB-IF | `debug` | `downloaded_and_verified` | `references/specs/companion_classes/usb_debug_class_rev_1_0_final_0.pdf` |

## 2. Tier 2 — Specifications Retained for Future Architectural Consideration

These specifications govern SuperSpeed USB 3.x, xHCI, eUSB2, USB Type-C, USB Power Delivery, USB4, and UAC 3.0/4.0 so that Iris's core abstractions, descriptor parsers, PAL/HAL boundaries, and request/transfer lifecycles remain forward-compatible without architectural rework.

| Spec ID | Category | Title | Revision | Pub Date | Provenance | Metadata source | Org | Components | Status | Primary Local Path |
|---|---|---|---|---|---|---|---|---|---|---|
| `USB-3.2` | Future Core Architecture (USB 3.x) | Universal Serial Bus 3.2 Specification (Revision 1.1 with ECNs) | Revision 1.1 | June 2022 | official | cover p1 | USB-IF | `future_usb3`, `ch9`, `hub`, `msc_uasp` | `downloaded_and_verified` | `references/specs/future_usb3/usb-3_2/usb_32_202206/usb_32_202206/USB 3.2 Revision 1.1.pdf` |
| `USB-OTG-EH-3.0` | Future Core Architecture (USB 3.x) | On-The-Go and Embedded Host Supplement to the USB Revision 3.0 Specification | Revision 1.1 | May 10, 2012 | official | cover p1 | USB-IF | `future_usb3`, `otg` | `downloaded_and_verified` | `references/specs/future_usb3/usb_otg_and_eh_3-0_release_1_1_10may2012.pdf` |
| `USB-EUSB2-1.2` | Future PHY Architecture (eUSB2) | Embedded USB2 (eUSB2) Physical Layer Supplement to the USB Revision 2.0 Specification (with V2.0 Supplement) | Revision 1.2 | 15 November 2021 | official | cover p1; revision history p10 | USB-IF | `future_eusb2`, `pal` | `downloaded_and_verified` | `references/specs/future_eusb2/usb-eusb2-1_2/eUSB2/eUSB2_1p2_20211217.pdf` |
| `USB-HC-XHCI-1.2B` | Future Host Controller (xHCI) | eXtensible Host Controller Interface for Universal Serial Bus (xHCI) Requirements Specification | Revision 1.2b | April 2023 | official | cover p1 | Intel Corporation | `future_xhci`, `host` | `downloaded_and_verified` | `references/specs/future_xhci/625472_xHCI_Rev1_2b.pdf` |
| `USB-HC-XHCI-2.0` | Future Host Controller (xHCI) | eXtensible Host Controller Interface for Universal Serial Bus (xHCI) Requirements Specification | Revision 2.0 | October 2025 | official | cover p1 | Intel Corporation | `future_xhci`, `host` | `downloaded_and_verified` | `references/specs/future_xhci/xHCI__Rev2.0.pdf` |
| `USB-TYPEC-2.5` | Future Architecture (USB Type-C) | USB Type-C Cable and Connector Specification | Release 2.5 | March 2026 | official | cover p1 | USB-IF | `future_typec`, `future_pd` | `downloaded_and_verified` | `references/specs/future_typec/usb-typec-2_5/USB Type-C 2.5 Release 202603/USB Type-C Spec R2.5 - March 2026.pdf` |
| `USB-TCPCI-2.0-1.3` | Future Architecture (USB Type-C) | Universal Serial Bus Type-C Port Controller Interface Specification | Revision 2.0, Version 1.3 | January 2022 | official | cover p1 | USB-IF | `future_typec`, `future_pd` | `downloaded_and_verified` | `references/specs/future_typec/USB_TCPCI_R2_V1p3_30122_CLEAN.pdf` |
| `USB-UCSI-3.2` | Future Architecture (USB Type-C) | USB Type-C Connector System Software Interface (UCSI) Specification | Revision 3.2 RC1 | 09/22/2026 | official | cover p1 | USB-IF | `future_typec`, `future_pd` | `downloaded_and_verified` | `references/specs/future_typec/usb-ucsi-3_2/USB Type-C Connector System Software Interface Revision_3.2 OR Clean.pdf` |
| `USB-PD-3.3` | Future Architecture (USB Power Delivery) | Universal Serial Bus Power Delivery Specification (Revision 3.3 v1.0, Companion R2.0 v1.3, R3.2 v1.2, and ECNs) | Release 3.3, Version 1.0 | October 16, 2026 | official | cover p1 | USB-IF | `future_pd`, `future_typec` | `downloaded_and_verified` | `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0_2026_10_16.pdf` |
| `USB4-2.0` | Future Architecture (USB4) | Universal Serial Bus 4 (USB4) Specification Version 2.0 Package (Core Spec, Connection Manager Guide 2.0, Inter-Domain Service 2.0, DROM, DVSEC 1.0, Retimer 2.0, and V1/V2 ECNs) | Version 2.0 | November 2025 | official | cover p1 | USB-IF | `future_usb4`, `tunneling` | `downloaded_and_verified` | `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 Specification 2.0 November 2025 - CLEAN.pdf` |
| `USB-UAC-3.0` | Future Audio Class (UAC 3.0 / 4.0) | Universal Serial Bus Device Class Definition for Audio Devices Release 3.0 (with Errata & Basic Audio Device 3.0) | Release 3.0-Errata | April 05, 2019 | official | cover p1 | USB-IF | `future_uac3`, `uac` | `downloaded_and_verified` | `references/specs/future_uac/usb-uac-3_0/USB Audio v3.0/Audio30-Errata.pdf` |
| `USB-UAC-4.0` | Future Audio Class (UAC 3.0 / 4.0) | Universal Serial Bus Device Class Definition for Audio Devices Release 4.0 with Errata and ECN through October 9, 2026 | Release 4.0 with Errata and ECN through October 9, 2026 | April 2023 | official | cover p1 (cutoff October 9, 2026) | USB-IF | `future_uac4`, `uac` | `downloaded_and_verified` | `references/specs/future_uac/usb-uac-4_0/USB Audio v4.0_0/USB Audio v4.0/Audio4_with_Errata_and ECN_through_October_09_2026.pdf` |
| `USB-BILLBOARD-1.2.2` | Future Architecture (USB Type-C / Alt Mode) | Universal Serial Bus Device Class Definition for Billboard Devices | Revision 1.2.2 | January 29, 2021 | official | cover p1 | USB-IF | `future_typec`, `ch9` | `downloaded_and_verified` | `references/specs/future_typec/usb-billboard-1_2_2/USB Billboard Rev 1.2.2 20210209/USB Billboard Revision 1.2.2 - CLEAN.pdf` |
| `USB-CTS-3.2-INTEROP-1.04` | Future Compliance & Interoperability | USB 3.2 Interoperability Testing with USB Type-C | Revision 1.04 | June 2025 | official | cover p1 | USB-IF | `conformance`, `future_usb3` | `downloaded_and_verified` | `references/specs/future_compliance/3.2_Interoperability_Testing_v1.04_w_USB_Type-C.pdf` |
| `USB-CTS-XHCI-BACKCOMPAT-1.7` | Future Compliance & Interoperability | xHCI Backwards Compatibility Interoperability Testing Procedure | Revision 1.7 | June 2016 | official | cover p1 | USB-IF | `conformance`, `future_xhci`, `host` | `downloaded_and_verified` | `references/specs/future_compliance/xHCI_Backwards_Compatibility_Testing_v1_7.pdf` |

## 3. Extracted Normative Documents & ECN Inventory (Key Multi-File Packages)

Multi-document archives from USB-IF are automatically extracted and verified under `references/specs/`:

### `USB-1.1` — Universal Serial Bus Specification (including USB 1.1 Cable & Connector ECN) (3 extracted files)

| Extracted File | Bytes | SHA-256 |
|---|---:|---|
| `references/specs/core/usb-1_1/Readme.txt` | 434 | `6a71ee36493f7022fc5544e127036dc593424709b66554c4b131765d2b94fe43` |
| `references/specs/core/usb-1_1/USBCableECN_final.pdf` | 34,735 | `1a416ac6c74acd143b888c2f2af04decdb2cd4f8fafda3281ecfd77bafbe7826` |
| `references/specs/core/usb-1_1/usb11.pdf` | 2,021,447 | `eb7632510f087e6b57f212e456f8377d6747901cb6d30a7d6baae4d193ecbaba` |

### `USB-2.0` — Universal Serial Bus Specification Revision 2.0 Package (Core Spec, Chapter 9 Device Framework, Chapter 11 Hub, Errata, ECNs, Link Power Management, IAD, and OTG & Embedded Host Supplement) (37 extracted files)

| Extracted File | Bytes | SHA-256 |
|---|---:|---|
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/2002_05_28_errata.pdf` | 176,056 | `0d5d8aa0128ae08c78928765da3ab10d6ec913732e13f5357ed085a5ceabf481` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/5V Short Circuit Withstand ECN.pdf` | 25,950 | `db641c18e53c776feae8856d8cbf4e6c43c5edc97286ea53861ae8376106577a` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/Connect Timing ECN.pdf` | 171,397 | `31528541e9d829b1401fd0c747829012c56e6d6d6b12d8f1591ff4cb6549b73b` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/Device Capacitance ECN.pdf` | 14,057 | `a6a8213b57001e3397e9376a287c09c882d9870ac1ef465465104321385a24d1` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/Disconnect_Supplement_HSIC_v1.0_18Sep2013.pdf` | 79,646 | `d4b8c631a398500b7dca32eb9aa8bcce1fc207d49b8629eb15c28b6f67b3e658` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/ECN for Core Spec TEST_MODE selector values.pdf` | 23,174 | `12fe237ad69f8d217892f4b48a7f64d022f2f73e71fce8996e8638b5058cc68b` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/HSIC_ECN_21May2012.pdf` | 89,452 | `952820684e44974256cafdb551f9e75ba32360ac2346f84e1da41c91ded65120` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/High Speed Inter-Chip_1_0 final.pdf` | 157,694 | `78d0ba51e31ee86fdfb572c78baaabcb9999468a4e8b39aa805b28b59d2e8e74` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/Inter-Chip USB Supplement to the USB 2.0 Specification_1.0.pdf` | 353,949 | `7ebdc280f47cf61bc1e44b2dc41f043d22d3715d510027acaea20a6e72329468` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/InterfaceAssociationDescriptor_ecn.pdf` | 142,347 | `494239252b46aed214ef4a22828c0a623b0ec0dac812ef249dc49a1d995c08a7` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/Micro-USB_final/Clarification on the Chamfer on USB 2 0 Micro Connectors ECN .pdf` | 134,738 | `ef89fce875fdd83eab3b61dd1e5b50e064a3b2210f1de884dc3725fc58d96220` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/Micro-USB_final/Maximum Unmating Force Value Definition to USB 2 0 Micro Connectors ECN.pdf` | 61,931 | `6898cc4b19ea3b95fd5a2d5de3e5933ebfe6f85f6857f082d442174121eb7b55` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/Micro-USB_final/Micro-USB Cables and Connectors ADOPTERS AGREEMENT - Device Class Spec.pdf` | 27,172 | `c5c48c7a6758b3850ff8486726c7069dcc4c8c2278fd559bca3966c997869f8b` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/Micro-USB_final/Micro-USB ECN for Cable R3.pdf` | 39,511 | `e71ada26e09018a1aa679ef0184dc0443a38e9b09a43a4d0df263597c1781635` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/Micro-USB_final/Micro-USB_1_01.pdf` | 1,231,932 | `64157f55767eb32ab0d999e0ddff637744d0feaf316f05203826e7e0b0a9d883` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/Micro-USB_final/MicroUSB ECN.pdf` | 44,936 | `23e28803f42b533ea46c118d8e1c7a24ea654ca2301631a441cd517ef46ab16f` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/Micro-USB_final/XV-4687C ECN Proposal for Micro USB.pdf` | 415,253 | `3393cf4a7eaae39f291d8342f9bed78354e1be597f614d14a4af0f522737850e` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/Micro-USB_final/XV-4687C_Supplement Quad cable R1.pdf` | 268,535 | `531c5f79b57afe8d17df641f5d05e93da716c845873e29a8845313e6f029e35b` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/Suspend Current ECN.pdf` | 71,263 | `1e3375761a72c37eebd198e48bccf528a4bd153bc56cc124e1f88c72722d5019` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/USB 2 0 Material Change ECN.pdf` | 16,296 | `464ce303e918e5a7ab4dbcf34c8e2e7684549e2d083c7dcac2a3750a4a65dba3` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/USB 2.0 DCR ECN.pdf` | 925,068 | `af334155f70cf12ac9abe69b587b9144dab310da46962cbc2c211cd521c57825` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/USB 2.0 Double Isochronous IN ECN.pdf` | 328,798 | `687989bdf0b7be4076ff29e3094ccefb9600467e513791998a15b3d043df9771` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/USB 2.0 ECN VBUS Max Limit.pdf` | 49,944 | `9ea1f49b46f295e71e175d950ffaebd9edfd82f831787c40e74c2486d7773767` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/USB 2.0 Phase-Locked SOFs ECN.pdf` | 14,199 | `f466459b6af8dd7c3f2d6947fa94077da5c2f23882f32dc638971f74c211fb68` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/USB 2.0 eUSB2 Repeater ECN.pdf` | 245,754 | `1c382e61b389ef545c358517df297c687528ff21358eac11f0ed815d69818d04` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/USB 2_0 Adopters Agreement - PDF Submission Update 20230216.pdf` | 162,119 | `ee6f829e5b3f8fd8fc7b3c0250a4573cd5f525f869b215590409de0ee5c94e47` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/USB OTG and Embedded Host/USB OTG ECN/USB OTGEH ECN Maximum Vbus Voltage OTGEH2.0.1.1A.001.pdf` | 63,548 | `b5198de9e7af2bfd5a708b6e5259bf69fb728c529d96518a10a99bcc9a611278` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/USB OTG and Embedded Host/USB OTG v2.0_ Amendment final_052609.pdf` | 12,537 | `39bf293cdde1edc2b86734715a057593dfa9db7ea851b5eec765ca735d01855e` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/USB OTG and Embedded Host/USB_OTG_and_EH_2-0-version 1_1a.pdf` | 1,587,151 | `8498707ad9d0820cf0b58f0fd9298548c6633162c0594907efe7305a849cc5bc` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/USB2-LPM-Errata-final.pdf` | 506,487 | `824c06e7cc05cc189a8e0039d3c8dc39f82caf32f603c63363cb24a6efe205f7` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/USB2_LinkPowerMangement_ECN[final].pdf` | 991,241 | `9774dc93323695b44c7781d2bc18bdd4dddefb936c185eea9fa792d92a3bd75d` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/UnicodeECN.pdf` | 86,055 | `5964609e49fbd08d25deeceafdf4fe1e1cc0c6699493df3691e780010c73f7c1` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/ecn1-usb20-miniB-revd.pdf` | 981,022 | `051d8c81b51c31663af21c2fab1ce5e4610cd2d9348d3f46d97691351a3cfbc8` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/errata-092800-1207001.pdf` | 138,383 | `1b94cd1cf303bdf0aba75a76d6a9333a357fa4ad626a57a76d6f132cb1498f23` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/resistor_ecn.pdf` | 135,192 | `7d54e297fd8b79706a37912a899d20dca08d01861b940f4ebe2c11498d492e51` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/rnd_chmfr_ECNFINAL.pdf` | 62,267 | `03eb52b6603db492c4e543440aea0a0fe03b294fc99c3a24723abeaf90400d91` |
| `references/specs/core/usb-2_0/usb_20_20250603/usb_20_20240927/usb_20_20240927/usb_20.pdf` | 5,983,789 | `d39698a33486c399124af92bd02e4f978fd9a836b5cf4e52e6e4633eb1d89f61` |

### `USB-MSC-UASP-1.0` — Universal Serial Bus Mass Storage Class — USB Attached SCSI Protocol (UASP) (2 extracted files)

| Extracted File | Bytes | SHA-256 |
|---|---:|---|
| `references/specs/msc/usb-msc-uasp-1_0/uasp_1_0/UASP Rev 1.0.pdf` | 232,056 | `fd3f4c3a94fe7b2e65f245bd89c92f265555168fb35201018397141dcef9293e` |
| `references/specs/msc/usb-msc-uasp-1_0/uasp_1_0/UASPv1_0_ADOPTERS AGREEMENT - Device Class FINAL.pdf` | 25,554 | `81282662b5848800dcad2ac0c959ab643366a412e895814c1c46981ce6830d08` |

### `USB-MSC-UASP-BOOT-1.0` — Universal Serial Bus Mass Storage Class — USB Attached SCSI Protocol (UASP) Bootability Specification (2 extracted files)

| Extracted File | Bytes | SHA-256 |
|---|---:|---|
| `references/specs/msc/usb-msc-uasp-boot-1_0/UASP Bootability Rev 1_0/UASP Bootability Adopters Agreement - Device Class Spec.pdf` | 20,280 | `1345f8920e439a1f1becdacf46c559219f1fb5c3856cc0ce8e86cf3ed0cbebd2` |
| `references/specs/msc/usb-msc-uasp-boot-1_0/UASP Bootability Rev 1_0/UASP Bootability Rev 1.0.pdf` | 554,215 | `e1509ad093bb2071506bd28d40cbe9ac499afc3707173a115050b7e6ee73640f` |

### `USB-CDC-1.2-PACKAGE` — Universal Serial Bus Class Definitions for Communications Devices (CDC 1.2 Core with Errata & ECN through Apr 3, 2025, PSTN/ACM 1.2, ECM 1.2, ATM 1.2, ISDN 1.2, and WMC 1.1) (10 extracted files)

| Extracted File | Bytes | SHA-256 |
|---|---:|---|
| `references/specs/cdc/usb-cdc-1_2-package/CDC1.2_WMC1.1_012011/CDC1.2_WMC1.1 Errata_1 ADOPTERS AGREEMENT 012011.pdf` | 25,754 | `aee1b7f59f35183172b92bb675f2a10bafd24733d71ca3cfeca7f2e280ea2fbd` |
| `references/specs/cdc/usb-cdc-1_2-package/CDC1.2_WMC1.1_012011/CDC1.2_WMC1.1/WMC110.pdf/WMC110-20101103-track.pdf` | 825,747 | `8506ce45d8cb4324203f6307f7918384c816a5ffd4e32f41d08bc64082c23027` |
| `references/specs/cdc/usb-cdc-1_2-package/CDC1.2_WMC1.1_012011/CDC1.2_WMC1.1/WMC110.pdf/WMC110-Errata1.pdf` | 355,369 | `b084ff9684951270b08bd2e4f50d42d348c7663687da3da772788669621afe26` |
| `references/specs/cdc/usb-cdc-1_2-package/CDC1.2_WMC1.1_012011/CDC1.2_WMC1.1/usbcdc12/ATM120.pdf` | 412,907 | `8f527abf83cdc32d5475506be8810943a788b49e4cb3225bd75491fe5889322c` |
| `references/specs/cdc/usb-cdc-1_2-package/CDC1.2_WMC1.1_012011/CDC1.2_WMC1.1/usbcdc12/CDC120-20101103-track.pdf` | 445,689 | `38b18b25509dcc906b8dda2b1ac50e1997836f02ed629ad45205d21fe8342f8a` |
| `references/specs/cdc/usb-cdc-1_2-package/CDC1.2_WMC1.1_012011/CDC1.2_WMC1.1/usbcdc12/CDC120-Errata1.pdf` | 303,945 | `6e53f3e125b676c4a23a56dcbecffab21ab0bdcf7df58d12c9a4997049ebf9ec` |
| `references/specs/cdc/usb-cdc-1_2-package/CDC1.2_WMC1.1_012011/CDC1.2_WMC1.1/usbcdc12/ECM120.pdf` | 433,574 | `15c375ee1a846ac8ed735daf882ffe3adc8c0f0178ec56a41d45b74429b7e66d` |
| `references/specs/cdc/usb-cdc-1_2-package/CDC1.2_WMC1.1_012011/CDC1.2_WMC1.1/usbcdc12/ISDN120.pdf` | 788,966 | `a6426efc400ee1d46ab8d6b77694d685f0c8d29ad138b62c1d779f869539b838` |
| `references/specs/cdc/usb-cdc-1_2-package/CDC1.2_WMC1.1_012011/CDC1.2_WMC1.1/usbcdc12/PSTN120.pdf` | 692,699 | `61dff30af2c90d53e53b7de0fc8dc8b6e22f4128442f35abc341a434d49dae19` |
| `references/specs/cdc/usb-cdc-1_2-package/CDC1.2_WMC1.1_012011/CDC120_with_Errata_and_ECN_through_Apr_3_2025.pdf` | 510,690 | `fab226276df40c55019381ab5d58c59e800fe3c4452edfed4f0c9fbdf7d4d1fd` |

### `USB-CDC-1.2-ERRATA-2012` — Errata for USB Class Definitions for Communications Devices (CDC 1.2 and WMC 1.1) (5 extracted files)

| Extracted File | Bytes | SHA-256 |
|---|---:|---|
| `references/specs/cdc/usb-cdc-1_2-errata-2012/2012-07-31-WMC110_errata.pdf` | 1,245,640 | `7ceb580406610e4ae001ae25ffbc017e43a5ee3ecd1a111c2bd8588116766b07` |
| `references/specs/cdc/usb-cdc-1_2-errata-2012/2012-07-31-WMCErrata-1.pdf` | 408,280 | `cba05fa8a723fd38638d29912bb1c3505ca703ee0388028bac33f3d08c8e0d15` |
| `references/specs/cdc/usb-cdc-1_2-errata-2012/2012-08-02-CDC120_errata.pdf` | 736,389 | `a78447e4b648bfd769b3354c67bff8bfaeff08c751f311dabaa55bd857628095` |
| `references/specs/cdc/usb-cdc-1_2-errata-2012/2012-08-02-CDCErrata-1.pdf` | 440,347 | `f1dfb251e1cb57d15f4343781cbf8792c8ba3ae78de95531aa55db9186bd60f6` |
| `references/specs/cdc/usb-cdc-1_2-errata-2012/CDC1.2_WMC1.1 Errata_1 ADOPTERS AGREEMENT 012011.pdf` | 25,754 | `aee1b7f59f35183172b92bb675f2a10bafd24733d71ca3cfeca7f2e280ea2fbd` |

### `USB-CDC-NCM-1.0` — Universal Serial Bus Communications Class Subclass Specification for Network Control Model Devices (3 extracted files)

| Extracted File | Bytes | SHA-256 |
|---|---:|---|
| `references/specs/cdc/usb-cdc-ncm-1_0/NCM10_012011/NCM10/NCM10-20101124-track.pdf` | 568,925 | `baeeddf671f6a763a74cd9e516bf391af777d459a2e3c1cc620962186f4347d5` |
| `references/specs/cdc/usb-cdc-ncm-1_0/NCM10_012011/NCM10/NCM10-Errata1.pdf` | 426,549 | `a22ff0a7689c299630d9db602a1ff8a27a7df45d1403e3739228e268b641ad4c` |
| `references/specs/cdc/usb-cdc-ncm-1_0/NCM10_012011/NCM10/NCMv1_0Errata_1 ADOPTERS AGREEMENT 012011.pdf` | 25,535 | `935a8b24e8a2fb01901564301bc3875c0170f0b42dcd1db6507984f61381f5db` |

### `USB-CDC-NCM-1.1` — Universal Serial Bus Communications Class Subclass Specification for Network Control Model Devices (with mDNS/TCPKA Supplement) (12 extracted files)

| Extracted File | Bytes | SHA-256 |
|---|---:|---|
| `references/specs/cdc/usb-cdc-ncm-1_1/NCM11_20260205/Changes - NCM11_20250522 and NCM11_20260205.pdf` | 2,063,325 | `0e05d14b1fb2157fadc71e86326d74ce535ea00b13225671985c86e15df10aee` |
| `references/specs/cdc/usb-cdc-ncm-1_1/NCM11_20260205/NCM v1.1 ADOPTERS AGREEMENT - Device Class.pdf` | 119,524 | `a324a72d29b975d7a654d3999d32246ec6a96c9a0e5bd40be5d48c6fbb2e22a3` |
| `references/specs/cdc/usb-cdc-ncm-1_1/NCM11_20260205/NCM11-Errata_20260205.pdf` | 474,858 | `f76cbeae00f1cf2d7f984625a7245edfde181180bf35a8697c189e25df3329e3` |
| `references/specs/cdc/usb-cdc-ncm-1_1/NCM11_20260205/NCM11_20260205.pdf` | 1,674,449 | `765adfe2c709f84e49a957cb74ef85c03433a35bad0ed9086ec583c898da83a9` |
| `references/specs/cdc/usb-cdc-ncm-1_1/NCM11_20260205/mDNS TCPKA Supplemental Jan 2026/mdns-tcpka-captures-for-usb.pdf` | 3,215,409 | `befbae6f0d68d98c57371f8122f2c2eaa2ece90ad00563e11f47528cb6a474fd` |
| `references/specs/cdc/usb-cdc-ncm-1_1/NCM11_20260205/mDNS TCPKA Supplemental Jan 2026/mdns-tcpka-for-usb.pdf` | 955,844 | `f5b2bf6114b6c8a540fa6f1f027053644eeb3a3dc0738c7c04ae3cbdb14cc427` |
| `references/specs/cdc/usb-cdc-ncm-1_1/NCM11_20260205/mDNS TCPKA Supplemental Jan 2026/mdns-tcpka-supplemental-toc.txt` | 1,547 | `b4d965a379ef3cc03c608dc50917db2aeeb8e3ba38a73a968250073670ce4965` |
| `references/specs/cdc/usb-cdc-ncm-1_1/NCM11_20260205/mDNS TCPKA Supplemental Jan 2026/parse-rr-bin.py` | 5,924 | `62b69e56874bc9a5f144ffc707c949cd8542deb144c15991fea2a3dcf94d58ef` |
| `references/specs/cdc/usb-cdc-ncm-1_1/NCM11_20260205/mDNS TCPKA Supplemental Jan 2026/peer-tcpka-v4.pcap` | 30,764 | `332d53914549ff87f300bf25182ee1e09304edaa1814d255ba8a9234a9f578d6` |
| `references/specs/cdc/usb-cdc-ncm-1_1/NCM11_20260205/mDNS TCPKA Supplemental Jan 2026/peer-tcpka-v6.pcap` | 76,884 | `112053fefa194aac6b5b69659bbb0b41bf99e980d18603875a5f31d1ccd14646` |
| `references/specs/cdc/usb-cdc-ncm-1_1/NCM11_20260205/mDNS TCPKA Supplemental Jan 2026/tcpka-v4.rr` | 804 | `81af1622e3d7f2267f893a3a0d1771040e3e5964c78dc360452f0388282d78c3` |
| `references/specs/cdc/usb-cdc-ncm-1_1/NCM11_20260205/mDNS TCPKA Supplemental Jan 2026/tcpka-v6.rr` | 855 | `24187377b86d10a420887a0414c1bb6cfa5f27c04e83f496b5f270a8a48e463b` |

### `USB-CDC-MBIM-1.0` — Universal Serial Bus Communications Class Subclass Specification for Mobile Broadband Interface Model (3 extracted files)

| Extracted File | Bytes | SHA-256 |
|---|---:|---|
| `references/specs/cdc/usb-cdc-mbim-1_0/MBIM10Errata1/Compare-MBIM-v1.0-to-MBIM-v1.0-errata-1.pdf` | 1,519,976 | `b07d571d902b135afa7219acd5d85cd8b36bbf0164c18d4c88e6feaad7ff4f47` |
| `references/specs/cdc/usb-cdc-mbim-1_0/MBIM10Errata1/MBIM v1 0 - errata-1.pdf` | 3,089,126 | `83c3bfc17b2342225db76d6dec2d9a2e0a0dfca8230ee2c7f152ecbe7881bb82` |
| `references/specs/cdc/usb-cdc-mbim-1_0/MBIM10Errata1/MBIMv1.0 ADOPTERS AGREEMENT - Device Class Spec.pdf` | 25,655 | `1c42f0a6cc76e65f3747bcb41400289dfc04ce8730ebacf2eb17fb68f9472369` |

### `USB-UVC-1.1` — Universal Serial Bus Device Class Definition for Video Devices (UVC 1.1 Core, Transport, Uncompressed, MJPEG, Frame-Based, Stream-Based, DV, MPEG-2 TS, and H.264 Payload Specifications) (16 extracted files)

| Extracted File | Bytes | SHA-256 |
|---|---:|---|
| `references/specs/uvc/usb-uvc-1_1/USB Video Class 1_1/USB_Video_Class_1.1.pdf` | 1,886,612 | `8e966a7a550f355357ec96c08156b0137178225ddd1a197d8b58ae2e2782ac73` |
| `references/specs/uvc/usb-uvc-1_1/USB Video Class 1_1/USB_Video_Example 1.1.pdf` | 1,648,450 | `66239aec2181da1ed40b260893a479daca5946bed5e10557f297e53307358d15` |
| `references/specs/uvc/usb-uvc-1_1/USB Video Class 1_1/USB_Video_FAQ_1.1.pdf` | 678,344 | `630f614aabe81d3e1473e4f3120193459bfb3dca3e3e82bc7e94f67c22952c15` |
| `references/specs/uvc/usb-uvc-1_1/USB Video Class 1_1/USB_Video_Identifiers_1.1.pdf` | 220,050 | `45fb107febaea515173b57268ebc8c1d0f00323be7512c0ab585396acadc4b49` |
| `references/specs/uvc/usb-uvc-1_1/USB Video Class 1_1/USB_Video_Payload_DV_1.1.pdf` | 403,527 | `fde459924ad60a87a8ae397cdcc56040959481b5ed63bc35717bb04bc6b0f458` |
| `references/specs/uvc/usb-uvc-1_1/USB Video Class 1_1/USB_Video_Payload_Frame_Based_1.1.pdf` | 321,320 | `de4062f22344ffb0d0107bc0539a22744ca60257a59798dfb8a9e77336b88bfe` |
| `references/specs/uvc/usb-uvc-1_1/USB Video Class 1_1/USB_Video_Payload_H 264_1 0.pdf` | 847,634 | `4d9dc769da6b2f6dc762a98ea201d02d299c2fb4dc82569c72d02cfe2a9640fd` |
| `references/specs/uvc/usb-uvc-1_1/USB Video Class 1_1/USB_Video_Payload_H 264_Compliance_1.0.pdf` | 253,105 | `4cc5d4eab54435845ece34f7996695ba38ab51972de864be7d865758f6338d3f` |
| `references/specs/uvc/usb-uvc-1_1/USB Video Class 1_1/USB_Video_Payload_H 264_FAQ_1.0.pdf` | 400,568 | `5139ae26bee7a49ceb35111db9c2329aa31a3a8ae53b131cbf3f31408cec5af4` |
| `references/specs/uvc/usb-uvc-1_1/USB Video Class 1_1/USB_Video_Payload_MJPEG_1.1.pdf` | 329,304 | `ce5be9b2d4612c933e3868aae0b389e859bee78da6382b1c00d1caea04a6defb` |
| `references/specs/uvc/usb-uvc-1_1/USB Video Class 1_1/USB_Video_Payload_MPEG-2_TS_1.1.pdf` | 308,572 | `a7ed324b65c15a9dcbd166365b9de3b10675ff532eacb491ac573cfe173d559a` |
| `references/specs/uvc/usb-uvc-1_1/USB Video Class 1_1/USB_Video_Payload_Stream_Based_1.1.pdf` | 272,194 | `1357bdf34a61b0f8947deda5188d346a30ecc4197a475d35df55d87d0bc26591` |
| `references/specs/uvc/usb-uvc-1_1/USB Video Class 1_1/USB_Video_Payload_Uncompressed_1.1.pdf` | 334,754 | `ff66f86e4f384333bc63080716b5821e7610df876182ec35630c12c189bc615e` |
| `references/specs/uvc/usb-uvc-1_1/USB Video Class 1_1/USB_Video_Transport_1.1.pdf` | 430,258 | `8687b8e29cf1ca4a60691a8322adce74b723e6bda6eb0d6bb205626745ff04f4` |
| `references/specs/uvc/usb-uvc-1_1/USB Video Class 1_1/UvcH264.h` | 8,526 | `3400919040273912441bf2ed998d3593c56045e94e0540af21f63d770c3a2dc4` |
| `references/specs/uvc/usb-uvc-1_1/USB Video Class 1_1/Video_Payload_H264_09Aug2011_errata.pdf` | 486,054 | `090874b18512713b4cb7590b87665e6bc47eab61ca50d738e3828d73c644b003` |

### `USB-UVC-1.5` — Universal Serial Bus Device Class Definition for Video Devices (UVC 1.5 Core, Transport, Uncompressed, MJPEG, Frame-Based, Stream-Based, DV, MPEG-2 TS, H.264, and VP8 Payload Specifications) (13 extracted files)

| Extracted File | Bytes | SHA-256 |
|---|---:|---|
| `references/specs/uvc/usb-uvc-1_5/USB Video Class 1_5/USB_Video_Example 1.5.pdf` | 1,087,790 | `5f85d6cb1a08244bd743890fde0c2b5689f4d2eb91536f8fc282032f135e5a75` |
| `references/specs/uvc/usb-uvc-1_5/USB Video Class 1_5/USB_Video_FAQ_1.5.pdf` | 554,058 | `2a2e8b7c35fa0f5867ee9c5ebb2804b3fffecd2ee204a3fb5aea04cb9990ac8e` |
| `references/specs/uvc/usb-uvc-1_5/USB Video Class 1_5/USB_Video_Payload_DV_15.pdf` | 410,817 | `b19992ce4a1ecd42b3f01100f99e7e8bb84c4690a1335a6dc594144a6f6f32fd` |
| `references/specs/uvc/usb-uvc-1_5/USB Video Class 1_5/USB_Video_Payload_Frame_Based_1.5.pdf` | 339,042 | `4e46ae8e0ca4bda28f26fa85d6d57c499b7d5eac26076e6b4781915676fd1a57` |
| `references/specs/uvc/usb-uvc-1_5/USB Video Class 1_5/USB_Video_Payload_H264_1.5.pdf` | 744,923 | `15e66cf6c040f5bc1b4f91df5d1e87f57cdb8526ca2a01a96e1ecabd657c60ac` |
| `references/specs/uvc/usb-uvc-1_5/USB Video Class 1_5/USB_Video_Payload_MJPEG_1.5.pdf` | 315,219 | `5d97920f25f850fc9b807607a22347491764f34c6b307b32bb0b250ab8f7244d` |
| `references/specs/uvc/usb-uvc-1_5/USB Video Class 1_5/USB_Video_Payload_MPEG-2_TS_1.5.pdf` | 331,334 | `e5a27202f5b5afb6d40747b4a71466a11d2b6041a820c33f1cf3d7f219a6608d` |
| `references/specs/uvc/usb-uvc-1_5/USB Video Class 1_5/USB_Video_Payload_Stream_Based_1.5.pdf` | 211,601 | `0b97c33a1d74a1dbc66a91e770e99be6ba4a6920cb327f499e1b0ff7d8fd95af` |
| `references/specs/uvc/usb-uvc-1_5/USB Video Class 1_5/USB_Video_Payload_Uncompressed_1.5.pdf` | 267,741 | `5b06aca4d91132d3f62f11c9d68f441631b6367ed1a3b8f63715bef014a86f93` |
| `references/specs/uvc/usb-uvc-1_5/USB Video Class 1_5/USB_Video_Payload_VP8_1.5.pdf` | 731,591 | `e956e2eef76e0383dae7a567bc14ce211225162c19c3732cf99998ee8e538180` |
| `references/specs/uvc/usb-uvc-1_5/USB Video Class 1_5/USB_Video_Temporal_Encoder_Examples_1.5.pdf` | 664,603 | `96d684cb1e707d0b800bade2aeea229459a7426ef7454167e456675b87181281` |
| `references/specs/uvc/usb-uvc-1_5/USB Video Class 1_5/USB_Video_Transport_1.5.pdf` | 423,292 | `77a4c6df1549fba2ad721ee8422ccf6c53128b276ebc9084fb9331aac8cd5469` |
| `references/specs/uvc/usb-uvc-1_5/USB Video Class 1_5/UVC 1.5 Class specification.pdf` | 2,241,936 | `df9978fead90838aa1f75e5e5fbb854d3790f68ff38da173c2658cbef0ee56b5` |

### `USB-UAC-2.0-PACKAGE` — Universal Serial Bus Device Class Definition for Audio Devices (Audio 2.0 Core, Audio Data Formats 2.0, and Terminal Types 2.0) (4 extracted files)

| Extracted File | Bytes | SHA-256 |
|---|---:|---|
| `references/specs/uac/usb-uac-2_0-package/Audio 2.0 Device Class Spec Adopters Agreement.pdf` | 33,556 | `8ef22ba12e16bc70b1cea4b1a2a13adef8d856f94f9ad264f976b9142418fd69` |
| `references/specs/uac/usb-uac-2_0-package/Audio2.0 final/Audio20 final.pdf` | 1,566,837 | `1d849e6c0a57ff6b15f302b27810c494ec3d095a538803eb8d2df1fef44c6ed0` |
| `references/specs/uac/usb-uac-2_0-package/Audio2.0 final/Frmts20 final.pdf` | 458,572 | `eff2b5e0b0795e0744b5caa06aad425a3073dc051f31fd6fbb4bc6e6ed142781` |
| `references/specs/uac/usb-uac-2_0-package/Audio2.0 final/Termt20 final.pdf` | 160,908 | `3a633f67988493f520a9021c65a2000e03307aef69bd0a2ddb7880f733e22458` |

### `USB-MAUSB-1.0A` — Media Agnostic USB (MA-USB) Specification (2 extracted files)

| Extracted File | Bytes | SHA-256 |
|---|---:|---|
| `references/specs/tunneling/usb-mausb-1_0a/Media Agnostic USB v1.0a/MA USB v1.0a-final.pdf` | 2,765,532 | `78df67fd1f0926e385cf3770e0070c163b767a33d17a3e6c8c0b0c3c361be006` |
| `references/specs/tunneling/usb-mausb-1_0a/Media Agnostic USB v1.0a/Media Agnostic USB ADOPTERS AGREEMENT - Device Class Spec.pdf` | 20,561 | `2c6fcdd3cfe98c2bbf340565025fac6409d5fd201a8203f68f63d0d0d14a3957` |

### `USB-CTS-BUNDLE-2026` — USB-IF Command Verifier & Class Compliance Test Specifications Bundle (USBCV Chapter 9, MSC 1.1a, UASP 0.9b, UVC 1.1 & 1.5, UAC 3.0 1.10, USB 3.2 CV 1.22, USB 3.2 Hub 1.21, xHCI 1.21, Billboard 1.1, Type-C Bridge 1.02) (14 extracted files)

| Extracted File | Bytes | SHA-256 |
|---|---:|---|
| `references/specs/compliance/usb-cts-bundle-2026/Billboard Class CV Compliance Tests-ver 1.1.pdf` | 293,822 | `f8fa0fcfc7e04bb1e2be7b07f268ef0de28a784bbef370a2d24a3a5ce30e16df` |
| `references/specs/compliance/usb-cts-bundle-2026/MSC-compliance-1.1a.pdf` | 1,039,486 | `f31b080ec372bb8913d96d2b378b1fef82987f56c1393284c6cd730be9fed3c8` |
| `references/specs/compliance/usb-cts-bundle-2026/UAC3-ComplianceTestSpec-v1.10.pdf` | 1,085,872 | `b3c95bd02a02f2dce8a0ab9276284af2bf53d699328ee47274e9bdf5937b177c` |
| `references/specs/compliance/usb-cts-bundle-2026/UASP-ComplianceTestSpec-v0.9b.pdf` | 675,549 | `4933f873140a2c64fbdce0228ace14626e2a66ca84a3e388e8a7dd7fba045790` |
| `references/specs/compliance/usb-cts-bundle-2026/USB 3.2 CV Compliance Tests-ver 1.22.pdf` | 746,803 | `03728df284fb938c1edc10cb68e8ff4d67df4381dacc3764ba3801c145317bdc` |
| `references/specs/compliance/usb-cts-bundle-2026/USB 3.2 Hub Compliance Tests-ver 1.21.pdf` | 1,229,709 | `5db9f2cc32a5db572d118bf40d4343e436d09e4e62533edd678716b592ed0cf5` |
| `references/specs/compliance/usb-cts-bundle-2026/USB Connector Type Tests-v0.73.pdf` | 481,899 | `7a858990e3c6ccf252e9a0713b55def60a39b578a80d19c053c1a855365831c3` |
| `references/specs/compliance/usb-cts-bundle-2026/USBCVSpec.pdf` | 722,463 | `004249ded0795b413598519e0e88c75ac3329bc578e46e210b65971adb9ad813` |
| `references/specs/compliance/usb-cts-bundle-2026/USBTypeCAuthentication-ComplianceTestSpec-v0.9.pdf` | 1,576,430 | `f188c1c25b2d3a6fe1e72a536d7ea0768d50fda4637ba6b6693687fd27cd72f5` |
| `references/specs/compliance/usb-cts-bundle-2026/USBTypeCBridge-ComplianceTestSpec-v1.02.pdf` | 1,061,417 | `d2b8306d5079d431e63a38b8ca2a43bfef6345e78296948d77f4433628bb1e01` |
| `references/specs/compliance/usb-cts-bundle-2026/USB_Video_Class_Compliance_1 1.pdf` | 2,447,782 | `745e43c58ce1e819ebba7da95a9f10992c0ae8a898362c9c73b29cd63a620db1` |
| `references/specs/compliance/usb-cts-bundle-2026/USB_Video_Class_Compliance_UVC_1.5_Addendum_M1.pdf` | 824,096 | `0513f979ddbfd54cc2832bca034faad9859b3b20a8f2f1391424323ba80fa794` |
| `references/specs/compliance/usb-cts-bundle-2026/xHCI-ComplianceTestSpec-r1_21 CLEAN.pdf` | 2,165,478 | `ba7c3483cadebe8c3e76418519e1f264733fc4739b1cba935eb0f5a9926e965e` |
| `references/specs/compliance/usb-cts-bundle-2026/xHCI-ComplianceTestSpec-r1_21 REDLINE.pdf` | 2,171,825 | `d887832b30923c625900c6d792d1b234c341a3d678101d1a78fd2e14aff2b385` |

### `USB-BC-1.2` — Battery Charging Specification (including Errata) (5 extracted files)

| Extracted File | Bytes | SHA-256 |
|---|---:|---|
| `references/specs/power/usb-bc-1_2/BCv1.2_070312/BCv1.2_070312/BC1.2 plus errata 2012-3-15.pdf` | 501,114 | `f76a1d13545a9e6ff78cdf7b100f16d96b6218e1038b4f54f6d57d54aa481bd9` |
| `references/specs/power/usb-bc-1_2/BCv1.2_070312/BCv1.2_070312/BC1.2_without errata 2010-12-7.pdf` | 757,887 | `160ad7f3435553f86c16754af8128889d1fd4f1d4b69d3e7aa38b39766c83810` |
| `references/specs/power/usb-bc-1_2/BCv1.2_070312/BCv1.2_070312/Battery Charging V1_2 ADOPTERS AGREEMENT - Device Class Spec.pdf` | 25,560 | `1430cbc522a6f14350aaff6854d1dd8dcdc2df2f3634f14190dacd131a1ed448` |
| `references/specs/power/usb-bc-1_2/BCv1.2_070312/BCv1.2_070312/Battery_Charging_Errata_Rev_1.2.pdf` | 176,003 | `7b3c196e2b9285784aaf01b36e20cbe99d57dab47696ce378a540f440f75add7` |
| `references/specs/power/usb-bc-1_2/BCv1.2_070312/BCv1.2_070312/Battery_Charging_Errata_Rev_1.2_2012-03-15.pdf` | 120,736 | `ae963f8800cd7768766e2d19f3492ee3565aec10a3d9b324ed64a85e3662725e` |

### `USB-TMC-1.0` — Universal Serial Bus Test and Measurement Class Specification (USBTMC) & USB488 Subclass (2 extracted files)

| Extracted File | Bytes | SHA-256 |
|---|---:|---|
| `references/specs/companion_classes/usb-tmc-1_0/USBTMC_1_00.pdf` | 412,058 | `c43f71baa0f337df84f75b9f730c2fca94efe68d521f35ddc6f2c38af35aa870` |
| `references/specs/companion_classes/usb-tmc-1_0/USBTMC_usb488_subclass_1_00.pdf` | 321,908 | `2bb73ed0300c975fc105be7ca14ca22158e9b9208726212d9de7fad39950b92d` |

### `USB-MTP-1.1` — Universal Serial Bus Media Transfer Protocol (MTP) Specification (2 extracted files)

| Extracted File | Bytes | SHA-256 |
|---|---:|---|
| `references/specs/companion_classes/usb-mtp-1_1/MTPv1_1/MTP1_1 ADOPTERS AGREEMENT - Device Class Spec.pdf` | 25,254 | `c3491a88b999c9f2053608e627c1fe936f64995e6f4988a2bf56b93f25df2f7e` |
| `references/specs/companion_classes/usb-mtp-1_1/MTPv1_1/MTPforUSB-IFv1.1.pdf` | 2,979,196 | `3235337f087053fe709eb617218c9cb6909ad4ab7ad4a1b79f5483854997ef7d` |

### `USB-3.2` — Universal Serial Bus 3.2 Specification (Revision 1.1 with ECNs) (23 extracted files)

| Extracted File | Bytes | SHA-256 |
|---|---:|---|
| `references/specs/future_usb3/usb-3_2/usb_32_202206/usb_32_202206/USB 3.2 ECNs/USB 3 2 ECN Gen 1x2 SKP OS Correction.pdf` | 183,127 | `3e5caa4cda31ec9263a1af1d20f2c027d1971a2693a345ea672eccc74f043889` |
| `references/specs/future_usb3/usb-3_2/usb_32_202206/usb_32_202206/USB 3.2 ECNs/USB 3.2 ECN BLR JTF - Jitter Gain limit change .pdf` | 219,980 | `c7ca6301c1337e743b0ebd0fc061f7e030a82c0b770d64801abcee3f798109e1` |
| `references/specs/future_usb3/usb-3_2/usb_32_202206/usb_32_202206/USB 3.2 ECNs/USB 3.2 ECN Gen1 Passthrough Loopback.pdf` | 170,055 | `a6d00fef0148a387bd30142769273bf0d7c5ec2060129800af96dae09639a67a` |
| `references/specs/future_usb3/usb-3_2/usb_32_202206/usb_32_202206/USB 3.2 ECNs/USB 3.2 ECN Gen1 SSCdf_dt Limit.pdf` | 173,649 | `0b2a07273db08b2489e9f0288c20b8c837238a9fcc41d675301ea7bdc05e471c` |
| `references/specs/future_usb3/usb-3_2/usb_32_202206/usb_32_202206/USB 3.2 ECNs/USB 3.2 ECN Gen2 SKP OS Insertion in PollingRxEQ.pdf` | 70,781 | `7fda9bd33ebe50b7bfd86a4aa6c013d60d227298d3dd73f1e0221777390c20d3` |
| `references/specs/future_usb3/usb-3_2/usb_32_202206/usb_32_202206/USB 3.2 ECNs/USB 3.2 ECN NRDY ERDY Behavior.pdf` | 160,970 | `63ddf3734e3f9bb5420cc8525176fdda8eadeb5759e4472d7c337f1a486e552c` |
| `references/specs/future_usb3/usb-3_2/usb_32_202206/usb_32_202206/USB 3.2 ECNs/USB 3.2 ECN Re-timer tPollingSCDLFPSTimeout Timer Update.pdf` | 198,306 | `9784f0ac1ff1985fba333a96926db8bef3110efbc124b00ec9f8d94d5b2f2014` |
| `references/specs/future_usb3/usb-3_2/usb_32_202206/usb_32_202206/USB 3.2 ECNs/USB 3.2 ECN Remove WiMax Friendly SSC.pdf` | 169,275 | `afc33fa4bd0c722f9f483149e3803a5b35f05cac69127fa70dffceacb372ef2c` |
| `references/specs/future_usb3/usb-3_2/usb_32_202206/usb_32_202206/USB 3.2 ECNs/USB 3.2 ECN Retimer Gen1 Clock Switch SSCdf dt.pdf` | 458,804 | `eef1c88e14bedc7a136378dc00bee0e2202f069f5dd3c13c7783339c82a7e0c7` |
| `references/specs/future_usb3/usb-3_2/usb_32_202206/usb_32_202206/USB 3.2 ECNs/USB 3.2 ECN Retimer tPollingSCDLFPSTimeout timer.pdf` | 237,058 | `2730a34ac6facdb49cb8a0a1b5509607aafb5f43dd056f2a3f3caf5405087e1b` |
| `references/specs/future_usb3/usb-3_2/usb_32_202206/usb_32_202206/USB 3.2 ECNs/USB 3.2 ECN RetimerEditorial.pdf` | 59,377 | `b5c641746d13665e06114be4e44a4f891ef59d31c47cece2587b906ce29a13ec` |
| `references/specs/future_usb3/usb-3_2/usb_32_202206/usb_32_202206/USB 3.2 ECNs/USB 3.2 ECN SSP Partially Nullified DPP CRC32.pdf` | 66,072 | `84fac333a24c7b5fd62f199bf694f641a3dd50d982274420e6c76dc57ee73932` |
| `references/specs/future_usb3/usb-3_2/usb_32_202206/usb_32_202206/USB 3.2 ECNs/USB 3.2 ECN System RFI spec_add CP0.pdf` | 160,133 | `d63bc2a03e41efbb5e80589a29ea71ed102e0a939345fb10a90f1dc2b51bf88e` |
| `references/specs/future_usb3/usb-3_2/usb_32_202206/usb_32_202206/USB 3.2 ECNs/USB 3.2 ECN TSx Symbols14_15 No_Check.pdf` | 227,152 | `b1b28bf73d3dd8f08c1eb8e9954edebff25c389dca60690d7577999494deab9c` |
| `references/specs/future_usb3/usb-3_2/usb_32_202206/usb_32_202206/USB 3.2 ECNs/USB 3.2 ECN TxEQ Equalization Settings.pdf` | 119,460 | `3f55a43d43caebc45db552e609cce35503e6aede524d8d26e4fa4181aa036087` |
| `references/specs/future_usb3/usb-3_2/usb_32_202206/usb_32_202206/USB 3.2 ECNs/USB 3.2 ECN UFP Exit Condition Clarification.pdf` | 175,435 | `5a828675ec546e573de44fe4cf9489d9851285f57867e072b07c6930bdf30d0b` |
| `references/specs/future_usb3/usb-3_2/usb_32_202206/usb_32_202206/USB 3.2 ECNs/USB 3.2 ECN USB FW Update.pdf` | 44,972 | `1d41b5732d816aa259e19211c39c833bcc37f0ecec516adcdb16aa53191818b5` |
| `references/specs/future_usb3/usb-3_2/usb_32_202206/usb_32_202206/USB 3.2 ECNs/USB 3.2 ECN VCM & TXDetect.pdf` | 205,561 | `8a34489b54fb47ef70d0730ccd8675f5d55280c4ac8b26c0f31cf9f3a932244c` |
| `references/specs/future_usb3/usb-3_2/usb_32_202206/usb_32_202206/USB 3.2 ECNs/USB 3.2 Updated Appendix E REDLINE.pdf` | 1,968,106 | `0cdc39985b220274a627b2c9dbe60066cd657841d2a307d4f1d0cd7ebd8579d6` |
| `references/specs/future_usb3/usb-3_2/usb_32_202206/usb_32_202206/USB 3.2 Revision 1.1 Redline against 3.2 R1.0.pdf` | 11,961,596 | `bc73ddc31e14f840680c985b273fd53f6e1e45caff9e07d2a841424ffdd005c2` |
| `references/specs/future_usb3/usb-3_2/usb_32_202206/usb_32_202206/USB 3.2 Revision 1.1.pdf` | 11,928,585 | `26e025a56ce0352f4f91fcaaca67b622d8e9e030ca429804bf7da98f52e674fd` |
| `references/specs/future_usb3/usb-3_2/usb_32_202206/usb_32_202206/USB 3.2 Specification Welcome Message - September 2017.pdf` | 11,339 | `223ef4e49086da0ba8e2067ec8826f18b0d7376348861f46902a74e61e18c922` |
| `references/specs/future_usb3/usb-3_2/usb_32_202206/usb_32_202206/USB 3_0 Adopters Agreement PDF Submission Update 20230219.pdf` | 193,266 | `dd52485b7009291cfe72915b15d5a7a3a18571ac25f09e2547a6d50448fff5f5` |

### `USB-EUSB2-1.2` — Embedded USB2 (eUSB2) Physical Layer Supplement to the USB Revision 2.0 Specification (with V2.0 Supplement) (3 extracted files)

| Extracted File | Bytes | SHA-256 |
|---|---:|---|
| `references/specs/future_eusb2/usb-eusb2-1_2/eUSB2/eUSB2 V1.2 ECN Native Mode Auto-Resume.pdf` | 154,412 | `f4e8bec0a5062611527c91fff0b4b836b02c6a2d119c0d5a67f3a7ca61686d41` |
| `references/specs/future_eusb2/usb-eusb2-1_2/eUSB2/eUSB2 V1.2 ECN Repeater HS SYNC.pdf` | 194,203 | `2a305e7ff5ea4a9b6dad090aab5ec8bb5739eece5f72efc3e1a2f1724eddf986` |
| `references/specs/future_eusb2/usb-eusb2-1_2/eUSB2/eUSB2_1p2_20211217.pdf` | 2,457,602 | `e53d0429aae55612c1df15a7fc05434fb5ae174a6f41dc9cfb0ccd1f66cfc1f1` |

### `USB-TYPEC-2.5` — USB Type-C Cable and Connector Specification (12 extracted files)

| Extracted File | Bytes | SHA-256 |
|---|---:|---|
| `references/specs/future_typec/usb-typec-2_5/USB Type-C 2.5 Release 202603/Release 2.4 ECNs incorporated into Release 2.5/USB Type-C R2.4 ECN Attached.SRC Clarification on Vbus duration.pdf` | 154,427 | `1d1951ccce50dc6b5a62cd680ec7002f308d2c7db95860881bd9aefa5a8f4447` |
| `references/specs/future_typec/usb-typec-2_5/USB Type-C 2.5 Release 202603/Release 2.4 ECNs incorporated into Release 2.5/USB Type-C R2.4 ECN Clarify Assured and Shared Capacity Definitions 20250403.pdf` | 313,317 | `5125bc064bf3ae769a70ccbb6030ae80eed4596716776067b408b510ecb0614a` |
| `references/specs/future_typec/usb-typec-2_5/USB Type-C 2.5 Release 202603/Release 2.4 ECNs incorporated into Release 2.5/USB Type-C R2.4 ECN Clarify PDP in Section 4.6.2.4 20260205.pdf` | 283,826 | `61955b0838b94ae907da6934ea1ef65d705415d000d1a9d59218acc61c770e44` |
| `references/specs/future_typec/usb-typec-2_5/USB Type-C 2.5 Release 202603/Release 2.4 ECNs incorporated into Release 2.5/USB Type-C R2.4 ECN LRD Cleanup r2.pdf` | 834,745 | `7447ec2452608f9e9d483cde80b8c5fc74b6dd7c1ef59ef5c1d6ff66c5c637f0` |
| `references/specs/future_typec/usb-typec-2_5/USB Type-C 2.5 Release 202603/Release 2.4 ECNs incorporated into Release 2.5/USB Type-C R2.4 ECN Ra Requirements 20250313.pdf` | 335,643 | `30c937b06d0aa0360201b8cdeae72f9361bcce20c42287afa8d42f6a260194f3` |
| `references/specs/future_typec/usb-typec-2_5/USB Type-C 2.5 Release 202603/Release 2.4 ECNs incorporated into Release 2.5/USB Type-C R2.4 ECN Section 4.5.2.4 Updates 20250313.pdf` | 545,416 | `8412ee45b10604ac126444952483088146858658294ff694b4ae13cf30937afc` |
| `references/specs/future_typec/usb-typec-2_5/USB Type-C 2.5 Release 202603/Release 2.4 ECNs incorporated into Release 2.5/USB Type-C R2.4 ECN Sink CC Pin Voltages Revised_11-25.pdf` | 335,797 | `8e892a89ddba1f5fc615ad5e93c70b1e54b345b055abd661f0890eb1aade2ec5` |
| `references/specs/future_typec/usb-typec-2_5/USB Type-C 2.5 Release 202603/Release 2.4 ECNs incorporated into Release 2.5/USB Type-C R2.4 ECN Sink with Accessory Support State Transition.pdf` | 568,195 | `e45334add9d0a43a2b044fbb0241e50e92c54be423f7becfb386c420e2064d51` |
| `references/specs/future_typec/usb-typec-2_5/USB Type-C 2.5 Release 202603/Release 2.4 ECNs incorporated into Release 2.5/USB Type-C R2.4 ECN Source Rp Clarification r1.pdf` | 202,879 | `34b9bd964af247831d70914f67b5e14005a84e5f7ddacd2c4366115f84a9f7f0` |
| `references/specs/future_typec/usb-typec-2_5/USB Type-C 2.5 Release 202603/USB 3_0 Adopters Agreement PDF Submission Update 20230219.pdf` | 193,266 | `dd52485b7009291cfe72915b15d5a7a3a18571ac25f09e2547a6d50448fff5f5` |
| `references/specs/future_typec/usb-typec-2_5/USB Type-C 2.5 Release 202603/USB Type-C Spec R2.5 - March 2026 Compared to R2.4.pdf` | 15,790,128 | `34c01559cd9f804dfd06b79057d027e6b3606eb12e08d34830605e8c73a274b2` |
| `references/specs/future_typec/usb-typec-2_5/USB Type-C 2.5 Release 202603/USB Type-C Spec R2.5 - March 2026.pdf` | 15,750,907 | `6636cd61387a2f78b0fa96c8ea86ccc0f39ec59f98821cdb57b206d31445a328` |

### `USB-UCSI-3.2` — USB Type-C Connector System Software Interface (UCSI) Specification (6 extracted files)

| Extracted File | Bytes | SHA-256 |
|---|---:|---|
| `references/specs/future_typec/usb-ucsi-3_2/UCSI 3.2 R 2 SET_USB_DEBUG_MODE Command_ECN.pdf` | 310,843 | `d6d82a8556b0364df2786256c51b84c53ebd095f41a1683db698e1d66c67f5e6` |
| `references/specs/future_typec/usb-ucsi-3_2/UCSI_3.0_PPM_RESET_ECN.pdf` | 233,893 | `3a5d27baed318a9fdc7ab52d2bbed876901761740f5d76885199ba600d885382` |
| `references/specs/future_typec/usb-ucsi-3_2/UCSI_ECR - Add DRP Try_ preference to Set_CCOM_v2_ECN.pdf` | 318,683 | `e8868873bb21b98570585547b6b7ffa75b490c0b90b3ec81eeb87462d31a506b` |
| `references/specs/future_typec/usb-ucsi-3_2/UCSI_ECR_GET_LPM_PPM_INFO_CORRECT_OFFSET_V1_ECN.pdf` | 394,001 | `5e4137d21e184a53feb01b6e4b5c7709e80e64cd187cb1beb3d3af01f1d2e7b5` |
| `references/specs/future_typec/usb-ucsi-3_2/USB Type-C Connector System Software Interface Revision_3.2 OR - Redlined.pdf` | 6,656,273 | `7a52e82249d91293c3c8277376297d5df7022e9dbb5e280b1879a1753a6d29a8` |
| `references/specs/future_typec/usb-ucsi-3_2/USB Type-C Connector System Software Interface Revision_3.2 OR Clean.pdf` | 2,569,946 | `25397d45c465c578922eeb2e5b2827d57b6a7fac2ec421f9fcbaab7fb612b916` |

### `USB-PD-3.3` — Universal Serial Bus Power Delivery Specification (Revision 3.3 v1.0, Companion R2.0 v1.3, R3.2 v1.2, and ECNs) (46 extracted files)

| Extracted File | Bytes | SHA-256 |
|---|---:|---|
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/ECN_Application_Order.txt` | 7,442 | `cf741ba7c59b976d0674c87a6d8d4dc549d74b00735a69cff7f66688838cb8d0` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - Add Deprecated VDO tables for Passive and Active Cables, and AMA.pdf` | 103,582 | `542d49a61288ca95997736298346266e0eef3165bbb1d14bcd4440ba7ef9af7a` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - Adding Vconn to Sink Mode Sources.pdf` | 61,809 | `a6273f3c2716695bcfb9213028ec820b492a5592d5d168b6d7cbc35062c78c00` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - Allow BUSY Response to Enter Mode Command.pdf` | 44,050 | `4072dccd416d9d30becf1a0ba9b7796b5f9faff02589feef508692d28e94be9f` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - BIST Shared Test Mode Deprecation.pdf` | 58,079 | `dd5c80e7ee0286d54673f6cc68a9c98ef2a01e016ad768ffdd9baa9187458feb` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - Clarify language around VDM requirements.pdf` | 45,118 | `64d246f1e6603be7f68428100c532a916283a14912a1b52ded8a08a0960699a6` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - Clean up Alternate Mode alias language.pdf` | 166,776 | `ca68854c024643ff5f23a563cfc88930eacb49ed497f83001fd7cf7868a1b01e` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - Data Reset Vconn Power Cycling Timing.pdf` | 79,485 | `ad0a70982dface839f03b766fde6764c1848155f242204cac651ff26c3fc47e9` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - Defer AVS and PPS APDOs.pdf` | 58,654 | `87565c08ebd0998ac7a0bb650fa122da1f3b5f95db0c6610e0a79f0f526d72f3` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - Deprecate VDMBusyCounter and Remove nBusyCount Limit.pdf` | 45,962 | `93d85d7811b58e380933059abb38d62699b64fedcb6ecb3d96f792c7bbaec52f` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - Disallow Source_cap PPS APDO without AVS APDO.pdf` | 48,110 | `770d6e5fbcbb0d78fe570b337cd09df4f5d2dd3f71cd0539d08a589985645f54` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - Discovery Identify Applicability and Port Number.pdf` | 49,483 | `db0f5eb71c79579cd527cc95de6683b2039614cebb07bdec0b79838a1acc6de5` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - EPR clarification.pdf` | 47,961 | `efc7b9ec56482c6ac37f865a861fcb59c9f9a09fba508640501f683b5bad3581` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - IppsCLMin.pdf` | 38,608 | `2381fd63d1430775682aaf610c9701a16610169ca5c49e9063f486af3292a901` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - Make Variable Supply Useful in Sink Capabilities.pdf` | 51,419 | `953f19197987088858f26b45146c33e36e3cd0c86e758ecefcedab0eb71e9904` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - MessageID counter behavior after Power Role Swap or Fast Role Swap.pdf` | 159,830 | `21621304a7037a0b21e979fbc325559c6236a1f7ac8e812f2d455ac8f2f0866b` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - Minor clarifications.pdf` | 42,723 | `fcbd550d5265bd7dd0e246547bd602496d60d963a6b4ff139f0727a12fd4958e` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - Negative AMS Acknowledgement.pdf` | 69,288 | `5ba05a739bc9b5e17325c62c8dc339b2032890531a0b698071802ac2d5430fc6` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - PPS Behavior Clarification.pdf` | 74,189 | `3cc43f1efdc6416569a0dbdabd64891532c343a6c1a48b5240ae89f622207e9d` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - PPS Constant Power Clarification.pdf` | 57,089 | `af7ca27df7c51c4c4ff90cfed310d50338cb874470d46f211875477bf0b63728` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - Remove Sink OVP Continuous Cycling Requirements.pdf` | 41,601 | `7e479613d749c9b942c2cd0491332623f44da1f47c534d4df1b16027cc5d2f5e` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - Remove VDEM Unstructured Field.pdf` | 38,909 | `8d6b18fcd49b5305123b93cc97af3e33f4b7c76d33226558e9795289506b4c5c` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - Require Source Capabilities Extended when source has batteries.pdf` | 46,668 | `cbe70754974c901465c958c478dcdc35656c3b4b7ad1297721b6f326b61965d5` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - Restore the AMC Product Type, and DFP VDO fixes and additions.pdf` | 150,376 | `4f9df25fb06bdf9c8ee194ae1337e8d8d1daa7d2b2ec9688af8ea7d28b977de2` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - Rounding Conflicts.pdf` | 100,081 | `96cd9805fdf4cae9a438a5953c57bbb772c1ea33d2530c6e4bd6455ccd39d7f2` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - SPR Sink AVS deprecation.pdf` | 42,641 | `ca6a8c658e1ecc73208c90eba670dd32659931d13b5b992a717dfd4312f75e31` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - Source Type Power Rules.pdf` | 62,011 | `50b40cfa95f27b45527ee8dd9afd16bab55db853c57cb2356b57811a7fbb8456` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - Standardize AMS Repetition.pdf` | 68,305 | `a9c245b96ad611c70153a670f7a1ffbb77929b23e6468c04149dfde8ff8fd3f2` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - UFP VDO fixes, Number of USB lanes, and UFP VDO Legacy Tables.pdf` | 66,050 | `72a56bc28953901f53c62cc61ed0e2a7883738dcc324212f777439b51646f62e` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - Update Capabilities.pdf` | 193,361 | `43e4cce9c25341f6b87ca4da8f46463924d75a73cfce39a2ded1cd6cdad25092` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - Update EPR Entry Flow.pdf` | 194,218 | `bf2ab04195e6d924ccc469f933ec75d38e4e2ada41453728cb51cd36451096f1` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - Updates and clarifications on source and sink requirements during transitions.pdf` | 137,586 | `f1fa115f6bb8d2f706e8dce51128862e56ab0aa060bad94ccb9cacb99bd9bf12` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - VCONN Ownership.pdf` | 46,109 | `75ad257fd1afa04f468a43714a951f7503495be8ac79ba7f01972f8d1f48ef8e` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - VCONN Removal Allowance for Non-Data-Capable Sources.pdf` | 62,194 | `8163f48052d78f72866a56daeb9d1f990fbf678ecb16489a89608c903f0ba662` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - Zero Negotiated Power.pdf` | 42,199 | `63ce67290d5b772dc9a7ade0d576f4c3733534c907f3f7218e3f55ae78fe0b31` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/ECNs/USB PD R3.2 V1.2 ECN - tSrcTransition.pdf` | 69,220 | `8bf44a8d6d67dec8d93d8454331685b6c4eb3fb822e89c65a868507e679bcaef` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/USB 2_0 Adopters Agreement - PDF Submission Update 20230216.pdf` | 162,119 | `ee6f829e5b3f8fd8fc7b3c0250a4573cd5f525f869b215590409de0ee5c94e47` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/USB 3_0 Adopters Agreement 20150622.pdf` | 161,910 | `b92dec31401b66e1c3caf01494a29edf4db36687dcc466872ddced87c37d1d6b` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/USB PD - USB 2.0 Amendment 20120709.pdf` | 69,466 | `589e8435944096958facd139794a25e76b905e9f99f21b9d5386b5ad69008064` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/USB_PD_R3.2_V1.2_reorg_guide_2026_10_16.pdf` | 52,409 | `366b6086ce6c3cec80ccf62e5760b59017b1d3bef57acd36e7695329c854556b` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0_2026_10_16.pdf` | 4,592,255 | `b034a7ffe6bf29af0d6d448ea493580f2f32bb4a2d357941b0747ad17d085d46` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0_2026_10_16_redline.pdf` | 4,501,809 | `0779277ef494ed3bd46a67bebefef74c185015abf37701ea49c2a06f1adf21a0` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/companion_specs/PDUSB_Status_and_States_R1.1_2026_01_01.pdf` | 216,173 | `ea8960d2bed4b9f9986babbe4d7fe6e13c3c06bd4317b2a270deed599952031c` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/companion_specs/USB_PD_R2_0 V1.3 - 20170112.pdf` | 11,035,204 | `13ec64f288c9fc6607cbb7d8cc02ccc202dceeec475298f5b44de904663745cf` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/companion_specs/USB_PD_R3.2_V1.2_2026_08_19_Previous_Rev.pdf` | 4,511,190 | `1a041ab16c7ffcd39569809859fc59e569ade9cf155e4c314a46c9e9b1184027` |
| `references/specs/future_pd/usb-pd-3_3/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/white_papers/BMC_Receiver_Design_Examples_R1.1_2026_01_01.pdf` | 1,421,050 | `ce03afb51dfcf161229c89984b1868e52287125dd8c19d40036ffaae34aed243` |

### `USB4-2.0` — Universal Serial Bus 4 (USB4) Specification Version 2.0 Package (Core Spec, Connection Manager Guide 2.0, Inter-Domain Service 2.0, DROM, DVSEC 1.0, Retimer 2.0, and V1/V2 ECNs) (49 extracted files)

| Extracted File | Bytes | SHA-256 |
|---|---:|---|
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/TMU Simulation/TMU Simulation.zip` | 758,909 | `2be28e676a4d6d125881b9d9ae15cdfadf11fa196cf6d608c95d7c235bcfd307` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 Adopters Agreement PDF Submission Update 20230223.pdf` | 101,612 | `61cf6a12a210f4a701ebc5be90b55837c475f508f3fa6742ebce1c1bebad6d7d` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 Connection Manager Guide 2.0 November 2025.pdf` | 2,148,027 | `09f4441915eaeb421ed5314156534d61a350f8a5b8eb8a9c63f65b7fbd251d42` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 DROM Specification November 2025.pdf` | 948,776 | `ba87d482f919c3b4b7916a027280f8b9d27c907b4fa856c26330f290296a2055` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 DVSEC Version 1.0.pdf` | 399,715 | `ce331604d25de88cc17d9475263ab5945191ed090e8971cd97ea9f8a6b9d1729` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 Inter-Domain Service Specification 2.0 November 2025.pdf` | 1,353,018 | `ab337460641c1f012a78c63dcf8cf182bf90deb29a7a841726973be79dcd7396` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 Retimer 2.0 Specification/USB4 Re-Timer Specification 2.0 November 2025 - CLEAN.pdf` | 1,454,526 | `64d36351ec884d82d65c1f53d9afe1a773e965280cee0178559c0a1abd31c566` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 Retimer 2.0 Specification/USB4 Re-Timer Specification 2.0 November 2025 - REDLINE.pdf` | 1,465,582 | `e7b584dee2fb9935082765fcdaf9ed32f317cc9077540613918b9bf95950eab9` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 Retimer 2.0 Specification/USB4 Re-timer 2.0 ECN/USB4 2.0 ECN - Adding Minimum SLOS time on CLx Exit .pdf` | 323,842 | `1e20529b4b26f24cd568a4cb94c11ee27bcffb49b3d2d3ede19d32f257dd0fc9` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 Retimer 2.0 Specification/USB4 Re-timer 2.0 ECN/USB4 2.0 ECN - Adding Timing Requirements for CLx Exit.pdf` | 400,335 | `4173714ccf0b7aa75742efa84be15e6f6f9d4fe201d1d1388091edb905ecab84` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 Retimer 2.0 Specification/USB4 Re-timer 2.0 ECN/USB4 2.0 ECN - CLx Latency Tolerance Enhancement.pdf` | 393,545 | `0dc0065fa82f327977fdba3e977238de1bac1ba3474f9ca02020946dc35df8bf` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 Retimer 2.0 Specification/USB4 Re-timer 2.0 ECN/USB4 2.0 ECN - LFPS Handshake on CLx Exit Flow.pdf` | 335,488 | `296847d3a4170d5085a4366e49dbea8db0004150785113a9db6dbe9a5bb62971` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 Specification 2.0 November 2025 - CLEAN.pdf` | 15,023,870 | `d2c27a35f5436559ba7e52448b873553434218544b2b8f160667bfd036ec024b` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 Specification 2.0 November 2025 - REDLINE.pdf` | 14,911,097 | `63922de9e5f28ccc332962f25cd8741ba496bfa059bf4befae33f5ca3b3e9696` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V1 ECN/USB4 1.0 ECN - Adding Minimum SLOS time on CLx Exit .pdf` | 323,633 | `00c831f758f6654e9d2c1c4617d07baf892f9b34518e98f6500ad0d61582a9c9` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V1 ECN/USB4 1.0 ECN - CLx Exit Timeouts.pdf` | 311,430 | `eef95f7c2d9c473db2a19df1d1336faeb2e8f045b0dbbfb61f222511a937d0e5` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V1 ECN/USB4 1.0 ECN - Clarification about TMU on Low Power States.pdf` | 147,800 | `3ed6e985f5502811019de117530abc1d1fbb278c68c0c3055d4ae1c25b51aad6` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V1 ECN/USB4 1.0 ECN - Converting NVM Router Operation to Optional.pdf` | 185,760 | `0afb7bacdde9d88ba70a991002f53d060bd81b4d43d23493796919e8157bcb63` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V1 ECN/USB4 1.0 ECN - Error Cases and Recovery.pdf` | 277,022 | `9eba53e35774f993db16810ffb7d3bb093d742c95bfbfdfe56e5700a3cd99a7e` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V1 ECN/USB4 1.0 ECN - Receiver Multi Error-Bursts Test Adjustments (Gen2& Gen3 only).pdf` | 930,321 | `63fbdc94419b84dd564c7054279d5e0b95486d23ed900f6778f617d418e15de4` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V1 ECN/USB4 1.0 ECN - Removing Requirement to Check ReturnBounce Bit.pdf` | 251,371 | `87d8e865b7c2891ea8e7333387c47c0849c2885065dfcbb432cf04be7108753a` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V1 ECN/USB4 1.0 ECN - Reset Router Operation Index.pdf` | 208,125 | `e6fac9259059d66d3d0226ff9d7aa3566c22a5641adb3cdae0f66ebeaf27bcf5` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V1 ECN/USB4 1.0 ECN- Removing Requirement to Check ReturnBounce Bit - Update.pdf` | 274,529 | `8333c66ac6a4a977f095e29444d7b3a5ef5c09ed2c7db10e8d51d579d97931a3` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V1 ECN/USB4 1.0 ECN- SLOS1 Pattern in SET_TX_COMPLIANCE to Optional.pdf` | 289,524 | `ba22ea4688733eaa5ed0ae31336e7362d3306a889f73d5163864e4904e45b27f` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V2 ECN/USB4 2.0 ECN - Adding Minimum SLOS time on CLx Exit .pdf` | 323,842 | `1e20529b4b26f24cd568a4cb94c11ee27bcffb49b3d2d3ede19d32f257dd0fc9` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V2 ECN/USB4 2.0 ECN - Adding Timing Requirements for CLx Exit.pdf` | 400,335 | `4173714ccf0b7aa75742efa84be15e6f6f9d4fe201d1d1388091edb905ecab84` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V2 ECN/USB4 2.0 ECN - CLx Exit Timeouts.pdf` | 311,437 | `39b3d3b4aabf11d557a8d5a57d8377f51ce32bcd9e49bb8a297794db1f87c0df` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V2 ECN/USB4 2.0 ECN - CLx Latency Tolerance Enhancement.pdf` | 393,545 | `0dc0065fa82f327977fdba3e977238de1bac1ba3474f9ca02020946dc35df8bf` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V2 ECN/USB4 2.0 ECN - Change the conditions to clear Start TxFFE bit.pdf` | 276,242 | `e911afe7fb3f9706ed64af388e949a55ecfc4b727e1a67d453157e0fb9282430` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V2 ECN/USB4 2.0 ECN - Clarification about TMU on Low Power States.pdf` | 147,803 | `a76bb4a9c925b4f0982b508b75a9c3cd6fb766dce3618d97ef4bab3f947ffe67` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V2 ECN/USB4 2.0 ECN - Configuration and Behavior When TMU is Disabled.pdf` | 258,596 | `af6404a13bdce86badd70c76b112e79a5a7c7739220522543352ddcb55531a0e` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V2 ECN/USB4 2.0 ECN - Converting NVM Router Operation to Optional.pdf` | 185,778 | `ae05dbff1ca44e5c1f9afb2ba8cfcd3bbe7b7e682037da3f19e78d1e613fb8f6` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V2 ECN/USB4 2.0 ECN - DP Clock Sync Window Count ppm.pdf` | 316,514 | `a986bb6fb17f4672aecee279576f324aa7bafe53a50c437fdc5ead4dd219d5e6` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V2 ECN/USB4 2.0 ECN - Error Cases and Recovery.pdf` | 277,045 | `73e69e01c0ed2824aabc78ffd0b0d970ebf70fcfc32a691683da04dddfd0a124` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V2 ECN/USB4 2.0 ECN - Gen T Objections Integration.pdf` | 241,940 | `0e5efd632a498fe66677a908482bcf1e8e90bb5e115385378902711593e75bf5` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V2 ECN/USB4 2.0 ECN - Gen T Path Enable on Disconnect.pdf` | 221,670 | `737df0fb99fa3955b2b9eade7eaad3abeb9d219fe5c36c90f5ba8dc0b0165098` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V2 ECN/USB4 2.0 ECN - Gen4 Link Recovery Timing Constraints.pdf` | 603,434 | `f85ea602fc164c6c92068fbf5e457b306f0abf1293830c99c7d2b8e1428d15bd` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V2 ECN/USB4 2.0 ECN - LFPS Handshake on CLx Exit Flow.pdf` | 335,488 | `296847d3a4170d5085a4366e49dbea8db0004150785113a9db6dbe9a5bb62971` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V2 ECN/USB4 2.0 ECN - Notification Packet Retry Limit.pdf` | 276,581 | `aecb43c478127dbb79a07b2d231535a0c977529373a0742cfe95742789e06679` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V2 ECN/USB4 2.0 ECN - PCIe Segment in Downstream Entry Mapping.pdf` | 335,406 | `036d03c2de2eada604ddc69e553b414d2229fae950ebf8141e29bf3ae35b5186` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V2 ECN/USB4 2.0 ECN - Receiver Multi Error-Bursts Test Adjustments (Gen2& Gen3 only).pdf` | 929,629 | `a883d30fb5a3bfbfc1758a4714b3ffdc5e522805fe59c68201e814a0f4e35d3f` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V2 ECN/USB4 2.0 ECN - Removing Requirement to Check ReturnBounce Bit - Update.pdf` | 274,454 | `4e62daddd20fd3137c6ea783983d341ca20382bc1d49ca693d0bdb2736723601` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V2 ECN/USB4 2.0 ECN - Removing Requirement to Check ReturnBounce Bit.pdf` | 251,306 | `7f73be7906eb524c94695ec0001df6df1712c61dec5e7a729c6c0cfc6dcbbba3` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V2 ECN/USB4 2.0 ECN - Reset Router Operation Index.pdf` | 208,826 | `70d8a8b966a6dd68c5862bb7539390b2b2220a4e7bee0d5befec799c4d93c780` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V2 ECN/USB4 2.0 ECN - SET_RX_COMPLIANCE Operation Data for Re-timer.pdf` | 168,356 | `f63bf3b2be5cdc04a10cde134d9cb7c2122cea325cc38f26772a01e471b8c3a1` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V2 ECN/USB4 2.0 ECN - TMU asymmetric correction wording simplification.pdf` | 369,856 | `d2127403863005ee1cc3f208e3fe8ba4d3a575634a87e001757ae6305b556b1d` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V2 ECN/USB4 2.0 ECN - USB3 Gen T Isochronous Deprecation.pdf` | 321,754 | `3cae10ad20d4899d916f3355e222bfbc9dc4df71a8e25382e84065bc5e78abd8` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V2 ECN/USB4 2.0 ECN - Updating Sideband Register 12 on Asymmetric Transitions.pdf` | 198,771 | `40ba579009df781c833b8c8b5c39238e242e5b5ebe152da89d39cf8f81b6a79a` |
| `references/specs/future_usb4/usb4-2_0/USB4 Specification November 2025/USB4 V2 ECN/USB4 2.0 ECN- SLOS1 Pattern in SET_TX_COMPLIANCE to Optional.pdf` | 290,283 | `a0bf773ab3cec7615e48770f594feb7235d1d7c1b0565468d3d88154e64b2df0` |

### `USB-UAC-3.0` — Universal Serial Bus Device Class Definition for Audio Devices Release 3.0 (with Errata & Basic Audio Device 3.0) (9 extracted files)

| Extracted File | Bytes | SHA-256 |
|---|---:|---|
| `references/specs/future_uac/usb-uac-3_0/USB Audio v3.0/Audio30-Errata.pdf` | 3,571,342 | `734cb0c09cee114a33635847abd6a150151ed83b5b195b79fb83879b3a2a43e3` |
| `references/specs/future_uac/usb-uac-3_0/USB Audio v3.0/BasicAudioDevice30-Errata.pdf` | 1,288,860 | `3a40c70db1447041318d0dd9e1430e4d9ed661c8898d2f44f7733f846313917b` |
| `references/specs/future_uac/usb-uac-3_0/USB Audio v3.0/Frmts30-Errata.pdf` | 679,732 | `0d4c5a17642ce5466de9c7dea864396531678f579f6ed23e526ce3da4337c74d` |
| `references/specs/future_uac/usb-uac-3_0/USB Audio v3.0/Initial Release/Audio30.pdf` | 3,447,662 | `573f06e60a72a111a1664291f4ef2ec0102ea408a933aa9983be797c1e73c170` |
| `references/specs/future_uac/usb-uac-3_0/USB Audio v3.0/Initial Release/BasicAudioDevice30.pdf` | 1,470,963 | `ccbc2ffb87f87336dd703a2075350435ee2d2970b3ec6ec6a1e6c234a17463f2` |
| `references/specs/future_uac/usb-uac-3_0/USB Audio v3.0/Initial Release/Frmts30.pdf` | 1,334,028 | `2aace994a39941668e3614317ca3875e50356352086a39b21c8feb0198d7c5b4` |
| `references/specs/future_uac/usb-uac-3_0/USB Audio v3.0/Initial Release/Termt30.pdf` | 877,188 | `4c7cc4dffd2c89026bdb61a9adf6a411bb4a624de1b1c93ab97d6cdb449c909c` |
| `references/specs/future_uac/usb-uac-3_0/USB Audio v3.0/Termt30.pdf` | 877,188 | `4c7cc4dffd2c89026bdb61a9adf6a411bb4a624de1b1c93ab97d6cdb449c909c` |
| `references/specs/future_uac/usb-uac-3_0/USB Audio v3.0/USB Audio v3.0 Adopters Agreement.pdf` | 124,451 | `290335ee73d5f2f0f978f83396e7be5266fa59bb0b66c8f8ae0e6303ccd54779` |

### `USB-UAC-4.0` — Universal Serial Bus Device Class Definition for Audio Devices Release 4.0 with Errata and ECN through October 9, 2026 (2 extracted files)

| Extracted File | Bytes | SHA-256 |
|---|---:|---|
| `references/specs/future_uac/usb-uac-4_0/USB Audio v4.0_0/USB Audio v4.0/Audio4_with_Errata_and ECN_through_October_09_2026.pdf` | 8,593,470 | `10ef58ee8e094757bc102ea5b4906e4117cb62a2f49ee9a3dd1127370c6830a8` |
| `references/specs/future_uac/usb-uac-4_0/USB Audio v4.0_0/USB Audio v4.0/USB Audio v4.0 ADOPTERS AGREEMENT - Device Class.pdf` | 127,970 | `d146f172f36d076c126557294c153731ed6e581683fbad5525c64238cffc6e68` |

### `USB-BILLBOARD-1.2.2` — Universal Serial Bus Device Class Definition for Billboard Devices (3 extracted files)

| Extracted File | Bytes | SHA-256 |
|---|---:|---|
| `references/specs/future_typec/usb-billboard-1_2_2/USB Billboard Rev 1.2.2 20210209/USB Billboard Revision 1.2.2 - CLEAN.pdf` | 443,628 | `c1fead564971e9554368de01aac199f2c31ef98e8b2c0a57e67072d90ca873f1` |
| `references/specs/future_typec/usb-billboard-1_2_2/USB Billboard Rev 1.2.2 20210209/USB Billboard Revision 1.2.2 - REDLINE.pdf` | 455,782 | `dacb09dab423346215d5dae0dad1fce81073627a076f10772733fb1d03b2f912` |
| `references/specs/future_typec/usb-billboard-1_2_2/USB Billboard Rev 1.2.2 20210209/USB Billboard v1.2.2 ADOPTERS AGREEMENT - Device Class.pdf` | 128,032 | `14dad03d7a88beba7f1c695f369cad446b80c25f2c70b1309d2a92d411021000` |

## 4. Superseded & Obsoleted Specifications

| Superseded Specification | Category | Replaced By | Notes |
|---|---|---|---|
| USB 1.0 (1996-01-15) | Core Specification | `USB-1.1 / USB-2.0` | Replaced by USB 1.1 (1998-09-23) and USB 2.0 (2000-04-27). |
| USB OTG Supplement Rev 1.0 / 1.0a / 1.2 / 1.3 | OTG & Embedded Host | `USB-OTG-2.0-AMEND / USB-2.0 (OTG & EH 2.0 v1.1a)` | Superseded by On-The-Go and Embedded Host Supplement Rev 2.0 version 1.1a (2012-07-27) in USB-2.0 bundle. |
| USB CDC Specification Rev 1.1 (1999-01-19) | Communications Device Class (CDC) | `USB-CDC-1.2-PACKAGE` | Superseded by CDC 1.2 (2007/2010) and consolidated CDC 1.2 with Errata & ECN through Apr 3, 2025. |
| USB HID Specification Rev 1.0 / 1.10 | Human Interface Device (HID) | `USB-HID-1.11` | Superseded by HID Version 1.11 (2001-06-27). |
| HID Usage Tables (HUT) 1.11 / 1.12v2 / 1.21 / 1.22 / 1.3.0 / 1.4 / 1.6 | Human Interface Device (HID) | `USB-HUT-1.7 (and USB-HUT-1.5 baseline)` | HUT 1.7 is the current cumulative USB-IF Usage Tables release containing all prior usage pages plus approved HUTRR additions. |
| USB DFU Specification Rev 1.0 (1999-05-13) | Device Firmware Upgrade (DFU) | `USB-DFU-1.1` | Superseded by DFU Version 1.1 (2004-08-05), which clarified manifestation and detach timing. |
| USB Video Class (UVC) Rev 1.0 / 1.0a | Video Class (UVC) | `USB-UVC-1.1 / USB-UVC-1.5` | Superseded by UVC 1.1 (2005-06-01) and UVC 1.5 (2012-08-09); both UVC 1.1 and UVC 1.5 are retained locally as active targets. |
| USB 3.0 Rev 1.0 (2008) & USB 3.1 Rev 1.0 (2013) | Future Core Architecture (USB 3.x) | `USB-3.2 (Revision 1.1)` | Absorbed and superseded by USB 3.2 Revision 1.1. |
| USB Power Delivery Rev 1.0 / 2.0 / 3.0 / 3.1 / 3.2 | Future Architecture (USB Power Delivery) | `USB-PD-3.3` | Superseded by USB PD Revision 3.3 v1.0 (companion R2.0 v1.3 and R3.2 v1.2 PDFs are included inside USB_PD_R3.3_V1.0.zip). |

## 5. Restricted / Membership-Gated External Normative Dependencies

In accordance with copyright and acquisition rules, specifications gated behind paid commercial stores or organizational member authentication are explicitly reported below rather than substituted with unofficial copies or secondary tutorials.

| Spec ID | Title | Revision | Org | Components | Status | Blocker & Mitigation |
|---|---|---|---|---|---|---|
| `INCITS-SPC-4` | Information technology — SCSI Primary Commands - 4 (SPC-4) | ANSI INCITS 513-2015 | ANSI / INCITS Technical Committee T10 | `scsi`, `msc_bot`, `msc_uasp` | `blocked_membership_or_paywall` | Full ANSI INCITS 513-2015 (SPC-4) PDF requires INCITS T10 member authentication via https://www.t10.org/cgi-bin/ac.pl or commercial purchase from ANSI/INCITS. Normative opcode and ASC/ASCQ tables are downloaded directly from t10.org/lists/ (T10-SCSI-OPCODES, T10-SCSI-ASC), and mandatory USB MSC command CDB layouts are cross-verified against USB-MSC-BOOT-1.0 and USB-MSC-UFI-1.0. |
| `INCITS-SPC-5` | Information technology — SCSI Primary Commands - 5 (SPC-5) | ANSI INCITS 502-2019 | ANSI / INCITS Technical Committee T10 | `scsi`, `msc_bot`, `msc_uasp` | `blocked_membership_or_paywall` | Full ANSI INCITS 502-2019 (SPC-5) PDF requires INCITS T10 member authentication via https://www.t10.org/cgi-bin/ac.pl or commercial purchase from ANSI/INCITS. |
| `INCITS-SBC-3` | Information technology — SCSI Block Commands - 3 (SBC-3) | ANSI INCITS 514-2014 | ANSI / INCITS Technical Committee T10 | `scsi`, `msc_bot`, `msc_uasp` | `blocked_membership_or_paywall` | Full ANSI INCITS 514-2014 (SBC-3) PDF requires INCITS T10 member authentication via https://www.t10.org/cgi-bin/ac.pl or commercial purchase from ANSI/INCITS. |
| `INCITS-SBC-4` | Information technology — SCSI Block Commands - 4 (SBC-4) | ANSI INCITS 506-2021 | ANSI / INCITS Technical Committee T10 | `scsi`, `msc_bot`, `msc_uasp` | `blocked_membership_or_paywall` | Full ANSI INCITS 506-2021 (SBC-4) PDF requires INCITS T10 member authentication via https://www.t10.org/cgi-bin/ac.pl or commercial purchase from ANSI/INCITS. |
| `INCITS-SAM-5` | Information technology — SCSI Architecture Model - 5 (SAM-5) | ANSI INCITS 515-2016 | ANSI / INCITS Technical Committee T10 | `scsi`, `msc_uasp` | `blocked_membership_or_paywall` | Full ANSI INCITS 515-2016 (SAM-5) PDF requires INCITS T10 member authentication via https://www.t10.org/cgi-bin/ac.pl or commercial purchase from ANSI/INCITS. |
| `INCITS-UAS` | Information technology — USB Attached SCSI (UAS) | ANSI INCITS 471-2010 [R2015] | ANSI / INCITS Technical Committee T10 | `msc_uasp`, `scsi` | `blocked_membership_or_paywall` | T10 INCITS 471-2010 PDF requires INCITS T10 member authentication via https://www.t10.org/cgi-bin/ac.pl; however, USB-IF's normative USB Attached SCSI Protocol (UASP) Revision 1.0 specification (USB-MSC-UASP-1.0) and UASP Compliance Test Specification v0.9b (in USB-CTS-BUNDLE-2026) are downloaded directly from usb.org. |
| `IEEE-802.3-2022` | IEEE Standard for Ethernet | IEEE Std 802.3-2022 | IEEE | `cdc_ecm`, `cdc_ncm`, `cdc_eem`, `rndis` | `blocked_membership_or_paywall` | Requires IEEE GET Program login/authentication; prohibited from automated redistribution. |

## 6. Verification & Checksums

Complete machine-readable metadata—including SHA-256 checksums for every primary document, archive, and extracted ECN/errata file, recorded source URLs, related specifications, and redistribution restrictions—is stored in `references/manifest.json`.

## 7. Unavailable from Official Source

These documents are excluded from acquisition. Existing mirror copies have not been deleted. No online availability check was performed for this audit.

| Spec ID | Revision | Pub Date | Provenance | Metadata source | Status | Unofficial mirror seen | Existing local path (remove manually) |
|---|---|---|---|---|---|---|---|
| `USB-HC-OHCI-1.0A` | Release: 1.0a | 09/14/99 2:33 PM | third-party-mirror | cover p1 | `unavailable_from_official_source` | `http://www.o3one.org/hwdocs/usb/hcir1_0a.pdf` | `references/specs/host_controller/hcir1_0a.pdf` |
| `USB-HC-UHCI-1.1` | REVISION 1.1 | March 1996 | third-party-mirror | cover p1 | `unavailable_from_official_source` | `http://ftp.slackware.com/pub/netwinder/pub/misc/docs/29765002-usb-uhci%20design%20guide.pdf` | `references/specs/host_controller/uhci11d.pdf` |
| `USB-PHY-ULPI-1.1` | Revision 1.1 | October 20, 2004 | third-party-mirror | cover p1 | `unavailable_from_official_source` | `https://cdn.sparkfun.com/assets/4/3/e/3/2/ULPI_v1_1.pdf` | `references/specs/phy/ULPI_v1_1.pdf` |
