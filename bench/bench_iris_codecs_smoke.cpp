// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file bench_iris_codecs_smoke.cpp
/// @brief Offline Iris SETUP / descriptor / CBW microbench smoke (no Google Benchmark).

#include "iris/class/msc/bot.hpp"
#include "iris/core/error.hpp"
#include "iris/usb/ch9.hpp"
#include "iris/usb/descriptors.hpp"
#include "iris/usb/setup_packet.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace
{

using clock = std::chrono::steady_clock;

constexpr int k_iters = 50'000;

template <typename Fn>
[[nodiscard]] double time_ms(Fn&& fn)
{
    const auto start = clock::now();
    fn();
    const auto end = clock::now();
    return std::chrono::duration<double, std::milli>(end - start).count();
}

} // namespace

int main()
{
    using iris::core::error;
    using iris::msc::cbw;
    using iris::msc::k_cbw_signature;
    using iris::usb::decode_setup;
    using iris::usb::device_descriptor;
    using iris::usb::encode_setup;
    using iris::usb::setup_packet;
    using iris::usb::ch9::k_descriptor_device;

    setup_packet setup{};
    setup.bm_request_type = 0x80U;
    setup.b_request = 0x06U;
    setup.w_value = 0x0100U;
    setup.w_length = 18U;
    std::array<uint8_t, 8U> setup_wire{};
    if (encode_setup(setup, setup_wire) != error::ok)
    {
        return EXIT_FAILURE;
    }

    device_descriptor dev{};
    dev.bcd_usb = 0x0200U;
    dev.b_max_packet_size0 = 64U;
    dev.id_vendor = 0x1234U;
    dev.id_product = 0x5678U;
    dev.b_num_configurations = 1U;
    std::array<uint8_t, device_descriptor::k_size> dev_wire{};
    if (dev.encode(dev_wire) != error::ok)
    {
        return EXIT_FAILURE;
    }
    if (dev_wire[1] != k_descriptor_device)
    {
        return EXIT_FAILURE;
    }

    cbw command{};
    command.d_cbw_signature = k_cbw_signature;
    command.d_cbw_tag = 1U;
    command.d_cbw_data_transfer_length = 36U;
    command.bm_cbw_flags = 0x80U;
    command.b_cbw_cb_length = 6U;
    command.cbwcb[0] = 0x12U;
    std::array<uint8_t, iris::msc::k_cbw_size> cbw_wire{};
    if (command.encode(cbw_wire) != error::ok)
    {
        return EXIT_FAILURE;
    }

    volatile std::uint64_t sink = 0U;

    const double setup_ms = time_ms(
        [&]
        {
            for (int i = 0; i < k_iters; ++i)
            {
                const auto decoded = decode_setup(setup_wire);
                sink += decoded.has_value() ? decoded.value().w_length : 0U;
            }
        });

    const double desc_ms = time_ms(
        [&]
        {
            for (int i = 0; i < k_iters; ++i)
            {
                const auto decoded = device_descriptor::decode(dev_wire);
                sink += decoded.has_value() ? decoded.value().id_vendor : 0U;
            }
        });

    const double cbw_ms = time_ms(
        [&]
        {
            for (int i = 0; i < k_iters; ++i)
            {
                const auto decoded = cbw::decode(cbw_wire);
                sink += decoded.has_value() ? decoded.value().d_cbw_tag : 0U;
            }
        });

    std::printf("bench_iris_codecs_smoke iters=%d setup=%.3fms desc=%.3fms cbw=%.3fms sink=%llu\n",
                k_iters, setup_ms, desc_ms, cbw_ms, static_cast<unsigned long long>(sink));
    return EXIT_SUCCESS;
}
