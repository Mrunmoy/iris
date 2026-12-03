# iris::hid

HID 1.11 class function: HID descriptor, class requests, Report descriptor parser, Boot
protocol layouts, HUT 1.7 usage constants, and a host-side HID class driver (`hid_host`) for
keyboards, mice, and generic HID interfaces. No heap, no exceptions.

| Header | Purpose |
|---|---|
| `hid.hpp` | `hid_descriptor` codec (§6.2.1), `hid_device` control handler (§7.1, §7.2) |
| `report_parser.hpp` | Short/long item decoder, bounded Push/Pop, local state, parsed field table |
| `boot_protocol.hpp` | Boot keyboard/mouse reports and Appendix B report descriptors |
| `usage_tables.hpp` | HUT 1.7 pages 0x01, 0x07, 0x08, 0x09, 0x0C |
| `hid_host.hpp` | `hid_host` host class driver (DD-014) and `hid_report_listener` |

## Host driver (`hid_host`)

Register for interface class `0x03` (any subclass/protocol). On `on_bound()` the driver walks
the configuration descriptor for the bound interface: HID descriptor (`0x21`,
`wDescriptorLength` of the Report descriptor), the mandatory Interrupt IN endpoint, and an
optional Interrupt OUT endpoint. Subclass 1 / protocol 1 is a boot keyboard, protocol 2 a boot
mouse, anything else generic.

```mermaid
stateDiagram-v2
    [*] --> get_report_descriptor: on_bound
    get_report_descriptor --> set_idle: parse_report_descriptor()
    set_idle --> set_protocol: boot device and use_boot_protocol
    set_idle --> running
    set_protocol --> running
    running --> running: Interrupt IN completes → deliver → re-prime
    running --> failed: STALL or 3 consecutive errors
```

- `hid_host_config`: `fetch_report_descriptor`, `idle_rate` (4 ms units), `use_boot_protocol`.
- GET_DESCRIPTOR(Report) is capped at `k_max_report_descriptor` (256) bytes and parsed into a
  bounded `parse_result` (`report_layout()`). SET_IDLE / SET_PROTOCOL STALLs are tolerated
  (§7.2.4: optional for mice).
- Interrupt IN is re-primed after every completion; a NAK-exhausted poll (`timeout`) means
  "no new report". Reports go to `hid_report_listener::on_input_report()` byte-for-byte and,
  for boot devices without Report IDs (or in Boot protocol), to `on_boot_keyboard()` /
  `on_boot_mouse()`. Pull helpers: `last_report()`, `last_keyboard_report()`,
  `last_mouse_report()`, `report_count()`.
- `set_keyboard_leds()` / `send_output_report()` use Interrupt OUT when present, otherwise
  SET_REPORT(Output) on EP0 (§7.2.2); a nonzero Report ID prefixes the payload. One output in
  flight at a time (`busy`).
- `on_unbound()` cancels every in-flight request; cancelled completions are absorbed.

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
| `USB-HID-1.11` | §4.2–4.4, §6.2.1, §6.2.2, §7.1, §7.2, Appendix B |
| `USB-HUT-1.7` | §3, §4, §10, §11, §12, §15 |

## Tests

`tests/test_hid.cpp`, `tests/test_hid_report_parser.cpp`, `tests/test_hid_usage_tables.cpp`.

`tests/test_hid_host_integration.cpp` — `host_stack` + `hid_host` ↔ `device_stack` +
`hid_device` over `sim_bus`: boot keyboard (enumeration, Report descriptor fetch and parse,
SET_IDLE reaching the device, modifier + keycode reports, `set_keyboard_leds(CapsLock |
NumLock)` arriving as the device's Output report), boot mouse (SET_PROTOCOL(Boot), movement
and button reports byte-for-byte, disconnect/unbind), generic HID with Interrupt OUT (with and
without Report ID), and descriptor rejection.
