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
