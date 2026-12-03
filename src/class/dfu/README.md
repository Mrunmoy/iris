# iris::dfu

USB Device Firmware Upgrade 1.1 class driver: functional descriptor codec, `DFU_GETSTATUS`
codec, and the normative 11-state FSM (`dfu_device`).

| Header | Purpose |
|---|---|
| `iris/class/dfu/dfu.hpp` | Constants, `functional_descriptor`, `status_response`, `firmware_store`, `dfu_device` |

## Behaviour summary

- **Detach (A.2.1–A.2.2):** `DFU_DETACH` enters `appDETACH`. Without `bitWillDetach` a detach
  timer (`min(wValue, wDetachTimeout)`) runs from the last `tick()`; expiry returns to
  `appIDLE`. With `bitWillDetach` no timer runs — the device detaches itself and the next USB
  reset enters `dfuIDLE`. Any other request in `appDETACH` stalls and returns to `appIDLE`.
- **Firmware validity:** the first `DNLOAD` block clears `firmware_valid()`; it becomes true only
  after `firmware_store::manifest()` and `firmware_store::verify()` succeed. A USB reset in any
  DFU-mode state goes to `appIDLE` when valid, otherwise `dfuERROR` / `errFIRMWARE`.
  `set_firmware_valid()` seeds the flag from a boot-time check.
- **dfuDNBUSY (A.2.4–A.2.5):** a block is busy when `firmware_store::write_block` returns
  `core::error::busy` or the application calls `begin_block_busy(poll_ms)`. `GETSTATUS` then
  reports `dfuDNBUSY` with `bwPollTimeout`; the poll timeout returns to `dfuDNLOAD-SYNC`, and the
  block stays busy until `complete_block()` / `fail_block()`.
- **dfuMANIFEST (A.2.7–A.2.8):** entering `dfuMANIFEST` starts `firmware_store::manifest()`.
  `core::error::busy` keeps manifestation in progress until `complete_manifestation()` or
  `fail_manifestation()`; poll-timer expiry alone never completes it.
- **Errors:** null store on `DNLOAD`/`UPLOAD` → `errTARGET`; write failure → `errWRITE`;
  manifest failure → `errPROG`; verify failure → `errVERIFY`; wrong-direction, unknown, or
  out-of-state requests → `errSTALLEDPKT` (`dfuERROR` keeps its original status).
- **Bounds:** `wTransferSize` is clamped to `dfu_device::k_max_transfer`; `UPLOAD` with
  `wLength == 0` stalls; short-frame detection compares against `min(wLength, buffer)`.
- **Timers:** all deadlines use wrap-safe signed 32-bit differences.

## Authoritative references (`docs/SPEC_MANIFEST.md`)

| Manifest ID | Sections |
|---|---|
| `USB-DFU-1.1` | §3 (requests), §4.1.3 / Table 4.2 (functional descriptor), §6.1.2 (status), Appendix A (state transitions) |

## Tests

`tests/test_dfu.cpp` — descriptor validation, detach timer and `bitWillDetach`, request routing,
download / `dfuDNBUSY` / manifestation lifecycle, firmware validity across resets, upload
short-frame handling, and `dfuERROR` recovery.
