# M9 — Hardening (fuzz, bench, Tier-2 seams)

## Delivered

- Eight libFuzzer harnesses under `fuzz/` covering all untrusted wire parsers
  (`fuzz_setup_packet`, `fuzz_descriptors`, `fuzz_bot_cbw`, `fuzz_ncm_ntb`,
  `fuzz_rndis`, `fuzz_hid_report`, `fuzz_uac_uvc`, `fuzz_usbip`). Host builds run
  deterministic `*_smoke` runners exercising 17,668 mutated + random inputs under
  Debug and ASan/UBSan. `IRIS_ENABLE_LIBFUZZER=ON` instruments both harnesses and
  parser libraries (`-fsanitize=fuzzer-no-link,address,undefined`).
- End-to-end specification conformance test suite under `tests/conformance/` (63
  tests mapped directly to `docs/SPEC_TRACEABILITY.md` requirement IDs).
- Offline Iris codec microbenchmarks under `bench/` (`bench_iris_codecs_smoke`, 7
  hot-path codecs reporting `ns/op`) plus optional Google Benchmark targets (`bench/README.md`).
- USB 3.2 forward-compat seams only in
  `src/usb/include/iris/usb/usb3_seams.hpp` (BOS / DEVICE CAPABILITY / SS+SSP
  companion constants and layout hooks). **Not** a SuperSpeed stack.
- xHCI 1.2b forward-compat seams only in
  `src/drivers/xhci/include/iris/drivers/xhci/xhci_seams.hpp` with host re-export
  `src/host/include/iris/host/xhci_seams.hpp` (capability/operational offsets,
  USBCMD bits, Table 6-91 TRB types, port-0 guard). **Not** a host-controller driver.

## Verification

- Specs: `references/specs/future_usb3/.../USB 3.2 Revision 1.1.pdf` Tables 9-6,
  9-12..9-16, 9-28..9-29; `references/specs/future_xhci/625472_xHCI_Rev1_2b.pdf`
  Tables 5-9, 5-18..5-20, 6-91.
- Suites: 1,002/1,002 passing under `host-debug` and `host-sanitizers`; all 8 Clang
  libFuzzer targets verified; ARM Cortex-M4F (61,156 B Flash, 0 B static RAM) and
  ARM Cortex-A9 (97,384 B Flash, 0 B static RAM) verified with zero allocation symbols.
