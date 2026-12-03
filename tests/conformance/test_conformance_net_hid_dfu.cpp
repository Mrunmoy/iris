// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_conformance_net_hid_dfu.cpp
/// @brief End-to-end conformance for CDC (ACM/ECM/NCM/EEM), RNDIS, HID/HUT, and DFU.
///
/// Every test name embeds the requirement ID from docs/SPEC_TRACEABILITY.md. Each function is
/// driven exclusively through its public control-request and data-plane seams, the same way the
/// device stack routes EP0 class requests and bulk/interrupt traffic to it.

#include "iris/bridge/network_interface.hpp"
#include "iris/class/cdc/acm.hpp"
#include "iris/class/cdc/ecm.hpp"
#include "iris/class/cdc/eem.hpp"
#include "iris/class/cdc/ncm.hpp"
#include "iris/class/cdc/wire.hpp"
#include "iris/class/dfu/dfu.hpp"
#include "iris/class/hid/boot_protocol.hpp"
#include "iris/class/hid/hid.hpp"
#include "iris/class/hid/report_parser.hpp"
#include "iris/class/hid/usage_tables.hpp"
#include "iris/class/rndis/rndis.hpp"
#include "iris/core/byte_order.hpp"
#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/usb/types.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>

using iris::core::error;
using iris::usb::setup_packet;

namespace
{

// ── file-local ───────────────────────────────────────────────

constexpr uint8_t k_class_out = 0x21U; ///< Host-to-device, class, interface.
constexpr uint8_t k_class_in = 0xA1U;  ///< Device-to-host, class, interface.
constexpr uint8_t k_std_in_if = 0x81U; ///< Device-to-host, standard, interface.

/// Loopback network double: records transmitted frames and serves one queued receive frame.
class loopback_net final : public iris::bridge::network_interface
{
public:
    static constexpr size_t k_max_frames = 16U;

    [[nodiscard]] error link_up() noexcept override
    {
        ++link_up_calls;
        up = true;
        return error::ok;
    }

    [[nodiscard]] error link_down() noexcept override
    {
        ++link_down_calls;
        up = false;
        return error::ok;
    }

    [[nodiscard]] error send_frame(const std::span<const uint8_t> frame) noexcept override
    {
        if (tx_count < k_max_frames)
        {
            tx_len[tx_count] = frame.size();
            tx_first[tx_count] = frame.empty() ? 0U : frame[0];
            tx_last[tx_count] = frame.empty() ? 0U : frame[frame.size() - 1U];
        }
        ++tx_count;
        return error::ok;
    }

    [[nodiscard]] iris::core::result<size_t>
    poll_rx(const std::span<uint8_t> buffer) noexcept override
    {
        if (rx_len == 0U)
        {
            return error::would_block;
        }
        if (buffer.size() < rx_len)
        {
            return error::no_buffer;
        }
        std::copy_n(rx.begin(), rx_len, buffer.begin());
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

    void queue_rx(const std::span<const uint8_t> frame) noexcept
    {
        rx_len = std::min(frame.size(), rx.size());
        std::copy_n(frame.begin(), rx_len, rx.begin());
    }

    bool up{false};
    size_t link_up_calls{0U};
    size_t link_down_calls{0U};
    size_t tx_count{0U};
    std::array<size_t, k_max_frames> tx_len{};
    std::array<uint8_t, k_max_frames> tx_first{};
    std::array<uint8_t, k_max_frames> tx_last{};
    std::array<uint8_t, 2048U> rx{};
    size_t rx_len{0U};
    std::array<uint8_t, 6U> mac{{0x02U, 0x00U, 0x5EU, 0x00U, 0x00U, 0x01U}};
};

/// Fill @p frame with byte i = seed + i so ordering and truncation are visible.
void fill_frame(const std::span<uint8_t> frame, const uint8_t seed) noexcept
{
    for (size_t i = 0U; i < frame.size(); ++i)
    {
        frame[i] = static_cast<uint8_t>(seed + i);
    }
}

[[nodiscard]] uint32_t read_le32(const std::span<const uint8_t> bytes, const size_t offset)
{
    const auto v = iris::core::load_le32(bytes, offset);
    EXPECT_TRUE(v.has_value());
    return v.value_or(0U);
}

[[nodiscard]] uint16_t read_le16(const std::span<const uint8_t> bytes, const size_t offset)
{
    const auto v = iris::core::load_le16(bytes, offset);
    EXPECT_TRUE(v.has_value());
    return v.value_or(0U);
}

[[nodiscard]] constexpr size_t align4(const size_t value) noexcept
{
    return (value + 3U) & ~size_t{3U};
}

/// Collects every datagram an NTB walk delivers.
struct datagram_collector
{
    std::array<size_t, 16U> lengths{};
    std::array<uint8_t, 16U> first{};
    std::array<uint8_t, 16U> last{};
    size_t count{0U};

    error operator()(const std::span<const uint8_t> datagram) noexcept
    {
        if (count < lengths.size())
        {
            lengths[count] = datagram.size();
            first[count] = datagram.empty() ? 0U : datagram[0];
            last[count] = datagram.empty() ? 0U : datagram[datagram.size() - 1U];
        }
        ++count;
        return error::ok;
    }
};

} // namespace

// ═════════════════════════════════════════════════════════════
// CDC ACM — USB-ACM-001 (USB-CDC-1.2-PACKAGE PSTN120 §6.3.10–§6.3.13, §6.5.4, Table 17)
// ═════════════════════════════════════════════════════════════

// PSTN120 §6.3.11 + USB-2.0 §9.3.5: a GET_LINE_CODING with wLength < 7 returns exactly
// wLength bytes of the Line Coding Structure; it is a short transfer, not a STALL.
TEST(ConformanceCdcAcm, USB_ACM_001_ShortGetLineCodingTruncatesToWLength)
{
    iris::cdc::acm_device acm{0U, iris::cdc::k_acm_cap_line};
    std::array<uint8_t, 7U> set{{0x80U, 0x25U, 0x00U, 0x00U, 0x00U, 0x00U, 0x08U}}; // 9600 8N1
    const setup_packet set_req{k_class_out, iris::cdc::k_request_set_line_coding, 0U, 0U, 7U};
    ASSERT_TRUE(acm.handle_request(set_req, set).has_value());

    for (uint16_t w_length = 1U; w_length <= 7U; ++w_length)
    {
        std::array<uint8_t, 64U> got{};
        got.fill(0xEEU);
        const setup_packet req{k_class_in, iris::cdc::k_request_get_line_coding, 0U, 0U, w_length};
        const auto r = acm.handle_request(req, got);
        ASSERT_TRUE(r.has_value()) << "wLength " << w_length;
        EXPECT_EQ(r.value(), w_length);
        EXPECT_TRUE(std::equal(got.begin(), got.begin() + w_length, set.begin()));
        EXPECT_EQ(got[w_length], 0xEEU) << "wrote past wLength " << w_length;
    }
}

// PSTN120 §6.3.10, Table 17: bCharFormat 0..2, bParityType 0..4, bDataBits {5,6,7,8,16}.
// A SET_LINE_CODING outside those ranges, or with wLength != 7, is a Request Error (STALL)
// and must leave the active coding unchanged.
TEST(ConformanceCdcAcm, USB_ACM_001_SetLineCodingValidatesTable17)
{
    iris::cdc::acm_device acm{0U, iris::cdc::k_acm_cap_line};
    const auto set = [&acm](std::array<uint8_t, 7U> bytes, const uint16_t w_length = 7U)
    {
        const setup_packet req{k_class_out, iris::cdc::k_request_set_line_coding, 0U, 0U, w_length};
        const auto r = acm.handle_request(req, std::span<uint8_t>(bytes.data(), w_length));
        return r.has_value() ? error::ok : r.err();
    };

    for (const uint8_t bits : std::array<uint8_t, 5U>{{5U, 6U, 7U, 8U, 16U}})
    {
        EXPECT_EQ(set({{0x00U, 0xC2U, 0x01U, 0x00U, 2U, 4U, bits}}), error::ok) << int{bits};
        EXPECT_EQ(acm.coding().b_data_bits, bits);
    }
    EXPECT_EQ(acm.coding().dw_dte_rate, 115200U);
    EXPECT_EQ(acm.coding().b_char_format, 2U);
    EXPECT_EQ(acm.coding().b_parity_type, 4U);

    EXPECT_EQ(set({{0x80U, 0x25U, 0U, 0U, 3U, 0U, 8U}}), error::stall);     // bCharFormat 3
    EXPECT_EQ(set({{0x80U, 0x25U, 0U, 0U, 0U, 5U, 8U}}), error::stall);     // bParityType 5
    EXPECT_EQ(set({{0x80U, 0x25U, 0U, 0U, 0U, 0U, 4U}}), error::stall);     // bDataBits 4
    EXPECT_EQ(set({{0x80U, 0x25U, 0U, 0U, 0U, 0U, 9U}}), error::stall);     // bDataBits 9
    EXPECT_EQ(set({{0x80U, 0x25U, 0U, 0U, 0U, 0U, 8U}}, 6U), error::stall); // wLength 6
    EXPECT_EQ(acm.coding().dw_dte_rate, 115200U);
    EXPECT_EQ(acm.coding().b_data_bits, 16U);
}

// PSTN120 §6.3.12: SET_CONTROL_LINE_STATE wValue D0 = DTR, D1 = RTS, D15..D2 reserved.
TEST(ConformanceCdcAcm, USB_ACM_001_SetControlLineStateMasksReservedBits)
{
    iris::cdc::acm_device acm{0U, iris::cdc::k_acm_cap_line};
    const std::array<std::array<uint16_t, 2U>, 4U> cases{{
        {{0xFFFFU, 0x0003U}},
        {{0xFFFDU, 0x0001U}},
        {{0x8002U, 0x0002U}},
        {{0x0000U, 0x0000U}},
    }};
    for (const auto& c : cases)
    {
        const setup_packet req{k_class_out, iris::cdc::k_request_set_control_line_state, c[0], 0U,
                               0U};
        ASSERT_TRUE(acm.handle_request(req, {}).has_value());
        EXPECT_EQ(acm.control_line_state(), c[1]) << std::hex << c[0];
    }
}

// PSTN120 §6.5.4, Table 31: bBreak, bRingSignal, bFraming, bParity and bOverRun are one-shot
// events and are cleared once reported; bRxCarrier/bTxCarrier are levels and persist.
TEST(ConformanceCdcAcm, USB_ACM_001_SerialStateOneShotBitsClearAfterNotification)
{
    iris::cdc::acm_device acm{2U, iris::cdc::k_acm_cap_line};
    const auto levels = static_cast<uint16_t>(iris::cdc::k_serial_state_rx_carrier |
                                              iris::cdc::k_serial_state_tx_carrier);
    const auto state = static_cast<uint16_t>(levels | iris::cdc::k_serial_state_one_shot_mask);
    ASSERT_EQ(acm.queue_serial_state(static_cast<uint16_t>(state | 0xFF80U)), error::ok);
    EXPECT_EQ(acm.uart_state(), state);

    std::array<uint8_t, iris::cdc::serial_state_notification::k_size> wire{};
    const auto n = acm.pop_notification(wire);
    ASSERT_TRUE(n.has_value());
    ASSERT_EQ(n.value(), 10U);
    // bmRequestType 0xA1, bNotification SERIAL_STATE, wValue 0, wIndex = interface, wLength 2.
    const std::array<uint8_t, 8U> header{{0xA1U, 0x20U, 0x00U, 0x00U, 0x02U, 0x00U, 0x02U, 0x00U}};
    EXPECT_TRUE(std::equal(header.begin(), header.end(), wire.begin()));
    EXPECT_EQ(read_le16(wire, 8U), state);

    EXPECT_EQ(acm.uart_state(), levels);
    EXPECT_FALSE(acm.has_pending_notification());

    ASSERT_EQ(acm.queue_serial_state(acm.uart_state()), error::ok);
    ASSERT_TRUE(acm.pop_notification(wire).has_value());
    EXPECT_EQ(read_le16(wire, 8U), levels);
}

// ═════════════════════════════════════════════════════════════
// CDC ECM — USB-ECM-001 (USB-CDC-1.2-PACKAGE ECM120 §3.3–§3.4, §6.2.4, §6.3; CDC120 §6.3)
// ═════════════════════════════════════════════════════════════

namespace
{
constexpr uint8_t k_ecm_comm = 0U;
constexpr uint8_t k_ecm_data = 1U;
} // namespace

// ECM120 §3.3–§3.4: the communications interface carries requests only; the data interface's
// alternate setting 0 has no endpoints and alternate setting 1 carries the bulk pipes.
TEST(ConformanceCdcEcm, USB_ECM_001_SeparateCommunicationAndDataInterfaces)
{
    loopback_net net{};
    iris::cdc::ecm_device ecm{net, k_ecm_comm, k_ecm_data};
    EXPECT_EQ(ecm.on_interface_changed(k_ecm_comm, 0U), error::ok);
    EXPECT_EQ(ecm.on_interface_changed(k_ecm_comm, 1U), error::invalid_argument);
    EXPECT_EQ(ecm.on_interface_changed(k_ecm_data, 2U), error::invalid_argument);
    EXPECT_FALSE(ecm.data_alt_active());
    EXPECT_EQ(net.link_up_calls, 0U);

    // SET_ETHERNET_PACKET_FILTER addressed to the data interface is not this function's.
    const setup_packet to_data{k_class_out, iris::cdc::k_request_set_ethernet_packet_filter,
                               iris::cdc::k_packet_type_promiscuous, k_ecm_data, 0U};
    EXPECT_EQ(ecm.handle_request(to_data, {}).err(), error::unsupported);
}

// ECM120 §6.2.4, Table 8: SET_ETHERNET_PACKET_FILTER (0x43), wLength 0, D15..D5 reserved.
TEST(ConformanceCdcEcm, USB_ECM_001_SetEthernetPacketFilter)
{
    loopback_net net{};
    iris::cdc::ecm_device ecm{net, k_ecm_comm, k_ecm_data};
    EXPECT_EQ(iris::cdc::k_request_set_ethernet_packet_filter, 0x43U);

    const auto filter = static_cast<uint16_t>(iris::cdc::k_packet_type_directed |
                                              iris::cdc::k_packet_type_broadcast |
                                              iris::cdc::k_packet_type_all_multicast);
    const setup_packet req{k_class_out, iris::cdc::k_request_set_ethernet_packet_filter,
                           static_cast<uint16_t>(filter | 0xFFE0U), k_ecm_comm, 0U};
    const auto r = ecm.handle_request(req, {});
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 0U);
    EXPECT_EQ(ecm.packet_filter(), filter);

    const setup_packet with_data{k_class_out, iris::cdc::k_request_set_ethernet_packet_filter,
                                 iris::cdc::k_packet_type_promiscuous, k_ecm_comm, 2U};
    EXPECT_EQ(ecm.handle_request(with_data, {}).err(), error::stall);
    EXPECT_EQ(ecm.packet_filter(), filter);
}

// ECM120 §6.3 / CDC120 §6.3.1, §6.3.3: selecting alt 1 raises the link and emits
// NETWORK_CONNECTION(1) followed by CONNECTION_SPEED_CHANGE; alt 0 emits NETWORK_CONNECTION(0).
TEST(ConformanceCdcEcm, USB_ECM_001_AltSettingLinkUpDownNotificationOrdering)
{
    loopback_net net{};
    iris::cdc::ecm_device ecm{net, k_ecm_comm, k_ecm_data, 480'000'000U};
    std::array<uint8_t, iris::cdc::ecm_device::k_max_notification_size> out{};

    ASSERT_EQ(ecm.on_interface_changed(k_ecm_data, 1U), error::ok);
    EXPECT_TRUE(ecm.data_alt_active());
    EXPECT_TRUE(net.up);

    auto n = ecm.pop_notification(out);
    ASSERT_TRUE(n.has_value());
    ASSERT_EQ(n.value(), iris::cdc::network_connection_notification::k_size);
    EXPECT_EQ(out[1], iris::cdc::k_notification_network_connection);
    const auto up = iris::cdc::network_connection_notification::decode(out);
    ASSERT_TRUE(up.has_value());
    EXPECT_TRUE(up.value().connected);
    EXPECT_EQ(up.value().interface_number, k_ecm_comm);

    n = ecm.pop_notification(out);
    ASSERT_TRUE(n.has_value());
    ASSERT_EQ(n.value(), iris::cdc::connection_speed_change_notification::k_size);
    EXPECT_EQ(out[1], iris::cdc::k_notification_connection_speed_change);
    const auto speed = iris::cdc::connection_speed_change_notification::decode(out);
    ASSERT_TRUE(speed.has_value());
    EXPECT_EQ(speed.value().dl_bit_rate, 480'000'000U);
    EXPECT_EQ(speed.value().ul_bit_rate, 480'000'000U);
    EXPECT_EQ(ecm.pop_notification(out).err(), error::would_block);

    ASSERT_EQ(ecm.on_interface_changed(k_ecm_data, 0U), error::ok);
    EXPECT_FALSE(ecm.data_alt_active());
    EXPECT_FALSE(net.up);
    ASSERT_TRUE(ecm.pop_notification(out).has_value());
    const auto down = iris::cdc::network_connection_notification::decode(out);
    ASSERT_TRUE(down.has_value());
    EXPECT_FALSE(down.value().connected);
    EXPECT_FALSE(ecm.has_pending_notification());
}

// ECM120 §3.3.1: bulk frames are IEEE 802.3 frames without FCS and flow only while the data
// interface is in its non-default alternate setting.
TEST(ConformanceCdcEcm, USB_ECM_001_FrameTransferBothDirections)
{
    loopback_net net{};
    iris::cdc::ecm_device ecm{net, k_ecm_comm, k_ecm_data};
    std::array<uint8_t, 64U> frame{};
    fill_frame(frame, 0x10U);
    std::array<uint8_t, 1514U> in{};

    EXPECT_EQ(ecm.feed_bulk_out(frame), error::invalid_state);
    EXPECT_EQ(ecm.pull_bulk_in(in).err(), error::invalid_state);
    ASSERT_EQ(ecm.on_interface_changed(k_ecm_data, 1U), error::ok);

    ASSERT_EQ(ecm.feed_bulk_out(frame), error::ok);
    ASSERT_EQ(net.tx_count, 1U);
    EXPECT_EQ(net.tx_len[0], 64U);
    EXPECT_EQ(net.tx_last[0], frame[63]);
    EXPECT_EQ(ecm.feed_bulk_out(std::span<const uint8_t>(frame.data(), 13U)),
              error::invalid_length);
    std::array<uint8_t, 1515U> oversize{};
    EXPECT_EQ(ecm.feed_bulk_out(oversize), error::invalid_length);

    net.queue_rx(frame);
    const auto got = ecm.pull_bulk_in(in);
    ASSERT_TRUE(got.has_value());
    ASSERT_EQ(got.value(), 64U);
    EXPECT_TRUE(std::equal(frame.begin(), frame.end(), in.begin()));
}

// ═════════════════════════════════════════════════════════════
// CDC NCM — USB-NCM-001 (USB-CDC-NCM-1.0 §3.2–§3.4, §6.2; NCM 1.1 §3.2–§3.4, §7.2)
// ═════════════════════════════════════════════════════════════

namespace
{

using frame_list = std::span<const std::span<const uint8_t>>;

/// Builds an NTB with two datagrams in the first NDP, then appends a third datagram and a
/// second NDP linked through wNextNdpIndex (NCM10 §3.3.1/§3.3.2).
template <iris::cdc::ntb_format Format>
struct chained_ntb
{
    std::array<uint8_t, 1024U> bytes{};
    size_t length{0U};
    std::array<std::array<uint8_t, 60U>, 3U> frames{};

    void build()
    {
        for (size_t i = 0U; i < frames.size(); ++i)
        {
            fill_frame(frames[i], static_cast<uint8_t>(0x20U * (i + 1U)));
        }
        const std::array<std::span<const uint8_t>, 2U> first_two{frames[0], frames[1]};
        const bool is16 = Format == iris::cdc::ntb_format::ntb16;
        const auto built = is16 ? iris::cdc::build_ntb16(bytes, 9U, frame_list(first_two))
                                : iris::cdc::build_ntb32(bytes, 9U, frame_list(first_two));
        ASSERT_TRUE(built.has_value());

        const size_t third = align4(built.value());
        std::copy(frames[2].begin(), frames[2].end(), bytes.begin() + static_cast<long>(third));
        const size_t second_ndp = align4(third + frames[2].size());

        iris::cdc::wire_writer w{bytes};
        if (is16)
        {
            const auto hdr = iris::cdc::nth16::decode(bytes);
            ASSERT_TRUE(hdr.has_value());
            iris::cdc::ndp16<1U> ndp{};
            ndp.count = 1U;
            ndp.datagrams[0] = {static_cast<uint16_t>(third),
                                static_cast<uint16_t>(frames[2].size())};
            ASSERT_EQ(ndp.encode(std::span<uint8_t>(bytes).subspan(second_ndp)), error::ok);
            length = second_ndp + ndp.wire_length();
            w.le16(hdr.value().w_ndp_index + 6U, static_cast<uint16_t>(second_ndp));
            w.le16(8U, static_cast<uint16_t>(length)); // wBlockLength
        }
        else
        {
            const auto hdr = iris::cdc::nth32::decode(bytes);
            ASSERT_TRUE(hdr.has_value());
            iris::cdc::ndp32<1U> ndp{};
            ndp.count = 1U;
            ndp.datagrams[0] = {static_cast<uint32_t>(third),
                                static_cast<uint32_t>(frames[2].size())};
            ASSERT_EQ(ndp.encode(std::span<uint8_t>(bytes).subspan(second_ndp)), error::ok);
            length = second_ndp + ndp.wire_length();
            w.le32(hdr.value().dw_ndp_index + 8U, static_cast<uint32_t>(second_ndp));
            w.le32(8U, static_cast<uint32_t>(length)); // dwBlockLength
        }
        ASSERT_EQ(w.status(), error::ok);
    }

    [[nodiscard]] std::span<const uint8_t> view() const
    {
        return std::span<const uint8_t>(bytes.data(), length);
    }
};

setup_packet ncm_in(const uint8_t request, const uint16_t w_length, const uint16_t value = 0U)
{
    return setup_packet{k_class_in, request, value, 0U, w_length};
}

setup_packet ncm_out(const uint8_t request, const uint16_t value, const uint16_t w_length = 0U)
{
    return setup_packet{k_class_out, request, value, 0U, w_length};
}

} // namespace

// NCM10 §3.2.1, §3.3.1, §3.3.2: NTB16 with multiple datagrams and a chained NDP16 delivers
// every datagram, in NDP order, byte-exact.
TEST(ConformanceCdcNcm, USB_NCM_001_Ntb16MultiDatagramChainedNdpRoundTrip)
{
    chained_ntb<iris::cdc::ntb_format::ntb16> ntb{};
    ntb.build();
    ASSERT_FALSE(HasFatalFailure());
    const auto hdr = iris::cdc::nth16::decode(ntb.view());
    ASSERT_TRUE(hdr.has_value());
    EXPECT_EQ(hdr.value().dw_signature, iris::cdc::k_nth16_signature);
    EXPECT_EQ(hdr.value().w_header_length, 12U);
    EXPECT_EQ(hdr.value().w_sequence, 9U);
    EXPECT_EQ(hdr.value().w_block_length, ntb.length);
    EXPECT_EQ(read_le32(ntb.view(), hdr.value().w_ndp_index), iris::cdc::k_ndp16_signature_ncm0);

    datagram_collector c{};
    const auto walked = iris::cdc::for_each_ntb16_datagram(ntb.view(), c);
    ASSERT_TRUE(walked.has_value());
    ASSERT_EQ(walked.value(), 3U);
    for (size_t i = 0U; i < 3U; ++i)
    {
        EXPECT_EQ(c.lengths[i], 60U);
        EXPECT_EQ(c.first[i], ntb.frames[i][0]);
        EXPECT_EQ(c.last[i], ntb.frames[i][59]);
    }

    // An NTB16 must not be accepted as an NTB32.
    datagram_collector wrong{};
    EXPECT_FALSE(iris::cdc::for_each_ntb32_datagram(ntb.view(), wrong).has_value());
}

// NCM10 §3.2.2, §3.3.2: the same multi-datagram chained layout in 32-bit form.
TEST(ConformanceCdcNcm, USB_NCM_001_Ntb32MultiDatagramChainedNdpRoundTrip)
{
    chained_ntb<iris::cdc::ntb_format::ntb32> ntb{};
    ntb.build();
    ASSERT_FALSE(HasFatalFailure());
    const auto hdr = iris::cdc::nth32::decode(ntb.view());
    ASSERT_TRUE(hdr.has_value());
    EXPECT_EQ(hdr.value().dw_signature, iris::cdc::k_nth32_signature);
    EXPECT_EQ(hdr.value().w_header_length, 16U);
    EXPECT_EQ(hdr.value().dw_block_length, ntb.length);
    EXPECT_EQ(read_le32(ntb.view(), hdr.value().dw_ndp_index), iris::cdc::k_ndp32_signature_ncm0);

    datagram_collector c{};
    const auto walked = iris::cdc::for_each_ntb32_datagram(ntb.view(), c);
    ASSERT_TRUE(walked.has_value());
    ASSERT_EQ(walked.value(), 3U);
    EXPECT_EQ(c.first[2], ntb.frames[2][0]);
    EXPECT_EQ(c.last[2], ntb.frames[2][59]);

    datagram_collector wrong{};
    EXPECT_FALSE(iris::cdc::for_each_ntb16_datagram(ntb.view(), wrong).has_value());
}

// NCM10 §3.3.1, Table 3-3 ("NCM1") and §6.2.11: a CRC-mode NDP carries a CRC-32 after each
// datagram; it is accepted only when CRC mode is on, verified, and stripped before delivery.
TEST(ConformanceCdcNcm, USB_NCM_001_Ncm1CrcVerification16And32)
{
    std::array<uint8_t, 60U> frame{};
    fill_frame(frame, 0x40U);
    const std::array<std::span<const uint8_t>, 1U> frames{frame};
    iris::cdc::ntb_parse_options crc_on{};
    crc_on.crc_mode = true;

    for (const iris::cdc::ntb_format fmt :
         {iris::cdc::ntb_format::ntb16, iris::cdc::ntb_format::ntb32})
    {
        std::array<uint8_t, 256U> ntb{};
        const bool is16 = fmt == iris::cdc::ntb_format::ntb16;
        const auto built = is16 ? iris::cdc::build_ntb16(ntb, 0U, frame_list(frames), true)
                                : iris::cdc::build_ntb32(ntb, 0U, frame_list(frames), true);
        ASSERT_TRUE(built.has_value());
        const auto view = std::span<const uint8_t>(ntb.data(), built.value());
        const size_t ndp = is16 ? read_le16(view, 10U) : read_le32(view, 12U);
        EXPECT_EQ(read_le32(view, ndp),
                  is16 ? iris::cdc::k_ndp16_signature_ncm1 : iris::cdc::k_ndp32_signature_ncm1);

        // The trailer following the datagram is the IEEE 802.3 CRC-32 of the payload.
        const size_t entry = ndp + (is16 ? 8U : 16U);
        const size_t index = is16 ? read_le16(view, entry) : read_le32(view, entry);
        const size_t length = is16 ? read_le16(view, entry + 2U) : read_le32(view, entry + 4U);
        ASSERT_EQ(length, frame.size() + iris::cdc::k_ncm_crc_size);
        EXPECT_EQ(read_le32(view, index + frame.size()), iris::cdc::crc32_ieee(frame));

        datagram_collector without{};
        EXPECT_EQ(iris::cdc::walk_ntb(view, fmt, {},
                                      &iris::cdc::detail::invoke_ntb_callback<datagram_collector>,
                                      &without)
                      .err(),
                  error::unsupported);

        datagram_collector accepted{};
        const auto ok = iris::cdc::walk_ntb(
            view, fmt, crc_on, &iris::cdc::detail::invoke_ntb_callback<datagram_collector>,
            &accepted);
        ASSERT_TRUE(ok.has_value());
        EXPECT_EQ(accepted.lengths[0], frame.size());

        ntb[index + 7U] ^= 0x01U;
        datagram_collector corrupted{};
        EXPECT_EQ(iris::cdc::walk_ntb(view, fmt, crc_on,
                                      &iris::cdc::detail::invoke_ntb_callback<datagram_collector>,
                                      &corrupted)
                      .err(),
                  error::crc_error);
        EXPECT_EQ(corrupted.count, 0U);
    }
}

// NCM10 §6.2.6–§6.2.7, Table 6-2: GET_NTB_INPUT_SIZE (0x85) / SET_NTB_INPUT_SIZE (0x86).
// Without bmNetworkCapabilities D5 only the 4-byte form is used; values below 2048 or above
// dwNtbInMaxSize are rejected.
TEST(ConformanceCdcNcm, USB_NCM_001_GetSetNtbInputSize)
{
    EXPECT_EQ(iris::cdc::k_request_get_ntb_input_size, 0x85U);
    EXPECT_EQ(iris::cdc::k_request_set_ntb_input_size, 0x86U);

    loopback_net net{};
    iris::cdc::ncm_config cfg{};
    cfg.params.dw_ntb_in_max_size = 8192U;
    iris::cdc::ncm_device ncm{net, cfg};

    std::array<uint8_t, 8U> got{};
    auto r = ncm.handle_request(ncm_in(iris::cdc::k_request_get_ntb_input_size, 8U), got);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 4U);
    EXPECT_EQ(read_le32(got, 0U), 8192U);

    std::array<uint8_t, 4U> size{};
    ASSERT_EQ(iris::core::store_le32(size, 0U, 4096U), error::ok);
    ASSERT_TRUE(ncm.handle_request(ncm_out(iris::cdc::k_request_set_ntb_input_size, 0U, 4U), size)
                    .has_value());
    EXPECT_EQ(ncm.ntb_in_max_size(), 4096U);

    for (const uint32_t bad : {iris::cdc::k_ntb_min_in_size - 1U, 8193U})
    {
        ASSERT_EQ(iris::core::store_le32(size, 0U, bad), error::ok);
        EXPECT_EQ(ncm.handle_request(ncm_out(iris::cdc::k_request_set_ntb_input_size, 0U, 4U), size)
                      .err(),
                  error::stall)
            << bad;
    }
    EXPECT_EQ(ncm.ntb_in_max_size(), 4096U);

    r = ncm.handle_request(ncm_in(iris::cdc::k_request_get_ntb_input_size, 4U), got);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(read_le32(got, 0U), 4096U);
}

// NCM10 §6.2.4–§6.2.5, Table 6-2: GET_NTB_FORMAT (0x83) / SET_NTB_FORMAT (0x84) require
// NTB32 support, take wValue 0 (NTB16) or 1 (NTB32), and are only legal while the data
// interface is in alternate setting 0.
TEST(ConformanceCdcNcm, USB_NCM_001_GetSetNtbFormat)
{
    EXPECT_EQ(iris::cdc::k_request_get_ntb_format, 0x83U);
    EXPECT_EQ(iris::cdc::k_request_set_ntb_format, 0x84U);

    loopback_net net{};
    iris::cdc::ncm_config cfg{};
    cfg.params.bm_ntb_formats_supported = iris::cdc::k_ntb_formats_32;
    iris::cdc::ncm_device ncm{net, cfg};
    EXPECT_EQ(ncm.parameters().bm_ntb_formats_supported,
              static_cast<uint16_t>(iris::cdc::k_ntb_formats_16 | iris::cdc::k_ntb_formats_32));

    std::array<uint8_t, 2U> fmt{};
    auto r = ncm.handle_request(ncm_in(iris::cdc::k_request_get_ntb_format, 2U), fmt);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(read_le16(fmt, 0U), 0U);

    ASSERT_TRUE(
        ncm.handle_request(ncm_out(iris::cdc::k_request_set_ntb_format, 1U), {}).has_value());
    EXPECT_EQ(ncm.format(), iris::cdc::ntb_format::ntb32);
    r = ncm.handle_request(ncm_in(iris::cdc::k_request_get_ntb_format, 2U), fmt);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(read_le16(fmt, 0U), 1U);
    EXPECT_EQ(ncm.handle_request(ncm_out(iris::cdc::k_request_set_ntb_format, 2U), {}).err(),
              error::stall);

    ASSERT_EQ(ncm.on_interface_changed(1U, 1U), error::ok);
    EXPECT_EQ(ncm.handle_request(ncm_out(iris::cdc::k_request_set_ntb_format, 0U), {}).err(),
              error::stall);
    EXPECT_EQ(ncm.format(), iris::cdc::ntb_format::ntb32);

    // A function supporting only NTB16 does not implement the format requests.
    iris::cdc::ncm_device only16{net};
    EXPECT_EQ(only16.handle_request(ncm_in(iris::cdc::k_request_get_ntb_format, 2U), fmt).err(),
              error::unsupported);
}

// NCM10 §3.3.1–§3.3.2: an NDP chain that loops back on itself, or an NDP that overlaps a
// previous NDP, is malformed and the entire NTB is discarded.
TEST(ConformanceCdcNcm, USB_NCM_001_RejectsNdpCycleAndOverlap)
{
    for (const bool self_loop : {true, false})
    {
        chained_ntb<iris::cdc::ntb_format::ntb16> ntb{};
        ntb.build();
        ASSERT_FALSE(HasFatalFailure());
        const auto hdr = iris::cdc::nth16::decode(ntb.view());
        ASSERT_TRUE(hdr.has_value());
        const size_t first = hdr.value().w_ndp_index;
        const size_t second = read_le16(ntb.view(), first + 6U);
        iris::cdc::wire_writer w{ntb.bytes};
        if (self_loop)
        {
            w.le16(second + 6U, static_cast<uint16_t>(first)); // second -> first -> second ...
        }
        else
        {
            w.le16(first + 6U, static_cast<uint16_t>(first + 4U)); // inside the first NDP
        }
        ASSERT_EQ(w.status(), error::ok);
        datagram_collector c{};
        EXPECT_EQ(iris::cdc::for_each_ntb16_datagram(ntb.view(), c).err(), error::malformed)
            << (self_loop ? "cycle" : "overlap");
    }
}

// NCM10 §3, §7.1: end-to-end data path through ncm_device — host OUT NTB with several
// datagrams reaches the network; network frames come back as a parseable IN NTB.
TEST(ConformanceCdcNcm, USB_NCM_001_DeviceDataPathRoundTrip)
{
    loopback_net net{};
    iris::cdc::ncm_device ncm{net};
    chained_ntb<iris::cdc::ntb_format::ntb16> ntb{};
    ntb.build();
    ASSERT_FALSE(HasFatalFailure());

    EXPECT_EQ(ncm.feed_bulk_out(ntb.view()).err(), error::invalid_state);
    ASSERT_EQ(ncm.on_interface_changed(1U, 1U), error::ok);
    const auto fed = ncm.feed_bulk_out(ntb.view());
    ASSERT_TRUE(fed.has_value());
    EXPECT_EQ(fed.value(), 3U);
    ASSERT_EQ(net.tx_count, 3U);
    EXPECT_EQ(net.tx_first[2], ntb.frames[2][0]);

    std::array<uint8_t, 100U> frame{};
    fill_frame(frame, 0x55U);
    net.queue_rx(frame);
    std::array<uint8_t, 2048U> in{};
    const auto n = ncm.pull_bulk_in(in);
    ASSERT_TRUE(n.has_value());
    std::array<uint8_t, 128U> parsed{};
    const auto len = iris::cdc::parse_ntb16_first_datagram(
        std::span<const uint8_t>(in.data(), n.value()), parsed);
    ASSERT_TRUE(len.has_value());
    EXPECT_EQ(len.value(), frame.size());
    EXPECT_TRUE(std::equal(frame.begin(), frame.end(), parsed.begin()));
}

// ═════════════════════════════════════════════════════════════
// CDC EEM — USB-EEM-001 (USB-CDC-EEM-1.0 §5.1.1–§5.1.2.3; USB-2.0 §8.1)
// ═════════════════════════════════════════════════════════════

namespace
{

struct eem_transfer
{
    std::array<uint8_t, 1024U> bytes{};
    size_t size{0U};

    void raw16(const uint16_t v)
    {
        ASSERT_EQ(iris::core::store_le16(bytes, size, v), error::ok);
        size += 2U;
    }

    void data(const std::span<const uint8_t> frame, const bool crc)
    {
        const auto n =
            iris::cdc::build_data_packet(std::span<uint8_t>(bytes).subspan(size), frame, crc);
        ASSERT_TRUE(n.has_value());
        size += n.value();
    }

    void echo(const std::span<const uint8_t> payload)
    {
        iris::cdc::eem_header h{};
        h.type = iris::cdc::eem_packet_kind::command;
        h.command = iris::cdc::eem_command::echo;
        h.length_or_param = static_cast<uint16_t>(payload.size());
        raw16(h.encode_raw());
        std::copy(payload.begin(), payload.end(), bytes.begin() + static_cast<long>(size));
        size += payload.size();
    }

    [[nodiscard]] std::span<const uint8_t> view() const
    {
        return std::span<const uint8_t>(bytes.data(), size);
    }
};

} // namespace

// EEM §5.1.2.3.1, §5.1.2.2.1, §5.1.2.1: one bulk transfer may concatenate data packets (with
// the 0xDEADBEEF sentinel or a real CRC-32), Echo commands, and Zero Length EEMs (0x0000).
// Every packet is processed; each Echo is answered with an identical-payload EchoResponse.
TEST(ConformanceCdcEem, USB_EEM_001_ConcatenatedTransferWithZleAndEcho)
{
    EXPECT_EQ(iris::cdc::k_eem_zle, 0x0000U);
    loopback_net net{};
    iris::cdc::eem_device eem{net};

    std::array<uint8_t, 60U> f1{};
    fill_frame(f1, 0x01U);
    std::array<uint8_t, 100U> f2{};
    fill_frame(f2, 0x80U);
    const std::array<uint8_t, 3U> echo_payload{{0xA1U, 0xA2U, 0xA3U}};

    eem_transfer t{};
    t.data(f1, false);
    t.raw16(iris::cdc::k_eem_zle);
    t.echo(echo_payload);
    t.data(f2, true);
    t.raw16(iris::cdc::k_eem_zle);
    ASSERT_FALSE(HasFatalFailure());

    std::array<uint8_t, 32U> resp{};
    const auto r = eem.handle_transfer(t.view(), resp);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value().packets, 5U);
    EXPECT_EQ(r.value().frames, 2U);
    ASSERT_EQ(r.value().response_bytes, 2U + echo_payload.size());

    const auto hdr = iris::cdc::eem_header::decode(resp);
    ASSERT_TRUE(hdr.has_value());
    EXPECT_EQ(hdr.value().type, iris::cdc::eem_packet_kind::command);
    EXPECT_EQ(hdr.value().command, iris::cdc::eem_command::echo_response);
    EXPECT_EQ(hdr.value().length_or_param, echo_payload.size());
    EXPECT_TRUE(std::equal(echo_payload.begin(), echo_payload.end(), resp.begin() + 2));

    ASSERT_EQ(net.tx_count, 2U);
    EXPECT_EQ(net.tx_len[0], 60U); // trailer stripped
    EXPECT_EQ(net.tx_len[1], 100U);
    EXPECT_EQ(net.tx_last[1], f2[99]);
}

// EEM §5.1.2.1: bmCRC = 0 → trailer is the sentinel 0xDEADBEEF (sent DE AD BE EF);
// bmCRC = 1 → trailer is the Ethernet CRC-32. Mismatches are rejected; TX→RX loops back.
TEST(ConformanceCdcEem, USB_EEM_001_TxRxSentinelAndCrc32)
{
    EXPECT_EQ(iris::cdc::k_eem_sentinel_crc, 0xDEADBEEFU);
    loopback_net host_side{};
    iris::cdc::eem_device tx{host_side};
    std::array<uint8_t, 70U> frame{};
    fill_frame(frame, 0x60U);
    std::array<uint8_t, 1520U> wire{};

    host_side.queue_rx(frame);
    auto n = tx.pull_bulk_in(wire, false);
    ASSERT_TRUE(n.has_value());
    ASSERT_EQ(n.value(), 2U + frame.size() + 4U);
    EXPECT_EQ(read_le16(wire, 0U), 74U); // bmType 0, bmCRC 0, length incl. trailer
    const std::array<uint8_t, 4U> sentinel{{0xDEU, 0xADU, 0xBEU, 0xEFU}};
    EXPECT_TRUE(std::equal(sentinel.begin(), sentinel.end(), wire.begin() + 72));

    loopback_net sink{};
    iris::cdc::eem_device rx{sink};
    std::array<uint8_t, 8U> resp{};
    ASSERT_TRUE(rx.handle_packet(std::span<const uint8_t>(wire.data(), n.value()), resp));
    EXPECT_EQ(sink.tx_len[0], frame.size());

    host_side.queue_rx(frame);
    n = tx.pull_bulk_in(wire, true);
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(read_le16(wire, 0U), static_cast<uint16_t>(0x4000U | 74U));
    EXPECT_EQ(read_le32(wire, 72U), iris::cdc::crc32_ieee(frame));
    ASSERT_TRUE(rx.handle_packet(std::span<const uint8_t>(wire.data(), n.value()), resp));
    EXPECT_EQ(sink.tx_count, 2U);

    wire[10] ^= 0x01U;
    EXPECT_EQ(rx.handle_packet(std::span<const uint8_t>(wire.data(), n.value()), resp).err(),
              error::crc_error);
    EXPECT_EQ(sink.tx_count, 2U);
}

// ═════════════════════════════════════════════════════════════
// RNDIS — USB-RNDIS-001 (MS-RNDIS §2.2.1–§2.2.14, §3; CDC120 §6.2 Table 19, §6.3 Table 20)
// ═════════════════════════════════════════════════════════════

namespace
{

class rndis_host
{
public:
    explicit rndis_host(iris::rndis::rndis_device& dev) noexcept
        : m_dev(dev)
    {
    }

    /// SEND_ENCAPSULATED_COMMAND; returns the handle_request result's success.
    [[nodiscard]] bool send(const std::span<const uint8_t> cmd)
    {
        std::array<uint8_t, 512U> buf{};
        std::copy(cmd.begin(), cmd.end(), buf.begin());
        const setup_packet s{k_class_out, iris::rndis::k_send_encapsulated_command, 0U, 0U,
                             static_cast<uint16_t>(cmd.size())};
        return m_dev.handle_request(s, std::span<uint8_t>(buf.data(), cmd.size())).has_value();
    }

    /// Consume RESPONSE_AVAILABLE, then GET_ENCAPSULATED_RESPONSE.
    [[nodiscard]] size_t fetch(std::span<uint8_t> out)
    {
        std::array<uint8_t, iris::rndis::k_notification_size> note{};
        const auto popped = m_dev.pop_response_available(note);
        EXPECT_TRUE(popped.has_value());
        const std::array<uint8_t, 8U> expected{{0xA1U, 0x01U, 0U, 0U, 0U, 0U, 0U, 0U}};
        EXPECT_EQ(note, expected);
        const setup_packet g{k_class_in, iris::rndis::k_get_encapsulated_response, 0U, 0U,
                             static_cast<uint16_t>(out.size())};
        const auto r = m_dev.handle_request(g, out);
        EXPECT_TRUE(r.has_value());
        return r.value_or(0U);
    }

    [[nodiscard]] size_t oid(const uint32_t type, const uint32_t request_id,
                             const uint32_t oid_value, const std::span<const uint8_t> info,
                             std::span<uint8_t> out)
    {
        iris::rndis::oid_request req{};
        req.message_type = type;
        req.request_id = request_id;
        req.oid = oid_value;
        req.info = info;
        std::array<uint8_t, 128U> cmd{};
        const auto n = req.encode(cmd);
        EXPECT_TRUE(n.has_value());
        EXPECT_TRUE(send(std::span<const uint8_t>(cmd.data(), n.value_or(0U))));
        return fetch(out);
    }

private:
    iris::rndis::rndis_device& m_dev;
};

} // namespace

// MS-RNDIS §3.1–§3.2, §2.2.2–§2.2.11, §2.2.14: full control/data lifecycle.
// INITIALIZE → RESPONSE_AVAILABLE → INITIALIZE_CMPLT → QUERY(OID_GEN_SUPPORTED_LIST) →
// unknown OID answered with RNDIS_STATUS_NOT_SUPPORTED (no EP0 STALL) →
// SET(OID_GEN_CURRENT_PACKET_FILTER) → data_initialized → PACKET_MSG TX/RX → HALT.
TEST(ConformanceRndis, USB_RNDIS_001_FullLifecycle)
{
    loopback_net net{};
    iris::rndis::rndis_device dev{net, 0U};
    rndis_host host{dev};
    std::array<uint8_t, 256U> resp{};
    EXPECT_EQ(dev.state(), iris::rndis::rndis_state::uninitialized);

    // ── initialize ──
    iris::rndis::initialize_msg init{};
    init.request_id = 0x11U;
    init.max_transfer_size = 4096U;
    std::array<uint8_t, iris::rndis::initialize_msg::k_size> init_bytes{};
    ASSERT_EQ(init.encode(init_bytes), error::ok);
    ASSERT_TRUE(host.send(init_bytes));
    ASSERT_TRUE(dev.has_response_available());
    size_t n = host.fetch(resp);
    ASSERT_EQ(n, iris::rndis::initialize_cmplt::k_size);
    EXPECT_EQ(read_le32(resp, 0U), iris::rndis::k_msg_initialize_cmplt);
    EXPECT_EQ(read_le32(resp, 4U), 52U);
    EXPECT_EQ(read_le32(resp, 8U), 0x11U);
    EXPECT_EQ(read_le32(resp, 12U), iris::rndis::k_status_success);
    EXPECT_EQ(read_le32(resp, 24U), iris::rndis::k_df_connectionless);
    EXPECT_EQ(read_le32(resp, 28U), iris::rndis::k_medium_802_3);
    EXPECT_EQ(dev.state(), iris::rndis::rndis_state::initialized);

    // ── query supported list ──
    n = host.oid(iris::rndis::k_msg_query, 0x12U, iris::rndis::k_oid_gen_supported_list, {}, resp);
    const size_t list_bytes = iris::rndis::k_supported_oids.size() * 4U;
    ASSERT_EQ(n, 24U + list_bytes);
    EXPECT_EQ(read_le32(resp, 0U), iris::rndis::k_msg_query_cmplt);
    EXPECT_EQ(read_le32(resp, 8U), 0x12U);
    EXPECT_EQ(read_le32(resp, 12U), iris::rndis::k_status_success);
    EXPECT_EQ(read_le32(resp, 16U), list_bytes);
    EXPECT_EQ(read_le32(resp, 20U), 16U); // offset from RequestId
    bool lists_filter = false;
    for (size_t i = 0U; i < iris::rndis::k_supported_oids.size(); ++i)
    {
        lists_filter = lists_filter || read_le32(resp, 24U + i * 4U) ==
                                           iris::rndis::k_oid_gen_current_packet_filter;
    }
    EXPECT_TRUE(lists_filter);

    // ── unknown OID: completion with NOT_SUPPORTED rather than STALL ──
    n = host.oid(iris::rndis::k_msg_query, 0x13U, 0x00FF00FFU, {}, resp);
    ASSERT_EQ(n, 24U);
    EXPECT_EQ(read_le32(resp, 0U), iris::rndis::k_msg_query_cmplt);
    EXPECT_EQ(read_le32(resp, 12U), iris::rndis::k_status_not_supported);
    EXPECT_EQ(iris::rndis::k_status_not_supported, 0xC00000BBU);

    // ── set packet filter → data_initialized ──
    std::array<uint8_t, 4U> filter{};
    ASSERT_EQ(iris::core::store_le32(filter, 0U, 0x0000000BU), error::ok);
    n = host.oid(iris::rndis::k_msg_set, 0x14U, iris::rndis::k_oid_gen_current_packet_filter,
                 filter, resp);
    ASSERT_EQ(n, 16U);
    EXPECT_EQ(read_le32(resp, 0U), iris::rndis::k_msg_set_cmplt);
    EXPECT_EQ(read_le32(resp, 8U), 0x14U);
    EXPECT_EQ(read_le32(resp, 12U), iris::rndis::k_status_success);
    EXPECT_EQ(dev.state(), iris::rndis::rndis_state::data_initialized);
    EXPECT_EQ(dev.packet_filter(), 0x0BU);

    // ── PACKET_MSG host → device ──
    std::array<uint8_t, 60U> frame{};
    fill_frame(frame, 0x30U);
    std::array<uint8_t, 128U> pkt{};
    const auto built = iris::rndis::build_packet_msg(pkt, frame);
    ASSERT_TRUE(built.has_value());
    EXPECT_EQ(built.value(), iris::rndis::k_packet_msg_header_size + frame.size());
    EXPECT_EQ(read_le32(pkt, 0U), iris::rndis::k_msg_packet);
    EXPECT_EQ(read_le32(pkt, 8U), 36U); // DataOffset from the DataOffset field
    ASSERT_EQ(dev.feed_bulk_out(std::span<const uint8_t>(pkt.data(), built.value())), error::ok);
    ASSERT_EQ(net.tx_count, 1U);
    EXPECT_EQ(net.tx_len[0], frame.size());
    EXPECT_EQ(net.tx_first[0], frame[0]);

    // ── PACKET_MSG device → host ──
    net.queue_rx(frame);
    std::array<uint8_t, 256U> in{};
    const auto pulled = dev.pull_bulk_in(in);
    ASSERT_TRUE(pulled.has_value());
    std::array<uint8_t, 64U> unwrapped{};
    const auto got = iris::rndis::parse_packet_msg(
        std::span<const uint8_t>(in.data(), pulled.value()), unwrapped);
    ASSERT_TRUE(got.has_value());
    ASSERT_EQ(got.value(), frame.size());
    EXPECT_TRUE(std::equal(frame.begin(), frame.end(), unwrapped.begin()));

    // ── halt: no completion message, back to uninitialized ──
    std::array<uint8_t, 12U> halt{};
    ASSERT_EQ(iris::core::store_le32(halt, 0U, iris::rndis::k_msg_halt), error::ok);
    ASSERT_EQ(iris::core::store_le32(halt, 4U, 12U), error::ok);
    ASSERT_EQ(iris::core::store_le32(halt, 8U, 0x15U), error::ok);
    ASSERT_TRUE(host.send(halt));
    EXPECT_EQ(dev.state(), iris::rndis::rndis_state::uninitialized);
    EXPECT_FALSE(dev.has_response_available());
    EXPECT_FALSE(dev.response_pending());
    EXPECT_FALSE(net.up);
    EXPECT_EQ(dev.feed_bulk_out(std::span<const uint8_t>(pkt.data(), built.value())),
              error::invalid_state);
}

// ═════════════════════════════════════════════════════════════
// HID — USB-HID-001/002/003 (USB-HID-1.11 §4.2–§4.3, §6.2, §7.1–§7.2, App. B; USB-HUT-1.7)
// ═════════════════════════════════════════════════════════════

// HID 1.11 Appendix B.1/B.2, §4.2–§4.3: the boot keyboard/mouse report descriptors must
// parse cleanly; the keyboard keycode array's Logical Maximum is unsigned 255 (encoded as
// the 2-byte item 0x26 0xFF 0x00, never the 1-byte 0x25 0xFF which means -1).
TEST(ConformanceHid, USB_HID_003_BootKeyboardMouseDescriptorsUnsignedLogicalMax255)
{
    EXPECT_EQ(iris::hid::k_subclass_boot, 0x01U);
    EXPECT_EQ(iris::hid::k_protocol_keyboard, 0x01U);
    EXPECT_EQ(iris::hid::k_protocol_mouse, 0x02U);

    const auto kbd_desc = iris::hid::boot_keyboard_report_descriptor();
    iris::hid::parse_result kbd{};
    ASSERT_EQ(iris::hid::parse_report_descriptor(kbd_desc, kbd), error::ok);
    EXPECT_EQ(kbd.collection_depth, 0U);
    bool keycode_array_found = false;
    for (const iris::hid::report_field& f : kbd.fields)
    {
        if (f.tag == iris::hid::main_tag::input && f.report_count == 6U && f.report_size == 8U)
        {
            keycode_array_found = true;
            EXPECT_EQ(f.logical_minimum, 0);
            EXPECT_EQ(f.logical_maximum, 255);
            EXPECT_EQ(f.usage_page, iris::hid::usage::page::k_keyboard);
        }
    }
    EXPECT_TRUE(keycode_array_found);
    for (size_t i = 0U; i + 1U < kbd_desc.size(); ++i)
    {
        EXPECT_FALSE(kbd_desc[i] == 0x25U && kbd_desc[i + 1U] == 0xFFU) << "signed -1 at " << i;
    }

    iris::hid::parse_result mouse{};
    ASSERT_EQ(iris::hid::parse_report_descriptor(iris::hid::boot_mouse_report_descriptor(), mouse),
              error::ok);
    EXPECT_EQ(mouse.collection_depth, 0U);

    // Appendix B: keyboard report 8 bytes, mouse 3 bytes, neither above the 8-byte BIOS limit.
    EXPECT_EQ(iris::hid::boot_keyboard_report::k_size, 8U);
    EXPECT_EQ(iris::hid::boot_mouse_report::k_size, 3U);
    iris::hid::boot_keyboard_report rep{};
    rep.modifiers = iris::hid::k_mod_left_shift;
    rep.keycodes[0] = iris::hid::usage::keyboard::k_a;
    std::array<uint8_t, 8U> wire{};
    ASSERT_EQ(rep.encode(wire), error::ok);
    const std::array<uint8_t, 8U> expected{{0x02U, 0x00U, 0x04U, 0U, 0U, 0U, 0U, 0U}};
    EXPECT_EQ(wire, expected);
}

// HID 1.11 §7.1.1, §6.2.1: HID (0x21) and Report (0x22) descriptors are served via a
// standard GET_DESCRIPTOR addressed to the interface.
TEST(ConformanceHid, USB_HID_001_GetHidAndReportDescriptorsViaInterface)
{
    iris::hid::hid_device dev{0U, true};
    const auto report = iris::hid::boot_mouse_report_descriptor();
    ASSERT_EQ(dev.set_report_descriptor(report), error::ok);

    std::array<uint8_t, 9U> hid_desc{};
    const setup_packet get_hid{k_std_in_if, iris::hid::k_get_descriptor,
                               static_cast<uint16_t>(iris::hid::k_descriptor_type_hid << 8U), 0U,
                               9U};
    auto r = dev.handle_request(get_hid, hid_desc);
    ASSERT_TRUE(r.has_value());
    ASSERT_EQ(r.value(), 9U);
    const auto decoded = iris::hid::hid_descriptor::decode(hid_desc);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded.value().bcd_hid, 0x0111U);
    EXPECT_EQ(decoded.value().b_descriptor_type, iris::hid::k_descriptor_type_report);
    EXPECT_EQ(decoded.value().w_descriptor_length, report.size());

    std::array<uint8_t, 256U> rep{};
    const setup_packet get_rep{k_std_in_if, iris::hid::k_get_descriptor,
                               static_cast<uint16_t>(iris::hid::k_descriptor_type_report << 8U), 0U,
                               static_cast<uint16_t>(report.size())};
    r = dev.handle_request(get_rep, rep);
    ASSERT_TRUE(r.has_value());
    ASSERT_EQ(r.value(), report.size());
    EXPECT_TRUE(std::equal(report.begin(), report.end(), rep.begin()));
}

// HID 1.11 §6.2.2.7 (Push/Pop), §6.2.2.8 (Local items cleared after each Main item).
TEST(ConformanceHid, USB_HID_002_PushPopAndLocalItemScope)
{
    // Report Size 8, Push, Report Size 16, Usage 0x30, Input, Pop, Report Count 1, Input.
    constexpr std::array<uint8_t, 13U> desc{{
        0x75U,
        0x08U, // Report Size (8)
        0xA4U, // Push
        0x75U,
        0x10U, // Report Size (16)
        0x95U,
        0x01U, // Report Count (1)
        0x09U,
        0x30U, // Usage (X)
        0x80U, // Input
        0xB4U, // Pop
        0x80U, // Input
        0xC0U, // stray End Collection (only in the full-length negative case)
    }};
    iris::hid::parse_result out{};
    ASSERT_EQ(iris::hid::parse_report_descriptor(std::span<const uint8_t>(desc.data(), 12U), out),
              error::ok);
    ASSERT_EQ(out.fields.size(), 2U);
    EXPECT_EQ(out.fields[0].report_size, 16U);
    EXPECT_EQ(out.fields[0].usage_count, 1U);
    EXPECT_EQ(out.fields[1].report_size, 8U); // restored by Pop
    EXPECT_EQ(out.fields[1].usage_count, 0U); // local Usage did not leak past the Main item

    // A stray End Collection is unbalanced and malformed.
    iris::hid::parse_result bad{};
    EXPECT_EQ(iris::hid::parse_report_descriptor(desc, bad), error::malformed);
    // Pop without Push is malformed.
    constexpr std::array<uint8_t, 1U> pop_only{{0xB4U}};
    EXPECT_EQ(iris::hid::parse_report_descriptor(pop_only, bad), error::malformed);
}

// HID 1.11 §6.2.2.7: Report Count is an unsigned global (4-byte item allowed); Report ID 0 is
// reserved and must be rejected.
TEST(ConformanceHid, USB_HID_002_ThirtyTwoBitReportCountAndReportIdZero)
{
    constexpr std::array<uint8_t, 8U> desc{{
        0x75U,
        0x01U, // Report Size (1)
        0x97U,
        0x00U,
        0x00U,
        0x01U,
        0x00U, // Report Count (65536), 4-byte item
        0x80U, // Input
    }};
    iris::hid::parse_result out{};
    ASSERT_EQ(iris::hid::parse_report_descriptor(desc, out), error::ok);
    ASSERT_EQ(out.fields.size(), 1U);
    EXPECT_EQ(out.fields[0].report_count, 0x00010000U);
    EXPECT_EQ(out.globals.report_count, 0x00010000U);

    constexpr std::array<uint8_t, 2U> id_zero{{0x85U, 0x00U}};
    EXPECT_EQ(iris::hid::parse_report_descriptor(id_zero, out), error::malformed);
    constexpr std::array<uint8_t, 2U> id_one{{0x85U, 0x01U}};
    ASSERT_EQ(iris::hid::parse_report_descriptor(id_one, out), error::ok);
    EXPECT_EQ(out.globals.report_id, 1U);
}

// HID 1.11 §7.2.1–§7.2.2: GET_REPORT / SET_REPORT wValue = (type << 8) | Report ID; reports
// with different IDs are independent.
TEST(ConformanceHid, USB_HID_001_MultiReportIdGetSetReport)
{
    iris::hid::hid_device dev{0U};
    ASSERT_EQ(
        dev.set_report(iris::hid::k_report_type_input, 1U, std::array<uint8_t, 2U>{{0x01U, 0xAAU}}),
        error::ok);
    ASSERT_EQ(dev.set_report(iris::hid::k_report_type_input, 2U,
                             std::array<uint8_t, 3U>{{0x02U, 0xBBU, 0xCCU}}),
              error::ok);

    const auto get = [&dev](const uint8_t type, const uint8_t id, std::span<uint8_t> out)
    {
        const setup_packet s{k_class_in, iris::hid::k_request_get_report,
                             static_cast<uint16_t>((type << 8U) | id), 0U,
                             static_cast<uint16_t>(out.size())};
        return dev.handle_request(s, out);
    };
    std::array<uint8_t, 8U> buf{};
    auto r = get(iris::hid::k_report_type_input, 2U, buf);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 3U);
    EXPECT_EQ(buf[2], 0xCCU);
    r = get(iris::hid::k_report_type_input, 1U, buf);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 2U);
    EXPECT_EQ(buf[1], 0xAAU);

    std::array<uint8_t, 2U> out_rep{{0x03U, 0x05U}};
    const setup_packet set_out{k_class_out, iris::hid::k_request_set_report,
                               static_cast<uint16_t>((iris::hid::k_report_type_output << 8U) | 3U),
                               0U, 2U};
    ASSERT_TRUE(dev.handle_request(set_out, out_rep).has_value());
    const auto stored = dev.report(iris::hid::k_report_type_output, 3U);
    ASSERT_TRUE(stored.has_value());
    EXPECT_EQ(stored.value()[1], 0x05U);
    EXPECT_EQ(get(iris::hid::k_report_type_input, 9U, buf).err(), error::not_found);
}

// HID 1.11 §7.2.4: SET_IDLE with Report ID 0 applies the duration to all reports.
TEST(ConformanceHid, USB_HID_001_SetIdleReportIdZeroResetsAll)
{
    iris::hid::hid_device dev{0U};
    const setup_packet per_id{k_class_out, iris::hid::k_request_set_idle,
                              static_cast<uint16_t>((50U << 8U) | 5U), 0U, 0U};
    ASSERT_TRUE(dev.handle_request(per_id, {}).has_value());
    EXPECT_EQ(dev.idle_rate(5U), 50U);
    EXPECT_EQ(dev.idle_rate(6U), 0U);

    const setup_packet all{k_class_out, iris::hid::k_request_set_idle,
                           static_cast<uint16_t>(100U << 8U), 0U, 0U};
    ASSERT_TRUE(dev.handle_request(all, {}).has_value());
    for (const uint8_t id : {uint8_t{0U}, uint8_t{5U}, uint8_t{6U}, uint8_t{255U}})
    {
        EXPECT_EQ(dev.idle_rate(id), 100U) << int{id};
    }
    std::array<uint8_t, 1U> idle{};
    const setup_packet get_idle{k_class_in, iris::hid::k_request_get_idle, 5U, 0U, 1U};
    ASSERT_TRUE(dev.handle_request(get_idle, idle).has_value());
    EXPECT_EQ(idle[0], 100U);
}

// USB-HUT-1.7 Tables 3.1, 4.1, 10.1, 11.1, 15.1 constants used by boot descriptors.
TEST(ConformanceHid, USB_HID_002_Hut17Constants)
{
    namespace u = iris::hid::usage;
    EXPECT_EQ(u::page::k_generic_desktop, 0x01U);
    EXPECT_EQ(u::page::k_keyboard, 0x07U);
    EXPECT_EQ(u::page::k_led, 0x08U);
    EXPECT_EQ(u::page::k_button, 0x09U);
    EXPECT_EQ(u::page::k_consumer, 0x0CU);
    EXPECT_EQ(u::generic_desktop::k_mouse, 0x02U);
    EXPECT_EQ(u::generic_desktop::k_keyboard, 0x06U);
    EXPECT_EQ(u::generic_desktop::k_x, 0x30U);
    EXPECT_EQ(u::generic_desktop::k_y, 0x31U);
    EXPECT_EQ(u::keyboard::k_a, 0x04U);
    EXPECT_EQ(u::keyboard::k_return, 0x28U);
    EXPECT_EQ(u::keyboard::k_left_control, 0xE0U);
    EXPECT_EQ(u::keyboard::k_right_gui, 0xE7U);
    EXPECT_EQ(u::led::k_num_lock, 0x01U);
    EXPECT_EQ(u::led::k_kana, 0x05U);
    EXPECT_EQ(u::consumer::k_play_pause, 0xCDU);
    EXPECT_EQ(u::consumer::k_mute, 0xE2U);
    EXPECT_EQ(u::extended(u::page::k_keyboard, u::keyboard::k_a), 0x00070004U);
}

// ═════════════════════════════════════════════════════════════
// DFU — USB-DFU-001/002 (USB-DFU-1.1 §3, §4.1–§4.2, §5–§6, Appendix A)
// ═════════════════════════════════════════════════════════════

namespace
{

class ram_store final : public iris::dfu::firmware_store
{
public:
    [[nodiscard]] error write_block(uint16_t, std::span<const uint8_t> data) noexcept override
    {
        if (m_len + data.size() > m_buf.size())
        {
            return error::no_buffer;
        }
        std::copy(data.begin(), data.end(), m_buf.begin() + static_cast<long>(m_len));
        m_len += data.size();
        return error::ok;
    }

    [[nodiscard]] iris::core::result<size_t> read_block(uint16_t block,
                                                        std::span<uint8_t> out) noexcept override
    {
        const size_t off = static_cast<size_t>(block) * 64U;
        if (off >= m_len)
        {
            return size_t{0U};
        }
        const size_t n = std::min(out.size(), m_len - off);
        std::copy_n(m_buf.begin() + static_cast<long>(off), n, out.begin());
        return n;
    }

    [[nodiscard]] size_t image_size() const noexcept override
    {
        return m_len;
    }

    [[nodiscard]] error manifest() noexcept override
    {
        ++manifest_calls;
        return error::ok;
    }

    [[nodiscard]] error verify() noexcept override
    {
        ++verify_calls;
        return error::ok;
    }

    [[nodiscard]] std::span<const uint8_t> image() const noexcept
    {
        return std::span<const uint8_t>(m_buf.data(), m_len);
    }

    int manifest_calls{0};
    int verify_calls{0};

private:
    std::array<uint8_t, 512U> m_buf{};
    size_t m_len{0U};
};

iris::dfu::functional_descriptor dfu_desc(const uint8_t attrs)
{
    iris::dfu::functional_descriptor d{};
    d.bm_attributes = attrs;
    d.w_detach_timeout = 1000U;
    d.w_transfer_size = 64U;
    d.bcd_dfu_version = iris::dfu::k_bcd_dfu_version;
    return d;
}

setup_packet dfu_dnload(const uint16_t block, const uint16_t len)
{
    return setup_packet{k_class_out, iris::dfu::k_request_dnload, block, 0U, len};
}

iris::dfu::status_response dfu_get_status(iris::dfu::dfu_device& dfu)
{
    std::array<uint8_t, iris::dfu::status_response::k_size> buf{};
    const setup_packet s{k_class_in, iris::dfu::k_request_get_status, 0U, 0U, 6U};
    const auto r = dfu.handle_request(s, buf);
    EXPECT_TRUE(r.has_value());
    EXPECT_EQ(r.value_or(0U), 6U);
    const auto decoded = iris::dfu::status_response::decode(buf);
    EXPECT_TRUE(decoded.has_value());
    return decoded.value_or(iris::dfu::status_response{});
}

constexpr uint8_t state_byte(const iris::dfu::dfu_state s) noexcept
{
    return static_cast<uint8_t>(s);
}

} // namespace

// DFU 1.1 §4.1.3 Table 4.2, §4.1.1, §4.2.1: 9-byte DFU Functional Descriptor (0x21) and the
// Runtime (protocol 1) / DFU-mode (protocol 2) interface triplets.
TEST(ConformanceDfu, USB_DFU_001_FunctionalDescriptorAndInterfaceTriplets)
{
    EXPECT_EQ(iris::dfu::k_interface_class, 0xFEU);
    EXPECT_EQ(iris::dfu::k_interface_subclass, 0x01U);
    EXPECT_EQ(iris::dfu::k_protocol_runtime, 0x01U);
    EXPECT_EQ(iris::dfu::k_protocol_dfu_mode, 0x02U);

    const auto d = dfu_desc(static_cast<uint8_t>(iris::dfu::k_attr_can_dnload |
                                                 iris::dfu::k_attr_manifestation_tolerant |
                                                 iris::dfu::k_attr_will_detach));
    std::array<uint8_t, iris::dfu::functional_descriptor::k_size> wire{};
    ASSERT_EQ(d.encode(wire), error::ok);
    const std::array<uint8_t, 9U> expected{
        {0x09U, 0x21U, 0x0DU, 0xE8U, 0x03U, 0x40U, 0x00U, 0x10U, 0x01U}};
    EXPECT_EQ(wire, expected);
    const auto back = iris::dfu::functional_descriptor::decode(wire);
    ASSERT_TRUE(back.has_value());
    EXPECT_EQ(back.value().w_detach_timeout, 1000U);
    EXPECT_EQ(back.value().bcd_dfu_version, 0x0110U);

    wire[2] = static_cast<uint8_t>(wire[2] | 0x80U); // reserved bmAttributes bit
    EXPECT_FALSE(iris::dfu::functional_descriptor::decode(wire).has_value());
}

// DFU 1.1 §5, §6.1, §7, Appendix A: the complete happy-path lifecycle.
// appIDLE → DFU_DETACH (bitWillDetach) → appDETACH → USB reset → dfuIDLE → DNLOAD →
// dfuDNLOAD-SYNC → dfuDNBUSY → dfuDNLOAD-SYNC → dfuDNLOAD-IDLE → zero-length DNLOAD →
// dfuMANIFEST-SYNC → dfuMANIFEST (verify) → dfuMANIFEST-SYNC → dfuIDLE → USB reset → appIDLE.
TEST(ConformanceDfu, USB_DFU_002_FullLifecycleDetachDownloadManifestReturn)
{
    using iris::dfu::dfu_state;
    ram_store store{};
    iris::dfu::dfu_device dfu{
        0U,
        dfu_desc(static_cast<uint8_t>(iris::dfu::k_attr_can_dnload | iris::dfu::k_attr_can_upload |
                                      iris::dfu::k_attr_manifestation_tolerant |
                                      iris::dfu::k_attr_will_detach)),
        false, &store};
    uint32_t now = 1000U;
    dfu.tick(now);
    EXPECT_EQ(dfu.state(), dfu_state::app_idle);

    // ── detach ──
    ASSERT_TRUE(dfu.handle_request(
        setup_packet{k_class_out, iris::dfu::k_request_detach, 500U, 0U, 0U}, {}));
    EXPECT_EQ(dfu.state(), dfu_state::app_detach);
    EXPECT_TRUE(dfu.will_self_detach());
    EXPECT_TRUE(dfu.wants_usb_reset_to_dfu());
    // bitWillDetach: the device performs the detach itself; no detach timer expiry.
    now += 5000U;
    dfu.tick(now);
    EXPECT_EQ(dfu.state(), dfu_state::app_detach);
    dfu.on_usb_reset();
    EXPECT_EQ(dfu.state(), dfu_state::dfu_idle);
    EXPECT_EQ(dfu_get_status(dfu).b_state, state_byte(dfu_state::dfu_idle));

    // ── block 0 with a busy programming phase ──
    std::array<uint8_t, 64U> block0{};
    fill_frame(block0, 0x00U);
    ASSERT_TRUE(dfu.handle_request(dfu_dnload(0U, 64U), block0));
    EXPECT_EQ(dfu.state(), dfu_state::dfu_dnload_sync);
    ASSERT_EQ(dfu.begin_block_busy(20U), error::ok);
    iris::dfu::status_response st = dfu_get_status(dfu);
    EXPECT_EQ(st.b_state, state_byte(dfu_state::dfu_dnbusy));
    EXPECT_EQ(st.bw_poll_timeout, 20U);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_dnbusy);
    dfu.complete_block();
    now += 20U;
    dfu.tick(now);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_dnload_sync);
    EXPECT_EQ(dfu_get_status(dfu).b_state, state_byte(dfu_state::dfu_dnload_idle));
    EXPECT_EQ(dfu.state(), dfu_state::dfu_dnload_idle);
    EXPECT_FALSE(dfu.firmware_valid());

    // ── block 1 ──
    std::array<uint8_t, 32U> block1{};
    fill_frame(block1, 0x40U);
    ASSERT_TRUE(dfu.handle_request(dfu_dnload(1U, 32U), block1));
    EXPECT_EQ(dfu_get_status(dfu).b_state, state_byte(dfu_state::dfu_dnload_idle));

    // ── zero-length DNLOAD ends the download ──
    ASSERT_TRUE(dfu.handle_request(dfu_dnload(2U, 0U), {}));
    EXPECT_EQ(dfu.state(), dfu_state::dfu_manifest_sync);
    st = dfu_get_status(dfu);
    EXPECT_EQ(st.b_state, state_byte(dfu_state::dfu_manifest));
    EXPECT_EQ(store.manifest_calls, 1);
    EXPECT_EQ(store.verify_calls, 1);
    EXPECT_TRUE(dfu.firmware_valid());
    now += st.bw_poll_timeout;
    dfu.tick(now);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_manifest_sync);
    EXPECT_EQ(dfu_get_status(dfu).b_state, state_byte(dfu_state::dfu_idle));
    EXPECT_EQ(dfu.state(), dfu_state::dfu_idle);
    EXPECT_EQ(dfu.status(), iris::dfu::dfu_status::ok);

    ASSERT_EQ(store.image().size(), 96U);
    EXPECT_TRUE(std::equal(block0.begin(), block0.end(), store.image().begin()));
    EXPECT_TRUE(std::equal(block1.begin(), block1.end(), store.image().begin() + 64));

    // ── return to the application ──
    dfu.on_usb_reset();
    EXPECT_EQ(dfu.state(), dfu_state::app_idle);
}

// DFU 1.1 §6.1.4, Appendix A.2: aborting or resetting mid-download leaves an incomplete image.
// The device must not run it: the next USB reset lands in dfuERROR with errFIRMWARE, which
// only DFU_CLRSTATUS clears (back to dfuIDLE).
TEST(ConformanceDfu, USB_DFU_002_MidDownloadAbortOrResetEntersErrFirmware)
{
    using iris::dfu::dfu_state;
    for (const bool use_abort : {true, false})
    {
        ram_store store{};
        iris::dfu::dfu_device dfu{
            0U,
            dfu_desc(static_cast<uint8_t>(iris::dfu::k_attr_can_dnload |
                                          iris::dfu::k_attr_manifestation_tolerant)),
            true, &store};
        ASSERT_EQ(dfu.state(), dfu_state::dfu_idle);
        std::array<uint8_t, 16U> block{};
        ASSERT_TRUE(dfu.handle_request(dfu_dnload(0U, 16U), block));
        ASSERT_EQ(dfu_get_status(dfu).b_state, state_byte(dfu_state::dfu_dnload_idle));
        EXPECT_FALSE(dfu.firmware_valid());

        if (use_abort)
        {
            ASSERT_TRUE(dfu.handle_request(
                setup_packet{k_class_out, iris::dfu::k_request_abort, 0U, 0U, 0U}, {}));
            EXPECT_EQ(dfu.state(), dfu_state::dfu_idle);
        }
        dfu.on_usb_reset();
        EXPECT_EQ(dfu.state(), dfu_state::dfu_error) << (use_abort ? "abort" : "reset");
        EXPECT_EQ(dfu.status(), iris::dfu::dfu_status::err_firmware);
        const iris::dfu::status_response st = dfu_get_status(dfu);
        EXPECT_EQ(st.b_status, static_cast<uint8_t>(iris::dfu::dfu_status::err_firmware));
        EXPECT_EQ(st.b_state, state_byte(dfu_state::dfu_error));

        ASSERT_TRUE(dfu.handle_request(
            setup_packet{k_class_out, iris::dfu::k_request_clr_status, 0U, 0U, 0U}, {}));
        EXPECT_EQ(dfu.state(), dfu_state::dfu_idle);
        EXPECT_EQ(dfu.status(), iris::dfu::dfu_status::ok);
        EXPECT_EQ(store.manifest_calls, 0);
    }
}
