// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_cdc_descriptors.cpp
/// @brief CDC functional descriptor codecs (USB-CDC-001).

#include "iris/class/cdc/descriptors.hpp"
#include "iris/core/error.hpp"

#include <gtest/gtest.h>

#include <array>

using iris::cdc::acm_functional_descriptor;
using iris::cdc::call_management_functional_descriptor;
using iris::cdc::ethernet_networking_functional_descriptor;
using iris::cdc::header_functional_descriptor;
using iris::cdc::k_cs_interface;
using iris::cdc::ncm_functional_descriptor;
using iris::cdc::union_functional_descriptor;
using iris::core::error;

TEST(cdc_descriptors, header_call_acm_union_ethernet_ncm)
{
    header_functional_descriptor hdr{};
    hdr.bcd_cdc = 0x0120U;
    std::array<uint8_t, 5U> hbytes{};
    ASSERT_EQ(hdr.encode(hbytes), error::ok);
    EXPECT_EQ(hbytes[0], 5U);
    EXPECT_EQ(hbytes[1], k_cs_interface);
    EXPECT_EQ(hbytes[2], 0x00U);
    EXPECT_EQ(hbytes[3], 0x20U);
    EXPECT_EQ(hbytes[4], 0x01U);
    const auto hdr_out = header_functional_descriptor::decode(hbytes);
    ASSERT_TRUE(hdr_out.has_value());
    EXPECT_EQ(hdr_out.value().bcd_cdc, 0x0120U);

    call_management_functional_descriptor call{};
    call.bm_capabilities = 0x03U;
    call.b_data_interface = 1U;
    std::array<uint8_t, 5U> cbytes{};
    ASSERT_EQ(call.encode(cbytes), error::ok);
    EXPECT_EQ(cbytes[2], 0x01U);
    const auto call_out = call_management_functional_descriptor::decode(cbytes);
    ASSERT_TRUE(call_out.has_value());
    EXPECT_EQ(call_out.value().b_data_interface, 1U);

    acm_functional_descriptor acm{};
    acm.bm_capabilities = 0x06U;
    std::array<uint8_t, 4U> abytes{};
    ASSERT_EQ(acm.encode(abytes), error::ok);
    EXPECT_EQ(abytes[2], 0x02U);
    EXPECT_EQ(abytes[3], 0x06U);

    union_functional_descriptor un{};
    un.b_control_interface = 0U;
    un.b_subordinate_interface0 = 1U;
    std::array<uint8_t, 5U> ubytes{};
    ASSERT_EQ(un.encode(ubytes), error::ok);
    EXPECT_EQ(ubytes[2], 0x06U);

    ethernet_networking_functional_descriptor eth{};
    eth.i_mac_address = 4U;
    eth.w_max_segment_size = 1514U;
    std::array<uint8_t, 13U> ebytes{};
    ASSERT_EQ(eth.encode(ebytes), error::ok);
    EXPECT_EQ(ebytes[1], k_cs_interface);
    EXPECT_EQ(ebytes[2], 0x0FU);
    const auto eth_out = ethernet_networking_functional_descriptor::decode(ebytes);
    ASSERT_TRUE(eth_out.has_value());
    EXPECT_EQ(eth_out.value().w_max_segment_size, 1514U);

    ncm_functional_descriptor ncm{};
    ncm.bcd_ncm_version = 0x0100U;
    ncm.bm_network_capabilities = 0x1FU;
    std::array<uint8_t, 6U> nbytes{};
    ASSERT_EQ(ncm.encode(nbytes), error::ok);
    EXPECT_EQ(nbytes[2], 0x1AU);
    EXPECT_EQ(nbytes[3], 0x00U);
    EXPECT_EQ(nbytes[4], 0x01U);
    const auto ncm_out = ncm_functional_descriptor::decode(nbytes);
    ASSERT_TRUE(ncm_out.has_value());
    EXPECT_EQ(ncm_out.value().bm_network_capabilities, 0x1FU);
}

TEST(cdc_descriptors, reject_wrong_type)
{
    std::array<uint8_t, 5U> bad{{5U, 0x23U, 0x00U, 0x20U, 0x01U}};
    EXPECT_EQ(header_functional_descriptor::decode(bad).err(), error::malformed);
}
