<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com> -->

# USB audio and MIDI

UAC1/UAC2 descriptor codecs, addressed Mute/Volume/Clock controls, explicit feedback, and MIDI event packets. GET replies are bounded by the host length and destination; SET volume and frequency round down to the configured resolution after clamping. The volume silence sentinel remains unchanged.

Authoritative manifest IDs: `USB-UAC-1.0`, `USB-UAC-1.0-FRMTS`, `USB-UAC-2.0-PACKAGE` (including Formats 2.0 Table 2-2), `USB-UAC-2.0-CONSOLIDATED-2026`, `USB-MIDI-1.0`, `USB-2.0`.

Tests: `test_uac`. Alternate summaries must contain the actual data endpoint attributes.
