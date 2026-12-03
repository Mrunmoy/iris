# iris::cdc

Communications Device Class functions: functional descriptors, ACM (virtual serial), ECM, NCM
(NTB16 + NTB32) and EEM. All codecs are allocation-free, bounds-checked and never reinterpret
wire bytes as structs.

| Header | Purpose |
|---|---|
| `iris/class/cdc/descriptors.hpp` | Header, Call Management, ACM, Union (1..8 subordinates), Ethernet, NCM functional descriptors |
| `iris/class/cdc/acm.hpp` | Line coding, SERIAL_STATE, `acm_device` with bounded notification queue |
| `iris/class/cdc/ecm.hpp` | NETWORK_CONNECTION / CONNECTION_SPEED_CHANGE, `link_notification_queue`, `ecm_device` |
| `iris/class/cdc/ncm.hpp` | NTH/NDP 16/32 codecs, NTB builders, streaming parser, `ncm_device` |
| `iris/class/cdc/eem.hpp` | EEM header, data/echo packet builders, `eem_device` |
| `iris/class/cdc/wire.hpp` | Sticky-error LE/BE field reader/writer, compile-time IEEE CRC-32 |

## Behaviour summary

- **Union descriptor:** `bFunctionLength = 4 + N`, `1 <= N <= k_max_subordinates` (CDC120 Table 16).
- **ACM:** `SET_LINE_CODING` requires `wLength == 7` and PSTN120 Table 17 ranges (stop bits 0..2,
  parity 0..4, data bits 5/6/7/8/16), otherwise STALL. `GET_LINE_CODING` truncates to `wLength`.
  `SET_CONTROL_LINE_STATE` keeps only DTR/RTS. `queue_serial_state()` / `pop_notification()`
  deliver SERIAL_STATE; one-shot bits (break, ring, framing, parity, overrun) clear once sent.
- **ECM:** packet filter is served on the communications interface, `SET_INTERFACE` on the data
  interface (alt 0/1, anything else rejected). Bridge `link_up()`/`link_down()` errors propagate.
  Connecting queues NETWORK_CONNECTION then CONNECTION_SPEED_CHANGE. Frames are validated against
  `network_interface::max_frame_bytes()`.
- **NCM:** a datagram pointer entry is Null when index **or** length is zero (Errata §3.7).
  `walk_ntb` / `for_each_ntb16_datagram` / `for_each_ntb32_datagram` deliver every datagram of every
  NDP in the `wNextNdpIndex` chain. Bounds are clamped to `min(received, block length)`; cycles,
  overlapping NDPs, chains longer than `k_max_ndp_chain`, datagrams overlapping the NTH/NDP and
  missing Null terminators are rejected, and each NDP is validated before any of its datagrams is
  delivered. `NCM1`/`ncm1` NDPs are accepted only in CRC mode and their CRC-32 is verified and
  stripped. `ncm_device` implements GET_NTB_PARAMETERS, GET/SET_NTB_FORMAT, GET/SET_NTB_INPUT_SIZE
  and GET/SET_CRC_MODE (gated by `bmNtbFormatsSupported` / `bmNetworkCapabilities`), resets on data
  alt 0 (§7.2), notifies speed before connection (§7.1), and provides `feed_bulk_out()` /
  `pull_bulk_in()`.
- **EEM:** `handle_transfer()` walks every concatenated packet; ZLEs (`0x0000`) are skipped;
  commands with bmReserved set or codes 6/7 are rejected. RX checks the sentinel (bytes
  `DE AD BE EF`, bmCRC = 0) or the IEEE CRC-32 (LSB first, bmCRC = 1); `build_data_packet()` and
  `pull_bulk_in()` produce either form.

## Authoritative references (`docs/SPEC_MANIFEST.md`)

| Manifest ID | Use |
|---|---|
| `USB-CDC-1.2-PACKAGE` | CDC120 (functional descriptors, notifications), PSTN120 (ACM), ECM120 |
| `USB-CDC-1.2-ERRATA-2012` | CDC 1.2 errata |
| `USB-CDC-NCM-1.0` | NCM10 with Errata 1: NTB16/NTB32, requests, sequencing |
| `USB-CDC-EEM-1.0` | EEM packet formats and handling |
| `USB-IAD-CLASS-1.0` | Function grouping of comm + data interfaces |

## Tests

`tests/test_cdc_{descriptors,acm,ecm,ncm,eem}.cpp`; `tests/cdc_test_net.hpp` is a recording
`network_interface` double.

## Host drivers

`acm_host`, `ecm_host`, and `ncm_host` implement `host::class_driver` using DD-014
completion dispatch. Construct them with the host stack (and a
`bridge::network_interface&` for Ethernet), then register class `0x02` with subclass
`0x02`, `0x06`, or `0x0D`, respectively. One instance binds one function. Keep the
driver and collaborators alive through disconnect cancellation completions; all
calls run in the host polling context.

The drivers copy descriptor identity and discover the Union subordinate interface,
its bulk endpoint pair in a single alternate setting, and optional notification IN
endpoint. They do not retain the temporary configuration span. Notification endpoints
are discovered but not polled; link-up currently represents successful control bring-up.

- ACM exposes asynchronous line coding and DTR/RTS requests, copied `send_data`,
  and partial `poll_rx` reads. A received buffer is held until consumed, providing
  bounded backpressure. `last_line_coding()` changes on a successful GET completion.
- ECM selects the data alternate, sets directed/broadcast/all-multicast filtering,
  raises the bridge link, and starts receiving.
- NCM fetches and validates NTB parameters before selecting the data alternate.
  It uses mandatory NTB16 without CRC, honors negotiated OUT payload/NDP alignment,
  and delivers every datagram in received NTBs. Devices advertising IN NTBs larger
  than the 16 KiB receive capacity are rejected as unsupported.

Ethernet `poll_tx()` consumes one frame from the bridge; `send_frame()` accepts a
caller frame directly. Received frames go to `network_interface::send_frame()`.
TX and RX each have 16 KiB storage, control has 256 bytes, and Ethernet frames are
limited to 1514 bytes. A busy TX leaves the bridge queue untouched. Other submission
errors are returned; a frame already pulled from the bridge is not retained for retry.
Asynchronous errors are exposed by `last_error()`. Idle receive timeouts re-prime
RX; other transfer failures stop that pipe. Packet-aligned OUT transfers send a
terminating ZLP. Disconnect cancels owned transfers and lowers Ethernet links.

`tests/test_cdc_host_integration.cpp` uses `host_stack`, `device_stack`, and `sim_bus`
for enumeration, ACM control/data round trips, ECM alternate/filter bring-up, NCM
parameter negotiation and multi-datagram RX. Regressions cover packet boundaries,
partial reads, cancellation, descriptor validation, invalid parameters, negotiated
alignment, and continued reception after a malformed frame.
