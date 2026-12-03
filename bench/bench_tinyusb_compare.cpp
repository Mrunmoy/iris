// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file bench_tinyusb_compare.cpp
/// @brief Compare Iris codecs against a minimal unvalidated reference parser baseline.

#include "iris/usb/descriptors.hpp"
#include "iris/usb/setup_packet.hpp"
#include "tusb_stub.hpp"

#include <benchmark/benchmark.h>

#include <array>
#include <cstdint>
#include <cstdlib>

namespace compare = reference_baseline;

namespace
{

[[nodiscard]] std::array<uint8_t, 8U> make_setup_wire() noexcept
{
    iris::usb::setup_packet setup{};
    setup.bm_request_type = 0x80U;
    setup.b_request = 0x06U;
    setup.w_value = 0x0100U;
    setup.w_length = 18U;
    std::array<uint8_t, 8U> wire{};
    if (iris::usb::encode_setup(setup, wire) != iris::core::error::ok)
    {
        std::abort();
    }
    return wire;
}

[[nodiscard]] std::array<uint8_t, iris::usb::device_descriptor::k_size> make_device_wire() noexcept
{
    iris::usb::device_descriptor dev{};
    dev.bcd_usb = 0x0200U;
    dev.b_max_packet_size0 = 64U;
    dev.id_vendor = 0x1234U;
    dev.id_product = 0x5678U;
    dev.b_num_configurations = 1U;
    std::array<uint8_t, iris::usb::device_descriptor::k_size> wire{};
    if (dev.encode(wire) != iris::core::error::ok)
    {
        std::abort();
    }
    return wire;
}

} // namespace

static void BM_iris_setup(benchmark::State& state) noexcept
{
    auto wire = make_setup_wire();
    for ([[maybe_unused]] auto iteration : state)
    {
        benchmark::DoNotOptimize(wire.data());
        benchmark::ClobberMemory();
        auto decoded = iris::usb::decode_setup(wire);
        benchmark::DoNotOptimize(decoded);
    }
}
BENCHMARK(BM_iris_setup);

static void BM_unvalidated_reference_setup(benchmark::State& state) noexcept
{
    auto wire = make_setup_wire();
    for ([[maybe_unused]] auto iteration : state)
    {
        benchmark::DoNotOptimize(wire.data());
        benchmark::ClobberMemory();
        compare::tusb_setup_packet out{};
        compare::parse_setup(wire.data(), &out);
        benchmark::DoNotOptimize(out);
    }
}
BENCHMARK(BM_unvalidated_reference_setup);

static void BM_iris_device(benchmark::State& state) noexcept
{
    auto wire = make_device_wire();
    for ([[maybe_unused]] auto iteration : state)
    {
        benchmark::DoNotOptimize(wire.data());
        benchmark::ClobberMemory();
        auto decoded = iris::usb::device_descriptor::decode(wire);
        benchmark::DoNotOptimize(decoded);
    }
}
BENCHMARK(BM_iris_device);

static void BM_unvalidated_reference_device(benchmark::State& state) noexcept
{
    auto wire = make_device_wire();
    for ([[maybe_unused]] auto iteration : state)
    {
        benchmark::DoNotOptimize(wire.data());
        benchmark::ClobberMemory();
        compare::tusb_desc_device out{};
        compare::parse_device(wire.data(), &out);
        benchmark::DoNotOptimize(out);
    }
}
BENCHMARK(BM_unvalidated_reference_device);

BENCHMARK_MAIN();
