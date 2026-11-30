// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file bench_tinyusb_compare.cpp
/// @brief Compare Iris SETUP/device codecs against TinyUSB or the offline stub.

#include "iris/usb/descriptors.hpp"
#include "iris/usb/setup_packet.hpp"

#include <array>
#include <benchmark/benchmark.h>
#include <cstdint>

#if defined(IRIS_HAS_TINYUSB)
// Real TinyUSB headers differ by version; prefer the local stub layout helpers when
// integrating a fetched tree. This path keeps the target linkable once TinyUSB is present.
#include "tusb_stub.hpp"
namespace compare = tinyusb_stub;
#else
#include "tusb_stub.hpp"
namespace compare = tinyusb_stub;
#endif

namespace
{

std::array<uint8_t, 8U> make_setup_wire()
{
    iris::usb::setup_packet setup{};
    setup.bm_request_type = 0x80U;
    setup.b_request = 0x06U;
    setup.w_value = 0x0100U;
    setup.w_length = 18U;
    std::array<uint8_t, 8U> wire{};
    (void)iris::usb::encode_setup(setup, wire);
    return wire;
}

std::array<uint8_t, iris::usb::device_descriptor::k_size> make_device_wire()
{
    iris::usb::device_descriptor dev{};
    dev.bcd_usb = 0x0200U;
    dev.b_max_packet_size0 = 64U;
    dev.id_vendor = 0x1234U;
    dev.id_product = 0x5678U;
    dev.b_num_configurations = 1U;
    std::array<uint8_t, iris::usb::device_descriptor::k_size> wire{};
    (void)dev.encode(wire);
    return wire;
}

} // namespace

static void BM_iris_setup(benchmark::State& state)
{
    const auto wire = make_setup_wire();
    for (auto _ : state)
    {
        auto decoded = iris::usb::decode_setup(wire);
        benchmark::DoNotOptimize(decoded);
    }
}
BENCHMARK(BM_iris_setup);

static void BM_tinyusb_stub_setup(benchmark::State& state)
{
    const auto wire = make_setup_wire();
    for (auto _ : state)
    {
        compare::tusb_setup_packet out{};
        compare::parse_setup(wire.data(), &out);
        benchmark::DoNotOptimize(out);
    }
}
BENCHMARK(BM_tinyusb_stub_setup);

static void BM_iris_device(benchmark::State& state)
{
    const auto wire = make_device_wire();
    for (auto _ : state)
    {
        auto decoded = iris::usb::device_descriptor::decode(wire);
        benchmark::DoNotOptimize(decoded);
    }
}
BENCHMARK(BM_iris_device);

static void BM_tinyusb_stub_device(benchmark::State& state)
{
    const auto wire = make_device_wire();
    for (auto _ : state)
    {
        compare::tusb_desc_device out{};
        compare::parse_device(wire.data(), &out);
        benchmark::DoNotOptimize(out);
    }
}
BENCHMARK(BM_tinyusb_stub_device);

BENCHMARK_MAIN();
