<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com> -->

# USB/IP protocol

Bounded USB/IP wire codecs and export sessions. Each session tracks up to 16 pending URBs; unlink removes the target and suppresses later completion replies. Disconnect clears pending state while retaining exports. A transport-owned `urb_executor` dispatches requests without heap allocation. The status/length overload of `handle_cmd_submit` is a reply encoder; transports use the executor overload and pending-URB APIs.

Authoritative manifest ID: `LINUX-USBIP` (management operations, 48-byte submit/unlink headers, and cancellation semantics).

Tests: `test_usbip`; end-to-end TCP integration lives in UsbLab.
