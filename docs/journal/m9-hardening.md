# M9 — Hardening (fuzz, bench, Tier-2 seams)

## Delivered

- libFuzzer harnesses under `fuzz/` for SETUP packet decode, USB descriptor /
  `configuration_walker` parse, and MSC BOT CBW/CSW codecs. Host-debug builds
  deterministic `*_smoke` runners that feed fixed corpora into
  `LLVMFuzzerTestOneInput` (no Clang/libFuzzer required). Optional
  `IRIS_ENABLE_LIBFUZZER` builds Clang `-fsanitize=fuzzer` binaries.
- Offline Iris codec microbenches under `bench/` (`bench_iris_codecs_smoke`).
  Optional `IRIS_ENABLE_BENCHMARK` FetchContent for Google Benchmark; optional
  `IRIS_BENCHMARK_TINYUSB` plus `bench/tinyusb_stub/` for offline TinyUSB-shaped
  comparison. See `bench/README.md`.
- USB 3.2 forward-compat seams only in
  `src/usb/include/iris/usb/usb3_seams.hpp` (BOS / DEVICE CAPABILITY / SS+SSP
  companion constants and layout hooks). **Not** a SuperSpeed stack.
- xHCI 1.2b forward-compat seams only in
  `src/drivers/xhci/include/iris/drivers/xhci/xhci_seams.hpp` with host re-export
  `src/host/include/iris/host/xhci_seams.hpp` (capability/operational offsets,
  USBCMD bits, Table 6-91 TRB types). **Not** a host-controller driver.

## Verification

- Specs: `references/specs/future_usb3/.../USB 3.2 Revision 1.1.pdf` Tables 9-6,
  9-12..9-16, 9-28..9-29; `references/specs/future_xhci/625472_xHCI_Rev1_2b.pdf`
  Tables 5-9, 5-18..5-20, 6-91.
- Tests: `fuzz_*_smoke`, `bench_iris_codecs_smoke`, `usb3_seams.*`,
  `xhci_seams.*`.
