#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>
"""Automated, repeatable USB specification acquisition and manifest generator for iris.

Downloads specifications from official or archived-official sources (PDFs, specification archives, normative
attachments, and RFCs) from USB-IF, Intel, Microsoft, T10, IETF, and kernel.org
into ``references/``, extracts archives, verifies document integrity (rejecting
HTML error pages or truncated files), computes SHA-256 checksums for all
downloaded and extracted normative documents, and emits
``references/manifest.json`` and ``docs/SPEC_MANIFEST.md``.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import hashlib
import json
import ssl
import sys
import urllib.error
import urllib.request
import zipfile
from dataclasses import dataclass, field
from datetime import datetime, timezone
from pathlib import Path
from typing import Any, Literal


USER_AGENT = (
    "Mozilla/5.0 (X11; Linux x86_64; rv:128.0) Gecko/20100101 Firefox/128.0"
)


@dataclass(frozen=True)
class SpecDefinition:
    spec_id: str
    title: str
    revision: str
    publication_date: str
    organization: str
    category: str
    phase: str  # "initial_usb2" or "future_expansion"
    source_url: str
    filename: str
    expected_format: str  # "pdf", "zip", "docx", "text"
    metadata_source: str
    provenance: Literal["official", "archived-official", "third-party-mirror"]
    acquisition_status: str = "downloaded_and_verified"
    primary_extracted_relpath: str = ""
    superseded_versions: tuple[str, ...] = ()
    amendments_and_errata: tuple[str, ...] = ()
    related_specifications: tuple[str, ...] = ()
    applicable_components: tuple[str, ...] = ()
    redistribution_restrictions: str = (
        "Copyrighted specification; personal/development reference only — do not "
        "commit to public repository or redistribute."
    )
    fallback_urls: tuple[str, ...] = ()


SPECIFICATIONS: tuple[SpecDefinition, ...] = (
    # =========================================================================
    # 1. USB 1.1 & USB 2.0 Core, Errata, Supplements, ECNs & OTG/Embedded Host
    # =========================================================================
    SpecDefinition(
        spec_id="USB-1.1",
        title="Universal Serial Bus Specification (including USB 1.1 Cable & Connector ECN)",
        revision="Revision 1.1",
        publication_date="September 23, 1998",
        metadata_source="cover p1",
        provenance="archived-official",
        organization="USB-IF (Compaq, Intel, Microsoft, NEC)",
        category="Core Specification",
        phase="initial_usb2",
        source_url="https://web.archive.org/web/20051101230410id_/http://www.usb.org/developers/docs/usbspec.zip",
        filename="usb_11_usbspec.zip",
        expected_format="zip",
        primary_extracted_relpath="usb11.pdf",
        superseded_versions=("USB 1.0 (1996-01-15)",),
        amendments_and_errata=("USBCableECN_final.pdf",),
        related_specifications=("USB-2.0", "USB-HC-UHCI-1.1", "USB-HC-OHCI-1.0A"),
        applicable_components=("core", "link", "transfers", "ch9", "hub", "host", "device"),
    ),
    SpecDefinition(
        spec_id="USB-2.0",
        title=(
            "Universal Serial Bus Specification Revision 2.0 Package "
            "(Core Spec, Chapter 9 Device Framework, Chapter 11 Hub, Errata, "
            "ECNs, Link Power Management, IAD, and OTG & Embedded Host Supplement)"
        ),
        revision="Revision 2.0",
        publication_date="April 27, 2000",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Core Specification & ECNs",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/usb_20_20250603.zip",
        filename="usb_20_20250603.zip",
        expected_format="zip",
        primary_extracted_relpath="usb_20_20250603/usb_20_20240927/usb_20_20240927/usb_20.pdf",
        superseded_versions=("USB 1.1 (1998-09-23)",),
        amendments_and_errata=(
            "errata-092800-1207001.pdf (2000-12-07)",
            "2002_05_28_errata.pdf (2002-05-28)",
            "InterfaceAssociationDescriptor_ecn.pdf",
            "USB2_LinkPowerMangement_ECN[final].pdf",
            "USB2-LPM-Errata-final.pdf",
            "UnicodeECN.pdf",
            "ECN for Core Spec TEST_MODE selector values.pdf",
            "Connect Timing ECN.pdf",
            "Suspend Current ECN.pdf",
            "Device Capacitance ECN.pdf",
            "USB 2.0 ECN VBUS Max Limit.pdf",
            "5V Short Circuit Withstand ECN.pdf",
            "USB 2.0 Double Isochronous IN ECN.pdf",
            "USB 2.0 Phase-Locked SOFs ECN.pdf",
            "USB 2.0 DCR ECN.pdf",
            "USB 2.0 eUSB2 Repeater ECN.pdf",
            "USB_OTG_and_EH_2-0-version 1_1a.pdf",
        ),
        related_specifications=(
            "USB-1.1",
            "USB-OTG-2.0-AMEND",
            "USB-IAD-CLASS-1.0",
            "USB-HC-EHCI-1.0",
            "USB-CTS-BUNDLE-2026",
        ),
        applicable_components=(
            "core",
            "link",
            "transfers",
            "ch9",
            "composite",
            "lpm",
            "hub",
            "otg",
            "host",
            "device",
        ),
    ),
    SpecDefinition(
        spec_id="USB-OTG-2.0-AMEND",
        title="On-The-Go Supplement to the USB 2.0 Specification Adopters Agreement Amendment Letter",
        revision="not stated in document",
        publication_date="May 26, 2009",
        metadata_source="letter p1 (supplement revision is not a letter revision)",
        provenance="official",
        organization="USB-IF",
        category="OTG & Embedded Host",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/USB_OTG_v2.0_Amendment_final_052609.pdf",
        filename="USB_OTG_v2.0_Amendment_final_052609.pdf",
        expected_format="pdf",
        superseded_versions=("USB OTG Supplement Rev 1.3 (2006-12-05)",),
        amendments_and_errata=(
            "USB_OTG_and_EH_2-0-version 1_1a.pdf (2012-07-27, in USB-2.0 bundle)",
            "USB OTGEH ECN Maximum Vbus Voltage OTGEH2.0.1.1A.001.pdf (in USB-2.0 bundle)",
        ),
        related_specifications=("USB-2.0", "USB-CTS-OTGEH-1.2"),
        applicable_components=("otg", "host", "device", "hub"),
    ),
    SpecDefinition(
        spec_id="USB-IAD-CLASS-1.0",
        title="Interface Association Descriptor Device Class Code and Use Model",
        revision="Revision 1.0",
        publication_date="July 23, 2003",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Composite Devices & IAD",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/iadclasscode_r10.pdf",
        filename="iadclasscode_r10.pdf",
        expected_format="pdf",
        superseded_versions=(),
        amendments_and_errata=("InterfaceAssociationDescriptor_ecn.pdf (in USB-2.0 bundle)",),
        related_specifications=("USB-2.0", "USB-UVC-1.5", "USB-UAC-2.0", "USB-CDC-1.2"),
        applicable_components=("ch9", "composite", "host", "device", "uvc", "uac", "cdc"),
    ),
    SpecDefinition(
        spec_id="USB-CRC-WP",
        title="Cyclic Redundancy Checks in USB",
        revision="Draft",
        publication_date="not stated in document",
        metadata_source="header p1; full document has no date",
        provenance="official",
        organization="USB-IF",
        category="Core Protocol & Framing",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/crcdes.pdf",
        filename="crcdes.pdf",
        expected_format="pdf",
        related_specifications=("USB-1.1", "USB-2.0"),
        applicable_components=("core", "link"),
    ),
    # =========================================================================
    # 2. Host Controller & Transceiver Specifications (USB 1.1 / 2.0)
    # =========================================================================
    SpecDefinition(
        spec_id="USB-HC-EHCI-1.0",
        title="Enhanced Host Controller Interface Specification for Universal Serial Bus",
        revision="1.0",
        publication_date="March 12, 2002",
        metadata_source="cover p1",
        provenance="official",
        organization="Intel Corporation",
        category="Host Controller",
        phase="initial_usb2",
        source_url="https://www.intel.com/content/dam/www/public/us/en/documents/technical-specifications/ehci-specification-for-usb.pdf",
        filename="ehci-specification-for-usb.pdf",
        expected_format="pdf",
        superseded_versions=("EHCI Revision 0.96",),
        amendments_and_errata=("USB-HC-EHCI-1.1-ADD",),
        related_specifications=("USB-2.0", "USB-HC-EHCI-1.1-ADD", "USB-HC-OHCI-1.0A", "USB-HC-UHCI-1.1"),
        applicable_components=("host", "hal_ehci", "transfers", "hub"),
    ),
    SpecDefinition(
        spec_id="USB-HC-EHCI-1.1-ADD",
        title="Enhanced Host Controller Interface (EHCI) v1.1 Addendum",
        revision="EHCI v1.1 Addendum",
        publication_date="August 2008",
        metadata_source="cover p1",
        provenance="official",
        organization="Intel Corporation",
        category="Host Controller",
        phase="initial_usb2",
        source_url="https://www.intel.com/content/dam/www/public/us/en/documents/technical-specifications/ehci-v1-1-addendum.pdf",
        filename="ehci-v1-1-addendum.pdf",
        expected_format="pdf",
        related_specifications=("USB-HC-EHCI-1.0", "USB-2.0"),
        applicable_components=("host", "hal_ehci", "lpm"),
    ),
    SpecDefinition(
        spec_id="USB-HC-OHCI-1.0A",
        title="Open Host Controller Interface Specification for USB",
        revision="Release: 1.0a",
        publication_date="09/14/99 2:33 PM",
        metadata_source="cover p1",
        provenance="third-party-mirror",
        acquisition_status="unavailable_from_official_source",
        organization="Compaq, Microsoft, National Semiconductor",
        category="Host Controller",
        phase="initial_usb2",
        source_url="http://www.o3one.org/hwdocs/usb/hcir1_0a.pdf",
        filename="hcir1_0a.pdf",
        expected_format="pdf",
        superseded_versions=("OHCI Release 1.0 (1996-10)",),
        related_specifications=("USB-1.1", "USB-2.0", "USB-HC-EHCI-1.0"),
        applicable_components=("host", "hal_ohci", "transfers"),
    ),
    SpecDefinition(
        spec_id="USB-HC-UHCI-1.1",
        title="Universal Host Controller Interface (UHCI) Design Guide",
        revision="REVISION 1.1",
        publication_date="March 1996",
        metadata_source="cover p1",
        provenance="third-party-mirror",
        acquisition_status="unavailable_from_official_source",
        organization="Intel Corporation",
        category="Host Controller",
        phase="initial_usb2",
        source_url="http://ftp.slackware.com/pub/netwinder/pub/misc/docs/29765002-usb-uhci%20design%20guide.pdf",
        filename="uhci11d.pdf",
        expected_format="pdf",
        superseded_versions=("UHCI Revision 1.0",),
        related_specifications=("USB-1.1", "USB-2.0", "USB-HC-EHCI-1.0"),
        applicable_components=("host", "hal_uhci", "transfers"),
    ),
    SpecDefinition(
        spec_id="USB-PHY-UTMI-1.05",
        title="USB 2.0 Transceiver Macrocell Interface (UTMI) Specification",
        revision="Version 1.05",
        publication_date="3/29/2001",
        metadata_source="cover p1",
        provenance="official",
        organization="Intel Corporation",
        category="Transceiver & PHY Interface",
        phase="initial_usb2",
        source_url="https://www.intel.com/content/dam/www/public/us/en/documents/technical-specifications/usb2-transceiver-macrocell-interface-specification.pdf",
        filename="usb2-transceiver-macrocell-interface-specification.pdf",
        expected_format="pdf",
        superseded_versions=("UTMI Version 1.02 (2000-05-26)",),
        related_specifications=("USB-2.0", "USB-PHY-ULPI-1.1"),
        applicable_components=("pal", "link", "device", "host"),
    ),
    SpecDefinition(
        spec_id="USB-PHY-ULPI-1.1",
        title="UTMI+ Low Pin Interface (ULPI) Specification",
        revision="Revision 1.1",
        publication_date="October 20, 2004",
        metadata_source="cover p1",
        provenance="third-party-mirror",
        acquisition_status="unavailable_from_official_source",
        organization="ULPI Working Group (ARC, Conexant, Mentor, Philips, SMSC, TransDimension)",
        category="Transceiver & PHY Interface",
        phase="initial_usb2",
        source_url="https://cdn.sparkfun.com/assets/4/3/e/3/2/ULPI_v1_1.pdf",
        filename="ULPI_v1_1.pdf",
        expected_format="pdf",
        superseded_versions=("ULPI Revision 1.0 (2004-02-25)",),
        related_specifications=("USB-2.0", "USB-PHY-UTMI-1.05", "USB-OTG-2.0-AMEND"),
        applicable_components=("pal", "link", "otg", "device", "host"),
    ),
    SpecDefinition(
        spec_id="USB-HOST-USBDI-1.0",
        title="Open Universal Serial Bus Driver Interface (OpenUSBDI) Specification",
        revision="Revision 1.0",
        publication_date="July 17, 2000",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF (Intel, Microsoft)",
        category="Host Software Architecture",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/usbdi10.pdf",
        filename="usbdi10.pdf",
        expected_format="pdf",
        related_specifications=("USB-1.1", "USB-2.0"),
        applicable_components=("host", "usbd"),
    ),
    # =========================================================================
    # 3. USB Mass Storage Class (Overview, BOT, UASP, CBI, UFI, Boot) & T10 SCSI
    # =========================================================================
    SpecDefinition(
        spec_id="USB-MSC-OVERVIEW-1.4",
        title="Universal Serial Bus Mass Storage Class Specification Overview",
        revision="Revision 1.4",
        publication_date="February 19, 2010",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Mass Storage Class (MSC)",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/Mass_Storage_Specification_Overview_v1.4_2-19-2010.pdf",
        filename="Mass_Storage_Specification_Overview_v1.4_2-19-2010.pdf",
        expected_format="pdf",
        superseded_versions=("MSC Overview Rev 1.0", "MSC Overview Rev 1.1", "MSC Overview Rev 1.2", "MSC Overview Rev 1.3"),
        related_specifications=("USB-2.0", "USB-MSC-BOT-1.0", "USB-MSC-UASP-1.0", "T10-SCSI-OPCODES"),
        applicable_components=("msc", "msc_bot", "msc_uasp", "scsi"),
    ),
    SpecDefinition(
        spec_id="USB-MSC-BOT-1.0",
        title="Universal Serial Bus Mass Storage Class Bulk-Only Transport (BOT)",
        revision="Revision 1.0",
        publication_date="September 31, 1999",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Mass Storage Class (MSC)",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/usbmassbulk_10.pdf",
        filename="usbmassbulk_10.pdf",
        expected_format="pdf",
        superseded_versions=("Bulk-Only Transport Rev 0.9",),
        related_specifications=("USB-2.0", "USB-MSC-OVERVIEW-1.4", "T10-SCSI-OPCODES", "T10-SCSI-ASC", "USB-CTS-BUNDLE-2026"),
        applicable_components=("msc", "msc_bot", "scsi"),
    ),
    SpecDefinition(
        spec_id="USB-MSC-UASP-1.0",
        title="Universal Serial Bus Mass Storage Class — USB Attached SCSI Protocol (UASP)",
        revision="Revision 1.0",
        publication_date="June 24, 2009",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Mass Storage Class (MSC)",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/uasp_1_0.zip",
        filename="uasp_1_0.zip",
        expected_format="zip",
        primary_extracted_relpath="uasp_1_0/UASP Rev 1.0.pdf",
        related_specifications=(
            "USB-2.0",
            "USB-3.2",
            "USB-MSC-OVERVIEW-1.4",
            "USB-MSC-UASP-BOOT-1.0",
            "T10-SCSI-OPCODES",
            "T10-SCSI-ASC",
            "USB-CTS-BUNDLE-2026",
        ),
        applicable_components=("msc", "msc_uasp", "scsi"),
    ),
    SpecDefinition(
        spec_id="USB-MSC-UASP-BOOT-1.0",
        title="Universal Serial Bus Mass Storage Class — USB Attached SCSI Protocol (UASP) Bootability Specification",
        revision="Revision 1.0",
        publication_date="March 04, 2013",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Mass Storage Class (MSC)",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/UASP_Bootability_Rev_1_0.zip",
        filename="UASP_Bootability_Rev_1_0.zip",
        expected_format="zip",
        primary_extracted_relpath="UASP Bootability Rev 1_0/UASP Bootability Rev 1.0.pdf",
        related_specifications=("USB-MSC-UASP-1.0", "USB-MSC-BOOT-1.0"),
        applicable_components=("msc", "msc_uasp", "scsi"),
    ),
    SpecDefinition(
        spec_id="USB-MSC-BOOT-1.0",
        title="Universal Serial Bus Mass Storage Class Bootability Specification",
        revision="Revision 1.0",
        publication_date="October 25, 2004",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Mass Storage Class (MSC)",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/usb_msc_boot_1.0.pdf",
        filename="usb_msc_boot_1.0.pdf",
        expected_format="pdf",
        related_specifications=("USB-MSC-OVERVIEW-1.4", "USB-MSC-BOT-1.0", "T10-SCSI-OPCODES"),
        applicable_components=("msc", "msc_bot", "scsi"),
    ),
    SpecDefinition(
        spec_id="USB-MSC-CBI-1.1",
        title="Universal Serial Bus Mass Storage Class Control/Bulk/Interrupt (CBI) Transport",
        revision="Revision 1.1",
        publication_date="June 23, 2003",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Mass Storage Class (MSC)",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/usb_msc_cbi_1.1.pdf",
        filename="usb_msc_cbi_1.1.pdf",
        expected_format="pdf",
        superseded_versions=("MSC CBI Transport Rev 1.0 (1998-12-14)",),
        related_specifications=("USB-MSC-OVERVIEW-1.4", "USB-MSC-UFI-1.0"),
        applicable_components=("msc",),
    ),
    SpecDefinition(
        spec_id="USB-MSC-UFI-1.0",
        title="Universal Serial Bus Mass Storage Class UFI Command Specification",
        revision="Revision 1.0",
        publication_date="December 14, 1998",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Mass Storage Class (MSC)",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/usbmass-ufi10.pdf",
        filename="usbmass-ufi10.pdf",
        expected_format="pdf",
        related_specifications=("USB-MSC-OVERVIEW-1.4", "USB-MSC-BOT-1.0", "USB-MSC-CBI-1.1", "T10-SCSI-OPCODES"),
        applicable_components=("msc", "scsi"),
    ),
    SpecDefinition(
        spec_id="T10-SCSI-OPCODES",
        title="SCSI Operation Codes — Numeric Sorted Listing (SPC / SBC Normative Opcode Table)",
        revision="not stated in document",
        publication_date="5/26/15",
        metadata_source="text header lines 1-5",
        provenance="official",
        organization="INCITS Technical Committee T10",
        category="SCSI Commands (SPC / SBC)",
        phase="initial_usb2",
        source_url="https://www.t10.org/lists/op-num.txt",
        filename="t10_scsi_op_num.txt",
        expected_format="text",
        related_specifications=("T10-SCSI-ASC", "USB-MSC-BOT-1.0", "USB-MSC-UASP-1.0"),
        applicable_components=("scsi", "msc_bot", "msc_uasp"),
    ),
    SpecDefinition(
        spec_id="T10-SCSI-ASC",
        title="SCSI Additional Sense Code (ASC/ASCQ) Assignments — Numeric Sorted Listing",
        revision="not stated in document",
        publication_date="Thu Nov 28 2024 at 17:41",
        metadata_source="text header lines 1-5",
        provenance="official",
        organization="INCITS Technical Committee T10",
        category="SCSI Commands (SPC / SBC)",
        phase="initial_usb2",
        source_url="https://www.t10.org/lists/asc-num.txt",
        filename="t10_scsi_asc_num.txt",
        expected_format="text",
        related_specifications=("T10-SCSI-OPCODES", "USB-MSC-BOT-1.0", "USB-MSC-UASP-1.0"),
        applicable_components=("scsi", "msc_bot", "msc_uasp"),
    ),
    # =========================================================================
    # 4. USB Communications Device Class (CDC 1.2, ACM/PSTN, ECM, NCM, EEM, MBIM) & RNDIS
    # =========================================================================
    SpecDefinition(
        spec_id="USB-CDC-1.2-PACKAGE",
        title=(
            "Universal Serial Bus Class Definitions for Communications Devices "
            "(CDC 1.2 Core with Errata & ECN through Apr 3, 2025, PSTN/ACM 1.2, "
            "ECM 1.2, ATM 1.2, ISDN 1.2, and WMC 1.1)"
        ),
        revision="Revision 1.2 with Errata and ECN through April 3, 2025",
        publication_date="April 3, 2025",
        metadata_source="cover p1 (consolidation cutoff)",
        provenance="official",
        organization="USB-IF",
        category="Communications Device Class (CDC)",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/CDC1.2_WMC1.1_012011_0.zip",
        filename="CDC1.2_WMC1.1_012011_0.zip",
        expected_format="zip",
        primary_extracted_relpath="CDC1.2_WMC1.1_012011/CDC120_with_Errata_and_ECN_through_Apr_3_2025.pdf",
        superseded_versions=("USB CDC Specification Rev 1.1 (1999-01-19)",),
        amendments_and_errata=(
            "CDC120-Errata1.pdf (2010-11-03)",
            "USB-CDC-1.2-ERRATA-2012 (2012-08-02)",
            "CDC120_with_Errata_and_ECN_through_Apr_3_2025.pdf",
        ),
        related_specifications=(
            "USB-2.0",
            "USB-CDC-1.2-ERRATA-2012",
            "USB-CDC-NCM-1.0",
            "USB-CDC-NCM-1.1",
            "USB-CDC-EEM-1.0",
            "USB-CDC-MBIM-1.0",
        ),
        applicable_components=("cdc", "cdc_acm", "cdc_ecm", "composite"),
    ),
    SpecDefinition(
        spec_id="USB-CDC-1.2-ERRATA-2012",
        title="Errata for USB Class Definitions for Communications Devices (CDC 1.2 and WMC 1.1)",
        revision="Revision 1.2",
        publication_date="December 6, 2012",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Communications Device Class (CDC)",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/CDC1.2_WMC1.1_052013.zip",
        filename="CDC1.2_WMC1.1_052013.zip",
        expected_format="zip",
        primary_extracted_relpath="2012-08-02-CDC120_errata.pdf",
        related_specifications=("USB-CDC-1.2-PACKAGE",),
        applicable_components=("cdc", "cdc_acm", "cdc_ecm"),
    ),
    SpecDefinition(
        spec_id="USB-CDC-NCM-1.0",
        title="Universal Serial Bus Communications Class Subclass Specification for Network Control Model Devices",
        revision="Revision 1.0 (Errata 1)",
        publication_date="November 24, 2010",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Communications Device Class (CDC)",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/NCM10_012011.zip",
        filename="NCM10_012011.zip",
        expected_format="zip",
        primary_extracted_relpath="NCM10_012011/NCM10/NCM10-20101124-track.pdf",
        amendments_and_errata=("NCM10-Errata1.pdf",),
        related_specifications=("USB-CDC-1.2-PACKAGE", "USB-CDC-NCM-1.1", "USB-CDC-ECM-1.2"),
        applicable_components=("cdc", "cdc_ncm"),
    ),
    SpecDefinition(
        spec_id="USB-CDC-NCM-1.1",
        title="Universal Serial Bus Communications Class Subclass Specification for Network Control Model Devices (with mDNS/TCPKA Supplement)",
        revision="Revision 1.1",
        publication_date="February 5, 2026",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Communications Device Class (CDC)",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/NCM11_20260205.zip",
        filename="NCM11_20260205.zip",
        expected_format="zip",
        primary_extracted_relpath="NCM11_20260205/NCM11_20260205.pdf",
        superseded_versions=("USB-CDC-NCM-1.0 (2010-11-24)",),
        amendments_and_errata=("NCM11-Errata_20260205.pdf", "mdns-tcpka-for-usb.pdf"),
        related_specifications=("USB-CDC-1.2-PACKAGE", "USB-CDC-NCM-1.0"),
        applicable_components=("cdc", "cdc_ncm"),
    ),
    SpecDefinition(
        spec_id="USB-CDC-EEM-1.0",
        title="Universal Serial Bus Communications Class Subclass Specification for Ethernet Emulation Model Devices",
        revision="Revision 1.0",
        publication_date="February 2, 2005",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Communications Device Class (CDC)",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/CDC_EEM10.pdf",
        filename="CDC_EEM10.pdf",
        expected_format="pdf",
        related_specifications=("USB-CDC-1.2-PACKAGE",),
        applicable_components=("cdc", "cdc_eem"),
    ),
    SpecDefinition(
        spec_id="USB-CDC-MBIM-1.0",
        title="Universal Serial Bus Communications Class Subclass Specification for Mobile Broadband Interface Model",
        revision="Revision 1.0 Errata-1",
        publication_date="May 1, 2013",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Communications Device Class (CDC)",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/MBIM10Errata1_073013.zip",
        filename="MBIM10Errata1_073013.zip",
        expected_format="zip",
        primary_extracted_relpath="MBIM10Errata1/MBIM v1 0 - errata-1.pdf",
        superseded_versions=("MBIM Revision 1.0 (2011-11-18)",),
        related_specifications=("USB-CDC-1.2-PACKAGE", "USB-CDC-NCM-1.0", "USB-CTS-MBIM-1.0"),
        applicable_components=("cdc", "cdc_ncm"),
    ),
    SpecDefinition(
        spec_id="MS-RNDIS",
        title="[MS-RNDIS]: Remote Network Driver Interface Specification (RNDIS) Protocol",
        revision="5.0",
        publication_date="Thursday, May 1, 2014",
        metadata_source="revision summary p3; release footer p1 (history lists 05/15/2014)",
        provenance="official",
        organization="Microsoft Corporation",
        category="RNDIS Networking",
        phase="initial_usb2",
        source_url="https://download.microsoft.com/download/5/0/1/501ED102-E53F-4CE0-AA6B-B0F93629DDC6/Windows/%5BMS-RNDIS%5D.pdf",
        filename="MS-RNDIS.pdf",
        expected_format="pdf",
        related_specifications=("USB-2.0", "USB-CDC-1.2-PACKAGE", "MS-OS-2.0-DESC"),
        applicable_components=("rndis", "cdc", "composite"),
    ),
    # =========================================================================
    # 5. USB Human Interface Device (HID 1.11, Usage Tables HUT 1.7 / 1.5, PID)
    # =========================================================================
    SpecDefinition(
        spec_id="USB-HID-1.11",
        title="Device Class Definition for Human Interface Devices (HID)",
        revision="Version 1.11",
        publication_date="5/27/01",
        metadata_source="cover p1 (footer also states 6/27/01)",
        provenance="official",
        organization="USB-IF",
        category="Human Interface Device (HID)",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/hid1_11.pdf",
        filename="hid1_11.pdf",
        expected_format="pdf",
        superseded_versions=("HID Version 1.0 (1997)", "HID Version 1.1 (1999-04-07)"),
        related_specifications=("USB-2.0", "USB-HUT-1.7", "USB-HUT-1.5", "USB-HID-PID-1.01"),
        applicable_components=("hid", "hid_report", "hid_boot"),
    ),
    SpecDefinition(
        spec_id="USB-HUT-1.7",
        title="HID Usage Tables for Universal Serial Bus (HUT)",
        revision="Version 1.7",
        publication_date="January 26, 2026",
        metadata_source="cover p1; revision history p4",
        provenance="official",
        organization="USB-IF",
        category="Human Interface Device (HID)",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/hut1_7.pdf",
        filename="hut1_7.pdf",
        expected_format="pdf",
        superseded_versions=(
            "HUT 1.11 (2001-06-27)",
            "HUT 1.12v2 (2004-10-28)",
            "HUT 1.21 (2020-11-17)",
            "HUT 1.22 (2021-03-31)",
            "HUT 1.3.0 (2022-01-21)",
            "HUT 1.4 (2022-10-28)",
            "HUT 1.5 (2023-10-20)",
            "HUT 1.6 (2025-02-05)",
        ),
        related_specifications=("USB-HID-1.11", "USB-HUT-1.5"),
        applicable_components=("hid", "hid_report", "hid_usages"),
    ),
    SpecDefinition(
        spec_id="USB-HUT-1.5",
        title="HID Usage Tables for Universal Serial Bus (HUT) — Baseline v1.5 Snapshot",
        revision="Version 1.5",
        publication_date="January 26, 2024",
        metadata_source="cover p1; revision history p4",
        provenance="official",
        organization="USB-IF",
        category="Human Interface Device (HID)",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/hut1_5.pdf",
        filename="hut1_5.pdf",
        expected_format="pdf",
        superseded_versions=("HUT 1.12v2", "HUT 1.21", "HUT 1.22", "HUT 1.3.0", "HUT 1.4"),
        related_specifications=("USB-HID-1.11", "USB-HUT-1.7"),
        applicable_components=("hid", "hid_usages"),
    ),
    SpecDefinition(
        spec_id="USB-HID-PID-1.01",
        title="Device Class Definition for Physical Interface Devices (PID)",
        revision="Version 1.0",
        publication_date="9/8/99",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Human Interface Device (HID)",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/pid1_01_0.pdf",
        filename="pid1_01_0.pdf",
        expected_format="pdf",
        related_specifications=("USB-HID-1.11", "USB-HUT-1.7"),
        applicable_components=("hid",),
    ),
    # =========================================================================
    # 6. USB Video Class (UVC 1.1 & UVC 1.5)
    # =========================================================================
    SpecDefinition(
        spec_id="USB-UVC-1.1",
        title=(
            "Universal Serial Bus Device Class Definition for Video Devices "
            "(UVC 1.1 Core, Transport, Uncompressed, MJPEG, Frame-Based, "
            "Stream-Based, DV, MPEG-2 TS, and H.264 Payload Specifications)"
        ),
        revision="Revision 1.1",
        publication_date="June 1, 2005",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Video Class (UVC)",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/USB_Video_Class_1_1_090711.zip",
        filename="USB_Video_Class_1_1_090711.zip",
        expected_format="zip",
        primary_extracted_relpath="USB Video Class 1_1/USB_Video_Class_1.1.pdf",
        superseded_versions=("UVC Revision 1.0 (2003-09-04)",),
        amendments_and_errata=("Video_Payload_H264_09Aug2011_errata.pdf",),
        related_specifications=("USB-2.0", "USB-IAD-CLASS-1.0", "USB-UVC-1.5", "USB-CTS-BUNDLE-2026"),
        applicable_components=("uvc", "composite", "transfers"),
    ),
    SpecDefinition(
        spec_id="USB-UVC-1.5",
        title=(
            "Universal Serial Bus Device Class Definition for Video Devices "
            "(UVC 1.5 Core, Transport, Uncompressed, MJPEG, Frame-Based, "
            "Stream-Based, DV, MPEG-2 TS, H.264, and VP8 Payload Specifications)"
        ),
        revision="Revision 1.5",
        publication_date="August 9, 2012",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Video Class (UVC)",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/USB_Video_Class_1_5.zip",
        filename="USB_Video_Class_1_5.zip",
        expected_format="zip",
        primary_extracted_relpath="USB Video Class 1_5/UVC 1.5 Class specification.pdf",
        superseded_versions=("USB-UVC-1.1 (2005-06-01)",),
        related_specifications=("USB-2.0", "USB-3.2", "USB-IAD-CLASS-1.0", "USB-UVC-1.1", "USB-CTS-BUNDLE-2026"),
        applicable_components=("uvc", "composite", "transfers"),
    ),
    # =========================================================================
    # 7. USB Audio Class (UAC 1.0, UAC 2.0, Basic Audio, MIDI 1.0 & 2.0)
    # =========================================================================
    SpecDefinition(
        spec_id="USB-UAC-1.0",
        title="Universal Serial Bus Device Class Definition for Audio Devices",
        revision="Release 1.0",
        publication_date="March 18, 1998",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Audio Class (UAC)",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/audio10.pdf",
        filename="audio10.pdf",
        expected_format="pdf",
        related_specifications=("USB-1.1", "USB-2.0", "USB-UAC-1.0-FRMTS", "USB-UAC-1.0-TERMT", "USB-MIDI-1.0"),
        applicable_components=("uac", "uac1", "transfers"),
    ),
    SpecDefinition(
        spec_id="USB-UAC-1.0-FRMTS",
        title="Universal Serial Bus Device Class Definition for Audio Data Formats",
        revision="Release 1.0",
        publication_date="March 18, 1998",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Audio Class (UAC)",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/frmts10.pdf",
        filename="frmts10.pdf",
        expected_format="pdf",
        related_specifications=("USB-UAC-1.0", "USB-UAC-1.0-TERMT"),
        applicable_components=("uac", "uac1"),
    ),
    SpecDefinition(
        spec_id="USB-UAC-1.0-TERMT",
        title="Universal Serial Bus Device Class Definition for Terminal Types",
        revision="Release 1.0",
        publication_date="March 18, 1998",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Audio Class (UAC)",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/termt10.pdf",
        filename="termt10.pdf",
        expected_format="pdf",
        related_specifications=("USB-UAC-1.0", "USB-UAC-1.0-FRMTS"),
        applicable_components=("uac", "uac1"),
    ),
    SpecDefinition(
        spec_id="USB-UAC-2.0-PACKAGE",
        title=(
            "Universal Serial Bus Device Class Definition for Audio Devices "
            "(Audio 2.0 Core, Audio Data Formats 2.0, and Terminal Types 2.0)"
        ),
        revision="Release 2.0",
        publication_date="May 31, 2006",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Audio Class (UAC)",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/Audio2.0_final.zip",
        filename="Audio2.0_final.zip",
        expected_format="zip",
        primary_extracted_relpath="Audio2.0 final/Audio20 final.pdf",
        amendments_and_errata=("USB-UAC-2.0-CONSOLIDATED-2026",),
        related_specifications=("USB-2.0", "USB-IAD-CLASS-1.0", "USB-UAC-2.0-CONSOLIDATED-2026"),
        applicable_components=("uac", "uac2", "composite", "transfers"),
    ),
    SpecDefinition(
        spec_id="USB-UAC-2.0-CONSOLIDATED-2026",
        title="Universal Serial Bus Device Class Definition for Audio Devices Release 2.0 with Errata and ECN through September 14, 2026",
        revision="Release 2.0 with Errata and ECN through September 14, 2026",
        publication_date="September 2026",
        metadata_source="cover p1 (cutoff September 14, 2026)",
        provenance="official",
        organization="USB-IF",
        category="Audio Class (UAC)",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/Audio2_with_Errata_and_ECN_through_Sep_14_2026.pdf",
        filename="Audio2_with_Errata_and_ECN_through_Sep_14_2026.pdf",
        expected_format="pdf",
        superseded_versions=("Audio 2.0 Base (2006-05-31)",),
        related_specifications=("USB-UAC-2.0-PACKAGE", "USB-2.0", "USB-IAD-CLASS-1.0"),
        applicable_components=("uac", "uac2", "composite", "transfers"),
    ),
    SpecDefinition(
        spec_id="USB-MIDI-1.0",
        title="Universal Serial Bus Device Class Definition for MIDI Devices",
        revision="Release 1.0",
        publication_date="Nov 1, 1999",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Audio Class (UAC) / MIDI",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/midi10.pdf",
        filename="midi10.pdf",
        expected_format="pdf",
        related_specifications=("USB-UAC-1.0", "USB-MIDI-2.0"),
        applicable_components=("uac", "midi"),
    ),
    SpecDefinition(
        spec_id="USB-MIDI-2.0",
        title="Universal Serial Bus Device Class Definition for MIDI Devices",
        revision="Release 2.0",
        publication_date="May 5, 2020",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Audio Class (UAC) / MIDI",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/USB%20MIDI%20v2_0.pdf",
        filename="USB_MIDI_v2_0.pdf",
        expected_format="pdf",
        related_specifications=("USB-MIDI-1.0", "USB-UAC-2.0-CONSOLIDATED-2026"),
        applicable_components=("uac", "midi"),
    ),
    # =========================================================================
    # 8. USB Device Firmware Upgrade (DFU 1.1)
    # =========================================================================
    SpecDefinition(
        spec_id="USB-DFU-1.1",
        title="Universal Serial Bus Device Class Specification for Device Firmware Upgrade",
        revision="Version 1.1",
        publication_date="Aug 5, 2004",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Device Firmware Upgrade (DFU)",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/DFU_1.1.pdf",
        filename="DFU_1.1.pdf",
        expected_format="pdf",
        superseded_versions=("DFU Version 1.0 (1999-05-13)",),
        related_specifications=("USB-2.0",),
        applicable_components=("dfu", "ch9", "transfers"),
    ),
    # =========================================================================
    # 9. USB/IP and Tunnelling Protocols (Linux USB/IP & USB-IF MA-USB 1.0a)
    # =========================================================================
    SpecDefinition(
        spec_id="LINUX-USBIP",
        title="USB/IP Protocol Specification",
        revision="not stated in document",
        publication_date="not stated in document",
        metadata_source="RST header; no document revision/date (wire version is separate)",
        provenance="official",
        organization="Linux Kernel Organization (kernel.org)",
        category="USB/IP & Tunneling",
        phase="initial_usb2",
        source_url="https://raw.githubusercontent.com/torvalds/linux/master/Documentation/usb/usbip_protocol.rst",
        filename="usbip_protocol.rst",
        expected_format="text",
        related_specifications=("USB-2.0", "USB-3.2", "USB-MAUSB-1.0A"),
        applicable_components=("usbip", "host", "device", "sim"),
        redistribution_restrictions="GPL-2.0 Linux kernel documentation; kept in local references/ corpus.",
        fallback_urls=(
            "https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/plain/Documentation/usb/usbip_protocol.rst",
        ),
    ),
    SpecDefinition(
        spec_id="USB-MAUSB-1.0A",
        title="Media Agnostic USB (MA-USB) Specification",
        revision="Release 1.0a",
        publication_date="July 29, 2015",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="USB/IP & Tunneling",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/Media_Agnostic_USB_v1.0a.zip",
        filename="Media_Agnostic_USB_v1.0a.zip",
        expected_format="zip",
        primary_extracted_relpath="Media Agnostic USB v1.0a/MA USB v1.0a-final.pdf",
        superseded_versions=("Wi-Fi Alliance WiGig Serial Extension v1.2",),
        related_specifications=("USB-2.0", "USB-3.2", "LINUX-USBIP"),
        applicable_components=("usbip", "tunneling"),
    ),
    # =========================================================================
    # 10. USB Compliance & Interoperability Test Specifications
    # =========================================================================
    SpecDefinition(
        spec_id="USB-CTS-BUNDLE-2026",
        title=(
            "USB-IF Command Verifier & Class Compliance Test Specifications Bundle "
            "(USBCV Chapter 9, MSC 1.1a, UASP 0.9b, UVC 1.1 & 1.5, UAC 3.0 1.10, "
            "USB 3.2 CV 1.22, USB 3.2 Hub 1.21, xHCI 1.21, Billboard 1.1, Type-C Bridge 1.02)"
        ),
        revision="Revision 1.42",
        publication_date="June 19, 2019",
        metadata_source="cover p1 (running header also states 7/10/2019)",
        provenance="official",
        organization="USB-IF",
        category="Compliance & Interoperability Testing",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/USB3CV_XHCICV_CTSs_November_2026.zip",
        filename="USB3CV_XHCICV_CTSs_November_2026.zip",
        expected_format="zip",
        primary_extracted_relpath="USBCVSpec.pdf",
        related_specifications=(
            "USB-2.0",
            "USB-MSC-BOT-1.0",
            "USB-MSC-UASP-1.0",
            "USB-UVC-1.1",
            "USB-UVC-1.5",
            "USB-UAC-3.0",
            "USB-3.2",
            "USB-HC-XHCI-1.2B",
        ),
        applicable_components=("conformance", "ch9", "hub", "msc_bot", "msc_uasp", "uvc", "uac"),
    ),
    SpecDefinition(
        spec_id="USB-CTS-TEST-PROC-1.3",
        title="USB-IF Compliance Program Test Procedure",
        revision="Revision 1.3",
        publication_date="February 2004",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Compliance & Interoperability Testing",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/USB-IFTestProc1_3.pdf",
        filename="USB-IFTestProc1_3.pdf",
        expected_format="pdf",
        related_specifications=("USB-2.0", "USB-CTS-2.0-MATRIX", "USB-CTS-BUNDLE-2026"),
        applicable_components=("conformance", "ch9", "hub", "host", "device"),
    ),
    SpecDefinition(
        spec_id="USB-CTS-2.0-MATRIX",
        title="USB 2.0 Compliance Test Matrix",
        revision="not stated in document",
        publication_date="not stated in document",
        metadata_source="entire document p1",
        provenance="official",
        organization="USB-IF",
        category="Compliance & Interoperability Testing",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/USB_2.0_Test_Matrix.pdf",
        filename="USB_2.0_Test_Matrix.pdf",
        expected_format="pdf",
        related_specifications=("USB-2.0", "USB-CTS-BUNDLE-2026", "USB-CTS-2.0-ELEC-1.08"),
        applicable_components=("conformance", "ch9", "hub", "host", "device"),
    ),
    SpecDefinition(
        spec_id="USB-CTS-2.0-ELEC-1.08",
        title="USB 2.0 Electrical Compliance Test Specification",
        revision="Version 1.08",
        publication_date="April 2026",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Compliance & Interoperability Testing",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/USB2%20Electrical%20Compliance%20Specification%20v1.08.pdf",
        filename="USB2_Electrical_Compliance_Specification_v1.08.pdf",
        expected_format="pdf",
        related_specifications=("USB-2.0", "USB-CTS-EHSET-1.01"),
        applicable_components=("conformance", "link", "pal"),
    ),
    SpecDefinition(
        spec_id="USB-CTS-EHSET-1.01",
        title="Embedded High-Speed Host Electrical Test Procedure",
        revision="Revision 1.01",
        publication_date="May 5, 2006",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Compliance & Interoperability Testing",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/EHSET_v1.01%281%29.pdf",
        filename="EHSET_v1.01.pdf",
        expected_format="pdf",
        related_specifications=("USB-2.0", "USB-OTG-2.0-AMEND"),
        applicable_components=("conformance", "host", "otg"),
    ),
    SpecDefinition(
        spec_id="USB-CTS-OTGEH-1.2",
        title="USB On-The-Go and Embedded Host Compliance Plan for the USB 2.0 Specification",
        revision="Version 1.2",
        publication_date="July 27, 2012",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Compliance & Interoperability Testing",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/otgeh_compliance_plan_1_2.pdf",
        filename="otgeh_compliance_plan_1_2.pdf",
        expected_format="pdf",
        related_specifications=("USB-2.0", "USB-OTG-2.0-AMEND"),
        applicable_components=("conformance", "otg", "host", "device"),
    ),
    SpecDefinition(
        spec_id="USB-CTS-TARGETED-HOST-1.0",
        title="Targeted Host Compliance Test Specification",
        revision="1.00",
        publication_date="Feb 27, 2019",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Compliance & Interoperability Testing",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/Targeted%20Host%20Compliance%20Test%20Specification%20v1.00.pdf",
        filename="Targeted_Host_Compliance_Test_Specification_v1.00.pdf",
        expected_format="pdf",
        related_specifications=("USB-2.0", "USB-OTG-2.0-AMEND"),
        applicable_components=("conformance", "host", "otg"),
    ),
    SpecDefinition(
        spec_id="USB-CTS-MBIM-1.0",
        title="Universal Serial Bus Communications Class MBIM Compliance Test Specification",
        revision="Revision 1.0",
        publication_date="February 7, 2013",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Compliance & Interoperability Testing",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/MBIM-Compliance-1.0.pdf",
        filename="MBIM-Compliance-1.0.pdf",
        expected_format="pdf",
        related_specifications=("USB-CDC-MBIM-1.0", "USB-CDC-NCM-1.0"),
        applicable_components=("conformance", "cdc", "cdc_ncm"),
    ),
    # =========================================================================
    # 11. Additional Normative References & Companion Device Classes (USB 2.0)
    # =========================================================================
    SpecDefinition(
        spec_id="RFC-2119",
        title="Key words for use in RFCs to Indicate Requirement Levels",
        revision="Request for Comments: 2119",
        publication_date="March 1997",
        metadata_source="text header p1",
        provenance="official",
        organization="IETF",
        category="Normative Requirement Keywords",
        phase="initial_usb2",
        source_url="https://www.rfc-editor.org/rfc/rfc2119.txt",
        filename="rfc2119.txt",
        expected_format="text",
        amendments_and_errata=("RFC-8174",),
        related_specifications=("RFC-8174",),
        applicable_components=("all", "conformance"),
        redistribution_restrictions="IETF RFC public specification.",
    ),
    SpecDefinition(
        spec_id="RFC-8174",
        title="Ambiguity of Uppercase vs Lowercase in RFC 2119 Key Words",
        revision="Request for Comments: 8174",
        publication_date="May 2017",
        metadata_source="text header p1",
        provenance="official",
        organization="IETF",
        category="Normative Requirement Keywords",
        phase="initial_usb2",
        source_url="https://www.rfc-editor.org/rfc/rfc8174.txt",
        filename="rfc8174.txt",
        expected_format="text",
        related_specifications=("RFC-2119",),
        applicable_components=("all", "conformance"),
        redistribution_restrictions="IETF RFC public specification.",
    ),
    SpecDefinition(
        spec_id="MS-OS-2.0-DESC",
        title="Microsoft OS 2.0 Descriptors Specification",
        revision="1",
        publication_date="July, 2018",
        metadata_source="docProps/core.xml cp:revision (package revision); document header (date)",
        provenance="official",
        organization="Microsoft Corporation",
        category="Vendor & Platform Descriptors",
        phase="initial_usb2",
        source_url="https://download.microsoft.com/download/3/5/6/3563ED4A-F318-4B66-A181-AB1D8F6FD42D/MS_OS_2_0_desc.docx",
        filename="MS_OS_2_0_desc.docx",
        expected_format="docx",
        superseded_versions=("Microsoft OS 1.0 Descriptors Specification",),
        related_specifications=("USB-2.0", "MS-RNDIS"),
        applicable_components=("ch9", "composite", "rndis", "device"),
    ),
    SpecDefinition(
        spec_id="USB-BC-1.2",
        title="Battery Charging Specification (including Errata)",
        revision="Revision 1.2",
        publication_date="March 15, 2012",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Power & Battery Charging",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/BCv1.2_070312_0.zip",
        filename="BCv1.2_070312_0.zip",
        expected_format="zip",
        primary_extracted_relpath="BCv1.2_070312/BCv1.2_070312/BC1.2 plus errata 2012-3-15.pdf",
        superseded_versions=("Battery Charging Rev 1.1 (2009-04-15)",),
        related_specifications=("USB-2.0", "USB-OTG-2.0-AMEND"),
        applicable_components=("pal", "link", "otg"),
    ),
    SpecDefinition(
        spec_id="USB-PRINTER-1.1",
        title="Universal Serial Bus Device Class Definition for Printing Devices",
        revision="Version 1.1",
        publication_date="January 2000",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Companion Device Classes",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/usbprint11a021811.pdf",
        filename="usbprint11a021811.pdf",
        expected_format="pdf",
        superseded_versions=("Printer Class Version 1.0",),
        related_specifications=("USB-2.0",),
        applicable_components=("class_printer",),
    ),
    SpecDefinition(
        spec_id="USB-CCID-1.1",
        title="Specification for Integrated Circuit(s) Cards Interface Devices (CCID)",
        revision="Revision 1.1",
        publication_date="April 22rd, 2005",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Companion Device Classes",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/DWG_Smart-Card_CCID_Rev110.pdf",
        filename="DWG_Smart-Card_CCID_Rev110.pdf",
        expected_format="pdf",
        superseded_versions=("CCID Revision 1.0",),
        related_specifications=("USB-2.0",),
        applicable_components=("class_ccid",),
    ),
    SpecDefinition(
        spec_id="USB-TMC-1.0",
        title="Universal Serial Bus Test and Measurement Class Specification (USBTMC) & USB488 Subclass",
        revision="Revision 1.0",
        publication_date="April 14, 2003",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Companion Device Classes",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/USBTMC_1_006a.zip",
        filename="USBTMC_1_006a.zip",
        expected_format="zip",
        primary_extracted_relpath="USBTMC_1_00.pdf",
        related_specifications=("USB-2.0",),
        applicable_components=("class_tmc",),
    ),
    SpecDefinition(
        spec_id="USB-MTP-1.1",
        title="Universal Serial Bus Media Transfer Protocol (MTP) Specification",
        revision="Revision 1.1",
        publication_date="April 6th, 2011",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Companion Device Classes",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/MTPv1_1.zip",
        filename="MTPv1_1.zip",
        expected_format="zip",
        primary_extracted_relpath="MTPv1_1/MTPforUSB-IFv1.1.pdf",
        superseded_versions=("MTP Revision 1.0", "Still Image Capture Class 1.0"),
        related_specifications=("USB-2.0",),
        applicable_components=("class_mtp",),
    ),
    SpecDefinition(
        spec_id="USB-DEBUG-1.0",
        title="Universal Serial Bus Debug Class Specification",
        revision="Revision 1.0",
        publication_date="July 14, 2015",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Companion Device Classes",
        phase="initial_usb2",
        source_url="https://www.usb.org/sites/default/files/documents/usb_debug_class_rev_1_0_final_0.pdf",
        filename="usb_debug_class_rev_1_0_final_0.pdf",
        expected_format="pdf",
        related_specifications=("USB-2.0", "USB-3.2"),
        applicable_components=("debug",),
    ),
    # =========================================================================
    # 12. Future Architectural Consideration Specifications
    #     (USB 3.x, xHCI, USB Type-C, USB Power Delivery, USB4, UAC 3.0/4.0, eUSB2)
    # =========================================================================
    SpecDefinition(
        spec_id="USB-3.2",
        title="Universal Serial Bus 3.2 Specification (Revision 1.1 with ECNs)",
        revision="Revision 1.1",
        publication_date="June 2022",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Future Core Architecture (USB 3.x)",
        phase="future_expansion",
        source_url="https://www.usb.org/sites/default/files/usb_32_202206_1.zip",
        filename="usb_32_202206_1.zip",
        expected_format="zip",
        primary_extracted_relpath="usb_32_202206/usb_32_202206/USB 3.2 Revision 1.1.pdf",
        superseded_versions=(
            "USB 3.0 Revision 1.0 (2008-11-12)",
            "USB 3.1 Revision 1.0 (2013-07-26)",
            "USB 3.2 Revision 1.0 (2017-09-22)",
        ),
        related_specifications=("USB-2.0", "USB-HC-XHCI-1.2B", "USB-HC-XHCI-2.0", "USB-TYPEC-2.5"),
        applicable_components=("future_usb3", "ch9", "hub", "msc_uasp"),
    ),
    SpecDefinition(
        spec_id="USB-OTG-EH-3.0",
        title="On-The-Go and Embedded Host Supplement to the USB Revision 3.0 Specification",
        revision="Revision 1.1",
        publication_date="May 10, 2012",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Future Core Architecture (USB 3.x)",
        phase="future_expansion",
        source_url="https://www.usb.org/sites/default/files/documents/usb_otg_and_eh_3-0_release_1_1_10may2012.pdf",
        filename="usb_otg_and_eh_3-0_release_1_1_10may2012.pdf",
        expected_format="pdf",
        related_specifications=("USB-3.2", "USB-OTG-2.0-AMEND"),
        applicable_components=("future_usb3", "otg"),
    ),
    SpecDefinition(
        spec_id="USB-EUSB2-1.2",
        title="Embedded USB2 (eUSB2) Physical Layer Supplement to the USB Revision 2.0 Specification (with V2.0 Supplement)",
        revision="Revision 1.2",
        publication_date="15 November 2021",
        metadata_source="cover p1; revision history p10",
        provenance="official",
        organization="USB-IF",
        category="Future PHY Architecture (eUSB2)",
        phase="future_expansion",
        source_url="https://www.usb.org/sites/default/files/eUSB2_0_20240927.zip",
        filename="eUSB2_0_20240927.zip",
        expected_format="zip",
        primary_extracted_relpath="eUSB2/eUSB2_1p2_20211217.pdf",
        related_specifications=("USB-2.0",),
        applicable_components=("future_eusb2", "pal"),
    ),
    SpecDefinition(
        spec_id="USB-HC-XHCI-1.2B",
        title="eXtensible Host Controller Interface for Universal Serial Bus (xHCI) Requirements Specification",
        revision="Revision 1.2b",
        publication_date="April 2023",
        metadata_source="cover p1",
        provenance="official",
        organization="Intel Corporation",
        category="Future Host Controller (xHCI)",
        phase="future_expansion",
        source_url="https://cdrdv2-public.intel.com/625472/625472_xHCI_Rev1_2b.pdf",
        filename="625472_xHCI_Rev1_2b.pdf",
        expected_format="pdf",
        superseded_versions=("xHCI Rev 1.0", "xHCI Rev 1.1", "xHCI Rev 1.2"),
        related_specifications=("USB-2.0", "USB-3.2", "USB-HC-XHCI-2.0", "USB-CTS-BUNDLE-2026"),
        applicable_components=("future_xhci", "host"),
    ),
    SpecDefinition(
        spec_id="USB-HC-XHCI-2.0",
        title="eXtensible Host Controller Interface for Universal Serial Bus (xHCI) Requirements Specification",
        revision="Revision 2.0",
        publication_date="October 2025",
        metadata_source="cover p1",
        provenance="official",
        organization="Intel Corporation",
        category="Future Host Controller (xHCI)",
        phase="future_expansion",
        source_url="https://cdrdv2-public.intel.com/868296/xHCI__Rev2.0.pdf",
        filename="xHCI__Rev2.0.pdf",
        expected_format="pdf",
        superseded_versions=("USB-HC-XHCI-1.2B",),
        related_specifications=("USB-2.0", "USB-3.2", "USB4-2.0", "USB-HC-XHCI-1.2B"),
        applicable_components=("future_xhci", "host"),
    ),
    SpecDefinition(
        spec_id="USB-TYPEC-2.5",
        title="USB Type-C Cable and Connector Specification",
        revision="Release 2.5",
        publication_date="March 2026",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Future Architecture (USB Type-C)",
        phase="future_expansion",
        source_url="https://www.usb.org/sites/default/files/USB%20Type-C%202.5%20Release%20202603.zip",
        filename="USB_Type-C_2.5_Release_202603.zip",
        expected_format="zip",
        primary_extracted_relpath="USB Type-C 2.5 Release 202603/USB Type-C Spec R2.5 - March 2026.pdf",
        superseded_versions=("USB Type-C Release 2.0", "USB Type-C Release 2.1", "USB Type-C Release 2.2", "USB Type-C Release 2.3", "USB Type-C Release 2.4"),
        related_specifications=("USB-2.0", "USB-3.2", "USB-PD-3.3", "USB4-2.0", "USB-TCPCI-2.0-1.3", "USB-UCSI-3.2"),
        applicable_components=("future_typec", "future_pd"),
    ),
    SpecDefinition(
        spec_id="USB-TCPCI-2.0-1.3",
        title="Universal Serial Bus Type-C Port Controller Interface Specification",
        revision="Revision 2.0, Version 1.3",
        publication_date="January 2022",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Future Architecture (USB Type-C)",
        phase="future_expansion",
        source_url="https://www.usb.org/sites/default/files/USB_TCPCI_R2_V1p3_30122_CLEAN.pdf",
        filename="USB_TCPCI_R2_V1p3_30122_CLEAN.pdf",
        expected_format="pdf",
        related_specifications=("USB-TYPEC-2.5", "USB-PD-3.3"),
        applicable_components=("future_typec", "future_pd"),
    ),
    SpecDefinition(
        spec_id="USB-UCSI-3.2",
        title="USB Type-C Connector System Software Interface (UCSI) Specification",
        revision="Revision 3.2 RC1",
        publication_date="09/22/2026",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Future Architecture (USB Type-C)",
        phase="future_expansion",
        source_url="https://www.usb.org/sites/default/files/USB%20Type-C%20Connector%20System%20Software%20Interface%20Revision_3.2%20OR.zip",
        filename="USB_Type-C_UCSI_Revision_3.2.zip",
        expected_format="zip",
        primary_extracted_relpath="USB Type-C Connector System Software Interface Revision_3.2 OR Clean.pdf",
        related_specifications=("USB-TYPEC-2.5", "USB-PD-3.3"),
        applicable_components=("future_typec", "future_pd"),
    ),
    SpecDefinition(
        spec_id="USB-PD-3.3",
        title="Universal Serial Bus Power Delivery Specification (Revision 3.3 v1.0, Companion R2.0 v1.3, R3.2 v1.2, and ECNs)",
        revision="Release 3.3, Version 1.0",
        publication_date="October 16, 2026",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Future Architecture (USB Power Delivery)",
        phase="future_expansion",
        source_url="https://www.usb.org/sites/default/files/USB_PD_R3.3_V1.0.zip",
        filename="USB_PD_R3.3_V1.0.zip",
        expected_format="zip",
        primary_extracted_relpath="USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0/USB_PD_R3.3_V1.0_2026_10_16.pdf",
        superseded_versions=("USB PD Rev 2.0 v1.3", "USB PD Rev 3.0", "USB PD Rev 3.1", "USB PD Rev 3.2 v1.2"),
        related_specifications=("USB-TYPEC-2.5", "USB-TCPCI-2.0-1.3", "USB-UCSI-3.2", "USB4-2.0"),
        applicable_components=("future_pd", "future_typec"),
    ),
    SpecDefinition(
        spec_id="USB4-2.0",
        title=(
            "Universal Serial Bus 4 (USB4) Specification Version 2.0 Package "
            "(Core Spec, Connection Manager Guide 2.0, Inter-Domain Service 2.0, "
            "DROM, DVSEC 1.0, Retimer 2.0, and V1/V2 ECNs)"
        ),
        revision="Version 2.0",
        publication_date="November 2025",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Future Architecture (USB4)",
        phase="future_expansion",
        source_url="https://www.usb.org/sites/default/files/USB4%20Specification%20November%202025.zip",
        filename="USB4_Specification_November_2025.zip",
        expected_format="zip",
        primary_extracted_relpath="USB4 Specification November 2025/USB4 Specification 2.0 November 2025 - CLEAN.pdf",
        superseded_versions=("USB4 Specification Version 1.0 (2019-08-29)",),
        related_specifications=("USB-3.2", "USB-TYPEC-2.5", "USB-PD-3.3", "USB-HC-XHCI-2.0"),
        applicable_components=("future_usb4", "tunneling"),
    ),
    SpecDefinition(
        spec_id="USB-UAC-3.0",
        title="Universal Serial Bus Device Class Definition for Audio Devices Release 3.0 (with Errata & Basic Audio Device 3.0)",
        revision="Release 3.0-Errata",
        publication_date="April 05, 2019",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Future Audio Class (UAC 3.0 / 4.0)",
        phase="future_expansion",
        source_url="https://www.usb.org/sites/default/files/USB%20Audio%20v3.0_0.zip",
        filename="USB_Audio_v3.0_0.zip",
        expected_format="zip",
        primary_extracted_relpath="USB Audio v3.0/Audio30-Errata.pdf",
        related_specifications=("USB-UAC-2.0-CONSOLIDATED-2026", "USB-UAC-4.0", "USB-CTS-BUNDLE-2026"),
        applicable_components=("future_uac3", "uac"),
    ),
    SpecDefinition(
        spec_id="USB-UAC-4.0",
        title="Universal Serial Bus Device Class Definition for Audio Devices Release 4.0 with Errata and ECN through October 9, 2026",
        revision="Release 4.0 with Errata and ECN through October 9, 2026",
        publication_date="April 2023",
        metadata_source="cover p1 (cutoff October 9, 2026)",
        provenance="official",
        organization="USB-IF",
        category="Future Audio Class (UAC 3.0 / 4.0)",
        phase="future_expansion",
        source_url="https://www.usb.org/sites/default/files/USB%20Audio%20v4.0_0_0.zip",
        filename="USB_Audio_v4.0_0_0.zip",
        expected_format="zip",
        primary_extracted_relpath="USB Audio v4.0_0/USB Audio v4.0/Audio4_with_Errata_and ECN_through_October_09_2026.pdf",
        related_specifications=("USB-UAC-3.0", "USB-UAC-2.0-CONSOLIDATED-2026"),
        applicable_components=("future_uac4", "uac"),
    ),
    SpecDefinition(
        spec_id="USB-BILLBOARD-1.2.2",
        title="Universal Serial Bus Device Class Definition for Billboard Devices",
        revision="Revision 1.2.2",
        publication_date="January 29, 2021",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Future Architecture (USB Type-C / Alt Mode)",
        phase="future_expansion",
        source_url="https://www.usb.org/sites/default/files/USB%20Billboard%20Rev%201.2.2%2020210209.zip",
        filename="USB_Billboard_Rev_1.2.2_20210209.zip",
        expected_format="zip",
        primary_extracted_relpath="USB Billboard Rev 1.2.2 20210209/USB Billboard Revision 1.2.2 - CLEAN.pdf",
        related_specifications=("USB-TYPEC-2.5", "USB-PD-3.3", "USB-CTS-BUNDLE-2026"),
        applicable_components=("future_typec", "ch9"),
    ),
    SpecDefinition(
        spec_id="USB-CTS-3.2-INTEROP-1.04",
        title="USB 3.2 Interoperability Testing with USB Type-C",
        revision="Revision 1.04",
        publication_date="June 2025",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Future Compliance & Interoperability",
        phase="future_expansion",
        source_url="https://www.usb.org/sites/default/files/3.2%20Interoperability%20Testing%20v1.04%20w%20USB%20Type-C.pdf",
        filename="3.2_Interoperability_Testing_v1.04_w_USB_Type-C.pdf",
        expected_format="pdf",
        related_specifications=("USB-3.2", "USB-TYPEC-2.5", "USB-CTS-BUNDLE-2026"),
        applicable_components=("conformance", "future_usb3"),
    ),
    SpecDefinition(
        spec_id="USB-CTS-XHCI-BACKCOMPAT-1.7",
        title="xHCI Backwards Compatibility Interoperability Testing Procedure",
        revision="Revision 1.7",
        publication_date="June 2016",
        metadata_source="cover p1",
        provenance="official",
        organization="USB-IF",
        category="Future Compliance & Interoperability",
        phase="future_expansion",
        source_url="https://www.usb.org/sites/default/files/xHCI_Backwards_Compatibility_Testing_v1_7.pdf",
        filename="xHCI_Backwards_Compatibility_Testing_v1_7.pdf",
        expected_format="pdf",
        related_specifications=("USB-HC-XHCI-1.2B", "USB-2.0", "USB-3.2"),
        applicable_components=("conformance", "future_xhci", "host"),
    ),
)


RESTRICTED_EXTERNAL_STANDARDS: list[dict[str, Any]] = [
    {
        "spec_id": "INCITS-SPC-4",
        "title": "Information technology — SCSI Primary Commands - 4 (SPC-4)",
        "revision": "ANSI INCITS 513-2015",
        "publication_date": "2015-10-12",
        "organization": "ANSI / INCITS Technical Committee T10",
        "category": "SCSI Commands (SPC / SBC)",
        "phase": "initial_usb2",
        "source_url": "https://www.t10.org/members/w_spc4.htm",
        "local_path": None,
        "sha256": None,
        "related_specifications": ["USB-MSC-BOT-1.0", "USB-MSC-UASP-1.0", "T10-SCSI-OPCODES", "T10-SCSI-ASC"],
        "applicable_components": ["scsi", "msc_bot", "msc_uasp"],
        "acquisition_status": "blocked_membership_or_paywall",
        "blocker_reason": (
            "Full ANSI INCITS 513-2015 (SPC-4) PDF requires INCITS T10 member authentication "
            "via https://www.t10.org/cgi-bin/ac.pl or commercial purchase from ANSI/INCITS. "
            "Normative opcode and ASC/ASCQ tables are downloaded directly from t10.org/lists/ "
            "(T10-SCSI-OPCODES, T10-SCSI-ASC), and mandatory USB MSC command CDB layouts are "
            "cross-verified against USB-MSC-BOOT-1.0 and USB-MSC-UFI-1.0."
        ),
        "redistribution_restrictions": "Restricted ANSI/INCITS copyrighted standard; requires purchase or T10 membership.",
    },
    {
        "spec_id": "INCITS-SPC-5",
        "title": "Information technology — SCSI Primary Commands - 5 (SPC-5)",
        "revision": "ANSI INCITS 502-2019",
        "publication_date": "2019-09-13",
        "organization": "ANSI / INCITS Technical Committee T10",
        "category": "SCSI Commands (SPC / SBC)",
        "phase": "initial_usb2",
        "source_url": "https://www.t10.org/members/w_spc5.htm",
        "local_path": None,
        "sha256": None,
        "related_specifications": ["INCITS-SPC-4", "USB-MSC-BOT-1.0", "USB-MSC-UASP-1.0", "T10-SCSI-OPCODES"],
        "applicable_components": ["scsi", "msc_bot", "msc_uasp"],
        "acquisition_status": "blocked_membership_or_paywall",
        "blocker_reason": (
            "Full ANSI INCITS 502-2019 (SPC-5) PDF requires INCITS T10 member authentication "
            "via https://www.t10.org/cgi-bin/ac.pl or commercial purchase from ANSI/INCITS."
        ),
        "redistribution_restrictions": "Restricted ANSI/INCITS copyrighted standard; requires purchase or T10 membership.",
    },
    {
        "spec_id": "INCITS-SBC-3",
        "title": "Information technology — SCSI Block Commands - 3 (SBC-3)",
        "revision": "ANSI INCITS 514-2014",
        "publication_date": "2014-10-16",
        "organization": "ANSI / INCITS Technical Committee T10",
        "category": "SCSI Commands (SPC / SBC)",
        "phase": "initial_usb2",
        "source_url": "https://www.t10.org/members/w_sbc3.htm",
        "local_path": None,
        "sha256": None,
        "related_specifications": ["INCITS-SPC-4", "USB-MSC-BOT-1.0", "USB-MSC-UASP-1.0", "T10-SCSI-OPCODES"],
        "applicable_components": ["scsi", "msc_bot", "msc_uasp"],
        "acquisition_status": "blocked_membership_or_paywall",
        "blocker_reason": (
            "Full ANSI INCITS 514-2014 (SBC-3) PDF requires INCITS T10 member authentication "
            "via https://www.t10.org/cgi-bin/ac.pl or commercial purchase from ANSI/INCITS."
        ),
        "redistribution_restrictions": "Restricted ANSI/INCITS copyrighted standard; requires purchase or T10 membership.",
    },
    {
        "spec_id": "INCITS-SBC-4",
        "title": "Information technology — SCSI Block Commands - 4 (SBC-4)",
        "revision": "ANSI INCITS 506-2021",
        "publication_date": "2021-04-02",
        "organization": "ANSI / INCITS Technical Committee T10",
        "category": "SCSI Commands (SPC / SBC)",
        "phase": "initial_usb2",
        "source_url": "https://www.t10.org/members/w_sbc4.htm",
        "local_path": None,
        "sha256": None,
        "related_specifications": ["INCITS-SBC-3", "USB-MSC-BOT-1.0", "USB-MSC-UASP-1.0", "T10-SCSI-OPCODES"],
        "applicable_components": ["scsi", "msc_bot", "msc_uasp"],
        "acquisition_status": "blocked_membership_or_paywall",
        "blocker_reason": (
            "Full ANSI INCITS 506-2021 (SBC-4) PDF requires INCITS T10 member authentication "
            "via https://www.t10.org/cgi-bin/ac.pl or commercial purchase from ANSI/INCITS."
        ),
        "redistribution_restrictions": "Restricted ANSI/INCITS copyrighted standard; requires purchase or T10 membership.",
    },
    {
        "spec_id": "INCITS-SAM-5",
        "title": "Information technology — SCSI Architecture Model - 5 (SAM-5)",
        "revision": "ANSI INCITS 515-2016",
        "publication_date": "2016-11-11",
        "organization": "ANSI / INCITS Technical Committee T10",
        "category": "SCSI Commands (SPC / SBC)",
        "phase": "initial_usb2",
        "source_url": "https://www.t10.org/members/w_sam5.htm",
        "local_path": None,
        "sha256": None,
        "related_specifications": ["INCITS-SPC-4", "USB-MSC-UASP-1.0"],
        "applicable_components": ["scsi", "msc_uasp"],
        "acquisition_status": "blocked_membership_or_paywall",
        "blocker_reason": (
            "Full ANSI INCITS 515-2016 (SAM-5) PDF requires INCITS T10 member authentication "
            "via https://www.t10.org/cgi-bin/ac.pl or commercial purchase from ANSI/INCITS."
        ),
        "redistribution_restrictions": "Restricted ANSI/INCITS copyrighted standard; requires purchase or T10 membership.",
    },
    {
        "spec_id": "INCITS-UAS",
        "title": "Information technology — USB Attached SCSI (UAS)",
        "revision": "ANSI INCITS 471-2010 [R2015]",
        "publication_date": "2010-12-13",
        "organization": "ANSI / INCITS Technical Committee T10",
        "category": "Mass Storage Class (MSC)",
        "phase": "initial_usb2",
        "source_url": "https://www.t10.org/members/w_uas-.htm",
        "local_path": None,
        "sha256": None,
        "related_specifications": ["USB-MSC-UASP-1.0", "USB-MSC-UASP-BOOT-1.0", "USB-CTS-BUNDLE-2026"],
        "applicable_components": ["msc_uasp", "scsi"],
        "acquisition_status": "blocked_membership_or_paywall",
        "blocker_reason": (
            "T10 INCITS 471-2010 PDF requires INCITS T10 member authentication via "
            "https://www.t10.org/cgi-bin/ac.pl; however, USB-IF's normative USB Attached SCSI "
            "Protocol (UASP) Revision 1.0 specification (USB-MSC-UASP-1.0) and UASP Compliance "
            "Test Specification v0.9b (in USB-CTS-BUNDLE-2026) are downloaded directly from usb.org."
        ),
        "redistribution_restrictions": "Restricted ANSI/INCITS copyrighted standard; requires purchase or T10 membership.",
    },
    {
        "spec_id": "IEEE-802.3-2022",
        "title": "IEEE Standard for Ethernet",
        "revision": "IEEE Std 802.3-2022",
        "publication_date": "2022-07-29",
        "organization": "IEEE",
        "category": "External Normative Dependency (CDC ECM/NCM/EEM & RNDIS)",
        "phase": "initial_usb2",
        "source_url": "https://ieeexplore.ieee.org/browse/standards/get-program/page/series?id=68",
        "local_path": None,
        "sha256": None,
        "related_specifications": ["USB-CDC-1.2-PACKAGE", "USB-CDC-NCM-1.0", "USB-CDC-NCM-1.1", "USB-CDC-EEM-1.0", "MS-RNDIS"],
        "applicable_components": ["cdc_ecm", "cdc_ncm", "cdc_eem", "rndis"],
        "acquisition_status": "blocked_membership_or_paywall",
        "blocker_reason": "Requires IEEE GET Program login/authentication; prohibited from automated redistribution.",
        "redistribution_restrictions": "Restricted IEEE copyrighted standard.",
    },
]


SUPERSEDED_SPECIFICATIONS: list[dict[str, str]] = [
    {
        "superseded_id": "USB 1.0 (1996-01-15)",
        "category": "Core Specification",
        "replaced_by": "USB-1.1 / USB-2.0",
        "notes": "Replaced by USB 1.1 (1998-09-23) and USB 2.0 (2000-04-27).",
    },
    {
        "superseded_id": "USB OTG Supplement Rev 1.0 / 1.0a / 1.2 / 1.3",
        "category": "OTG & Embedded Host",
        "replaced_by": "USB-OTG-2.0-AMEND / USB-2.0 (OTG & EH 2.0 v1.1a)",
        "notes": "Superseded by On-The-Go and Embedded Host Supplement Rev 2.0 version 1.1a (2012-07-27) in USB-2.0 bundle.",
    },
    {
        "superseded_id": "USB CDC Specification Rev 1.1 (1999-01-19)",
        "category": "Communications Device Class (CDC)",
        "replaced_by": "USB-CDC-1.2-PACKAGE",
        "notes": "Superseded by CDC 1.2 (2007/2010) and consolidated CDC 1.2 with Errata & ECN through Apr 3, 2025.",
    },
    {
        "superseded_id": "USB HID Specification Rev 1.0 / 1.10",
        "category": "Human Interface Device (HID)",
        "replaced_by": "USB-HID-1.11",
        "notes": "Superseded by HID Version 1.11 (2001-06-27).",
    },
    {
        "superseded_id": "HID Usage Tables (HUT) 1.11 / 1.12v2 / 1.21 / 1.22 / 1.3.0 / 1.4 / 1.6",
        "category": "Human Interface Device (HID)",
        "replaced_by": "USB-HUT-1.7 (and USB-HUT-1.5 baseline)",
        "notes": "HUT 1.7 is the current cumulative USB-IF Usage Tables release containing all prior usage pages plus approved HUTRR additions.",
    },
    {
        "superseded_id": "USB DFU Specification Rev 1.0 (1999-05-13)",
        "category": "Device Firmware Upgrade (DFU)",
        "replaced_by": "USB-DFU-1.1",
        "notes": "Superseded by DFU Version 1.1 (2004-08-05), which clarified manifestation and detach timing.",
    },
    {
        "superseded_id": "USB Video Class (UVC) Rev 1.0 / 1.0a",
        "category": "Video Class (UVC)",
        "replaced_by": "USB-UVC-1.1 / USB-UVC-1.5",
        "notes": "Superseded by UVC 1.1 (2005-06-01) and UVC 1.5 (2012-08-09); both UVC 1.1 and UVC 1.5 are retained locally as active targets.",
    },
    {
        "superseded_id": "USB 3.0 Rev 1.0 (2008) & USB 3.1 Rev 1.0 (2013)",
        "category": "Future Core Architecture (USB 3.x)",
        "replaced_by": "USB-3.2 (Revision 1.1)",
        "notes": "Absorbed and superseded by USB 3.2 Revision 1.1.",
    },
    {
        "superseded_id": "USB Power Delivery Rev 1.0 / 2.0 / 3.0 / 3.1 / 3.2",
        "category": "Future Architecture (USB Power Delivery)",
        "replaced_by": "USB-PD-3.3",
        "notes": "Superseded by USB PD Revision 3.3 v1.0 (companion R2.0 v1.3 and R3.2 v1.2 PDFs are included inside USB_PD_R3.3_V1.0.zip).",
    },
]


CATEGORY_DIR_MAP: dict[str, str] = {
    "Core Specification": "core",
    "Core Specification & ECNs": "core",
    "Core Protocol & Framing": "core",
    "OTG & Embedded Host": "otg",
    "Composite Devices & IAD": "composite",
    "Host Controller": "host_controller",
    "Transceiver & PHY Interface": "phy",
    "Host Software Architecture": "host_controller",
    "Mass Storage Class (MSC)": "msc",
    "SCSI Commands (SPC / SBC)": "scsi",
    "Communications Device Class (CDC)": "cdc",
    "RNDIS Networking": "rndis",
    "Human Interface Device (HID)": "hid",
    "Video Class (UVC)": "uvc",
    "Audio Class (UAC)": "uac",
    "Audio Class (UAC) / MIDI": "uac",
    "Device Firmware Upgrade (DFU)": "dfu",
    "USB/IP & Tunneling": "tunneling",
    "Compliance & Interoperability Testing": "compliance",
    "Normative Requirement Keywords": "normative_keywords",
    "Vendor & Platform Descriptors": "vendor",
    "Power & Battery Charging": "power",
    "Companion Device Classes": "companion_classes",
    "Future Core Architecture (USB 3.x)": "future_usb3",
    "Future PHY Architecture (eUSB2)": "future_eusb2",
    "Future Host Controller (xHCI)": "future_xhci",
    "Future Architecture (USB Type-C)": "future_typec",
    "Future Architecture (USB Power Delivery)": "future_pd",
    "Future Architecture (USB4)": "future_usb4",
    "Future Audio Class (UAC 3.0 / 4.0)": "future_uac",
    "Future Architecture (USB Type-C / Alt Mode)": "future_typec",
    "Future Compliance & Interoperability": "future_compliance",
}


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def build_ssl_context() -> ssl.SSLContext:
    ctx = ssl.create_default_context()
    ctx.set_ciphers("DEFAULT:@SECLEVEL=1")
    ctx.set_alpn_protocols(["http/1.1"])
    return ctx


def verify_file_integrity(path: Path, expected_format: str) -> None:
    if not path.exists():
        raise RuntimeError(f"File missing after download: {path}")
    size = path.stat().st_size
    if size < 128:
        raise RuntimeError(f"File too small ({size} bytes): {path}")

    with path.open("rb") as f:
        head = f.read(512)
        f.seek(max(0, size - 4096))
        tail = f.read(4096)

    head_lower = head.lstrip().lower()
    if expected_format != "text" and (
        head_lower.startswith(b"<!doctype html")
        or head_lower.startswith(b"<html")
        or b"<title>access denied</title>" in head_lower
        or b"<title>404 not found</title>" in head_lower
    ):
        raise RuntimeError(f"Downloaded HTML error page instead of {expected_format}: {path}")

    if expected_format == "pdf":
        if not head.startswith(b"%PDF-"):
            raise RuntimeError(f"Invalid PDF header in {path}: {head[:16]!r}")
        if b"%%EOF" not in tail and b"%%eof" not in tail.lower():
            raise RuntimeError(f"Missing %%EOF trailer (truncated PDF?) in {path}")
    elif expected_format in ("zip", "docx"):
        if not head.startswith(b"PK\x03\x04"):
            raise RuntimeError(f"Invalid ZIP/DOCX magic bytes in {path}: {head[:16]!r}")
        if not zipfile.is_zipfile(path):
            raise RuntimeError(f"Corrupted ZIP/DOCX structure in {path}")
    elif expected_format == "text":
        try:
            text = head.decode("utf-8")
        except UnicodeDecodeError as exc:
            raise RuntimeError(f"Invalid UTF-8 text in {path}: {exc}") from exc
        if "<html" in text.lower() or "<!doctype html" in text.lower():
            raise RuntimeError(f"Unexpected HTML in text specification {path}")


def download_url(
    url: str, dest: Path, expected_format: str, force: bool = False,
    timeout: int = 90, offline: bool = False,
) -> bool:
    if dest.exists() and dest.stat().st_size > 0 and not force:
        try:
            verify_file_integrity(dest, expected_format)
            return False
        except Exception:
            if offline:
                raise
            dest.unlink(missing_ok=True)

    if offline:
        raise RuntimeError(f"Cached file unavailable in offline mode: {dest}")

    dest.parent.mkdir(parents=True, exist_ok=True)
    headers = {
        "User-Agent": USER_AGENT,
        "Accept": "text/html,application/xhtml+xml,application/xml;q=0.9,*/*;q=0.8",
        "Accept-Language": "en-US,en;q=0.5",
        "Accept-Encoding": "identity",
        "Connection": "keep-alive",
    }
    req = urllib.request.Request(url, headers=headers)
    ctx = build_ssl_context() if url.startswith("https://") else None
    tmp = dest.with_suffix(dest.suffix + ".tmp")

    with urllib.request.urlopen(req, context=ctx, timeout=timeout) as resp:
        status = getattr(resp, "status", 200)
        if status and status != 200:
            raise RuntimeError(f"HTTP {status} for {url}")
        with tmp.open("wb") as out:
            while True:
                chunk = resp.read(65536)
                if not chunk:
                    break
                out.write(chunk)

    verify_file_integrity(tmp, expected_format)
    tmp.replace(dest)
    return True


def fetch_and_extract_spec(
    spec: SpecDefinition,
    repo_root: Path,
    archives_dir: Path,
    specs_dir: Path,
    force: bool,
    offline: bool = False,
) -> dict[str, Any]:
    if spec.acquisition_status == "unavailable_from_official_source":
        raise ValueError(f"Acquisition prohibited for {spec.spec_id}")
    cat_slug = CATEGORY_DIR_MAP.get(spec.category, "misc")
    cat_dir = specs_dir / cat_slug
    if not offline:
        cat_dir.mkdir(parents=True, exist_ok=True)

    if spec.expected_format == "zip":
        download_dest = archives_dir / spec.filename
    else:
        download_dest = cat_dir / spec.filename

    urls_to_try = (spec.source_url, *spec.fallback_urls)
    last_err: Exception | None = None
    used_url = spec.source_url
    downloaded_now = False
    actual_format = spec.expected_format

    for candidate_url in urls_to_try:
        try:
            cand_fmt = "pdf" if candidate_url.endswith(".pdf") else spec.expected_format
            cand_dest = (cat_dir / Path(candidate_url).name) if cand_fmt != spec.expected_format else download_dest
            downloaded_now = download_url(candidate_url, cand_dest, cand_fmt, force=force, offline=offline)
            download_dest = cand_dest
            actual_format = cand_fmt
            used_url = candidate_url
            last_err = None
            break
        except Exception as exc:  # noqa: BLE001
            last_err = exc

    if last_err is not None:
        raise RuntimeError(f"All URLs failed for {spec.spec_id}: {last_err}")

    extracted_records: list[dict[str, Any]] = []
    primary_local_path = download_dest.relative_to(repo_root).as_posix()
    primary_sha256 = sha256_file(download_dest)
    primary_bytes = download_dest.stat().st_size
    archive_relpath: str | None = None

    if actual_format == "zip":
        archive_relpath = download_dest.relative_to(repo_root).as_posix()
        extract_root = cat_dir / spec.spec_id.lower().replace(".", "_")
        if not offline:
            extract_root.mkdir(parents=True, exist_ok=True)

        with zipfile.ZipFile(download_dest) as zf:
            for member in zf.infolist():
                if member.is_dir():
                    continue
                target_path = extract_root / member.filename
                if not target_path.resolve().is_relative_to(extract_root.resolve()):
                    raise RuntimeError(f"Unsafe zip path in {download_dest}: {member.filename}")
                if not target_path.exists() or force or downloaded_now:
                    if offline:
                        raise RuntimeError(f"Cached archive member unavailable: {target_path}")
                    target_path.parent.mkdir(parents=True, exist_ok=True)
                    with zf.open(member) as src, target_path.open("wb") as dst:
                        while True:
                            buf = src.read(65536)
                            if not buf:
                                break
                            dst.write(buf)
                if target_path.suffix.lower() == ".pdf":
                    verify_file_integrity(target_path, "pdf")
                extracted_records.append(
                    {
                        "archive_member": member.filename,
                        "local_path": target_path.relative_to(repo_root).as_posix(),
                        "sha256": sha256_file(target_path),
                        "bytes": target_path.stat().st_size,
                    }
                )

        if spec.primary_extracted_relpath:
            primary_target = extract_root / spec.primary_extracted_relpath
            if not primary_target.exists():
                raise RuntimeError(
                    f"Expected primary extracted file '{spec.primary_extracted_relpath}' "
                    f"not found in {extract_root}"
                )
            verify_file_integrity(primary_target, "pdf")
            primary_local_path = primary_target.relative_to(repo_root).as_posix()
            primary_sha256 = sha256_file(primary_target)
            primary_bytes = primary_target.stat().st_size
        else:
            primary_local_path = extract_root.relative_to(repo_root).as_posix()

    return {
        "spec_id": spec.spec_id,
        "title": spec.title,
        "revision": spec.revision,
        "publication_date": spec.publication_date,
        "metadata_source": spec.metadata_source,
        "provenance": spec.provenance,
        "organization": spec.organization,
        "category": spec.category,
        "phase": spec.phase,
        "source_url": used_url,
        "local_path": primary_local_path,
        "sha256": primary_sha256,
        "bytes": primary_bytes,
        "archive_path": archive_relpath,
        "archive_sha256": sha256_file(download_dest) if archive_relpath else None,
        "archive_bytes": download_dest.stat().st_size if archive_relpath else None,
        "extracted_file_count": len(extracted_records),
        "extracted_files": extracted_records,
        "superseded_versions": list(spec.superseded_versions),
        "amendments_and_errata": list(spec.amendments_and_errata),
        "related_specifications": list(spec.related_specifications),
        "applicable_components": list(spec.applicable_components),
        "acquisition_status": spec.acquisition_status,
        "redistribution_restrictions": spec.redistribution_restrictions,
        "downloaded_now": downloaded_now,
    }


def render_markdown_manifest(
    records: list[dict[str, Any]],
    generated_at: str,
    unavailable: list[dict[str, Any]],
    manifest_location: str = "references/manifest.json",
) -> str:
    initial_specs = [r for r in records if r["phase"] == "initial_usb2"]
    future_specs = [r for r in records if r["phase"] == "future_expansion"]
    total_extracted = sum(
        r["extracted_file_count"] if r["extracted_file_count"] > 0 else 1
        for r in records
    )

    lines: list[str] = [
        "# Iris USB Specification Manifest",
        "",
        f"Generated: `{generated_at}` by `tools/fetch_specs.py`.",
        "",
        "Accepted documents use official sources, except USB-1.1, which uses an archived capture of the official USB-IF URL. Provenance describes the recorded acquisition URL, not independent authentication of cached bytes. Third-party mirrors are excluded from acquisition and listed separately. Structural checks and SHA-256 checksums do not establish provenance. Revision and publication-date text describe the primary local document, not the archive release date.",
        "",
        "> **Redistribution Notice:** Downloaded specification PDFs and archives in `references/` are subject to USB-IF, Intel, Microsoft, and T10 copyright and adopter agreement terms. They are excluded from Git tracking via `.gitignore` and kept strictly for local specification-driven development and verification.",
        "",
        "## Corpus Summary",
        "",
        f"- **Accepted specification packages structurally verified:** **{len(records)}**",
        f"  - **Tier 1 — Initial USB 2.0 Implementation Corpus:** **{len(initial_specs)}** specification packages",
        f"  - **Tier 2 — Future Architectural Consideration Corpus (USB 3.x / xHCI / Type-C / PD / USB4 / UAC 3.0 & 4.0):** **{len(future_specs)}** specification packages",
        f"- **Total verified local specification files (including extracted ECNs, errata, and subclass PDFs):** **{total_extracted}**",
        f"- **Restricted / membership-gated external standards documented:** **{len(RESTRICTED_EXTERNAL_STANDARDS)}**",
        "",
        "---",
        "",
        "## 1. Tier 1 — Specifications Required for Initial USB 2.0 Implementation",
        "",
        "| Spec ID | Category | Title | Revision | Pub Date | Provenance | Metadata source | Org | Components | Status | Primary Local Path |",
        "|---|---|---|---|---|---|---|---|---|---|---|",
    ]

    for r in initial_specs:
        title = r["title"].replace("|", "\\|")
        comps = ", ".join(f"`{c}`" for c in r["applicable_components"])
        lines.append(
            f"| `{r['spec_id']}` | {r['category']} | {title} | {r['revision']} "
            f"| {r['publication_date']} | {r['provenance']} | {r['metadata_source']} | {r['organization']} | {comps} "
            f"| `{r['acquisition_status']}` | `{r['local_path']}` |"
        )

    lines.extend(
        [
            "",
            "## 2. Tier 2 — Specifications Retained for Future Architectural Consideration",
            "",
            "These specifications govern SuperSpeed USB 3.x, xHCI, eUSB2, USB Type-C, USB Power Delivery, USB4, and UAC 3.0/4.0 so that Iris's core abstractions, descriptor parsers, PAL/HAL boundaries, and request/transfer lifecycles remain forward-compatible without architectural rework.",
            "",
            "| Spec ID | Category | Title | Revision | Pub Date | Provenance | Metadata source | Org | Components | Status | Primary Local Path |",
            "|---|---|---|---|---|---|---|---|---|---|---|",
        ]
    )

    for r in future_specs:
        title = r["title"].replace("|", "\\|")
        comps = ", ".join(f"`{c}`" for c in r["applicable_components"])
        lines.append(
            f"| `{r['spec_id']}` | {r['category']} | {title} | {r['revision']} "
            f"| {r['publication_date']} | {r['provenance']} | {r['metadata_source']} | {r['organization']} | {comps} "
            f"| `{r['acquisition_status']}` | `{r['local_path']}` |"
        )

    lines.extend(
        [
            "",
            "## 3. Extracted Normative Documents & ECN Inventory (Key Multi-File Packages)",
            "",
            "Multi-document archives from USB-IF are automatically extracted and verified under `references/specs/`:",
            "",
        ]
    )

    for r in records:
        if not r["extracted_files"]:
            continue
        lines.append(
            f"### `{r['spec_id']}` — {r['title']} ({len(r['extracted_files'])} extracted files)"
        )
        lines.append("")
        lines.append("| Extracted File | Bytes | SHA-256 |")
        lines.append("|---|---:|---|")
        for ef in sorted(r["extracted_files"], key=lambda x: x["local_path"]):
            lines.append(
                f"| `{ef['local_path']}` | {ef['bytes']:,} | `{ef['sha256']}` |"
            )
        lines.append("")

    lines.extend(
        [
            "## 4. Superseded & Obsoleted Specifications",
            "",
            "| Superseded Specification | Category | Replaced By | Notes |",
            "|---|---|---|---|",
        ]
    )
    for sup in SUPERSEDED_SPECIFICATIONS:
        lines.append(
            f"| {sup['superseded_id']} | {sup['category']} | `{sup['replaced_by']}` | {sup['notes']} |"
        )

    lines.extend(
        [
            "",
            "## 5. Restricted / Membership-Gated External Normative Dependencies",
            "",
            "In accordance with copyright and acquisition rules, specifications gated behind paid commercial stores or organizational member authentication are explicitly reported below rather than substituted with unofficial copies or secondary tutorials.",
            "",
            "| Spec ID | Title | Revision | Org | Components | Status | Blocker & Mitigation |",
            "|---|---|---|---|---|---|---|",
        ]
    )
    for ext in RESTRICTED_EXTERNAL_STANDARDS:
        comps = ", ".join(f"`{c}`" for c in ext["applicable_components"])
        lines.append(
            f"| `{ext['spec_id']}` | {ext['title']} | {ext['revision']} | {ext['organization']} "
            f"| {comps} | `{ext['acquisition_status']}` | {ext['blocker_reason']} |"
        )

    lines.extend(
        [
            "",
            "## 6. Verification & Checksums",
            "",
            "Complete machine-readable metadata—including SHA-256 checksums for every primary document, archive, and extracted ECN/errata file, recorded source URLs, related specifications, and redistribution restrictions—is stored in `references/manifest.json`.",
            "",
        ]
    )
    lines.extend([
        "## 7. Unavailable from Official Source",
        "",
        "These documents are excluded from acquisition. Existing mirror copies have not been deleted. No online availability check was performed for this audit.",
        "",
        "| Spec ID | Revision | Pub Date | Provenance | Metadata source | Status | Unofficial mirror seen | Existing local path (remove manually) |",
        "|---|---|---|---|---|---|---|---|",
    ])
    for r in unavailable:
        lines.append(
            f"| `{r['spec_id']}` | {r['revision']} | {r['publication_date']} "
            f"| {r['provenance']} | {r['metadata_source']} | `{r['acquisition_status']}` "
            f"| `{r['unofficial_mirror_seen']}` | `{r['local_path']}` |"
        )
    lines.append("")
    return "\n".join(lines).replace("references/manifest.json", manifest_location)


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Fetch and verify authoritative USB specifications for iris."
    )
    parser.add_argument(
        "--repo-root",
        type=Path,
        default=Path(__file__).resolve().parent.parent,
        help="Repository root directory",
    )
    parser.add_argument(
        "--force",
        action="store_true",
        help="Re-download and re-extract files even if already cached locally",
    )
    parser.add_argument(
        "--workers",
        type=int,
        default=6,
        help="Concurrent download workers",
    )
    parser.add_argument(
        "--manifest-out", type=Path,
        help="Write JSON manifest here instead of references/manifest.json",
    )
    parser.add_argument(
        "--offline", action="store_true",
        help="Use cached files only; never download, delete, or extract files",
    )
    args = parser.parse_args()
    if args.offline and args.force:
        parser.error("--offline cannot be combined with --force")

    repo_root: Path = args.repo_root.resolve()
    ref_dir = repo_root / "references"
    archives_dir = ref_dir / "archives"
    specs_dir = ref_dir / "specs"
    docs_dir = repo_root / "docs"
    if not args.offline:
        archives_dir.mkdir(parents=True, exist_ok=True)
        specs_dir.mkdir(parents=True, exist_ok=True)
    docs_dir.mkdir(parents=True, exist_ok=True)

    print(
        f"Fetching and verifying {len(SPECIFICATIONS)} USB specification definitions (excluding unavailable sources) in {ref_dir} ..."
    )

    unavailable: list[dict[str, Any]] = [
        {
            "spec_id": spec.spec_id,
            "title": spec.title,
            "revision": spec.revision,
            "publication_date": spec.publication_date,
            "metadata_source": spec.metadata_source,
            "provenance": spec.provenance,
            "acquisition_status": spec.acquisition_status,
            "unofficial_mirror_seen": spec.source_url,
            "local_path": (
                Path("references/specs") / CATEGORY_DIR_MAP.get(spec.category, "misc")
                / spec.filename
            ).as_posix(),
        }
        for spec in SPECIFICATIONS
        if spec.acquisition_status == "unavailable_from_official_source"
    ]
    records: list[dict[str, Any]] = []
    errors: list[str] = []

    with concurrent.futures.ThreadPoolExecutor(max_workers=args.workers) as pool:
        future_map = {
            pool.submit(
                fetch_and_extract_spec,
                spec,
                repo_root,
                archives_dir,
                specs_dir,
                args.force,
                args.offline,
            ): spec
            for spec in SPECIFICATIONS
            if spec.acquisition_status != "unavailable_from_official_source"
        }
        for fut in concurrent.futures.as_completed(future_map):
            spec = future_map[fut]
            try:
                rec = fut.result()
                records.append(rec)
                print(
                    f"  [OK] {spec.spec_id:<28} -> {rec['local_path']} "
                    f"({rec['bytes']:,} B, extracted={rec['extracted_file_count']})"
                )
            except Exception as exc:  # noqa: BLE001
                errors.append(f"{spec.spec_id}: {exc}")
                print(f"  [ERR] {spec.spec_id}: {exc}", file=sys.stderr)

    if errors:
        print("\nErrors during specification fetch:", file=sys.stderr)
        for err in sorted(errors):
            print(f"  - {err}", file=sys.stderr)
        return 1

    order = {spec.spec_id: idx for idx, spec in enumerate(SPECIFICATIONS)}
    records.sort(key=lambda r: order[r["spec_id"]])

    generated_at = datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    initial_count = sum(1 for r in records if r["phase"] == "initial_usb2")
    future_count = sum(1 for r in records if r["phase"] == "future_expansion")
    total_extracted_files = sum(
        r["extracted_file_count"] if r["extracted_file_count"] > 0 else 1
        for r in records
    )

    manifest_json = {
        "generated_at": generated_at,
        "generator": "tools/fetch_specs.py",
        "specification_count": len(records),
        "initial_usb2_specification_count": initial_count,
        "future_expansion_specification_count": future_count,
        "total_verified_local_files": total_extracted_files,
        "restricted_external_standard_count": len(RESTRICTED_EXTERNAL_STANDARDS),
        "specifications": records,
        "unavailable_from_official_source": unavailable,
        "superseded_specifications": SUPERSEDED_SPECIFICATIONS,
        "restricted_external_standards": RESTRICTED_EXTERNAL_STANDARDS,
    }

    manifest_path = args.manifest_out or ref_dir / "manifest.json"
    if not manifest_path.is_absolute():
        manifest_path = repo_root / manifest_path
    manifest_location = (
        manifest_path.relative_to(repo_root).as_posix()
        if manifest_path.is_relative_to(repo_root) else str(manifest_path)
    )
    manifest_path.write_text(
        json.dumps(manifest_json, indent=2) + "\n", encoding="utf-8"
    )

    md_manifest_path = docs_dir / "SPEC_MANIFEST.md"
    md_manifest_path.write_text(
        render_markdown_manifest(records, generated_at, unavailable, manifest_location), encoding="utf-8"
    )

    newly = sum(1 for r in records if r["downloaded_now"])
    print(
        f"\nSuccess: {len(records)} specification packages verified "
        f"({newly} newly downloaded, {len(records) - newly} cached; "
        f"{total_extracted_files} total verified files)."
    )
    print(f"  Machine-readable manifest: {manifest_location}")
    print(f"  Documentation manifest:    {md_manifest_path.relative_to(repo_root)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
