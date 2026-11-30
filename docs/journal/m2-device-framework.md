# Journal: M2 device framework

## Scope

Descriptor codecs and Chapter 9 vocabulary (`iris::usb`), the device state machine with EP0
control pipe and standard-request dispatcher (`iris::device`), and a deterministic
transfer-level virtual bus (`iris::pal::sim::sim_bus`).

## How the work was split

The lead froze `descriptor_provider` and `control_handler`, then ran three parallel workers
in `/home/mrumoy/sandbox/cpp/iris-wt/{m2-desc,m2-device,m2-sim}`. Each worker owned only its
paths, wrote tests first, and left an uncommitted `REPORT.md`. The lead reviewed every diff,
unified Chapter 9 constants onto `iris/usb/ch9.hpp`, added the host↔device integration test,
recorded DD-011..DD-013, and updated traceability.

## Review notes

- Descriptor codecs cite USB-2.0 Tables 9-8..9-16, the IAD/LPM/Unicode/TEST_MODE ECNs, and
  fill BOS/DEVICE CAPABILITY numeric codes from the local USB 3.2 PDF where the LPM ECN
  delegates to Wireless USB.
- The device stack's private `detail/ch9.hpp` now re-exports `iris::usb::ch9` and keeps only
  device-local helpers (wIndex masks, descriptor offsets, test-mode vendor range).
- Policy STALLs for unspecified Table 9-3 cases are documented on `device_stack_core` and
  must not be promoted into `tests/conformance/` as mandated rejections (USB-CH9-001/002).
- `device_listener` holds TEST_MODE entry and class-endpoint completions temporarily
  (DD-011, DD-012). Halt feature state stays on the stack (DD-013).
- `GET_DESCRIPTOR(BOS)` is a pass-through to the provider so USB-LPM-001 codecs can be
  exercised without a frozen-contract change; the LPM token engine remains deferred.
- End-to-end coverage: `test_sim_integration` drives encoded descriptors through
  `device_stack` over `sim_bus` for enumeration plus a bulk OUT/IN pair.

## Footprint

Host MinSizeRel (`-Os`, tests off): `libiris_usb.a` 7,529 B `.text`, `libiris_device.a`
9,957 B `.text`, both 0 B static RAM. Cortex-M4F: usb 3,992 B / device 5,012 B.
Cortex-A9: usb 6,296 B / device 8,342 B. All 0 B `.data`/`.bss`; `iris_verify_no_alloc`
clean on host and both ARM targets.
