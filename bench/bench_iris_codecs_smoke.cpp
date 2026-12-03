// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file bench_iris_codecs_smoke.cpp
/// @brief Offline core codec microbenchmarks with checked results and input barriers.

#include "iris/class/cdc/ncm.hpp"
#include "iris/class/hid/report_parser.hpp"
#include "iris/class/msc/bot.hpp"
#include "iris/class/rndis/rndis.hpp"
#include "iris/core/error.hpp"
#include "iris/usb/ch9.hpp"
#include "iris/usb/descriptors.hpp"
#include "iris/usb/setup_packet.hpp"
#include "iris/usbip/usbip_codec.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace
{

using clock = std::chrono::steady_clock;

constexpr int k_iters = 50'000;

template <typename Fn, typename Wire>
void measure(const char* name, Wire& wire, Fn fn) noexcept
{
    uint64_t checksum = 0;
    const auto start = clock::now();
    for (int i = 0; i < k_iters; ++i)
    {
        // GCC/Clang compiler barrier: each iteration must read the input again.
        asm volatile("" : : "g"(wire.data()) : "memory");
        checksum += fn(std::span<const uint8_t>(wire));
    }
    const double ns = std::chrono::duration<double, std::nano>(clock::now() - start).count();
    std::printf("%-24s %10.2f ns/op  iterations=%d checksum=%llu\n", name, ns / k_iters, k_iters,
                static_cast<unsigned long long>(checksum));
}

void require(bool value) noexcept
{
    if (!value)
    {
        std::abort();
    }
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

    measure("SETUP decode", setup_wire,
            [](std::span<const uint8_t> bytes) noexcept
            {
                const auto decoded = decode_setup(bytes);
                require(decoded.has_value());
                return decoded.value().w_length;
            });
    measure("Device Descriptor decode", dev_wire,
            [](std::span<const uint8_t> bytes) noexcept
            {
                const auto decoded = device_descriptor::decode(bytes);
                require(decoded.has_value());
                return decoded.value().id_vendor;
            });
    measure("BOT CBW decode", cbw_wire,
            [](std::span<const uint8_t> bytes) noexcept
            {
                const auto decoded = cbw::decode(bytes);
                require(decoded.has_value());
                return decoded.value().d_cbw_tag;
            });
    std::array<uint8_t, 44> ntb = {78, 67, 77, 72, 12, 0, 0, 0, 44, 0, 12, 0,
                                   78, 67, 77, 48, 16, 0, 0, 0, 28, 0, 16, 0};
    measure("NCM NTB16 walk", ntb,
            [](std::span<const uint8_t> bytes) noexcept
            {
                size_t total = 0;
                const auto result =
                    iris::cdc::for_each_ntb16_datagram(bytes,
                                                       [&](std::span<const uint8_t> frame) noexcept
                                                       {
                                                           total += frame.size();
                                                           return error::ok;
                                                       });
                require(result.has_value() && result.value() == 1 && total == 16);
                return total;
            });
    std::array<uint8_t, 60> rndis{};
    std::array<uint8_t, 16> frame{};
    const auto built = iris::rndis::build_packet_msg(rndis, frame);
    require(built.has_value() && built.value() == rndis.size());
    measure("RNDIS PACKET_MSG parse", rndis,
            [](std::span<const uint8_t> bytes) noexcept
            {
                std::array<uint8_t, 16> out{};
                const auto result = iris::rndis::parse_packet_msg(bytes, out);
                require(result.has_value() && result.value() == out.size());
                return result.value();
            });
    std::array<uint8_t, 15> hid = {5, 1, 9, 2, 161, 1, 117, 8, 149, 1, 9, 48, 129, 2, 192};
    measure("HID Report parse", hid,
            [](std::span<const uint8_t> bytes) noexcept
            {
                iris::hid::parse_result result;
                require(iris::hid::parse_report_descriptor(bytes, result) == error::ok);
                require(result.fields.size() == 1);
                return result.items.size();
            });
    std::array<uint8_t, 48> submit = {0, 0, 0, 1};
    measure("USB/IP Submit decode", submit,
            [](std::span<const uint8_t> bytes) noexcept
            {
                const auto decoded = iris::usbip::decode_submit_header(bytes);
                require(decoded.has_value());
                return decoded.value().basic.command;
            });
    return EXIT_SUCCESS;
}
