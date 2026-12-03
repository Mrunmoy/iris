<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com> -->

# USB wire protocol

Packet identifiers, CRC5-protected token/SOF codecs, PING flow control, descriptor walking, and isochronous PID conversion. Composite builders validate complete interface groups before writing.

Authoritative manifest IDs: `USB-2.0` (Tables 8-1 and 9-10, §§8.4–8.5), `USB-CRC-WP`, `USB-IAD-CLASS-1.0` and the IAD ECN in `USB-2.0`.

Tests: `test_usb` and `test_composite`. Library storage is bounded and allocation-free.
