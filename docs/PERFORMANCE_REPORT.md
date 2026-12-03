# Iris Performance & Footprint Report

All measurements below were collected directly from the verified build artifacts on this repository.

## 1. ARM Bare-Metal Static Footprint (`MinSizeRel`, `-Os`)

Cross-compiled with `arm-none-eabi-g++` (`-std=c++20 -Os -fno-exceptions -fno-rtti -ffunction-sections -fdata-sections`) and measured with `arm-none-eabi-size` (`iris_report_footprint`) and ELF symbol inspection (`iris_verify_no_alloc`):

| Static Library Archive | Cortex-M4F (`.text`, B) | Cortex-A9 (`.text`, B) | `.data` (B) | `.bss` (B) | Dynamic Alloc / EH / RTTI |
|---|---:|---:|---:|---:|---|
| `libiris_usb.a` | 4,630 | 7,364 | 0 | 0 | 0 symbols |
| `libiris_device.a` | 5,768 | 9,334 | 0 | 0 | 0 symbols |
| `libiris_host.a` | 4,290 | 6,356 | 0 | 0 | 0 symbols |
| `libiris_otg.a` | 1,226 | 2,104 | 0 | 0 | 0 symbols |
| `libiris_chipidea.a` | 122 | 204 | 0 | 0 | 0 symbols |
| `libiris_dwc2.a` | 302 | 440 | 0 | 0 | 0 symbols |
| `libiris_msc.a` | 5,185 | 8,297 | 0 | 0 | 0 symbols |
| `libiris_cdc.a` | 12,216 | 18,648 | 0 | 0 | 0 symbols |
| `libiris_rndis.a` | 4,857 | 7,927 | 0 | 0 | 0 symbols |
| `libiris_hid.a` | 3,034 | 4,826 | 0 | 0 | 0 symbols |
| `libiris_dfu.a` | 2,018 | 3,468 | 0 | 0 | 0 symbols |
| `libiris_uac.a` | 4,332 | 7,492 | 0 | 0 | 0 symbols |
| `libiris_uvc.a` | 6,096 | 9,596 | 0 | 0 | 0 symbols |
| `libiris_composite.a` | 1,792 | 2,812 | 0 | 0 | 0 symbols |
| `libiris_usbip.a` | 5,288 | 8,516 | 0 | 0 | 0 symbols |
| **Total (All 15 Archives)** | **61,156 B (59.7 KiB)** | **97,384 B (95.1 KiB)** | **0 B** | **0 B** | **0 symbols** |

*Note: Individual deployments link only the needed class libraries (`-Wl,--gc-sections`). For example, a minimal USB Device + CDC ACM firmware links `libiris_usb.a` + `libiris_device.a` + the ACM subset of `libiris_cdc.a` (~12 KiB Flash on Cortex-M4F).*

## 2. Wire Codec Microbenchmarks (x86_64, GCC 11.4.0, `-O3` Release)

Measured via `./build/bench-rel/bench/bench_iris_codecs_smoke` (50,000 iterations per codec with non-deprecated volatile sink barrier and verified checksum accumulation):

| Codec / Hot Path | Mean Latency | Effective Throughput | Validation Performed |
|---|---:|---:|---|
| **SETUP Packet Decode** (`decode_setup`) | **2.88 ns/op** | ~347 M ops/s | Bounds + LE field decode |
| **Device Descriptor Decode** (`device_descriptor::decode`) | **2.98 ns/op** | ~336 M ops/s | `bLength`/`bDescriptorType` + LE fields |
| **MSC BOT CBW Decode** (`cbw::decode`) | **12.55 ns/op** | ~79.7 M ops/s | 31 B length, `"USBC"` signature, flags/LUN/CBLen |
| **RNDIS PACKET_MSG Parse** (`parse_packet_msg`) | **13.87 ns/op** | ~72.1 M ops/s | 44 B header + subtraction-safe offset/length bounds |
| **USB/IP Submit Decode** (`decode_submit_header`) | **22.42 ns/op** | ~44.6 M ops/s | 48 B big-endian header validation |
| **CDC NCM NTB16 Walk** (`for_each_ntb16_datagram`) | **79.69 ns/op** | ~12.5 M ops/s | NTH16 + NDP16 chain + cycle & overlap validation |
| **HID Report Descriptor Parse** (`parse_report_descriptor`) | **114.50 ns/op** | ~8.7 M ops/s | Full boot keyboard descriptor (Main/Global/Local + stack) |

## 3. Reproducing Locally

```bash
# Release microbenchmark smoke
cmake -S . -B build/bench-rel -G Ninja -DCMAKE_BUILD_TYPE=Release -DIRIS_BUILD_TESTS=ON
cmake --build build/bench-rel --target bench_iris_codecs_smoke
./build/bench-rel/bench/bench_iris_codecs_smoke

# Optional Google Benchmark suite (see bench/README.md)
cmake -S . -B build/bench-gb -G Ninja -DCMAKE_BUILD_TYPE=Release -DIRIS_BUILD_BENCHMARKS=ON
cmake --build build/bench-gb --target bench_iris_codecs bench_tinyusb_compare

# ARM Cortex-M4F & Cortex-A9 footprint + zero-alloc verification
nix develop .#arm --command bash -c '
  for p in arm-cortex-m4 arm-cortex-a9; do
    cmake --preset "$p" && cmake --build --preset "$p" --target iris_verify_no_alloc iris_report_footprint
  done'
```
