// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_rndis.cpp
/// @brief RNDIS codecs, state machine, OIDs, notifications, and data plane (USB-RNDIS-001).

#include "iris/bridge/network_interface.hpp"
#include "iris/class/rndis/rndis.hpp"
#include "iris/core/byte_order.hpp"
#include "iris/core/error.hpp"
#include "iris/usb/types.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace rndis = iris::rndis;
using iris::bridge::network_interface;
using iris::core::error;
using iris::rndis::rndis_device;
using iris::rndis::rndis_state;
using iris::usb::setup_packet;

namespace
{

// ── fixtures ─────────────────────────────────────────────────

class stub_net final : public network_interface
{
public:
    [[nodiscard]] error link_up() noexcept override
    {
        ++link_up_calls;
        if (link_up_result == error::ok)
        {
            up = true;
        }
        return link_up_result;
    }
    [[nodiscard]] error link_down() noexcept override
    {
        up = false;
        return link_down_result;
    }
    [[nodiscard]] error send_frame(std::span<const uint8_t> frame) noexcept override
    {
        if (send_result != error::ok)
        {
            return send_result;
        }
        ++tx_count;
        last_tx_len = frame.size();
        last_tx_first = frame.empty() ? 0U : frame[0];
        return error::ok;
    }
    [[nodiscard]] iris::core::result<size_t> poll_rx(std::span<uint8_t> buffer) noexcept override
    {
        if (rx_len == 0U)
        {
            return error::would_block;
        }
        if (buffer.size() < rx_len)
        {
            return error::no_buffer;
        }
        for (size_t i = 0U; i < rx_len; ++i)
        {
            buffer[i] = static_cast<uint8_t>(0xA0U + i);
        }
        const size_t n = rx_len;
        rx_len = 0U;
        return n;
    }
    [[nodiscard]] size_t max_frame_bytes() const noexcept override
    {
        return 1514U;
    }
    [[nodiscard]] const std::array<uint8_t, 6U>& mac_address() const noexcept override
    {
        return mac;
    }

    bool up{false};
    int link_up_calls{0};
    error link_up_result{error::ok};
    error link_down_result{error::ok};
    error send_result{error::ok};
    int tx_count{0};
    size_t last_tx_len{0U};
    uint8_t last_tx_first{0U};
    size_t rx_len{0U};
    std::array<uint8_t, 6U> mac{{0x02U, 0x11U, 0x22U, 0x33U, 0x44U, 0x55U}};
};

constexpr setup_packet k_send{0x21U, rndis::k_send_encapsulated_command, 0U, 0U, 1024U};
constexpr setup_packet k_get{0xA1U, rndis::k_get_encapsulated_response, 0U, 0U, 1024U};

[[nodiscard]] uint32_t le32(std::span<const uint8_t> b, size_t off)
{
    const auto v = iris::core::load_le32(b, off);
    EXPECT_TRUE(v.has_value());
    return v.value_or(0xDEADBEEFU);
}

void put32(std::span<uint8_t> b, size_t off, uint32_t v)
{
    ASSERT_EQ(iris::core::store_le32(b, off, v), error::ok);
}

struct response
{
    std::array<uint8_t, 512U> bytes{};
    size_t length{0U};
};

class rndis_fixture : public ::testing::Test
{
protected:
    [[nodiscard]] iris::core::result<size_t> send(std::span<const uint8_t> cmd)
    {
        std::array<uint8_t, 512U> buf{};
        for (size_t i = 0U; i < cmd.size(); ++i)
        {
            buf[i] = cmd[i];
        }
        setup_packet s = k_send;
        s.w_length = static_cast<uint16_t>(cmd.size());
        return dev.handle_request(s, std::span<uint8_t>(buf.data(), cmd.size()));
    }

    [[nodiscard]] response get()
    {
        response r{};
        const auto n = dev.handle_request(k_get, r.bytes);
        EXPECT_TRUE(n.has_value());
        r.length = n.value_or(0U);
        return r;
    }

    void initialize(uint32_t request_id = 1U, uint32_t max_xfer = 4096U)
    {
        rndis::initialize_msg init{};
        init.request_id = request_id;
        init.max_transfer_size = max_xfer;
        std::array<uint8_t, 24U> cmd{};
        ASSERT_EQ(init.encode(cmd), error::ok);
        ASSERT_TRUE(send(cmd).has_value());
        const response r = get();
        ASSERT_EQ(r.length, 52U);
        ASSERT_EQ(le32(r.bytes, 12U), rndis::k_status_success);
        drain_notifications();
    }

    [[nodiscard]] response oid_round_trip(uint32_t type, uint32_t oid,
                                          std::span<const uint8_t> info = {},
                                          uint32_t request_id = 7U, uint32_t reserved = 0U)
    {
        rndis::oid_request req{};
        req.message_type = type;
        req.request_id = request_id;
        req.oid = oid;
        req.reserved = reserved;
        req.info = info;
        std::array<uint8_t, 256U> cmd{};
        const auto n = req.encode(cmd);
        EXPECT_TRUE(n.has_value());
        const auto r = send(std::span<const uint8_t>(cmd.data(), n.value_or(0U)));
        EXPECT_TRUE(r.has_value());
        return get();
    }

    [[nodiscard]] response query(uint32_t oid)
    {
        return oid_round_trip(rndis::k_msg_query, oid);
    }

    void set_filter(uint32_t filter)
    {
        std::array<uint8_t, 4U> info{};
        put32(info, 0U, filter);
        const response r =
            oid_round_trip(rndis::k_msg_set, rndis::k_oid_gen_current_packet_filter, info);
        ASSERT_EQ(r.length, 16U);
        ASSERT_EQ(le32(r.bytes, 12U), rndis::k_status_success);
        drain_notifications();
    }

    void drain_notifications()
    {
        std::array<uint8_t, 8U> n{};
        while (dev.has_response_available())
        {
            ASSERT_TRUE(dev.pop_response_available(n).has_value());
        }
    }

    stub_net net{};
    rndis_device dev{net, 0U};
};

} // namespace

// ── codecs ───────────────────────────────────────────────────

TEST(rndis_messages, packet_msg_44_byte_header)
{
    EXPECT_EQ(rndis::k_packet_msg_header_size, 44U);
    EXPECT_EQ(rndis::k_msg_packet, 0x00000001U);

    std::array<uint8_t, 14U> frame{};
    frame[12] = 0x08U;
    std::array<uint8_t, 64U> msg{};
    const auto built = rndis::build_packet_msg(msg, frame);
    ASSERT_TRUE(built.has_value());
    EXPECT_EQ(built.value(), 58U);

    const auto hdr = rndis::packet_msg_header::decode(msg);
    ASSERT_TRUE(hdr.has_value());
    EXPECT_EQ(hdr.value().message_type, rndis::k_msg_packet);
    EXPECT_EQ(hdr.value().data_offset, 36U);
    EXPECT_EQ(hdr.value().data_length, 14U);

    std::array<uint8_t, 32U> out{};
    const auto parsed =
        rndis::parse_packet_msg(std::span<const uint8_t>(msg.data(), built.value()), out);
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(parsed.value(), 14U);
    EXPECT_EQ(out[12], 0x08U);
}

TEST(rndis_messages, build_packet_msg_rejects_small_output)
{
    std::array<uint8_t, 14U> frame{};
    std::array<uint8_t, 57U> msg{};
    EXPECT_EQ(rndis::build_packet_msg(msg, frame).err(), error::invalid_length);
    std::array<uint8_t, 10U> tiny{};
    EXPECT_EQ(rndis::build_packet_msg(tiny, frame).err(), error::invalid_length);
}

TEST(rndis_messages, parse_packet_msg_rejects_bad_bounds)
{
    std::array<uint8_t, 14U> frame{};
    std::array<uint8_t, 64U> msg{};
    ASSERT_TRUE(rndis::build_packet_msg(msg, frame).has_value());
    std::array<uint8_t, 32U> out{};
    const auto parse = [&](uint32_t len, uint32_t off, uint32_t dlen)
    {
        std::array<uint8_t, 64U> m = msg;
        put32(m, 4U, len);
        put32(m, 8U, off);
        put32(m, 12U, dlen);
        return rndis::parse_packet_msg(std::span<const uint8_t>(m.data(), 58U), out).err();
    };
    EXPECT_EQ(parse(43U, 36U, 0U), error::malformed);          // MessageLength < 44
    EXPECT_EQ(parse(59U, 36U, 14U), error::malformed);         // MessageLength > buffer
    EXPECT_EQ(parse(58U, 35U, 14U), error::malformed);         // DataOffset < 36
    EXPECT_EQ(parse(58U, 51U, 0U), error::malformed);          // DataOffset > len - 8
    EXPECT_EQ(parse(58U, 36U, 15U), error::malformed);         // DataLength past end
    EXPECT_EQ(parse(58U, 0xFFFFFFF8U, 14U), error::malformed); // would wrap on 32-bit
    EXPECT_EQ(parse(58U, 36U, 0xFFFFFFFFU), error::malformed); // would wrap on 32-bit
    EXPECT_EQ(parse(0xFFFFFFFFU, 36U, 14U), error::malformed);
    EXPECT_EQ(parse(58U, 50U, 0U), error::ok); // DataOffset == len - 8, empty payload
    EXPECT_EQ(parse(58U, 38U, 12U), error::ok);

    std::array<uint8_t, 4U> small{};
    EXPECT_EQ(rndis::parse_packet_msg(std::span<const uint8_t>(msg.data(), 58U), small).err(),
              error::no_buffer);
    EXPECT_EQ(rndis::parse_packet_msg(std::span<const uint8_t>(msg.data(), 43U), out).err(),
              error::invalid_length);
    msg[0] = 0x02U;
    EXPECT_EQ(rndis::parse_packet_msg(std::span<const uint8_t>(msg.data(), 58U), out).err(),
              error::malformed);
}

TEST(rndis_messages, keepalive_decode_validates_length)
{
    std::array<uint8_t, 12U> ka{};
    put32(ka, 0U, rndis::k_msg_keepalive);
    put32(ka, 4U, 12U);
    put32(ka, 8U, 0x99U);
    const auto ok = rndis::keepalive_msg::decode(ka);
    ASSERT_TRUE(ok.has_value());
    EXPECT_EQ(ok.value().request_id, 0x99U);
    put32(ka, 4U, 11U);
    EXPECT_EQ(rndis::keepalive_msg::decode(ka).err(), error::malformed);
    EXPECT_EQ(rndis::keepalive_msg::decode(std::span<const uint8_t>(ka.data(), 8U)).err(),
              error::invalid_length);
}

TEST(rndis_messages, oid_request_decode_bounds)
{
    std::array<uint8_t, 4U> info{{1U, 2U, 3U, 4U}};
    rndis::oid_request req{};
    req.message_type = rndis::k_msg_set;
    req.oid = rndis::k_oid_gen_current_packet_filter;
    req.info = info;
    std::array<uint8_t, 64U> buf{};
    const auto n = req.encode(buf);
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(n.value(), 32U);
    EXPECT_EQ(le32(buf, 20U), 20U); // InformationBufferOffset from RequestID

    const std::span<const uint8_t> msg(buf.data(), n.value());
    const auto ok = rndis::oid_request::decode(msg, rndis::k_msg_set);
    ASSERT_TRUE(ok.has_value());
    ASSERT_EQ(ok.value().info.size(), 4U);
    EXPECT_EQ(ok.value().info[3], 4U);

    EXPECT_EQ(rndis::oid_request::decode(msg, rndis::k_msg_query).err(), error::malformed);
    std::array<uint8_t, 64U> bad = buf;
    put32(bad, 16U, 5U); // length overruns MessageLength
    EXPECT_EQ(
        rndis::oid_request::decode(std::span<const uint8_t>(bad.data(), 32U), rndis::k_msg_set)
            .err(),
        error::malformed);
    bad = buf;
    put32(bad, 20U, 0xFFFFFFFCU); // offset would wrap
    EXPECT_EQ(
        rndis::oid_request::decode(std::span<const uint8_t>(bad.data(), 32U), rndis::k_msg_set)
            .err(),
        error::malformed);
    bad = buf;
    put32(bad, 20U, 4U); // offset points back into the header
    EXPECT_EQ(
        rndis::oid_request::decode(std::span<const uint8_t>(bad.data(), 32U), rndis::k_msg_set)
            .err(),
        error::malformed);
    bad = buf;
    put32(bad, 4U, 64U); // MessageLength beyond received bytes
    EXPECT_EQ(
        rndis::oid_request::decode(std::span<const uint8_t>(bad.data(), 32U), rndis::k_msg_set)
            .err(),
        error::malformed);
    EXPECT_EQ(
        rndis::oid_request::decode(std::span<const uint8_t>(buf.data(), 27U), rndis::k_msg_set)
            .err(),
        error::invalid_length);
}

TEST(rndis_messages, cmplt_and_indicate_builders)
{
    std::array<uint8_t, 32U> out{};
    const auto set = rndis::build_set_cmplt(out, 5U, rndis::k_status_not_supported);
    ASSERT_TRUE(set.has_value());
    EXPECT_EQ(set.value(), 16U);
    EXPECT_EQ(le32(out, 0U), rndis::k_msg_set_cmplt);
    EXPECT_EQ(le32(out, 4U), 16U);
    EXPECT_EQ(le32(out, 12U), 0xC00000BBU);

    const auto ind = rndis::build_indicate_status(out, rndis::k_status_media_connect);
    ASSERT_TRUE(ind.has_value());
    EXPECT_EQ(ind.value(), 20U);
    EXPECT_EQ(le32(out, 0U), rndis::k_msg_indicate_status);
    EXPECT_EQ(le32(out, 8U), 0x4001000BU);

    const std::array<uint8_t, 2U> info{{0xAAU, 0xBBU}};
    const auto q = rndis::build_query_cmplt(out, 9U, rndis::k_status_success, info);
    ASSERT_TRUE(q.has_value());
    EXPECT_EQ(q.value(), 26U);
    EXPECT_EQ(le32(out, 16U), 2U);
    EXPECT_EQ(le32(out, 20U), 16U);
    EXPECT_EQ(out[24], 0xAAU);

    std::array<uint8_t, 8U> small{};
    EXPECT_EQ(rndis::build_set_cmplt(small, 0U, 0U).err(), error::invalid_length);
    EXPECT_EQ(rndis::build_indicate_status(small, 0U).err(), error::invalid_length);
    EXPECT_EQ(rndis::build_query_cmplt(small, 0U, 0U, {}).err(), error::invalid_length);
}

// ── initialize / state machine ───────────────────────────────

TEST_F(rndis_fixture, initialize_reports_device_max_transfer_and_tracks_host_max)
{
    EXPECT_EQ(dev.state(), rndis_state::uninitialized);
    rndis::initialize_msg init{};
    init.request_id = 0x42U;
    init.max_transfer_size = 4096U;
    std::array<uint8_t, 24U> cmd{};
    ASSERT_EQ(init.encode(cmd), error::ok);
    ASSERT_TRUE(send(cmd).has_value());
    EXPECT_TRUE(dev.response_pending());
    EXPECT_TRUE(dev.has_response_available());
    EXPECT_TRUE(net.up);
    EXPECT_EQ(dev.state(), rndis_state::initialized);
    EXPECT_EQ(dev.host_max_transfer_size(), 4096U);
    EXPECT_EQ(dev.device_max_transfer_size(), 44U + 1514U);

    const response r = get();
    ASSERT_EQ(r.length, 52U);
    EXPECT_EQ(le32(r.bytes, 0U), rndis::k_msg_initialize_cmplt);
    EXPECT_EQ(le32(r.bytes, 8U), 0x42U);
    EXPECT_EQ(le32(r.bytes, 12U), rndis::k_status_success);
    EXPECT_EQ(le32(r.bytes, 16U), 1U);
    EXPECT_EQ(le32(r.bytes, 20U), 0U);
    EXPECT_EQ(le32(r.bytes, 24U), rndis::k_df_connectionless);
    EXPECT_EQ(le32(r.bytes, 32U), 1U);    // MaxPacketsPerTransfer
    EXPECT_EQ(le32(r.bytes, 36U), 1558U); // device RX limit, not the host's 4096
    EXPECT_FALSE(dev.response_pending());
}

TEST_F(rndis_fixture, initialize_rejects_wrong_version)
{
    for (const auto [major, minor] : {std::array<uint32_t, 2U>{2U, 0U}, {1U, 1U}, {0U, 0U}})
    {
        rndis::initialize_msg init{};
        init.major_version = major;
        init.minor_version = minor;
        init.max_transfer_size = 4096U;
        std::array<uint8_t, 24U> cmd{};
        ASSERT_EQ(init.encode(cmd), error::ok);
        ASSERT_TRUE(send(cmd).has_value());
        const response r = get();
        ASSERT_EQ(r.length, 52U);
        EXPECT_NE(le32(r.bytes, 12U), rndis::k_status_success);
        EXPECT_EQ(dev.state(), rndis_state::uninitialized);
        EXPECT_FALSE(net.up);
    }
}

TEST_F(rndis_fixture, initialize_rejects_tiny_host_max_transfer)
{
    rndis::initialize_msg init{};
    init.max_transfer_size = 43U;
    std::array<uint8_t, 24U> cmd{};
    ASSERT_EQ(init.encode(cmd), error::ok);
    ASSERT_TRUE(send(cmd).has_value());
    const response r = get();
    EXPECT_NE(le32(r.bytes, 12U), rndis::k_status_success);
    EXPECT_EQ(dev.state(), rndis_state::uninitialized);
}

TEST_F(rndis_fixture, initialize_link_up_failure_reports_failure_status)
{
    net.link_up_result = error::io_error;
    rndis::initialize_msg init{};
    init.max_transfer_size = 4096U;
    std::array<uint8_t, 24U> cmd{};
    ASSERT_EQ(init.encode(cmd), error::ok);
    ASSERT_TRUE(send(cmd).has_value());
    const response r = get();
    EXPECT_EQ(le32(r.bytes, 12U), rndis::k_status_failure);
    EXPECT_EQ(dev.state(), rndis_state::uninitialized);
}

TEST_F(rndis_fixture, truncated_initialize_stalls_while_uninitialized)
{
    std::array<uint8_t, 24U> cmd{};
    rndis::initialize_msg init{};
    ASSERT_EQ(init.encode(cmd), error::ok);
    put32(cmd, 4U, 20U); // MessageLength shorter than INITIALIZE_MSG
    EXPECT_FALSE(send(cmd).has_value());
    EXPECT_FALSE(send(std::span<const uint8_t>(cmd.data(), 4U)).has_value());
    EXPECT_EQ(dev.state(), rndis_state::uninitialized);
    EXPECT_FALSE(dev.response_pending());
}

TEST_F(rndis_fixture, control_messages_rejected_while_uninitialized)
{
    std::array<uint8_t, 12U> ka{};
    put32(ka, 0U, rndis::k_msg_keepalive);
    put32(ka, 4U, 12U);
    EXPECT_EQ(send(ka).err(), error::invalid_state);
    put32(ka, 0U, rndis::k_msg_reset);
    EXPECT_EQ(send(ka).err(), error::invalid_state);

    rndis::oid_request q{};
    q.oid = rndis::k_oid_gen_link_speed;
    std::array<uint8_t, 28U> cmd{};
    ASSERT_TRUE(q.encode(cmd).has_value());
    EXPECT_EQ(send(cmd).err(), error::invalid_state);
    q.message_type = rndis::k_msg_set;
    ASSERT_TRUE(q.encode(cmd).has_value());
    EXPECT_EQ(send(cmd).err(), error::invalid_state);

    // HALT while uninitialized is a no-op without a response.
    put32(ka, 0U, rndis::k_msg_halt);
    EXPECT_TRUE(send(ka).has_value());
    EXPECT_FALSE(dev.response_pending());
}

TEST_F(rndis_fixture, packet_filter_transitions_initialized_and_data_initialized)
{
    initialize();
    EXPECT_EQ(dev.state(), rndis_state::initialized);
    set_filter(0x0000000FU);
    EXPECT_EQ(dev.state(), rndis_state::data_initialized);
    EXPECT_EQ(dev.packet_filter(), 0x0FU);

    const response r = query(rndis::k_oid_gen_current_packet_filter);
    EXPECT_EQ(le32(r.bytes, 24U), 0x0FU);

    set_filter(0U);
    EXPECT_EQ(dev.state(), rndis_state::initialized);
}

TEST_F(rndis_fixture, halt_returns_to_uninitialized_and_drops_responses)
{
    initialize();
    set_filter(1U);
    std::array<uint8_t, 12U> ka{};
    put32(ka, 0U, rndis::k_msg_keepalive);
    put32(ka, 4U, 12U);
    ASSERT_TRUE(send(ka).has_value());
    ASSERT_TRUE(dev.response_pending());

    std::array<uint8_t, 12U> halt{};
    put32(halt, 0U, rndis::k_msg_halt);
    put32(halt, 4U, 12U);
    ASSERT_TRUE(send(halt).has_value());
    EXPECT_EQ(dev.state(), rndis_state::uninitialized);
    EXPECT_FALSE(net.up);
    EXPECT_FALSE(dev.response_pending());
    EXPECT_FALSE(dev.has_response_available());
    EXPECT_EQ(dev.packet_filter(), 0U);
    EXPECT_EQ(dev.host_max_transfer_size(), 0U);
}

TEST_F(rndis_fixture, halt_propagates_link_down_error)
{
    initialize();
    net.link_down_result = error::io_error;
    std::array<uint8_t, 12U> halt{};
    put32(halt, 0U, rndis::k_msg_halt);
    put32(halt, 4U, 12U);
    EXPECT_EQ(send(halt).err(), error::io_error);
    EXPECT_EQ(dev.state(), rndis_state::uninitialized);
}

TEST_F(rndis_fixture, short_halt_indicates_invalid_data)
{
    initialize();
    std::array<uint8_t, 8U> halt{};
    put32(halt, 0U, rndis::k_msg_halt);
    put32(halt, 4U, 8U);
    ASSERT_TRUE(send(halt).has_value());
    EXPECT_EQ(dev.state(), rndis_state::initialized);
    const response r = get();
    EXPECT_EQ(le32(r.bytes, 0U), rndis::k_msg_indicate_status);
    EXPECT_EQ(le32(r.bytes, 8U), rndis::k_status_invalid_data);
}

TEST_F(rndis_fixture, reset_returns_to_initialized_with_addressing_reset)
{
    initialize();
    set_filter(1U);
    const std::array<uint8_t, 6U> mc{{0x01U, 0x00U, 0x5EU, 0x00U, 0x00U, 0x01U}};
    const response mr = oid_round_trip(rndis::k_msg_set, rndis::k_oid_802_3_multicast_list, mc);
    ASSERT_EQ(le32(mr.bytes, 12U), rndis::k_status_success);
    ASSERT_EQ(dev.multicast_count(), 1U);

    std::array<uint8_t, 12U> reset{};
    put32(reset, 0U, rndis::k_msg_reset);
    put32(reset, 4U, 12U);
    ASSERT_TRUE(send(reset).has_value());
    EXPECT_EQ(dev.state(), rndis_state::initialized);
    EXPECT_EQ(dev.packet_filter(), 0U);
    EXPECT_EQ(dev.multicast_count(), 0U);
    const response r = get();
    ASSERT_EQ(r.length, 16U);
    EXPECT_EQ(le32(r.bytes, 0U), rndis::k_msg_reset_cmplt);
    EXPECT_EQ(le32(r.bytes, 8U), rndis::k_status_success);
    EXPECT_EQ(le32(r.bytes, 12U), 1U);
}

TEST_F(rndis_fixture, keepalive_echoes_request_id_and_validates_length)
{
    initialize();
    std::array<uint8_t, 12U> ka{};
    put32(ka, 0U, rndis::k_msg_keepalive);
    put32(ka, 4U, 12U);
    put32(ka, 8U, 0x1234U);
    ASSERT_TRUE(send(ka).has_value());
    response r = get();
    ASSERT_EQ(r.length, 16U);
    EXPECT_EQ(le32(r.bytes, 0U), rndis::k_msg_keepalive_cmplt);
    EXPECT_EQ(le32(r.bytes, 8U), 0x1234U);

    put32(ka, 4U, 8U); // MessageLength < 12
    ASSERT_TRUE(send(std::span<const uint8_t>(ka.data(), 8U)).has_value());
    r = get();
    EXPECT_EQ(le32(r.bytes, 0U), rndis::k_msg_indicate_status);
    EXPECT_EQ(le32(r.bytes, 8U), rndis::k_status_invalid_data);
}

TEST_F(rndis_fixture, reinitialize_restarts_session)
{
    initialize(1U, 4096U);
    set_filter(1U);
    initialize(2U, 2048U);
    EXPECT_EQ(dev.state(), rndis_state::initialized);
    EXPECT_EQ(dev.packet_filter(), 0U);
    EXPECT_EQ(dev.host_max_transfer_size(), 2048U);
}

TEST_F(rndis_fixture, configuration_change_acts_as_halt)
{
    initialize();
    set_filter(1U);
    net.link_down_result = error::io_error;
    dev.on_configuration_changed(0U);
    EXPECT_EQ(dev.state(), rndis_state::uninitialized);
    EXPECT_EQ(dev.last_link_error(), error::io_error);
    EXPECT_FALSE(dev.response_pending());
}

TEST_F(rndis_fixture, unknown_message_and_control_packet_msg_indicate_status)
{
    initialize();
    std::array<uint8_t, 12U> unk{};
    put32(unk, 0U, 0x00000077U);
    put32(unk, 4U, 12U);
    ASSERT_TRUE(send(unk).has_value());
    response r = get();
    EXPECT_EQ(le32(r.bytes, 0U), rndis::k_msg_indicate_status);
    EXPECT_EQ(le32(r.bytes, 8U), rndis::k_status_not_supported);

    std::array<uint8_t, 58U> pkt{};
    const std::array<uint8_t, 14U> frame{};
    ASSERT_TRUE(rndis::build_packet_msg(pkt, frame).has_value());
    ASSERT_TRUE(send(pkt).has_value());
    r = get();
    EXPECT_EQ(le32(r.bytes, 8U), rndis::k_status_invalid_data);
}

TEST_F(rndis_fixture, message_length_beyond_received_bytes_indicates_invalid_data)
{
    initialize();
    std::array<uint8_t, 12U> ka{};
    put32(ka, 0U, rndis::k_msg_keepalive);
    put32(ka, 4U, 100U);
    ASSERT_TRUE(send(ka).has_value());
    const response r = get();
    EXPECT_EQ(le32(r.bytes, 8U), rndis::k_status_invalid_data);
}

// ── QUERY / SET ──────────────────────────────────────────────

TEST_F(rndis_fixture, query_supported_list_fits_response)
{
    initialize();
    const response r = query(rndis::k_oid_gen_supported_list);
    ASSERT_EQ(r.length, 24U + 80U);
    EXPECT_EQ(le32(r.bytes, 0U), rndis::k_msg_query_cmplt);
    EXPECT_EQ(le32(r.bytes, 4U), 104U);
    EXPECT_EQ(le32(r.bytes, 8U), 7U);
    EXPECT_EQ(le32(r.bytes, 12U), rndis::k_status_success);
    EXPECT_EQ(le32(r.bytes, 16U), 80U);
    EXPECT_EQ(le32(r.bytes, 20U), 16U);
    for (size_t i = 0U; i < rndis::k_supported_oids.size(); ++i)
    {
        EXPECT_EQ(le32(r.bytes, 24U + (i * 4U)), rndis::k_supported_oids[i]);
    }
}

TEST_F(rndis_fixture, query_scalar_oids)
{
    initialize();
    struct expectation
    {
        uint32_t oid;
        uint32_t value;
    };
    const std::array<expectation, 14U> cases{{
        {rndis::k_oid_gen_hardware_status, 0U},
        {rndis::k_oid_gen_media_supported, 0U},
        {rndis::k_oid_gen_media_in_use, 0U},
        {rndis::k_oid_gen_maximum_frame_size, 1500U},
        {rndis::k_oid_gen_link_speed, 1000000U},
        {rndis::k_oid_gen_transmit_block_size, 1514U},
        {rndis::k_oid_gen_receive_block_size, 1514U},
        {rndis::k_oid_gen_vendor_id, 0x00FFFFFFU},
        {rndis::k_oid_gen_maximum_total_size, 1558U},
        {rndis::k_oid_gen_media_connect_status, rndis::k_media_state_connected},
        {rndis::k_oid_802_3_maximum_list_size, 32U},
        {rndis::k_oid_802_3_rcv_error_alignment, 0U},
        {rndis::k_oid_802_3_xmit_one_collision, 0U},
        {rndis::k_oid_802_3_xmit_more_collisions, 0U},
    }};
    for (const expectation& c : cases)
    {
        const response r = query(c.oid);
        ASSERT_EQ(r.length, 28U) << std::hex << c.oid;
        EXPECT_EQ(le32(r.bytes, 12U), rndis::k_status_success) << std::hex << c.oid;
        EXPECT_EQ(le32(r.bytes, 16U), 4U);
        EXPECT_EQ(le32(r.bytes, 24U), c.value) << std::hex << c.oid;
    }
    dev.set_link_speed(4800000U);
    EXPECT_EQ(le32(query(rndis::k_oid_gen_link_speed).bytes, 24U), 4800000U);
}

TEST_F(rndis_fixture, query_addresses_and_description)
{
    initialize();
    for (const uint32_t oid :
         {rndis::k_oid_802_3_permanent_address, rndis::k_oid_802_3_current_address})
    {
        const response r = query(oid);
        ASSERT_EQ(r.length, 30U);
        EXPECT_EQ(le32(r.bytes, 16U), 6U);
        for (size_t i = 0U; i < 6U; ++i)
        {
            EXPECT_EQ(r.bytes[24U + i], net.mac[i]);
        }
    }
    const response d = query(rndis::k_oid_gen_vendor_description);
    ASSERT_EQ(le32(d.bytes, 16U), rndis_device::k_vendor_description.size());
    EXPECT_EQ(d.bytes[24], 'i');
    EXPECT_EQ(d.bytes[24U + rndis_device::k_vendor_description.size() - 1U], 0U);
}

TEST_F(rndis_fixture, unknown_oid_query_and_set_reply_not_supported_without_stall)
{
    initialize();
    const response q = query(0x00FF00FFU);
    ASSERT_EQ(q.length, 24U);
    EXPECT_EQ(le32(q.bytes, 0U), rndis::k_msg_query_cmplt);
    EXPECT_EQ(le32(q.bytes, 12U), 0xC00000BBU);
    EXPECT_EQ(le32(q.bytes, 16U), 0U);
    EXPECT_EQ(le32(q.bytes, 20U), 0U);

    std::array<uint8_t, 4U> info{};
    const response s = oid_round_trip(rndis::k_msg_set, 0x00FF00FFU, info);
    ASSERT_EQ(s.length, 16U);
    EXPECT_EQ(le32(s.bytes, 0U), rndis::k_msg_set_cmplt);
    EXPECT_EQ(le32(s.bytes, 12U), 0xC00000BBU);

    // Read-only OIDs cannot be set.
    const response ro = oid_round_trip(rndis::k_msg_set, rndis::k_oid_gen_link_speed, info);
    EXPECT_EQ(le32(ro.bytes, 12U), rndis::k_status_not_supported);
}

TEST_F(rndis_fixture, set_rejects_bad_filter_length_and_reserved)
{
    initialize();
    const std::array<uint8_t, 2U> short_info{};
    response r =
        oid_round_trip(rndis::k_msg_set, rndis::k_oid_gen_current_packet_filter, short_info);
    EXPECT_EQ(le32(r.bytes, 12U), rndis::k_status_invalid_data);
    EXPECT_EQ(dev.state(), rndis_state::initialized);

    std::array<uint8_t, 4U> info{};
    put32(info, 0U, 1U);
    r = oid_round_trip(rndis::k_msg_set, rndis::k_oid_gen_current_packet_filter, info, 3U, 1U);
    EXPECT_EQ(le32(r.bytes, 8U), 3U);
    EXPECT_EQ(le32(r.bytes, 12U), rndis::k_status_invalid_data);
    EXPECT_EQ(dev.state(), rndis_state::initialized);
}

TEST_F(rndis_fixture, multicast_list_set_and_query)
{
    initialize();
    std::array<uint8_t, 12U> list{};
    for (size_t i = 0U; i < list.size(); ++i)
    {
        list[i] = static_cast<uint8_t>(i + 1U);
    }
    response r = oid_round_trip(rndis::k_msg_set, rndis::k_oid_802_3_multicast_list, list);
    EXPECT_EQ(le32(r.bytes, 12U), rndis::k_status_success);
    EXPECT_EQ(dev.multicast_count(), 2U);

    r = query(rndis::k_oid_802_3_multicast_list);
    ASSERT_EQ(le32(r.bytes, 16U), 12U);
    EXPECT_EQ(r.bytes[24], 1U);
    EXPECT_EQ(r.bytes[35], 12U);

    const std::array<uint8_t, 7U> odd{};
    r = oid_round_trip(rndis::k_msg_set, rndis::k_oid_802_3_multicast_list, odd);
    EXPECT_EQ(le32(r.bytes, 12U), rndis::k_status_invalid_data);
    EXPECT_EQ(dev.multicast_count(), 2U);

    std::array<uint8_t, 6U * 33U> too_many{};
    r = oid_round_trip(rndis::k_msg_set, rndis::k_oid_802_3_multicast_list, too_many);
    EXPECT_EQ(le32(r.bytes, 12U), rndis::k_status_invalid_data);
}

TEST_F(rndis_fixture, malformed_query_indicates_invalid_data)
{
    initialize();
    std::array<uint8_t, 28U> cmd{};
    rndis::oid_request q{};
    ASSERT_TRUE(q.encode(cmd).has_value());
    put32(cmd, 16U, 8U); // info length without data
    put32(cmd, 20U, 20U);
    ASSERT_TRUE(send(cmd).has_value());
    const response r = get();
    EXPECT_EQ(le32(r.bytes, 0U), rndis::k_msg_indicate_status);
    EXPECT_EQ(le32(r.bytes, 8U), rndis::k_status_invalid_data);
}

// ── RESPONSE_AVAILABLE / GET_ENCAPSULATED_RESPONSE ───────────

TEST_F(rndis_fixture, response_available_notification_per_response)
{
    std::array<uint8_t, 8U> n{};
    EXPECT_FALSE(dev.has_response_available());
    EXPECT_EQ(dev.pop_response_available(n).err(), error::would_block);

    rndis::initialize_msg init{};
    init.max_transfer_size = 4096U;
    std::array<uint8_t, 24U> cmd{};
    ASSERT_EQ(init.encode(cmd), error::ok);
    rndis_device dev3{net, 3U};
    setup_packet s = k_send;
    s.w_index = 3U;
    s.w_length = 24U;
    ASSERT_TRUE(dev3.handle_request(s, cmd).has_value());
    ASSERT_TRUE(dev3.has_response_available());

    std::array<uint8_t, 7U> small{};
    EXPECT_EQ(dev3.pop_response_available(small).err(), error::invalid_length);
    const auto popped = dev3.pop_response_available(n);
    ASSERT_TRUE(popped.has_value());
    EXPECT_EQ(popped.value(), 8U);
    const std::array<uint8_t, 8U> expected{
        {0xA1U, 0x01U, 0x00U, 0x00U, 0x03U, 0x00U, 0x00U, 0x00U}};
    EXPECT_EQ(n, expected);
    EXPECT_FALSE(dev3.has_response_available());
    EXPECT_TRUE(dev3.response_pending());
}

TEST_F(rndis_fixture, get_encapsulated_response_when_idle_returns_single_zero)
{
    std::array<uint8_t, 16U> data{};
    data.fill(0xEEU);
    const auto r = dev.handle_request(k_get, data);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 1U);
    EXPECT_EQ(data[0], 0x00U);

    const auto empty = dev.handle_request(k_get, {});
    ASSERT_TRUE(empty.has_value());
    EXPECT_EQ(empty.value(), 0U);
}

TEST_F(rndis_fixture, response_queue_is_bounded_and_fifo)
{
    initialize();
    std::array<uint8_t, 12U> ka{};
    put32(ka, 0U, rndis::k_msg_keepalive);
    put32(ka, 4U, 12U);
    for (uint32_t i = 0U; i < rndis_device::k_response_queue_depth; ++i)
    {
        put32(ka, 8U, 100U + i);
        ASSERT_TRUE(send(ka).has_value());
    }
    EXPECT_EQ(send(ka).err(), error::queue_full);
    for (uint32_t i = 0U; i < rndis_device::k_response_queue_depth; ++i)
    {
        const response r = get();
        EXPECT_EQ(le32(r.bytes, 8U), 100U + i);
    }
    EXPECT_FALSE(dev.response_pending());
}

TEST_F(rndis_fixture, request_routing)
{
    std::array<uint8_t, 8U> data{};
    setup_packet other_iface = k_send;
    other_iface.w_index = 1U;
    EXPECT_EQ(dev.handle_request(other_iface, data).err(), error::unsupported);
    setup_packet wrong_dir = k_send;
    wrong_dir.bm_request_type = 0xA1U;
    EXPECT_EQ(dev.handle_request(wrong_dir, data).err(), error::unsupported);
    setup_packet wrong_req = k_get;
    wrong_req.b_request = 0x22U;
    EXPECT_EQ(dev.handle_request(wrong_req, data).err(), error::unsupported);
}

// ── link status ──────────────────────────────────────────────

TEST_F(rndis_fixture, media_state_change_indicates_status)
{
    EXPECT_EQ(dev.set_media_connected(false), error::ok); // uninitialized: no indication
    EXPECT_FALSE(dev.response_pending());
    initialize();
    EXPECT_EQ(le32(query(rndis::k_oid_gen_media_connect_status).bytes, 24U),
              rndis::k_media_state_disconnected);
    drain_notifications();

    EXPECT_EQ(dev.set_media_connected(true), error::ok);
    EXPECT_TRUE(dev.has_response_available());
    const response r = get();
    EXPECT_EQ(le32(r.bytes, 0U), rndis::k_msg_indicate_status);
    EXPECT_EQ(le32(r.bytes, 8U), rndis::k_status_media_connect);
    EXPECT_EQ(dev.set_media_connected(true), error::ok); // unchanged: nothing queued
    EXPECT_FALSE(dev.response_pending());
    EXPECT_EQ(dev.set_media_connected(false), error::ok);
    EXPECT_EQ(le32(get().bytes, 8U), rndis::k_status_media_disconnect);
}

// ── data plane ───────────────────────────────────────────────

TEST_F(rndis_fixture, bulk_out_requires_data_initialized)
{
    std::array<uint8_t, 58U> pkt{};
    const std::array<uint8_t, 14U> frame{};
    ASSERT_TRUE(rndis::build_packet_msg(pkt, frame).has_value());
    EXPECT_EQ(dev.feed_bulk_out(pkt), error::invalid_state);
    initialize();
    EXPECT_EQ(dev.feed_bulk_out(pkt), error::invalid_state);
    set_filter(1U);
    EXPECT_EQ(dev.feed_bulk_out(pkt), error::ok);
    EXPECT_EQ(net.tx_count, 1);
    EXPECT_EQ(net.last_tx_len, 14U);
}

TEST_F(rndis_fixture, bulk_out_handles_concatenated_messages_and_padding)
{
    initialize();
    set_filter(1U);
    std::array<uint8_t, 200U> xfer{};
    std::array<uint8_t, 20U> f1{};
    f1[0] = 0x11U;
    std::array<uint8_t, 30U> f2{};
    f2[0] = 0x22U;
    const auto a = rndis::build_packet_msg(xfer, f1);
    ASSERT_TRUE(a.has_value());
    const auto b = rndis::build_packet_msg(std::span<uint8_t>(xfer).subspan(a.value()), f2);
    ASSERT_TRUE(b.has_value());
    const size_t total = a.value() + b.value() + 1U; // trailing ZLP-avoidance pad byte
    EXPECT_EQ(dev.feed_bulk_out(std::span<const uint8_t>(xfer.data(), total)), error::ok);
    EXPECT_EQ(net.tx_count, 2);
    EXPECT_EQ(net.last_tx_first, 0x22U);

    xfer[a.value() + b.value()] = 0x55U; // non-zero trailer is a framing error
    EXPECT_EQ(dev.feed_bulk_out(std::span<const uint8_t>(xfer.data(), total)), error::malformed);
}

TEST_F(rndis_fixture, bulk_out_rejects_bad_frames)
{
    initialize();
    set_filter(1U);
    std::array<uint8_t, 2000U> xfer{};
    std::array<uint8_t, 1515U> big{};
    ASSERT_TRUE(rndis::build_packet_msg(xfer, big).has_value());
    EXPECT_EQ(dev.feed_bulk_out(std::span<const uint8_t>(xfer.data(), 44U + 1515U)),
              error::invalid_length); // above device MaxTransferSize

    std::array<uint8_t, 13U> runt{};
    ASSERT_TRUE(rndis::build_packet_msg(xfer, runt).has_value());
    EXPECT_EQ(dev.feed_bulk_out(std::span<const uint8_t>(xfer.data(), 57U)), error::invalid_length);

    std::array<uint8_t, 14U> ok{};
    ASSERT_TRUE(rndis::build_packet_msg(xfer, ok).has_value());
    put32(xfer, 12U, 100U); // DataLength past MessageLength
    EXPECT_EQ(dev.feed_bulk_out(std::span<const uint8_t>(xfer.data(), 58U)), error::malformed);

    ASSERT_TRUE(rndis::build_packet_msg(xfer, ok).has_value());
    net.send_result = error::busy;
    EXPECT_EQ(dev.feed_bulk_out(std::span<const uint8_t>(xfer.data(), 58U)), error::busy);
}

TEST_F(rndis_fixture, bulk_in_wraps_frame_and_honours_host_max_transfer)
{
    std::array<uint8_t, 2048U> out{};
    EXPECT_EQ(dev.pull_bulk_in(out).err(), error::invalid_state);
    initialize(1U, 100U); // host accepts at most 100-byte messages
    set_filter(1U);
    EXPECT_EQ(dev.pull_bulk_in(out).err(), error::would_block);

    net.rx_len = 50U;
    const auto ok = dev.pull_bulk_in(out);
    ASSERT_TRUE(ok.has_value());
    EXPECT_EQ(ok.value(), 94U);
    std::array<uint8_t, 64U> frame{};
    const auto parsed = rndis::parse_packet_msg(std::span<const uint8_t>(out.data(), 94U), frame);
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(parsed.value(), 50U);
    EXPECT_EQ(frame[0], 0xA0U);

    net.rx_len = 60U; // 44 + 60 > host's 100-byte limit
    EXPECT_EQ(dev.pull_bulk_in(out).err(), error::no_buffer);

    std::array<uint8_t, 44U> tiny{};
    EXPECT_EQ(dev.pull_bulk_in(tiny).err(), error::no_buffer);
}
