# iris::hid

HID 1.11 class function: HID descriptor, class requests, Report descriptor parser, Boot
protocol layouts, and HUT 1.7 usage constants. No heap, no exceptions.

| Header | Purpose |
|---|---|
| `hid.hpp` | `hid_descriptor` codec (§6.2.1), `hid_device` control handler (§7.1, §7.2) |
| `report_parser.hpp` | Short/long item decoder, bounded Push/Pop, local state, parsed field table |
| `boot_protocol.hpp` | Boot keyboard/mouse reports and Appendix B report descriptors |
| `usage_tables.hpp` | HUT 1.7 pages 0x01, 0x07, 0x08, 0x09, 0x0C |

## Behaviour notes

- GET_REPORT / SET_REPORT buffers are keyed by `(report type, report ID)` in a bounded table
  (`k_max_report_entries`); unknown pairs STALL.
- SET_IDLE with Report ID 0 applies the duration to every report ID (§7.2.4).
- `on_configuration_changed()` restores the Report protocol and the default idle rate.
- `hid_descriptor::decode` requires `bLength == 6 + 3 * bNumDescriptors`; `encode` emits the
  9-byte single-descriptor layout only.
- The parser rejects Report ID 0 or > 255, Pop underflow, unbalanced collections, and unpaired
  usage ranges as `malformed`; Report Size/Count are 32-bit; Unit Exponent nibbles are
  sign-extended (`0x0E` → −2). Local items are cleared after every Main item.
- Boot keyboard keycode Logical Maximum is encoded `26 FF 00` (unsigned 255).

## Authoritative references (`docs/SPEC_MANIFEST.md`)

| Manifest ID | Sections |
|---|---|
| `USB-HID-1.11` | §6.2.1, §6.2.2, §7.1, §7.2, Appendix B |
| `USB-HUT-1.7` | §3, §4, §10, §11, §12, §15 |

## Tests

`tests/test_hid.cpp`, `tests/test_hid_report_parser.cpp`, `tests/test_hid_usage_tables.cpp`.
