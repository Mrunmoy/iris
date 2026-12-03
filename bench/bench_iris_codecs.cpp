// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file bench_iris_codecs.cpp
/// @brief Google Benchmark targets for Iris SETUP / descriptor / CBW codecs.

#include "iris/class/msc/bot.hpp"
#include "iris/usb/descriptors.hpp"
#include "iris/usb/setup_packet.hpp"

#include <benchmark/benchmark.h>

#include <array>
#include <cstdint>
#include <cstdlib>

namespace
{

[[nodiscard]] iris::usb::setup_packet make_setup() noexcept
{
    iris::usb::setup_packet setup{};
    setup.bm_request_type = 0x80U;
    setup.b_request = 0x06U;
    setup.w_value = 0x0100U;
    setup.w_length = 18U;
    return setup;
}

[[nodiscard]] std::array<uint8_t, 8U> make_setup_wire() noexcept
{
    std::array<uint8_t, 8U> wire{};
    if (iris::usb::encode_setup(make_setup(), wire) != iris::core::error::ok)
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

[[nodiscard]] std::array<uint8_t, iris::msc::k_cbw_size> make_cbw_wire() noexcept
{
    iris::msc::cbw command{};
    command.d_cbw_signature = iris::msc::k_cbw_signature;
    command.d_cbw_tag = 1U;
    command.d_cbw_data_transfer_length = 36U;
    command.bm_cbw_flags = 0x80U;
    command.b_cbw_cb_length = 6U;
    command.cbwcb[0] = 0x12U;
    std::array<uint8_t, iris::msc::k_cbw_size> wire{};
    if (command.encode(wire) != iris::core::error::ok)
    {
        std::abort();
    }
    return wire;
}

} // namespace

static void BM_iris_setup_decode(benchmark::State& state) noexcept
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
BENCHMARK(BM_iris_setup_decode);

static void BM_iris_device_descriptor_decode(benchmark::State& state) noexcept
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
BENCHMARK(BM_iris_device_descriptor_decode);

static void BM_iris_cbw_decode(benchmark::State& state) noexcept
{
    auto wire = make_cbw_wire();
    for ([[maybe_unused]] auto iteration : state)
    {
        benchmark::DoNotOptimize(wire.data());
        benchmark::ClobberMemory();
        auto decoded = iris::msc::cbw::decode(wire);
        benchmark::DoNotOptimize(decoded);
    }
}
BENCHMARK(BM_iris_cbw_decode);

BENCHMARK_MAIN();
