// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_cdc_descriptors.cpp
/// @brief CDC functional descriptor codecs (USB-CDC-001).

#include "iris/class/cdc/descriptors.hpp"
#include "iris/class/cdc/wire.hpp"
#include "iris/core/error.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <span>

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
    const auto acm_out = acm_functional_descriptor::decode(abytes);
    ASSERT_TRUE(acm_out.has_value());
    EXPECT_EQ(acm_out.value().bm_capabilities, 0x06U);

    ethernet_networking_functional_descriptor eth{};
    eth.i_mac_address = 4U;
    eth.bm_ethernet_statistics = 0x01020304U;
    eth.w_max_segment_size = 1514U;
    eth.w_number_mc_filters = 0x8010U;
    eth.b_number_power_filters = 2U;
    std::array<uint8_t, 13U> ebytes{};
    ASSERT_EQ(eth.encode(ebytes), error::ok);
    EXPECT_EQ(ebytes[1], k_cs_interface);
    EXPECT_EQ(ebytes[2], 0x0FU);
    EXPECT_EQ(ebytes[4], 0x04U);
    EXPECT_EQ(ebytes[8], 0xEAU);
    EXPECT_EQ(ebytes[9], 0x05U);
    EXPECT_EQ(ebytes[12], 2U);
    const auto eth_out = ethernet_networking_functional_descriptor::decode(ebytes);
    ASSERT_TRUE(eth_out.has_value());
    EXPECT_EQ(eth_out.value().w_max_segment_size, 1514U);
    EXPECT_EQ(eth_out.value().bm_ethernet_statistics, 0x01020304U);
    EXPECT_EQ(eth_out.value().w_number_mc_filters, 0x8010U);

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

TEST(cdc_descriptors, encoders_reject_short_buffers)
{
    std::array<uint8_t, 12U> small{};
    EXPECT_EQ(ethernet_networking_functional_descriptor{}.encode(small), error::invalid_length);
    std::array<uint8_t, 5U> five{};
    EXPECT_EQ(ncm_functional_descriptor{}.encode(five), error::invalid_length);
    std::array<uint8_t, 4U> four{};
    EXPECT_EQ(header_functional_descriptor{}.encode(four), error::invalid_length);
}

TEST(cdc_descriptors, reject_wrong_type)
{
    std::array<uint8_t, 5U> bad{{5U, 0x23U, 0x00U, 0x20U, 0x01U}};
    EXPECT_EQ(header_functional_descriptor::decode(bad).err(), error::malformed);
    std::array<uint8_t, 5U> bad_len{{6U, 0x24U, 0x00U, 0x20U, 0x01U}};
    EXPECT_EQ(header_functional_descriptor::decode(bad_len).err(), error::malformed);
    std::array<uint8_t, 3U> truncated{{5U, 0x24U, 0x00U}};
    EXPECT_EQ(header_functional_descriptor::decode(truncated).err(), error::invalid_length);
}

TEST(cdc_descriptors, union_single_subordinate)
{
    union_functional_descriptor un{};
    un.b_control_interface = 0U;
    un.b_subordinate_interface[0] = 1U;
    std::array<uint8_t, 5U> bytes{};
    ASSERT_EQ(un.encode(bytes), error::ok);
    EXPECT_EQ(bytes[0], 5U);
    EXPECT_EQ(bytes[2], 0x06U);
    EXPECT_EQ(bytes[4], 1U);
    const auto out = union_functional_descriptor::decode(bytes);
    ASSERT_TRUE(out.has_value());
    EXPECT_EQ(out.value().subordinate_count, 1U);
    EXPECT_EQ(out.value().b_subordinate_interface[0], 1U);
}

TEST(cdc_descriptors, union_variable_length_round_trip)
{
    // CDC120 Table 16: bFunctionLength = 4 + N.
    union_functional_descriptor un{};
    un.b_control_interface = 2U;
    un.subordinate_count = 3U;
    un.b_subordinate_interface[0] = 3U;
    un.b_subordinate_interface[1] = 4U;
    un.b_subordinate_interface[2] = 5U;
    EXPECT_EQ(un.wire_length(), 7U);
    std::array<uint8_t, 7U> bytes{};
    ASSERT_EQ(un.encode(bytes), error::ok);
    const std::array<uint8_t, 7U> expected{{7U, 0x24U, 0x06U, 2U, 3U, 4U, 5U}};
    EXPECT_EQ(bytes, expected);
    const auto out = union_functional_descriptor::decode(bytes);
    ASSERT_TRUE(out.has_value());
    EXPECT_EQ(out.value().b_control_interface, 2U);
    EXPECT_EQ(out.value().subordinate_count, 3U);
    EXPECT_EQ(out.value().b_subordinate_interface[2], 5U);
}

TEST(cdc_descriptors, union_maximum_subordinates)
{
    std::array<uint8_t, union_functional_descriptor::k_max_size> bytes{};
    bytes[0] = static_cast<uint8_t>(union_functional_descriptor::k_max_size);
    bytes[1] = 0x24U;
    bytes[2] = 0x06U;
    for (size_t i = 4U; i < bytes.size(); ++i)
    {
        bytes[i] = static_cast<uint8_t>(i);
    }
    const auto out = union_functional_descriptor::decode(bytes);
    ASSERT_TRUE(out.has_value());
    EXPECT_EQ(out.value().subordinate_count, union_functional_descriptor::k_max_subordinates);
}

TEST(cdc_descriptors, union_rejects_bad_lengths)
{
    std::array<uint8_t, 5U> zero_subordinates{{4U, 0x24U, 0x06U, 0U, 0U}};
    EXPECT_EQ(union_functional_descriptor::decode(zero_subordinates).err(), error::malformed);

    std::array<uint8_t, 6U> truncated{{7U, 0x24U, 0x06U, 0U, 1U, 2U}};
    EXPECT_EQ(union_functional_descriptor::decode(truncated).err(), error::invalid_length);

    std::array<uint8_t, 13U> too_many{};
    too_many[0] = 13U;
    too_many[1] = 0x24U;
    too_many[2] = 0x06U;
    EXPECT_EQ(union_functional_descriptor::decode(too_many).err(), error::overflow);

    union_functional_descriptor none{};
    none.subordinate_count = 0U;
    std::array<uint8_t, 16U> buf{};
    EXPECT_EQ(none.encode(buf), error::invalid_argument);
    none.subordinate_count = 9U;
    EXPECT_EQ(none.encode(buf), error::invalid_argument);

    union_functional_descriptor two{};
    two.subordinate_count = 2U;
    std::array<uint8_t, 5U> small{};
    EXPECT_EQ(two.encode(small), error::invalid_length);
}

TEST(cdc_wire, crc32_known_vector)
{
    // IEEE 802.3 CRC-32 check value for "123456789".
    const std::array<uint8_t, 9U> msg{{'1', '2', '3', '4', '5', '6', '7', '8', '9'}};
    EXPECT_EQ(iris::cdc::crc32_ieee(msg), 0xCBF43926U);
}

TEST(cdc_wire, writer_and_reader_latch_first_error)
{
    std::array<uint8_t, 4U> buf{};
    iris::cdc::wire_writer w{buf};
    w.le16(0U, 0x1234U);
    w.le32(2U, 0xAABBCCDDU); // out of bounds
    w.u8(0U, 0xFFU);         // skipped after the error
    EXPECT_EQ(w.status(), error::invalid_length);
    EXPECT_EQ(buf[0], 0x34U);

    iris::cdc::wire_reader r{buf};
    EXPECT_EQ(r.le16(0U), 0x1234U);
    EXPECT_EQ(r.le32(1U), 0U);
    EXPECT_EQ(r.u8(0U), 0U);
    EXPECT_EQ(r.status(), error::invalid_length);
}
