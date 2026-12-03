// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>
#include "iris/usb/isoc.hpp"
#include "iris/usb/packet.hpp"

#include <gtest/gtest.h>

#include <array>
using namespace iris;
// ── USB-PKT-001/002/005 ──────────────────────────────────────
TEST(Packet, AllPidsAndCorruption)
{
    for (uint8_t p = 1; p < 16; ++p)
    {
        const uint8_t wire = usb::encode_pid_byte(static_cast<usb::pid>(p));
        const core::result<usb::pid> decoded = usb::decode_pid_byte(wire);
        ASSERT_TRUE(decoded);
        EXPECT_EQ(static_cast<uint8_t>(decoded.value()), p);
        for (uint8_t bit = 0; bit < 8; ++bit)
        {
            EXPECT_EQ(usb::decode_pid_byte(static_cast<uint8_t>(wire ^ (1U << bit))).err(),
                      core::error::malformed);
        }
    }
    EXPECT_FALSE(usb::decode_pid_byte(0xF0));
    EXPECT_EQ(usb::to_wire_pid(usb::isoc_data_pid::data0), 3);
    EXPECT_EQ(usb::to_wire_pid(usb::isoc_data_pid::data1), 11);
    EXPECT_EQ(usb::to_wire_pid(usb::isoc_data_pid::data2), 7);
    EXPECT_EQ(usb::to_wire_pid(usb::isoc_data_pid::mdata), 15);
}
TEST(Packet, TokensAndSof)
{
    std::array<uint8_t, 3> wire{};
    for (usb::pid type : {usb::pid::out, usb::pid::in, usb::pid::setup, usb::pid::ping})
    {
        ASSERT_EQ(usb::encode_token({type, 127, 15}, wire), core::error::ok);
        const core::result<usb::token_packet> token = usb::decode_token(wire);
        ASSERT_TRUE(token);
        EXPECT_EQ(token.value().address, 127);
        EXPECT_EQ(token.value().endpoint, 15);
        for (size_t bit = 0; bit < 16; ++bit)
        {
            std::array<uint8_t, 3> bad = wire;
            bad[1 + bit / 8] ^= static_cast<uint8_t>(1U << (bit % 8));
            EXPECT_FALSE(usb::decode_token(bad));
        }
    }
    EXPECT_EQ(usb::encode_token({usb::pid::out, 128, 0}, wire), core::error::invalid_argument);
    EXPECT_EQ(usb::encode_token({usb::pid::out, 0, 16}, wire), core::error::invalid_argument);
    EXPECT_EQ(usb::encode_sof(2048, wire), core::error::invalid_argument);
    for (uint16_t frame : {uint16_t{0}, uint16_t{2047}})
    {
        ASSERT_EQ(usb::encode_sof(frame, wire), core::error::ok);
        ASSERT_TRUE(usb::decode_sof(wire));
        EXPECT_EQ(usb::decode_sof(wire).value(), frame);
        wire[2] ^= 0x80;
        EXPECT_FALSE(usb::decode_sof(wire));
    }
}
TEST(Packet, PingTransitions)
{
    usb::hs_ping_state state;
    EXPECT_FALSE(state.do_ping);
    state.on_nyet();
    EXPECT_TRUE(state.do_ping);
    state.on_ping_nak();
    EXPECT_TRUE(state.do_ping);
    state.on_ping_ack();
    EXPECT_FALSE(state.do_ping);
    state.on_data_ack();
    EXPECT_FALSE(state.do_ping);
    state.on_nyet();
    state.on_stall();
    EXPECT_FALSE(state.do_ping);
}
