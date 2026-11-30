// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_rndis.cpp
/// @brief RNDIS messages, PACKET_MSG, encapsulated commands (USB-RNDIS-001).

#include "iris/bridge/network_interface.hpp"
#include "iris/class/rndis/rndis.hpp"
#include "iris/core/error.hpp"
#include "iris/usb/types.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

using iris::bridge::network_interface;
using iris::core::error;
using iris::rndis::build_packet_msg;
using iris::rndis::initialize_msg;
using iris::rndis::k_get_encapsulated_response;
using iris::rndis::k_msg_initialize;
using iris::rndis::k_msg_initialize_cmplt;
using iris::rndis::k_msg_packet;
using iris::rndis::k_packet_msg_header_size;
using iris::rndis::k_send_encapsulated_command;
using iris::rndis::packet_msg_header;
using iris::rndis::parse_packet_msg;
using iris::rndis::rndis_device;
using iris::usb::setup_packet;

namespace
{

class stub_net final : public network_interface
{
public:
    [[nodiscard]] error link_up() noexcept override
    {
        up = true;
        return error::ok;
    }
    [[nodiscard]] error link_down() noexcept override
    {
        up = false;
        return error::ok;
    }
    [[nodiscard]] error send_frame(std::span<const uint8_t>) noexcept override
    {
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
    bool up{false};
    std::array<uint8_t, 6U> mac{};
};

} // namespace

TEST(rndis_messages, packet_msg_44_byte_header)
{
    EXPECT_EQ(k_packet_msg_header_size, 44U);
    EXPECT_EQ(k_msg_packet, 0x00000001U);

    std::array<uint8_t, 14U> frame{};
    frame[12] = 0x08U;
    std::array<uint8_t, 64U> msg{};
    const auto built = build_packet_msg(msg, frame);
    ASSERT_TRUE(built.has_value());
    EXPECT_EQ(built.value(), 58U);

    const auto hdr = packet_msg_header::decode(msg);
    ASSERT_TRUE(hdr.has_value());
    EXPECT_EQ(hdr.value().message_type, k_msg_packet);
    EXPECT_EQ(hdr.value().data_offset, 36U);
    EXPECT_EQ(hdr.value().data_length, 14U);

    std::array<uint8_t, 32U> out{};
    const auto parsed = parse_packet_msg(std::span<const uint8_t>(msg.data(), built.value()), out);
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(parsed.value(), 14U);
    EXPECT_EQ(out[12], 0x08U);
}

TEST(rndis_messages, initialize_and_encapsulated)
{
    stub_net net{};
    rndis_device dev{net, 0U};

    initialize_msg init{};
    init.request_id = 0x42U;
    init.major_version = 1U;
    init.minor_version = 0U;
    init.max_transfer_size = 4096U;
    std::array<uint8_t, 24U> cmd{};
    ASSERT_EQ(init.encode(cmd), error::ok);
    EXPECT_EQ(cmd[0], 0x02U); // INITIALIZE_MSG LE

    setup_packet send{0x21U, k_send_encapsulated_command, 0U, 0U, 24U};
    auto r = dev.handle_request(send, cmd);
    ASSERT_TRUE(r.has_value());
    EXPECT_TRUE(dev.response_pending());
    EXPECT_TRUE(net.up);

    std::array<uint8_t, 64U> resp{};
    setup_packet get{0xA1U, k_get_encapsulated_response, 0U, 0U, 64U};
    r = dev.handle_request(get, resp);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 52U);
    EXPECT_EQ(resp[0], 0x02U);
    EXPECT_EQ(resp[1], 0x00U);
    EXPECT_EQ(resp[2], 0x00U);
    EXPECT_EQ(resp[3], 0x80U); // INITIALIZE_CMPLT
    EXPECT_EQ(k_msg_initialize, 0x00000002U);
    EXPECT_EQ(k_msg_initialize_cmplt, 0x80000002U);
}
