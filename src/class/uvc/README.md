<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com> -->

# USB video

UVC 1.1 (34-byte) and 1.5 (48-byte) Probe/Commit codecs, request validation, descriptor codecs, and payload framing. The default stream is 320×240 YUY2 at 15 fps with a 1024-byte payload limit. Probe clamps indices and intervals; Commit must match the negotiated stream fields. Unsupported payload extensions are rejected. VS input headers support up to 16 formats with one control byte each.

Authoritative manifest IDs: `USB-UVC-1.1`, `USB-UVC-1.5`, `USB-IAD-CLASS-1.0`, `USB-2.0`.

Tests: `test_uvc`.
