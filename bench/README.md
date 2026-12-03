# Codec benchmarks

`bench_iris_codecs_smoke` is built whenever this directory is enabled: host tests
or `IRIS_ENABLE_BENCHMARK=ON`. It has no external benchmark dependency. It times
50,000 operations each for SETUP, Device Descriptor, BOT CBW, NCM NTB16 walking,
RNDIS PACKET_MSG parsing, HID Report Descriptor parsing and USB/IP Submit Header
decoding. Each line prints **ns/op**, iterations and a consumed checksum. Fixture
construction checks encode results; timed operations check expected successes.
A GCC/Clang compiler memory barrier makes inputs observable on every iteration.
Debug and sanitizer timings are smoke diagnostics, not performance claims.

```sh
cmake --preset host-debug
cmake --build --preset host-debug
ctest --preset host-debug -L bench --output-on-failure
```

## Google Benchmark

```sh
cmake -S . -B build/host-bench -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DIRIS_ENABLE_BENCHMARK=ON
cmake --build build/host-bench --target bench_iris_codecs bench_tinyusb_compare
ctest --test-dir build/host-bench -L bench --output-on-failure
```

CMake fetches Google Benchmark **v1.8.3**. A failed fetch fails configuration;
there is no automatic fallback. For offline smoke builds leave
`IRIS_ENABLE_BENCHMARK=OFF`. For offline Google Benchmark builds provide a populated
cache or `-DFETCHCONTENT_SOURCE_DIR_GOOGLEBENCHMARK=/path/to/benchmark`.
`bench_iris_codecs` measures SETUP, device-descriptor and CBW decoding. Both Google
Benchmark executables apply input `DoNotOptimize` and `ClobberMemory` barriers,
and consume parsed outputs. Use release builds on a stable, otherwise idle host
for performance comparisons; validation overhead is part of Iris decoding.

## Reference baseline, not TinyUSB performance

The historical executable name `bench_tinyusb_compare` is retained, but its
`BM_unvalidated_reference_*` cases use the bundled **minimal unvalidated reference
parser baseline** in `tinyusb_stub/tusb_stub.hpp`. This is not TinyUSB source or a
TinyUSB stack benchmark. It reads fields from known complete valid buffers without
checking bounds, descriptor types or semantics. Its timings are not equivalent
work to Iris's validated decoders and cannot establish a TinyUSB speed ratio.

The compatibility option `IRIS_BENCHMARK_TINYUSB` does **not** fetch or use TinyUSB;
turning it on prints a status message identifying the bundled baseline. Both
Google Benchmark targets already build when `IRIS_ENABLE_BENCHMARK=ON`, regardless
of this compatibility option. There is no `IRIS_HAS_TINYUSB` alternate code path.

Wire formats follow the implementations referenced by
[the specification manifest](../docs/SPEC_MANIFEST.md), including USB-2.0,
USB-MSC-BOT-1.0, USB-CDC-NCM-1.0, MS-RNDIS, USB-HID-1.11 and LINUX-USBIP.
