# M5 — CDC ACM/ECM/NCM/EEM, RNDIS, Charon bridge

## Delivered

- Charon-shaped `iris::bridge::network_interface` (link up/down, send_frame, poll_rx, mtu, MAC).
- CDC functional descriptors: Header, Call Management, ACM, Union, Ethernet Networking, NCM
  (`CS_INTERFACE` `0x24`).
- ACM: SET/GET_LINE_CODING, SET_CONTROL_LINE_STATE, SEND_BREAK, SERIAL_STATE notification.
- ECM: SET_ETHERNET_PACKET_FILTER, NETWORK_CONNECTION / CONNECTION_SPEED_CHANGE notifications,
  frame helper excluding FCS, bulk path via `network_interface`.
- NCM: NTH16 `"NCMH"` / NDP16 `"NCM0"`/`"NCM1"`, GetNtbParameters (`0x80`), NTB16 build/parse.
- EEM: 2-byte LE header (bmType/bmCRC/length), Echo → Echo Response with identical payload.
- RNDIS: message types, 44-byte `REMOTE_NDIS_PACKET_MSG`, SEND/GET_ENCAPSULATED_COMMAND/RESPONSE
  for INITIALIZE / KEEPALIVE / RESET / HALT.

## Verification

- Unit tests: `test_cdc_descriptors`, `test_cdc_acm`, `test_cdc_ecm`, `test_cdc_ncm`,
  `test_cdc_eem`, `test_rndis`, `test_network_interface`.
