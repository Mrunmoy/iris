// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_cdc_ncm.cpp
/// @brief NCM NTB16 and GetNtbParameters (USB-NCM-001).

#include "iris/bridge/network_interface.hpp"
#include "iris/class/cdc/ncm.hpp"
#include "iris/core/error.hpp"
#include "iris/usb/types.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

using iris::bridge::network_interface;
using iris::cdc::build_ntb16;
using iris::cdc::k_ndp16_signature_ncm0;
using iris::cdc::k_nth16_signature;
using iris::cdc::k_request_get_ntb_parameters;
using iris::cdc::ncm_device;
using iris::cdc::ntb_parameters;
using iris::cdc::nth16;
using iris::cdc::parse_ntb16_first_datagram;
using iris::core::error;
using iris::usb::setup_packet;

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
    std::array<uint8_t, 6U> mac{};
};

} // namespace

TEST(cdc_ncm, ntb16_build_parse_and_signatures)
{
    std::array<uint8_t, 64U> frame{};
    for (size_t i = 0U; i < 14U; ++i)
    {
        frame[i] = static_cast<uint8_t>(i);
    }
    const auto frame_span = std::span<const uint8_t>(frame.data(), 14U);
    std::array<uint8_t, 128U> ntb{};
    const auto built = build_ntb16(ntb, 7U, frame_span);
    ASSERT_TRUE(built.has_value());

    EXPECT_EQ(ntb[0], 0x4EU);
    EXPECT_EQ(ntb[1], 0x43U);
    EXPECT_EQ(ntb[2], 0x4DU);
    EXPECT_EQ(ntb[3], 0x48U); // "NCMH"

    const auto hdr = nth16::decode(ntb);
    ASSERT_TRUE(hdr.has_value());
    EXPECT_EQ(hdr.value().dw_signature, k_nth16_signature);
    EXPECT_EQ(hdr.value().w_sequence, 7U);

    // NDP signature at w_ndp_index
    const size_t ndp = hdr.value().w_ndp_index;
    EXPECT_EQ(ntb[ndp + 0U], 0x4EU);
    EXPECT_EQ(ntb[ndp + 1U], 0x43U);
    EXPECT_EQ(ntb[ndp + 2U], 0x4DU);
    EXPECT_EQ(ntb[ndp + 3U], 0x30U); // "NCM0"
    EXPECT_EQ(k_ndp16_signature_ncm0, 0x304D434EU);

    std::array<uint8_t, 64U> out{};
    const auto parsed =
        parse_ntb16_first_datagram(std::span<const uint8_t>(ntb.data(), built.value()), out);
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(parsed.value(), 14U);
    EXPECT_EQ(out[3], 3U);
}

TEST(cdc_ncm, get_ntb_parameters)
{
    stub_net net{};
    ncm_device ncm{net, 0U};
    std::array<uint8_t, 28U> buf{};
    setup_packet req{0xA1U, k_request_get_ntb_parameters, 0U, 0U, 28U};
    const auto r = ncm.handle_request(req, buf);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 28U);
    EXPECT_EQ(buf[0], 0x1CU);
    EXPECT_EQ(buf[1], 0x00U);
    EXPECT_EQ(buf[2], 0x01U); // 16-bit NTB supported
    const auto params = ntb_parameters::decode(buf);
    ASSERT_TRUE(params.has_value());
    EXPECT_EQ(params.value().w_length, 0x1CU);
    EXPECT_EQ(params.value().bm_ntb_formats_supported & 0x0001U, 0x0001U);
}
