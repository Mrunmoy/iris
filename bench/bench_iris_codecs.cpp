// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file bench_iris_codecs.cpp
/// @brief Google Benchmark targets for Iris SETUP / descriptor / CBW codecs.

#include "iris/class/msc/bot.hpp"
#include "iris/usb/descriptors.hpp"
#include "iris/usb/setup_packet.hpp"

#include <array>
#include <benchmark/benchmark.h>
#include <cstdint>

namespace
{

iris::usb::setup_packet make_setup()
{
    iris::usb::setup_packet setup{};
    setup.bm_request_type = 0x80U;
    setup.b_request = 0x06U;
    setup.w_value = 0x0100U;
    setup.w_length = 18U;
    return setup;
}

std::array<uint8_t, 8U> make_setup_wire()
{
    std::array<uint8_t, 8U> wire{};
    (void)iris::usb::encode_setup(make_setup(), wire);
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

std::array<uint8_t, iris::msc::k_cbw_size> make_cbw_wire()
{
    iris::msc::cbw command{};
    command.d_cbw_signature = iris::msc::k_cbw_signature;
    command.d_cbw_tag = 1U;
    command.d_cbw_data_transfer_length = 36U;
    command.bm_cbw_flags = 0x80U;
    command.b_cbw_cb_length = 6U;
    command.cbwcb[0] = 0x12U;
    std::array<uint8_t, iris::msc::k_cbw_size> wire{};
    (void)command.encode(wire);
    return wire;
}

} // namespace

static void BM_iris_setup_decode(benchmark::State& state)
{
    const auto wire = make_setup_wire();
    for (auto _ : state)
    {
        const auto decoded = iris::usb::decode_setup(wire);
        benchmark::DoNotOptimize(decoded);
    }
}
BENCHMARK(BM_iris_setup_decode);

static void BM_iris_device_descriptor_decode(benchmark::State& state)
{
    const auto wire = make_device_wire();
    for (auto _ : state)
    {
        const auto decoded = iris::usb::device_descriptor::decode(wire);
        benchmark::DoNotOptimize(decoded);
    }
}
BENCHMARK(BM_iris_device_descriptor_decode);

static void BM_iris_cbw_decode(benchmark::State& state)
{
    const auto wire = make_cbw_wire();
    for (auto _ : state)
    {
        const auto decoded = iris::msc::cbw::decode(wire);
        benchmark::DoNotOptimize(decoded);
    }
}
BENCHMARK(BM_iris_cbw_decode);

BENCHMARK_MAIN();
