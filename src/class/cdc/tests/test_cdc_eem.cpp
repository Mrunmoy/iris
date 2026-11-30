// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_cdc_eem.cpp
/// @brief CDC EEM headers and Echo (USB-EEM-001).

#include "iris/bridge/network_interface.hpp"
#include "iris/class/cdc/eem.hpp"
#include "iris/core/error.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

using iris::bridge::network_interface;
using iris::cdc::eem_build_echo_response;
using iris::cdc::eem_command;
using iris::cdc::eem_device;
using iris::cdc::eem_header;
using iris::cdc::eem_packet_kind;
using iris::cdc::k_eem_sentinel_crc;
using iris::core::error;

namespace
{

class stub_net final : public network_interface
{
public:
    [[nodiscard]] error link_up() noexcept override
    {
        return error::ok;
    }
    [[nodiscard]] error link_down() noexcept override
    {
        return error::ok;
    }
    [[nodiscard]] error send_frame(std::span<const uint8_t> frame) noexcept override
    {
        last = frame.size();
        return error::ok;
    }
    [[nodiscard]] iris::core::result<size_t> poll_rx(std::span<uint8_t>) noexcept override
    {
        return error::would_block;
    }
    [[nodiscard]] size_t mtu() const noexcept override
    {
        return 1514U;
    }
    [[nodiscard]] const std::array<uint8_t, 6U>& mac_address() const noexcept override
    {
        return mac;
    }
    size_t last{0U};
    std::array<uint8_t, 6U> mac{};
};

} // namespace

TEST(cdc_eem, data_and_command_headers)
{
    eem_header data{};
    data.type = eem_packet_kind::data;
    data.crc_calculated = false;
    data.length_or_param = 64U;
    EXPECT_EQ(data.encode_raw(), 64U);

    data.crc_calculated = true;
    EXPECT_EQ(data.encode_raw(), static_cast<uint16_t>(64U | 0x4000U));

    eem_header cmd{};
    cmd.type = eem_packet_kind::command;
    cmd.command = eem_command::echo;
    cmd.length_or_param = 4U;
    const uint16_t raw = cmd.encode_raw();
    EXPECT_EQ(raw & 0x8000U, 0x8000U);
    EXPECT_EQ((raw >> 11U) & 0x07U, 0U);
    EXPECT_EQ(raw & 0x07FFU, 4U);

    std::array<uint8_t, 2U> bytes{};
    ASSERT_EQ(cmd.encode(bytes), error::ok);
    const auto decoded = eem_header::decode(bytes);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded.value().command, eem_command::echo);
    EXPECT_EQ(k_eem_sentinel_crc, 0xDEADBEEFU);
}

TEST(cdc_eem, echo_response_identical_payload)
{
    const std::array<uint8_t, 3U> payload{{0xAAU, 0xBBU, 0xCCU}};
    std::array<uint8_t, 16U> out{};
    const auto n = eem_build_echo_response(out, payload);
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(n.value(), 5U);
    const auto hdr = eem_header::decode(out);
    ASSERT_TRUE(hdr.has_value());
    EXPECT_EQ(hdr.value().type, eem_packet_kind::command);
    EXPECT_EQ(hdr.value().command, eem_command::echo_response);
    EXPECT_EQ(out[2], 0xAAU);
    EXPECT_EQ(out[3], 0xBBU);
    EXPECT_EQ(out[4], 0xCCU);

    stub_net net{};
    eem_device eem{net};
    // Build an Echo command packet and handle it.
    std::array<uint8_t, 8U> echo_pkt{};
    eem_header echo{};
    echo.type = eem_packet_kind::command;
    echo.command = eem_command::echo;
    echo.length_or_param = 3U;
    ASSERT_EQ(echo.encode(echo_pkt), error::ok);
    echo_pkt[2] = 0x11U;
    echo_pkt[3] = 0x22U;
    echo_pkt[4] = 0x33U;
    std::array<uint8_t, 16U> resp{};
    const auto handled = eem.handle_packet(std::span<const uint8_t>(echo_pkt.data(), 5U), resp);
    ASSERT_TRUE(handled.has_value());
    EXPECT_EQ(handled.value(), 5U);
    EXPECT_EQ(resp[2], 0x11U);
}
