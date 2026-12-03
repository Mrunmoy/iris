<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com> -->

# USB video

This module supports UVC 1.1 (34-byte) and UVC 1.5 (48-byte) streams. It contains:

- codecs for the Probe/Commit block, descriptors and payload headers
- request checks for the Probe/Commit controls
- a zero-allocation camera function (`uvc_device`)
- a zero-allocation host class driver (`uvc_host`)

The negotiator's default stream is 320×240 YUY2 at 15 fps, with payloads of up to 1024 bytes. Probe clamps the format index, frame index and frame interval to supported values. Commit must match the fields that were negotiated. Unsupported payload extensions are rejected. A VS input header can list up to 16 formats, with one control byte each.

Authoritative manifest IDs: `USB-UVC-1.1`, `USB-UVC-1.5`, `USB-IAD-CLASS-1.0`, `USB-2.0`.

## Camera function (`uvc_device`)

`uvc_device` is a `device::control_handler`. Register it for both the VideoControl and the VideoStreaming interface. DD-012 then routes the isochronous IN completions back to it.

- **Requests.** Every VS class request goes to `uvc_stream_negotiator`, which handles Probe and Commit for both versions. The VC interface serves `VC_REQUEST_ERROR_CODE_CONTROL` with `GET_CUR` and `GET_INFO` (UVC 1.5 §4.2.1.2). The control reports the last Table 4-7 code, then resets to "No error".
- **Alternate settings.** A non-zero alternate on the VS interface starts streaming and resets FID to 0. That request STALLs if no Commit has been accepted. Alternate 0 stops streaming. A frame still in flight is aborted when its cancelled completion comes back.
- **Packetizer.** `submit_frame(frame, pts, scr_stc, scr_sof)` borrows the caller's frame until `frame_complete()`. The packetizer splits the frame into payloads. Each payload is no larger than `min(max_payload_bytes, committed dwMaxPayloadTransferSize, 3072)`.
- **Payload headers.** Every payload starts with a 2-byte or 12-byte header with `EOH` set. The header carries the frame's FID and, when enabled, the same `PTS` in every payload plus `SCR`. `EOF` is set on the last payload; this is optional and controlled by `emit_eof`. `flag_stream_error()` sets `ERR` on the frame's remaining payloads.
- **After each frame.** FID toggles, and `uvc_device_listener::on_frame_sent` or `on_frame_aborted` is called.
- **Controller access.** `device_stack` has no class submission API. Payloads therefore go to the same `pal::device_controller` that the stack drives.

## Host driver (`uvc_host`)

Register the driver with `register_class_driver(0x0E, 0x01, 0xFF, uvc)`.

### Discovery (`on_bound`)

`on_bound` walks the configuration descriptor and records:

- `bcdUVC`: `0x0110` selects v1.1 and `0x0150` selects v1.5. Any other value is rejected as `unsupported`.
- the VS interface number, from `baInterfaceNr`
- the input header `bEndpointAddress`
- up to 4 Uncompressed/MJPEG formats and up to 16 frames, with discrete or continuous intervals
- up to 8 isochronous IN alternates, with `wMaxPacketSize` and the transactions per microframe

### Starting a stream

`start_stream` runs these steps through DD-014 `submit_class_transfer`:

1. `SET_CUR(PROBE)`
2. `GET_CUR(PROBE)`
3. `SET_CUR(COMMIT)`, which echoes the negotiated block
4. `SET_INTERFACE`, choosing the smallest alternate whose capacity covers `dwMaxPayloadTransferSize`
5. one isochronous IN transfer, resubmitted after every completion

### Reassembly

The reassembler decodes every payload header.

- **Frame boundaries.** A frame ends at `EOF`, or at a FID toggle when `EOF` was not sent (UVC 1.5 §2.4.3.3).
- **ERR or malformed headers.** These drop the frame. Trailing payloads with the old FID are ignored until the FID toggles.
- **Overflow.** A frame larger than the caller's buffer is dropped without writing past the buffer.
- **Unreleased frames.** A frame is never written over the previous one before `release_frame()` is called.
- **Delivery.** Completed frames are reported through `frame_ready()`, `last_frame_size()`, `last_pts()` and `uvc_frame_listener::on_frame`.

### Stopping

`stop_stream` cancels the isochronous IN transfer and selects alternate 0.

```mermaid
sequenceDiagram
    participant H as uvc_host
    participant D as uvc_device
    H->>D: SET_CUR(VS_PROBE_CONTROL)
    H->>D: GET_CUR(VS_PROBE_CONTROL)
    D-->>H: dwMaxVideoFrameSize, dwMaxPayloadTransferSize
    H->>D: SET_CUR(VS_COMMIT_CONTROL)
    H->>D: SET_INTERFACE(vs, alt)
    loop each frame
        D-->>H: iso IN [hdr FID PTS SCR | data] ... [hdr FID EOF | data]
    end
    H->>D: SET_INTERFACE(vs, 0)
```

## Tests

- **`test_uvc`** covers the codecs and the negotiator.
- **`test_uvc_streaming`** runs the host stack against the device stack over `sim_bus` at high speed:
  - enumeration of an IAD + VC + VS function (alternate 0 with no bandwidth, alternate 1 with 1024-byte isochronous IN)
  - Probe → Commit → SET_INTERFACE, for the UVC 1.1 and UVC 1.5 profiles
  - two 2,500-byte frames, each split into 3 payloads with FID 0 then 1, PTS/SCR and EOF
  - ERR-frame and overflow-frame drop, with recovery on the next FID
  - stop, then restart
  - delivery at an implicit FID boundary when EOF is not sent
  - device request and packetizer unit tests, and host discovery error paths
