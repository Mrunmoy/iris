// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_cdc_eem.cpp
/// @brief CDC EEM headers, transfers, Echo and data packets (USB-EEM-001).

#include "cdc_test_net.hpp"
#include "iris/class/cdc/eem.hpp"
#include "iris/class/cdc/wire.hpp"
#include "iris/core/error.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

using iris::cdc::build_data_packet;
using iris::cdc::crc32_ieee;
using iris::cdc::eem_build_echo_response;
using iris::cdc::eem_command;
using iris::cdc::eem_device;
using iris::cdc::eem_header;
using iris::cdc::eem_packet_kind;
using iris::cdc::k_eem_sentinel_crc;
using iris::cdc::test::fill_frame;
using iris::cdc::test::recording_net;
using iris::core::error;

namespace
{

/// Appends EEM packets to a transfer buffer.
struct transfer_builder
{
    std::array<uint8_t, 2048U> bytes{};
    size_t size{0U};

    void raw16(const uint16_t v)
    {
        bytes[size++] = static_cast<uint8_t>(v & 0xFFU);
        bytes[size++] = static_cast<uint8_t>(v >> 8U);
    }

    void data(const size_t frame_len, const uint8_t seed, const bool crc)
    {
        std::array<uint8_t, 1600U> frame{};
        fill_frame(std::span<uint8_t>(frame).first(frame_len), seed);
        const auto n = build_data_packet(std::span<uint8_t>(bytes).subspan(size),
                                         std::span<const uint8_t>(frame.data(), frame_len), crc);
        ASSERT_TRUE(n.has_value());
        size += n.value();
    }

    void echo(const std::span<const uint8_t> payload)
    {
        eem_header h{};
        h.type = eem_packet_kind::command;
        h.command = eem_command::echo;
        h.length_or_param = static_cast<uint16_t>(payload.size());
        raw16(h.encode_raw());
        for (const uint8_t b : payload)
        {
            bytes[size++] = b;
        }
    }

    void command(const eem_command cmd, const uint16_t param)
    {
        eem_header h{};
        h.type = eem_packet_kind::command;
        h.command = cmd;
        h.length_or_param = param;
        raw16(h.encode_raw());
    }

    [[nodiscard]] std::span<const uint8_t> view() const
    {
        return std::span<const uint8_t>(bytes.data(), size);
    }
};

} // namespace

TEST(cdc_eem, data_and_command_headers)
{
    eem_header data{};
    data.length_or_param = 64U;
    EXPECT_EQ(data.encode_raw(), 64U);
    data.crc_calculated = true;
    EXPECT_EQ(data.encode_raw(), static_cast<uint16_t>(64U | 0x4000U));

    eem_header cmd{};
    cmd.type = eem_packet_kind::command;
    cmd.command = eem_command::tickle;
    cmd.length_or_param = 4U;
    const uint16_t raw = cmd.encode_raw();
    EXPECT_EQ(raw & 0x8000U, 0x8000U);
    EXPECT_EQ(raw & 0x4000U, 0U);
    EXPECT_EQ((raw >> 11U) & 0x07U, 5U);
    EXPECT_EQ(raw & 0x07FFU, 4U);

    std::array<uint8_t, 2U> bytes{};
    ASSERT_EQ(cmd.encode(bytes), error::ok);
    const auto decoded = eem_header::decode(bytes);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded.value().command, eem_command::tickle);
    EXPECT_EQ(k_eem_sentinel_crc, 0xDEADBEEFU);
    EXPECT_EQ(eem_header::decode(std::span<const uint8_t>(bytes.data(), 1U)).err(),
              error::invalid_length);
}

TEST(cdc_eem, rejects_reserved_command_bits_and_codes)
{
    // bmReserved (D14) set on a command packet.
    EXPECT_EQ(eem_header::decode_raw(0xC000U).err(), error::malformed);
    // bmEEMCmd 6 and 7 are reserved.
    EXPECT_EQ(eem_header::decode_raw(static_cast<uint16_t>(0x8000U | (6U << 11U))).err(),
              error::malformed);
    EXPECT_EQ(eem_header::decode_raw(static_cast<uint16_t>(0x8000U | (7U << 11U))).err(),
              error::malformed);
    for (uint16_t code = 0U; code < 6U; ++code)
    {
        EXPECT_TRUE(eem_header::decode_raw(
                        static_cast<uint16_t>(0x8000U | (static_cast<uint32_t>(code) << 11U)))
                        .has_value());
    }
    // D14 is bmCRC on data packets, so it is legal there.
    EXPECT_TRUE(eem_header::decode_raw(0x4040U).has_value());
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
    EXPECT_EQ(hdr.value().command, eem_command::echo_response);
    EXPECT_EQ(out[4], 0xCCU);

    std::array<uint8_t, 4U> small{};
    EXPECT_EQ(eem_build_echo_response(small, payload).err(), error::invalid_length);

    recording_net net{};
    eem_device eem{net};
    transfer_builder t{};
    const std::array<uint8_t, 3U> echo{{0x11U, 0x22U, 0x33U}};
    t.echo(echo);
    std::array<uint8_t, 16U> resp{};
    const auto handled = eem.handle_packet(t.view(), resp);
    ASSERT_TRUE(handled.has_value());
    EXPECT_EQ(handled.value(), 5U);
    EXPECT_EQ(resp[2], 0x11U);

    std::array<uint8_t, 3U> tiny_resp{};
    EXPECT_EQ(eem.handle_packet(t.view(), tiny_resp).err(), error::no_buffer);
}

TEST(cdc_eem, build_data_packet_sentinel_and_crc)
{
    std::array<uint8_t, 60U> frame{};
    fill_frame(frame, 0x00U);
    std::array<uint8_t, 80U> out{};
    auto n = build_data_packet(out, frame, false);
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(n.value(), 66U);
    EXPECT_EQ(out[0], 64U); // length includes the 4-byte trailer
    EXPECT_EQ(out[1], 0x00U);
    EXPECT_EQ(out[62], 0xDEU);
    EXPECT_EQ(out[63], 0xADU);
    EXPECT_EQ(out[64], 0xBEU);
    EXPECT_EQ(out[65], 0xEFU);

    n = build_data_packet(out, frame, true);
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(out[1], 0x40U); // bmCRC
    const uint32_t crc = crc32_ieee(frame);
    EXPECT_EQ(out[62], static_cast<uint8_t>(crc & 0xFFU));
    EXPECT_EQ(out[65], static_cast<uint8_t>(crc >> 24U));

    std::array<uint8_t, 13U> runt{};
    EXPECT_EQ(build_data_packet(out, runt, false).err(), error::invalid_length);
    std::array<uint8_t, 65U> small{};
    EXPECT_EQ(build_data_packet(small, frame, false).err(), error::invalid_length);
    std::array<uint8_t, 0x3FFCU> huge{};
    std::array<uint8_t, 0x4100U> huge_out{};
    EXPECT_EQ(build_data_packet(huge_out, huge, false).err(), error::invalid_length);
}

TEST(cdc_eem, data_packet_forwards_frame_without_trailer)
{
    recording_net net{};
    eem_device eem{net};
    transfer_builder t{};
    t.data(60U, 0x20U, false);
    std::array<uint8_t, 16U> resp{};
    const auto r = eem.handle_packet(t.view(), resp);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 0U);
    ASSERT_EQ(net.tx_count, 1U);
    EXPECT_EQ(net.tx_len[0], 60U);
    EXPECT_EQ(net.tx_last[0], static_cast<uint8_t>(0x20U + 59U));
}

TEST(cdc_eem, validates_sentinel_and_crc_on_receive)
{
    recording_net net{};
    eem_device eem{net};
    std::array<uint8_t, 16U> resp{};

    transfer_builder good_crc{};
    good_crc.data(60U, 0x30U, true);
    ASSERT_TRUE(eem.handle_packet(good_crc.view(), resp).has_value());

    transfer_builder bad_crc = good_crc;
    bad_crc.bytes[10] ^= 0x01U;
    EXPECT_EQ(eem.handle_packet(bad_crc.view(), resp).err(), error::crc_error);

    transfer_builder bad_sentinel{};
    bad_sentinel.data(60U, 0x30U, false);
    bad_sentinel.bytes[bad_sentinel.size - 1U] = 0xEEU;
    EXPECT_EQ(eem.handle_packet(bad_sentinel.view(), resp).err(), error::crc_error);

    // Sentinel must not be accepted when bmCRC = 1.
    transfer_builder sentinel_as_crc{};
    sentinel_as_crc.data(60U, 0x30U, false);
    sentinel_as_crc.bytes[1] = static_cast<uint8_t>(sentinel_as_crc.bytes[1] | 0x40U);
    EXPECT_EQ(eem.handle_packet(sentinel_as_crc.view(), resp).err(), error::crc_error);
    EXPECT_EQ(net.tx_count, 1U);
}

TEST(cdc_eem, rejects_bad_data_lengths)
{
    recording_net net{};
    net.max_frame = 100U;
    eem_device eem{net};
    std::array<uint8_t, 16U> resp{};

    transfer_builder too_big{};
    too_big.data(101U, 0U, false);
    EXPECT_EQ(eem.handle_packet(too_big.view(), resp).err(), error::invalid_length);

    transfer_builder runt{};
    runt.raw16(17U); // 13-byte frame + 4-byte trailer
    runt.size += 17U;
    EXPECT_EQ(eem.handle_packet(runt.view(), resp).err(), error::invalid_length);

    transfer_builder truncated{};
    truncated.data(60U, 0U, false);
    EXPECT_EQ(eem.handle_packet(truncated.view().first(truncated.size - 1U), resp).err(),
              error::invalid_length);

    transfer_builder crc_only{};
    crc_only.raw16(0x4000U); // bmCRC set, length 0: not a ZLE
    EXPECT_EQ(eem.handle_packet(crc_only.view(), resp).err(), error::invalid_length);
    EXPECT_EQ(net.tx_count, 0U);
}

TEST(cdc_eem, zero_length_eem_is_skipped)
{
    recording_net net{};
    eem_device eem{net};
    transfer_builder t{};
    t.raw16(0x0000U);
    std::array<uint8_t, 16U> resp{};
    const auto single = eem.handle_packet(t.view(), resp);
    ASSERT_TRUE(single.has_value());
    EXPECT_EQ(single.value(), 0U);

    t.data(60U, 0x40U, false);
    t.raw16(0x0000U);
    const auto r = eem.handle_transfer(t.view(), resp);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value().packets, 3U);
    EXPECT_EQ(r.value().frames, 1U);
    EXPECT_EQ(net.tx_count, 1U);
}

TEST(cdc_eem, handles_concatenated_packets_in_one_transfer)
{
    recording_net net{};
    eem_device eem{net};
    transfer_builder t{};
    t.data(60U, 0x01U, false);
    const std::array<uint8_t, 2U> echo1{{0xA1U, 0xA2U}};
    t.echo(echo1);
    t.data(100U, 0x02U, true);
    t.command(eem_command::response_hint, 50U); // parameter, not a payload length
    const std::array<uint8_t, 1U> echo2{{0xB1U}};
    t.echo(echo2);
    t.data(14U, 0x03U, false);
    t.command(eem_command::tickle, 0U);

    std::array<uint8_t, 32U> resp{};
    const auto r = eem.handle_transfer(t.view(), resp);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value().packets, 7U);
    EXPECT_EQ(r.value().frames, 3U);
    EXPECT_EQ(r.value().response_bytes, 7U); // (2+2) + (2+1)
    EXPECT_EQ(resp[2], 0xA1U);
    EXPECT_EQ(resp[6], 0xB1U);
    ASSERT_EQ(net.tx_count, 3U);
    EXPECT_EQ(net.tx_len[0], 60U);
    EXPECT_EQ(net.tx_len[1], 100U);
    EXPECT_EQ(net.tx_len[2], 14U);
    EXPECT_EQ(net.tx_first[2], 0x03U);
}

TEST(cdc_eem, transfer_stops_at_first_invalid_packet)
{
    recording_net net{};
    eem_device eem{net};
    std::array<uint8_t, 32U> resp{};

    transfer_builder reserved{};
    reserved.data(60U, 0U, false);
    reserved.raw16(0xC000U);
    reserved.data(60U, 0U, false);
    EXPECT_EQ(eem.handle_transfer(reserved.view(), resp).err(), error::malformed);
    EXPECT_EQ(net.tx_count, 1U);

    transfer_builder trailing{};
    trailing.data(60U, 0U, false);
    trailing.bytes[trailing.size++] = 0x05U; // lone byte: truncated header
    EXPECT_EQ(eem.handle_transfer(trailing.view(), resp).err(), error::invalid_length);

    transfer_builder echo_overrun{};
    echo_overrun.raw16(static_cast<uint16_t>(0x8000U | 10U)); // Echo of 10 bytes, none present
    EXPECT_EQ(eem.handle_transfer(echo_overrun.view(), resp).err(), error::invalid_length);

    const auto empty = eem.handle_transfer({}, resp);
    ASSERT_TRUE(empty.has_value());
    EXPECT_EQ(empty.value().packets, 0U);

    net.send_error = error::io_error;
    transfer_builder data{};
    data.data(60U, 0U, false);
    EXPECT_EQ(eem.handle_transfer(data.view(), resp).err(), error::io_error);
}

TEST(cdc_eem, pull_bulk_in_wraps_frame)
{
    recording_net net{};
    eem_device eem{net};
    std::array<uint8_t, 1520U> out{};
    EXPECT_EQ(eem.pull_bulk_in(out).err(), error::would_block);
    std::array<uint8_t, 1519U> small{};
    EXPECT_EQ(eem.pull_bulk_in(small).err(), error::no_buffer);

    std::array<uint8_t, 70U> frame{};
    fill_frame(frame, 0x60U);
    net.queue_rx(frame);
    auto n = eem.pull_bulk_in(out, true);
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(n.value(), 76U);

    // Loop the packet back through the receive path to prove it is well formed.
    recording_net sink{};
    eem_device peer{sink};
    std::array<uint8_t, 8U> resp{};
    ASSERT_TRUE(
        peer.handle_packet(std::span<const uint8_t>(out.data(), n.value()), resp).has_value());
    EXPECT_EQ(sink.tx_len[0], 70U);
    EXPECT_EQ(sink.tx_first[0], 0x60U);

    net.queue_rx(frame);
    n = eem.pull_bulk_in(out);
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(out[n.value() - 4U], 0xDEU);
}
