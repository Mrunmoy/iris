# M8 — Composite builder, USB/IP, UsbLab

## Delivered

- Composite configuration builder under `src/usb/composite/` that prepends IAD
  groupings for contiguous interfaces, finalizes `wTotalLength` /
  `bNumInterfaces`, and records endpoint layouts for the device stack.
- `composite_provider` implementing `descriptor_provider`, forcing Multi-Interface
  Function device class codes (`0xEF` / `0x02` / `0x01`) when IADs are present
  (USB-IAD-001 / USB-IAD-CLASS-1.0 Table 1-1).
- USB/IP big-endian management codecs: version `0x0111`, `OP_REQ/REP_DEVLIST`
  (`0x8005` / `0x0005`), `OP_REQ/REP_IMPORT` (`0x8003` / `0x0003`); TCP port
  `3240` documented for usbipd / vhci_hcd (not stated in the local RST).
- 48-byte `usbip_header` encode/decode for `CMD_SUBMIT` / `RET_SUBMIT` /
  `CMD_UNLINK` / `RET_UNLINK`, plus best-effort `iso_packet_descriptor` arrays.
- Session-aware `usbip::server` with bounded pending-URB tracking, `CMD_UNLINK`
  suppression, and `urb_executor` seam wired to `iris::device::device_stack`.
- `usblab/` host-side `vhci_hcd` interop harness: shell-quoted `usbip --tcp-port`
  attach/list helpers plus real POSIX loopback TCP test (`test_usblab_tcp_loopback`)
  exchanging `OP_REQ_DEVLIST`, `OP_REQ_IMPORT`, and `GET_DESCRIPTOR(Device)` over TCP.

## Verification

- Specs: `references/specs/composite/iadclasscode_r10.pdf`,
  `references/specs/tunneling/usbip_protocol.rst`.
- Unit tests: `test_composite` (`iad_*`, `composite_*`), `test_usbip`
  (`usbip_*`), `test_usblab` (`usblab_*`).
