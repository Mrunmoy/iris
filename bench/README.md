# Iris microbenchmarks (M9)

## Offline (default)

`bench_iris_codecs_smoke` is always built when `bench/` is enabled. It times Iris
SETUP / descriptor / CBW encode–decode loops with a fixed iteration count and
needs no network dependencies.

## Google Benchmark (`IRIS_ENABLE_BENCHMARK`)

```bash
cmake -S . -B build/host-bench -G Ninja \
  -DCMAKE_CXX_COMPILER=g++ \
  -DIRIS_ENABLE_BENCHMARK=ON
cmake --build build/host-bench --target bench_iris_codecs
ctest --test-dir build/host-bench -R 'bench_'
```

Root CMake adds this directory when `IRIS_ENABLE_BENCHMARK` is ON **or** when
host tests are enabled (`iris_tests_enabled(bench)` / `IRIS_BUILD_TESTS`).

FetchContent pulls [Google Benchmark](https://github.com/google/benchmark) v1.8.3.
If the fetch fails (offline / egress-restricted), the Iris-only smoke target still
builds and the Google Benchmark targets are skipped with a CMake warning.

## Optional TinyUSB comparison (`IRIS_BENCHMARK_TINYUSB`)

When both `IRIS_ENABLE_BENCHMARK` and `IRIS_BENCHMARK_TINYUSB` are ON, CMake
attempts to FetchContent TinyUSB. If that fails, `bench/tinyusb_stub/` provides a
minimal offline stub so `bench_tinyusb_compare` still compiles and reports Iris
timings against a documented stand-in rather than a full TinyUSB stack.
