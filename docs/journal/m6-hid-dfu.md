# M6 — HID 1.11 + DFU 1.1

## Delivered

- HID class descriptor (`0x21`) encode/decode and GET_DESCRIPTOR(HID/Report) on the
  interface; class requests GET/SET_REPORT, GET/SET_IDLE, GET/SET_PROTOCOL.
- Report Descriptor parser for short and long items (Main / Global / Local), with a
  bounded Push/Pop global-state stack (`k_parser_stack_depth`).
- Boot Interface keyboard (8-byte Input, LED Output) and mouse (3-byte Input) codecs
  plus Appendix B report descriptor constants.
- DFU Runtime (`protocol 01`) / DFU Mode (`protocol 02`) constants and 9-byte Functional
  Descriptor (`0x21`, `bcdDFUVersion = 0x0110`).
- Eleven-state DFU FSM and seven class requests (DETACH, DNLOAD, UPLOAD, GETSTATUS,
  CLRSTATUS, GETSTATE, ABORT).

## Verification

- Specs checked with pypdf against `references/specs/hid/hid1_11.pdf` and
  `references/specs/dfu/DFU_1.1.pdf`.
- Unit tests: `test_hid`, `test_hid_report_parser`, `test_dfu`.
