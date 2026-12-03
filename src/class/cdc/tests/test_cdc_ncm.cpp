// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_cdc_ncm.cpp
/// @brief NCM NTB16/NTB32 codecs, streaming parser, requests and data plane (USB-NCM-001).

#include "cdc_test_net.hpp"
#include "iris/class/cdc/ecm.hpp"
#include "iris/class/cdc/ncm.hpp"
#include "iris/class/cdc/wire.hpp"
#include "iris/core/error.hpp"
#include "iris/usb/types.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

using iris::cdc::build_ntb16;
using iris::cdc::build_ntb32;
using iris::cdc::connection_speed_change_notification;
using iris::cdc::for_each_ntb16_datagram;
using iris::cdc::for_each_ntb32_datagram;
using iris::cdc::k_max_ntb_build_datagrams;
using iris::cdc::k_ncm_cap_crc_mode;
using iris::cdc::k_ncm_cap_ntb_input_8;
using iris::cdc::k_ndp16_signature_ncm0;
using iris::cdc::k_ndp16_signature_ncm1;
using iris::cdc::k_ndp32_signature_ncm0;
using iris::cdc::k_ntb_formats_32;
using iris::cdc::k_nth16_signature;
using iris::cdc::k_nth32_signature;
using iris::cdc::k_request_get_crc_mode;
using iris::cdc::k_request_get_ntb_format;
using iris::cdc::k_request_get_ntb_input_size;
using iris::cdc::k_request_get_ntb_parameters;
using iris::cdc::k_request_set_crc_mode;
using iris::cdc::k_request_set_ntb_format;
using iris::cdc::k_request_set_ntb_input_size;
using iris::cdc::ncm_config;
using iris::cdc::ncm_device;
using iris::cdc::ndp16;
using iris::cdc::ndp32;
using iris::cdc::ndp_entry_is_null;
using iris::cdc::network_connection_notification;
using iris::cdc::ntb_format;
using iris::cdc::ntb_parameters;
using iris::cdc::ntb_parse_options;
using iris::cdc::nth16;
using iris::cdc::nth32;
using iris::cdc::parse_ntb16_first_datagram;
using iris::cdc::wire_writer;
using iris::cdc::test::fill_frame;
using iris::cdc::test::recording_net;
using iris::core::error;
using iris::usb::setup_packet;

namespace
{

using frame_list = std::span<const std::span<const uint8_t>>;

/// Collects datagram lengths and first bytes delivered by the parser.
struct collector
{
    std::array<size_t, 32U> lengths{};
    std::array<uint8_t, 32U> first{};
    size_t count{0U};
    error fail_at_call{error::ok};
    size_t fail_index{0U};

    error operator()(const std::span<const uint8_t> datagram) noexcept
    {
        if (fail_at_call != error::ok && count == fail_index)
        {
            return fail_at_call;
        }
        if (count < lengths.size())
        {
            lengths[count] = datagram.size();
            first[count] = datagram.empty() ? 0U : datagram[0];
        }
        ++count;
        return error::ok;
    }
};

/// Hand-assembled NTB16 helper for malformed/edge-case layouts.
struct ntb16_writer
{
    std::array<uint8_t, 512U> bytes{};

    void nth(const uint16_t block_length, const uint16_t ndp_index)
    {
        nth16 h{};
        h.w_block_length = block_length;
        h.w_ndp_index = ndp_index;
        ASSERT_EQ(h.encode(bytes), error::ok);
    }

    void ndp(const size_t offset, const uint32_t signature, const uint16_t length,
             const uint16_t next)
    {
        wire_writer w{bytes};
        w.le32(offset, signature);
        w.le16(offset + 4U, length);
        w.le16(offset + 6U, next);
        ASSERT_EQ(w.status(), error::ok);
    }

    void entry(const size_t ndp_offset, const size_t i, const uint16_t index, const uint16_t length)
    {
        wire_writer w{bytes};
        w.le16(ndp_offset + 8U + i * 4U, index);
        w.le16(ndp_offset + 8U + i * 4U + 2U, length);
        ASSERT_EQ(w.status(), error::ok);
    }

    void datagram(const size_t offset, const size_t length, const uint8_t seed)
    {
        fill_frame(std::span<uint8_t>(bytes).subspan(offset, length), seed);
    }

    [[nodiscard]] std::span<const uint8_t> view(const size_t length) const
    {
        return std::span<const uint8_t>(bytes.data(), length);
    }
};

/// Standard two-datagram NTB16 with one NDP at offset 96 (block length 128).
ntb16_writer two_datagram_ntb()
{
    ntb16_writer w{};
    w.nth(128U, 96U);
    w.datagram(12U, 20U, 0x10U);
    w.datagram(40U, 30U, 0x20U);
    w.ndp(96U, k_ndp16_signature_ncm0, 20U, 0U);
    w.entry(96U, 0U, 12U, 20U);
    w.entry(96U, 1U, 40U, 30U);
    w.entry(96U, 2U, 0U, 0U);
    return w;
}

std::array<std::array<uint8_t, 60U>, k_max_ntb_build_datagrams> make_frames()
{
    std::array<std::array<uint8_t, 60U>, k_max_ntb_build_datagrams> frames{};
    for (size_t i = 0U; i < frames.size(); ++i)
    {
        fill_frame(frames[i], static_cast<uint8_t>(i * 16U));
    }
    return frames;
}

setup_packet in_req(const uint8_t request, const uint16_t w_length, const uint16_t value = 0U,
                    const uint16_t iface = 0U)
{
    return setup_packet{0xA1U, request, value, iface, w_length};
}

setup_packet out_req(const uint8_t request, const uint16_t value, const uint16_t w_length = 0U,
                     const uint16_t iface = 0U)
{
    return setup_packet{0x21U, request, value, iface, w_length};
}

} // namespace

// ── codecs ───────────────────────────────────────────────────

TEST(cdc_ncm, ntb16_build_parse_and_signatures)
{
    std::array<uint8_t, 64U> frame{};
    fill_frame(std::span<uint8_t>(frame).first(14U), 0U);
    const auto frame_span = std::span<const uint8_t>(frame.data(), 14U);
    std::array<uint8_t, 128U> ntb{};
    const auto built = build_ntb16(ntb, 7U, frame_span);
    ASSERT_TRUE(built.has_value());

    EXPECT_EQ(ntb[0], 0x4EU);
    EXPECT_EQ(ntb[3], 0x48U); // "NCMH"
    const auto hdr = nth16::decode(ntb);
    ASSERT_TRUE(hdr.has_value());
    EXPECT_EQ(hdr.value().dw_signature, k_nth16_signature);
    EXPECT_EQ(hdr.value().w_sequence, 7U);
    EXPECT_EQ(hdr.value().w_block_length, built.value());

    const size_t ndp = hdr.value().w_ndp_index;
    EXPECT_EQ(ndp % 4U, 0U);
    EXPECT_EQ(ntb[ndp + 3U], 0x30U); // "NCM0"

    std::array<uint8_t, 64U> out{};
    const auto parsed =
        parse_ntb16_first_datagram(std::span<const uint8_t>(ntb.data(), built.value()), out);
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(parsed.value(), 14U);
    EXPECT_EQ(out[3], 3U);
}

TEST(cdc_ncm, nth16_decode_rejections)
{
    std::array<uint8_t, 12U> b{};
    nth16 h{};
    h.w_ndp_index = 12U;
    ASSERT_EQ(h.encode(b), error::ok);
    EXPECT_TRUE(nth16::decode(b).has_value());
    EXPECT_EQ(nth16::decode(std::span<const uint8_t>(b.data(), 11U)).err(), error::invalid_length);

    h.w_ndp_index = 14U; // unaligned
    ASSERT_EQ(h.encode(b), error::ok);
    EXPECT_EQ(nth16::decode(b).err(), error::malformed);
    h.w_ndp_index = 8U; // inside the header
    ASSERT_EQ(h.encode(b), error::ok);
    EXPECT_EQ(nth16::decode(b).err(), error::malformed);
    h.w_ndp_index = 12U;
    h.w_block_length = 4U; // shorter than the header
    ASSERT_EQ(h.encode(b), error::ok);
    EXPECT_EQ(nth16::decode(b).err(), error::malformed);
    h.w_block_length = 0U;
    h.w_header_length = 16U;
    ASSERT_EQ(h.encode(b), error::ok);
    EXPECT_EQ(nth16::decode(b).err(), error::malformed);
}

TEST(cdc_ncm, null_entry_is_index_or_length_zero)
{
    // NCM10 Errata §3.7.
    EXPECT_TRUE(ndp_entry_is_null(0U, 0U));
    EXPECT_TRUE(ndp_entry_is_null(0U, 60U));
    EXPECT_TRUE(ndp_entry_is_null(12U, 0U));
    EXPECT_FALSE(ndp_entry_is_null(12U, 60U));
}

TEST(cdc_ncm, ndp16_template_decode_stops_at_partial_null)
{
    std::array<uint8_t, 24U> b{};
    wire_writer w{b};
    w.le32(0U, k_ndp16_signature_ncm0);
    w.le16(4U, 24U);
    w.le16(8U, 12U);
    w.le16(10U, 60U);
    w.le16(12U, 80U); // index set, length zero -> Null
    w.le16(14U, 0U);
    w.le16(16U, 200U); // ignored: after the first Null
    w.le16(18U, 60U);
    ASSERT_EQ(w.status(), error::ok);
    const auto d = ndp16<4U>::decode(b);
    ASSERT_TRUE(d.has_value());
    EXPECT_EQ(d.value().count, 1U);

    // No Null terminator at all.
    std::array<uint8_t, 16U> unterminated{};
    wire_writer u{unterminated};
    u.le32(0U, k_ndp16_signature_ncm0);
    u.le16(4U, 16U);
    u.le16(8U, 12U);
    u.le16(10U, 60U);
    u.le16(12U, 80U);
    u.le16(14U, 60U);
    ASSERT_EQ(u.status(), error::ok);
    EXPECT_EQ(ndp16<4U>::decode(unterminated).err(), error::malformed);

    ndp16<1U> overflow{};
    overflow.count = 2U;
    std::array<uint8_t, 32U> out{};
    EXPECT_EQ(overflow.encode(out), error::invalid_length);
}

TEST(cdc_ncm, ndp32_template_round_trip)
{
    ndp32<2U> n{};
    n.count = 2U;
    n.dw_next_ndp_index = 0x40U;
    n.datagrams[0] = {16U, 60U};
    n.datagrams[1] = {80U, 70U};
    EXPECT_EQ(n.wire_length(), 40U);
    std::array<uint8_t, 40U> b{};
    ASSERT_EQ(n.encode(b), error::ok);
    EXPECT_EQ(b[0], 0x6EU);
    EXPECT_EQ(b[3], 0x30U); // "ncm0"
    const auto d = ndp32<2U>::decode(b);
    ASSERT_TRUE(d.has_value());
    EXPECT_EQ(d.value().count, 2U);
    EXPECT_EQ(d.value().dw_next_ndp_index, 0x40U);
    EXPECT_EQ(d.value().datagrams[1].length, 70U);
    EXPECT_EQ(d.value().dw_signature, k_ndp32_signature_ncm0);

    b[4] = 36U; // wLength not a multiple of 8
    EXPECT_EQ(ndp32<2U>::decode(b).err(), error::malformed);
}

// ── streaming parser (NTB16) ─────────────────────────────────

TEST(cdc_ncm, walks_every_datagram_beyond_eight)
{
    const auto frames = make_frames();
    std::array<std::span<const uint8_t>, k_max_ntb_build_datagrams> spans{};
    for (size_t i = 0U; i < spans.size(); ++i)
    {
        spans[i] = frames[i];
    }
    std::array<uint8_t, 2048U> ntb{};
    const auto built = build_ntb16(ntb, 1U, frame_list(spans));
    ASSERT_TRUE(built.has_value());

    collector c{};
    const auto walked =
        for_each_ntb16_datagram(std::span<const uint8_t>(ntb.data(), built.value()), c);
    ASSERT_TRUE(walked.has_value());
    EXPECT_EQ(walked.value(), k_max_ntb_build_datagrams);
    ASSERT_EQ(c.count, k_max_ntb_build_datagrams);
    for (size_t i = 0U; i < c.count; ++i)
    {
        EXPECT_EQ(c.lengths[i], 60U);
        EXPECT_EQ(c.first[i], static_cast<uint8_t>(i * 16U));
    }
}

TEST(cdc_ncm, partial_null_entry_terminates_ndp)
{
    ntb16_writer w = two_datagram_ntb();
    w.entry(96U, 1U, 40U, 0U); // index non-zero, length zero
    w.entry(96U, 2U, 40U, 30U);
    collector c{};
    const auto walked = for_each_ntb16_datagram(w.view(128U), c);
    ASSERT_TRUE(walked.has_value());
    EXPECT_EQ(walked.value(), 1U);

    ntb16_writer z = two_datagram_ntb();
    z.entry(96U, 0U, 0U, 20U); // index zero, length non-zero
    collector c2{};
    const auto walked2 = for_each_ntb16_datagram(z.view(128U), c2);
    ASSERT_TRUE(walked2.has_value());
    EXPECT_EQ(walked2.value(), 0U);
}

TEST(cdc_ncm, follows_next_ndp_chain)
{
    ntb16_writer w = two_datagram_ntb();
    w.bytes[96U + 6U] = 116U; // wNextNdpIndex -> second NDP
    w.nth(160U, 96U);
    w.datagram(72U, 16U, 0x30U);
    w.ndp(116U, k_ndp16_signature_ncm0, 16U, 0U);
    w.entry(116U, 0U, 72U, 16U);
    w.entry(116U, 1U, 0U, 0U);
    collector c{};
    const auto walked = for_each_ntb16_datagram(w.view(160U), c);
    ASSERT_TRUE(walked.has_value());
    EXPECT_EQ(walked.value(), 3U);
    EXPECT_EQ(c.lengths[2], 16U);
    EXPECT_EQ(c.first[2], 0x30U);
}

TEST(cdc_ncm, rejects_overlapping_ndps)
{
    ntb16_writer w = two_datagram_ntb();
    w.nth(160U, 96U);
    w.bytes[96U + 6U] = 112U; // inside the first NDP (96..115)
    w.ndp(112U, k_ndp16_signature_ncm0, 16U, 0U);
    collector c{};
    EXPECT_EQ(for_each_ntb16_datagram(w.view(160U), c).err(), error::malformed);
}

TEST(cdc_ncm, rejects_ndp_cycles_and_long_chains)
{
    ntb16_writer self = two_datagram_ntb();
    self.bytes[96U + 6U] = 96U; // points at itself
    collector c{};
    EXPECT_EQ(for_each_ntb16_datagram(self.view(128U), c).err(), error::malformed);

    ntb16_writer ping = two_datagram_ntb();
    ping.nth(160U, 96U);
    ping.bytes[96U + 6U] = 116U;
    ping.ndp(116U, k_ndp16_signature_ncm0, 16U, 96U); // back to the first
    ping.entry(116U, 0U, 72U, 16U);
    collector c2{};
    EXPECT_EQ(for_each_ntb16_datagram(ping.view(160U), c2).err(), error::malformed);

    ntb16_writer chain = two_datagram_ntb();
    chain.nth(160U, 96U);
    chain.bytes[96U + 6U] = 116U;
    chain.ndp(116U, k_ndp16_signature_ncm0, 16U, 0U);
    chain.entry(116U, 0U, 72U, 16U);
    ntb_parse_options one{};
    one.max_ndps = 1U;
    collector c3{};
    EXPECT_EQ(for_each_ntb16_datagram(chain.view(160U), c3, one).err(), error::malformed);
}

TEST(cdc_ncm, block_length_bounds_are_clamped)
{
    // Declared block shorter than the buffer: the NDP at 96 lies outside it.
    ntb16_writer w = two_datagram_ntb();
    w.nth(90U, 96U);
    collector c{};
    EXPECT_EQ(for_each_ntb16_datagram(w.view(128U), c).err(), error::malformed);

    // Declared block longer than received: only the received bytes are used.
    ntb16_writer longer = two_datagram_ntb();
    longer.nth(400U, 96U);
    collector c2{};
    const auto walked = for_each_ntb16_datagram(longer.view(128U), c2);
    ASSERT_TRUE(walked.has_value());
    EXPECT_EQ(walked.value(), 2U);

    // A datagram reaching past the received bytes is rejected.
    ntb16_writer past = two_datagram_ntb();
    past.entry(96U, 1U, 40U, 100U);
    collector c3{};
    EXPECT_EQ(for_each_ntb16_datagram(past.view(128U), c3).err(), error::malformed);

    // Block length 0: terminated by the short packet.
    ntb16_writer zero = two_datagram_ntb();
    zero.nth(0U, 96U);
    collector c4{};
    ASSERT_TRUE(for_each_ntb16_datagram(zero.view(128U), c4).has_value());
    EXPECT_EQ(c4.count, 2U);
}

TEST(cdc_ncm, rejects_ndp_index_outside_block)
{
    ntb16_writer w = two_datagram_ntb();
    w.nth(128U, 128U);
    collector c{};
    EXPECT_EQ(for_each_ntb16_datagram(w.view(128U), c).err(), error::malformed);
    w.nth(128U, 120U); // NDP would not fit
    EXPECT_EQ(for_each_ntb16_datagram(w.view(128U), c).err(), error::malformed);
    EXPECT_EQ(c.count, 0U);
}

TEST(cdc_ncm, rejects_datagrams_overlapping_headers)
{
    ntb16_writer nth_overlap = two_datagram_ntb();
    nth_overlap.entry(96U, 0U, 4U, 20U);
    collector c{};
    EXPECT_EQ(for_each_ntb16_datagram(nth_overlap.view(128U), c).err(), error::malformed);

    ntb16_writer ndp_overlap = two_datagram_ntb();
    ndp_overlap.entry(96U, 1U, 80U, 20U); // runs into the NDP at 96
    collector c2{};
    EXPECT_EQ(for_each_ntb16_datagram(ndp_overlap.view(128U), c2).err(), error::malformed);
    // Validation precedes delivery: the valid first datagram was not handed out.
    EXPECT_EQ(c2.count, 0U);

    ntb16_writer runt = two_datagram_ntb();
    runt.entry(96U, 0U, 12U, 13U); // shorter than an Ethernet header
    collector c3{};
    EXPECT_EQ(for_each_ntb16_datagram(runt.view(128U), c3).err(), error::malformed);
}

TEST(cdc_ncm, rejects_bad_ndp_structure)
{
    ntb16_writer sig = two_datagram_ntb();
    sig.ndp(96U, 0x324D434EU, 20U, 0U); // "NCM2"
    collector c{};
    EXPECT_EQ(for_each_ntb16_datagram(sig.view(128U), c).err(), error::malformed);

    ntb16_writer len = two_datagram_ntb();
    len.ndp(96U, k_ndp16_signature_ncm0, 18U, 0U);
    EXPECT_EQ(for_each_ntb16_datagram(len.view(128U), c).err(), error::malformed);
    len.ndp(96U, k_ndp16_signature_ncm0, 12U, 0U);
    EXPECT_EQ(for_each_ntb16_datagram(len.view(128U), c).err(), error::malformed);
    len.ndp(96U, k_ndp16_signature_ncm0, 64U, 0U); // past the block
    EXPECT_EQ(for_each_ntb16_datagram(len.view(128U), c).err(), error::malformed);

    // NDP without a Null terminator.
    ntb16_writer unterminated = two_datagram_ntb();
    unterminated.ndp(96U, k_ndp16_signature_ncm0, 16U, 0U);
    collector c2{};
    EXPECT_EQ(for_each_ntb16_datagram(unterminated.view(128U), c2).err(), error::malformed);
    EXPECT_EQ(c2.count, 0U);
}

TEST(cdc_ncm, crc_ndp_requires_crc_mode_and_valid_crc)
{
    std::array<uint8_t, 60U> frame{};
    fill_frame(frame, 0x40U);
    const std::array<std::span<const uint8_t>, 1U> frames{frame};
    std::array<uint8_t, 256U> ntb{};
    const auto built = build_ntb16(ntb, 0U, frame_list(frames), true);
    ASSERT_TRUE(built.has_value());
    const auto view = std::span<const uint8_t>(ntb.data(), built.value());
    const auto hdr = nth16::decode(view);
    ASSERT_TRUE(hdr.has_value());
    EXPECT_EQ(ntb[hdr.value().w_ndp_index + 3U], 0x31U); // "NCM1"

    collector rejected{};
    EXPECT_EQ(for_each_ntb16_datagram(view, rejected).err(), error::unsupported);

    ntb_parse_options crc{};
    crc.crc_mode = true;
    collector accepted{};
    const auto walked = for_each_ntb16_datagram(view, accepted, crc);
    ASSERT_TRUE(walked.has_value());
    EXPECT_EQ(accepted.lengths[0], 60U); // CRC stripped
    EXPECT_EQ(accepted.first[0], 0x40U);

    ntb[nth16::k_size + 5U] ^= 0x01U; // corrupt payload
    collector bad{};
    EXPECT_EQ(for_each_ntb16_datagram(view, bad, crc).err(), error::crc_error);
    EXPECT_EQ(k_ndp16_signature_ncm1, 0x314D434EU);
}

TEST(cdc_ncm, callback_error_and_datagram_limit_propagate)
{
    const ntb16_writer w = two_datagram_ntb();
    collector fail{};
    fail.fail_at_call = error::no_buffer;
    fail.fail_index = 1U;
    EXPECT_EQ(for_each_ntb16_datagram(w.view(128U), fail).err(), error::no_buffer);
    EXPECT_EQ(fail.count, 1U);

    ntb_parse_options limit{};
    limit.max_datagrams = 1U;
    collector c{};
    EXPECT_EQ(for_each_ntb16_datagram(w.view(128U), c, limit).err(), error::overflow);
    EXPECT_EQ(c.count, 0U);
    limit.max_datagrams = 2U;
    EXPECT_TRUE(for_each_ntb16_datagram(w.view(128U), c, limit).has_value());
}

TEST(cdc_ncm, first_datagram_helper_errors)
{
    ntb16_writer empty = two_datagram_ntb();
    empty.entry(96U, 0U, 0U, 0U);
    std::array<uint8_t, 64U> out{};
    EXPECT_EQ(parse_ntb16_first_datagram(empty.view(128U), out).err(), error::not_found);

    const ntb16_writer w = two_datagram_ntb();
    std::array<uint8_t, 10U> small{};
    EXPECT_EQ(parse_ntb16_first_datagram(w.view(128U), small).err(), error::no_buffer);
    const auto first = parse_ntb16_first_datagram(w.view(128U), out);
    ASSERT_TRUE(first.has_value());
    EXPECT_EQ(first.value(), 20U);
    EXPECT_EQ(out[0], 0x10U);

    EXPECT_EQ(parse_ntb16_first_datagram(w.view(8U), out).err(), error::invalid_length);
}

TEST(cdc_ncm, builder_rejections)
{
    std::array<uint8_t, 2048U> out{};
    EXPECT_EQ(build_ntb16(out, 0U, frame_list{}).err(), error::invalid_argument);
    const auto frames = make_frames();
    std::array<std::span<const uint8_t>, k_max_ntb_build_datagrams + 1U> many{};
    for (auto& s : many)
    {
        s = frames[0];
    }
    EXPECT_EQ(build_ntb16(out, 0U, frame_list(many)).err(), error::invalid_argument);
    std::array<uint8_t, 13U> runt{};
    EXPECT_EQ(build_ntb16(out, 0U, std::span<const uint8_t>(runt)).err(), error::invalid_length);
    std::array<uint8_t, 70U> tiny{};
    EXPECT_EQ(build_ntb16(tiny, 0U, std::span<const uint8_t>(frames[0])).err(),
              error::invalid_length);
}

// ── ntb32 ────────────────────────────────────────────────────

TEST(cdc_ncm, nth32_codec)
{
    nth32 h{};
    h.w_sequence = 9U;
    h.dw_block_length = 0x00012345U;
    h.dw_ndp_index = 0x00010000U;
    std::array<uint8_t, 16U> b{};
    ASSERT_EQ(h.encode(b), error::ok);
    EXPECT_EQ(b[0], 0x6EU);
    EXPECT_EQ(b[1], 0x63U);
    EXPECT_EQ(b[2], 0x6DU);
    EXPECT_EQ(b[3], 0x68U); // "ncmh"
    EXPECT_EQ(b[4], 0x10U);
    const auto d = nth32::decode(b);
    ASSERT_TRUE(d.has_value());
    EXPECT_EQ(d.value().dw_signature, k_nth32_signature);
    EXPECT_EQ(d.value().dw_block_length, 0x00012345U);
    EXPECT_EQ(d.value().dw_ndp_index, 0x00010000U);

    h.dw_ndp_index = 12U;
    ASSERT_EQ(h.encode(b), error::ok);
    EXPECT_EQ(nth32::decode(b).err(), error::malformed);
    h.dw_ndp_index = 18U;
    ASSERT_EQ(h.encode(b), error::ok);
    EXPECT_EQ(nth32::decode(b).err(), error::malformed);
    b[0] = 0x4EU;
    EXPECT_EQ(nth32::decode(b).err(), error::malformed);
    EXPECT_EQ(nth32::decode(std::span<const uint8_t>(b.data(), 15U)).err(), error::invalid_length);
}

TEST(cdc_ncm, ntb32_build_and_walk_multiple)
{
    const auto frames = make_frames();
    const std::array<std::span<const uint8_t>, 3U> spans{frames[1], frames[2], frames[3]};
    std::array<uint8_t, 512U> ntb{};
    const auto built = build_ntb32(ntb, 5U, frame_list(spans));
    ASSERT_TRUE(built.has_value());
    const auto view = std::span<const uint8_t>(ntb.data(), built.value());
    const auto hdr = nth32::decode(view);
    ASSERT_TRUE(hdr.has_value());
    EXPECT_EQ(hdr.value().dw_block_length, built.value());
    EXPECT_EQ(ntb[hdr.value().dw_ndp_index + 3U], 0x30U); // "ncm0"

    collector c{};
    const auto walked = for_each_ntb32_datagram(view, c);
    ASSERT_TRUE(walked.has_value());
    EXPECT_EQ(walked.value(), 3U);
    EXPECT_EQ(c.first[2], frames[3][0]);

    // An NTB32 is not a valid NTB16 and vice versa.
    collector wrong{};
    EXPECT_EQ(for_each_ntb16_datagram(view, wrong).err(), error::malformed);

    const auto single = build_ntb32(ntb, 0U, std::span<const uint8_t>(frames[0]));
    ASSERT_TRUE(single.has_value());
    collector one{};
    ASSERT_TRUE(for_each_ntb32_datagram(std::span<const uint8_t>(ntb.data(), single.value()), one)
                    .has_value());
    EXPECT_EQ(one.count, 1U);
}

TEST(cdc_ncm, ntb32_chain_and_crc)
{
    const auto frames = make_frames();
    const std::array<std::span<const uint8_t>, 2U> spans{frames[4], frames[5]};
    std::array<uint8_t, 512U> ntb{};
    const auto built = build_ntb32(ntb, 0U, frame_list(spans), true);
    ASSERT_TRUE(built.has_value());
    const auto view = std::span<const uint8_t>(ntb.data(), built.value());
    collector no_crc{};
    EXPECT_EQ(for_each_ntb32_datagram(view, no_crc).err(), error::unsupported);
    ntb_parse_options crc{};
    crc.crc_mode = true;
    collector c{};
    ASSERT_TRUE(for_each_ntb32_datagram(view, c, crc).has_value());
    EXPECT_EQ(c.count, 2U);
    EXPECT_EQ(c.lengths[1], 60U);

    // Append a second NDP32 and link it from the first.
    const auto hdr = nth32::decode(view);
    ASSERT_TRUE(hdr.has_value());
    const size_t first_ndp = hdr.value().dw_ndp_index;
    const size_t second_ndp = built.value();
    ndp32<1U> extra{};
    extra.dw_signature = iris::cdc::k_ndp32_signature_ncm1;
    extra.count = 1U;
    extra.datagrams[0] = {static_cast<uint32_t>(nth32::k_size), 64U};
    ASSERT_EQ(extra.encode(std::span<uint8_t>(ntb).subspan(second_ndp)), error::ok);
    wire_writer w{ntb};
    w.le32(first_ndp + 8U, static_cast<uint32_t>(second_ndp));
    w.le32(8U, static_cast<uint32_t>(second_ndp + extra.wire_length()));
    ASSERT_EQ(w.status(), error::ok);
    collector chained{};
    const auto walked = for_each_ntb32_datagram(
        std::span<const uint8_t>(ntb.data(), second_ndp + extra.wire_length()), chained, crc);
    ASSERT_TRUE(walked.has_value());
    EXPECT_EQ(walked.value(), 3U);
    EXPECT_EQ(chained.first[2], frames[4][0]);
}

// ── device requests ──────────────────────────────────────────

TEST(cdc_ncm, get_ntb_parameters_full_and_truncated)
{
    recording_net net{};
    ncm_device ncm{net};
    std::array<uint8_t, 28U> buf{};
    const auto r = ncm.handle_request(in_req(k_request_get_ntb_parameters, 28U), buf);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 28U);
    EXPECT_EQ(buf[0], 0x1CU);
    EXPECT_EQ(buf[2], 0x01U);
    const auto params = ntb_parameters::decode(buf);
    ASSERT_TRUE(params.has_value());
    EXPECT_EQ(params.value().w_length, 0x1CU);

    for (const uint16_t len : std::array<uint16_t, 4U>{{1U, 2U, 10U, 27U}})
    {
        std::array<uint8_t, 28U> partial{};
        const auto t = ncm.handle_request(in_req(k_request_get_ntb_parameters, len),
                                          std::span<uint8_t>(partial.data(), len));
        ASSERT_TRUE(t.has_value()) << len;
        EXPECT_EQ(t.value(), len);
        EXPECT_EQ(partial[0], 0x1CU);
    }
    std::array<uint8_t, 64U> big{};
    const auto capped = ncm.handle_request(in_req(k_request_get_ntb_parameters, 64U), big);
    ASSERT_TRUE(capped.has_value());
    EXPECT_EQ(capped.value(), 28U);

    EXPECT_EQ(ncm.handle_request(in_req(k_request_get_ntb_parameters, 28U, 1U), buf).err(),
              error::stall);
    EXPECT_EQ(ncm.handle_request(in_req(k_request_get_ntb_parameters, 28U, 0U, 1U), buf).err(),
              error::unsupported);
}

TEST(cdc_ncm, ntb_format_requests)
{
    recording_net net{};
    ncm_device only16{net};
    std::array<uint8_t, 2U> buf{};
    EXPECT_EQ(only16.handle_request(in_req(k_request_get_ntb_format, 2U), buf).err(),
              error::unsupported);
    EXPECT_EQ(only16.handle_request(out_req(k_request_set_ntb_format, 1U), {}).err(),
              error::unsupported);

    ncm_config cfg{};
    cfg.params.bm_ntb_formats_supported = k_ntb_formats_32;
    ncm_device ncm{net, cfg};
    EXPECT_EQ(ncm.parameters().bm_ntb_formats_supported, 0x0003U); // NTB16 forced on
    auto r = ncm.handle_request(in_req(k_request_get_ntb_format, 2U), buf);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 2U);
    EXPECT_EQ(buf[0], 0U);

    ASSERT_TRUE(ncm.handle_request(out_req(k_request_set_ntb_format, 1U), {}).has_value());
    EXPECT_EQ(ncm.format(), ntb_format::ntb32);
    r = ncm.handle_request(in_req(k_request_get_ntb_format, 2U), buf);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(buf[0], 1U);

    EXPECT_EQ(ncm.handle_request(out_req(k_request_set_ntb_format, 2U), {}).err(), error::stall);
    EXPECT_EQ(ncm.format(), ntb_format::ntb32);
    EXPECT_EQ(ncm.handle_request(out_req(k_request_set_ntb_format, 0U, 2U), buf).err(),
              error::stall);

    ASSERT_EQ(ncm.on_interface_changed(1U, 1U), error::ok);
    EXPECT_EQ(ncm.handle_request(out_req(k_request_set_ntb_format, 0U), {}).err(), error::stall);
}

TEST(cdc_ncm, ntb_input_size_requests_short_form)
{
    recording_net net{};
    ncm_config cfg{};
    cfg.params.dw_ntb_in_max_size = 8192U;
    ncm_device ncm{net, cfg};
    std::array<uint8_t, 8U> buf{};
    auto r = ncm.handle_request(in_req(k_request_get_ntb_input_size, 8U), buf);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 4U); // D5 clear: never more than 4 bytes
    EXPECT_EQ(buf[0], 0x00U);
    EXPECT_EQ(buf[1], 0x20U); // 8192

    std::array<uint8_t, 4U> size{{0x00U, 0x10U, 0x00U, 0x00U}}; // 4096
    ASSERT_TRUE(
        ncm.handle_request(out_req(k_request_set_ntb_input_size, 0U, 4U), size).has_value());
    EXPECT_EQ(ncm.ntb_in_max_size(), 4096U);

    std::array<uint8_t, 8U> full{{0x00U, 0x10U, 0x00U, 0x00U, 4U, 0U, 0U, 0U}};
    EXPECT_EQ(ncm.handle_request(out_req(k_request_set_ntb_input_size, 0U, 8U), full).err(),
              error::stall);
    std::array<uint8_t, 4U> too_small{{0xFFU, 0x07U, 0x00U, 0x00U}}; // 2047
    EXPECT_EQ(ncm.handle_request(out_req(k_request_set_ntb_input_size, 0U, 4U), too_small).err(),
              error::stall);
    std::array<uint8_t, 4U> too_big{{0x01U, 0x20U, 0x00U, 0x00U}}; // 8193
    EXPECT_EQ(ncm.handle_request(out_req(k_request_set_ntb_input_size, 0U, 4U), too_big).err(),
              error::stall);
    EXPECT_EQ(ncm.handle_request(out_req(k_request_set_ntb_input_size, 0U, 5U), full).err(),
              error::stall);
    EXPECT_EQ(ncm.handle_request(out_req(k_request_set_ntb_input_size, 0U, 4U),
                                 std::span<uint8_t>(size.data(), 2U))
                  .err(),
              error::stall);
    EXPECT_EQ(ncm.ntb_in_max_size(), 4096U); // unchanged by rejected requests

    r = ncm.handle_request(in_req(k_request_get_ntb_input_size, 2U),
                           std::span<uint8_t>(buf.data(), 2U));
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 2U);
}

TEST(cdc_ncm, ntb_input_size_requests_full_form)
{
    recording_net net{};
    ncm_config cfg{};
    cfg.bm_network_capabilities = k_ncm_cap_ntb_input_8;
    cfg.params.dw_ntb_in_max_size = 16384U;
    ncm_device ncm{net, cfg};
    std::array<uint8_t, 8U> full{{0x00U, 0x30U, 0x00U, 0x00U, 6U, 0U, 0U, 0U}};
    ASSERT_TRUE(
        ncm.handle_request(out_req(k_request_set_ntb_input_size, 0U, 8U), full).has_value());
    EXPECT_EQ(ncm.ntb_in_max_size(), 0x3000U);
    EXPECT_EQ(ncm.ntb_in_max_datagrams(), 6U);

    std::array<uint8_t, 8U> got{};
    const auto r = ncm.handle_request(in_req(k_request_get_ntb_input_size, 8U), got);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 8U);
    EXPECT_EQ(got[4], 6U);

    std::array<uint8_t, 4U> short_form{{0x00U, 0x08U, 0x00U, 0x00U}};
    ASSERT_TRUE(
        ncm.handle_request(out_req(k_request_set_ntb_input_size, 0U, 4U), short_form).has_value());
    EXPECT_EQ(ncm.ntb_in_max_datagrams(), 0U); // 4-byte form implies no limit
}

TEST(cdc_ncm, crc_mode_requests_gated_by_capability)
{
    recording_net net{};
    ncm_device plain{net};
    std::array<uint8_t, 2U> buf{};
    EXPECT_EQ(plain.handle_request(in_req(k_request_get_crc_mode, 2U), buf).err(),
              error::unsupported);
    EXPECT_EQ(plain.handle_request(out_req(k_request_set_crc_mode, 1U), {}).err(),
              error::unsupported);

    ncm_config cfg{};
    cfg.bm_network_capabilities = k_ncm_cap_crc_mode;
    ncm_device ncm{net, cfg};
    ASSERT_TRUE(ncm.handle_request(out_req(k_request_set_crc_mode, 1U), {}).has_value());
    EXPECT_TRUE(ncm.crc_mode());
    const auto r = ncm.handle_request(in_req(k_request_get_crc_mode, 2U), buf);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(buf[0], 1U);
    EXPECT_EQ(ncm.handle_request(out_req(k_request_set_crc_mode, 2U), {}).err(), error::stall);
}

TEST(cdc_ncm, rejects_unknown_requests_and_directions)
{
    recording_net net{};
    ncm_device ncm{net};
    std::array<uint8_t, 8U> buf{};
    EXPECT_EQ(ncm.handle_request(in_req(0x87U, 2U), buf).err(), error::unsupported);
    EXPECT_EQ(ncm.handle_request(out_req(0x88U, 0U), {}).err(), error::unsupported);
    EXPECT_EQ(ncm.handle_request(setup_packet{0xC1U, k_request_get_ntb_parameters, 0U, 0U, 8U}, buf)
                  .err(),
              error::unsupported);
    EXPECT_EQ(ncm.handle_request(out_req(k_request_get_ntb_parameters, 0U), {}).err(),
              error::unsupported);
}

// ── device interfaces and notifications ──────────────────────

TEST(cdc_ncm, separate_comm_and_data_interfaces)
{
    recording_net net{};
    ncm_config cfg{};
    cfg.comm_interface = 4U;
    cfg.data_interface = 5U;
    ncm_device ncm{net, cfg};
    std::array<uint8_t, 28U> buf{};
    EXPECT_TRUE(
        ncm.handle_request(in_req(k_request_get_ntb_parameters, 28U, 0U, 4U), buf).has_value());
    EXPECT_EQ(ncm.handle_request(in_req(k_request_get_ntb_parameters, 28U, 0U, 5U), buf).err(),
              error::unsupported);

    EXPECT_EQ(ncm.on_interface_changed(4U, 0U), error::ok);
    EXPECT_EQ(ncm.on_interface_changed(4U, 1U), error::invalid_argument);
    EXPECT_FALSE(ncm.data_alt_active());
    EXPECT_EQ(ncm.on_interface_changed(5U, 2U), error::invalid_argument);
    EXPECT_EQ(ncm.on_interface_changed(5U, 1U), error::ok);
    EXPECT_TRUE(ncm.data_alt_active());
    EXPECT_TRUE(net.up);
}

TEST(cdc_ncm, link_errors_propagate)
{
    recording_net net{};
    ncm_device ncm{net};
    net.link_up_error = error::io_error;
    EXPECT_EQ(ncm.on_interface_changed(1U, 1U), error::io_error);
    EXPECT_FALSE(ncm.data_alt_active());
    EXPECT_FALSE(ncm.has_pending_notification());
    net.link_up_error = error::ok;
    ASSERT_EQ(ncm.on_interface_changed(1U, 1U), error::ok);
    net.link_down_error = error::timeout;
    EXPECT_EQ(ncm.on_interface_changed(1U, 0U), error::timeout);
    EXPECT_TRUE(ncm.data_alt_active());
}

TEST(cdc_ncm, notifications_speed_before_connection)
{
    recording_net net{};
    ncm_config cfg{};
    cfg.link_speed_bps = 1'000'000'000U;
    ncm_device ncm{net, cfg};
    ASSERT_EQ(ncm.on_interface_changed(1U, 1U), error::ok);
    std::array<uint8_t, ncm_device::k_max_notification_size> out{};
    auto n = ncm.pop_notification(out);
    ASSERT_TRUE(n.has_value());
    ASSERT_EQ(n.value(), connection_speed_change_notification::k_size);
    const auto sc = connection_speed_change_notification::decode(out);
    ASSERT_TRUE(sc.has_value());
    EXPECT_EQ(sc.value().dl_bit_rate, 1'000'000'000U);
    n = ncm.pop_notification(out);
    ASSERT_TRUE(n.has_value());
    const auto nc = network_connection_notification::decode(out);
    ASSERT_TRUE(nc.has_value());
    EXPECT_TRUE(nc.value().connected);
    EXPECT_EQ(ncm.pop_notification(out).err(), error::would_block);

    ASSERT_EQ(ncm.on_interface_changed(1U, 0U), error::ok);
    ASSERT_TRUE(ncm.pop_notification(out).has_value());
    const auto down = network_connection_notification::decode(out);
    ASSERT_TRUE(down.has_value());
    EXPECT_FALSE(down.value().connected);
}

TEST(cdc_ncm, alt_zero_resets_function_parameters)
{
    recording_net net{};
    ncm_config cfg{};
    cfg.bm_network_capabilities = k_ncm_cap_crc_mode;
    cfg.params.bm_ntb_formats_supported = k_ntb_formats_32;
    cfg.params.dw_ntb_in_max_size = 8192U;
    ncm_device ncm{net, cfg};
    ASSERT_TRUE(ncm.handle_request(out_req(k_request_set_ntb_format, 1U), {}).has_value());
    ASSERT_TRUE(ncm.handle_request(out_req(k_request_set_crc_mode, 1U), {}).has_value());
    std::array<uint8_t, 4U> size{{0x00U, 0x08U, 0x00U, 0x00U}};
    ASSERT_TRUE(
        ncm.handle_request(out_req(k_request_set_ntb_input_size, 0U, 4U), size).has_value());
    ASSERT_EQ(ncm.on_interface_changed(1U, 1U), error::ok);
    EXPECT_EQ(ncm.format(), ntb_format::ntb32);
    ASSERT_EQ(ncm.on_interface_changed(1U, 0U), error::ok);
    EXPECT_EQ(ncm.format(), ntb_format::ntb16);
    EXPECT_FALSE(ncm.crc_mode());
    EXPECT_EQ(ncm.ntb_in_max_size(), 8192U);
}

// ── data plane ───────────────────────────────────────────────

TEST(cdc_ncm, feed_bulk_out_forwards_every_datagram)
{
    recording_net net{};
    ncm_device ncm{net};
    const auto frames = make_frames();
    std::array<std::span<const uint8_t>, 10U> spans{};
    for (size_t i = 0U; i < spans.size(); ++i)
    {
        spans[i] = frames[i];
    }
    std::array<uint8_t, 2048U> ntb{};
    const auto built = build_ntb16(ntb, 0U, frame_list(spans));
    ASSERT_TRUE(built.has_value());
    const auto view = std::span<const uint8_t>(ntb.data(), built.value());

    EXPECT_EQ(ncm.feed_bulk_out(view).err(), error::invalid_state);
    ASSERT_EQ(ncm.on_interface_changed(1U, 1U), error::ok);
    const auto fed = ncm.feed_bulk_out(view);
    ASSERT_TRUE(fed.has_value());
    EXPECT_EQ(fed.value(), 10U);
    EXPECT_EQ(net.tx_count, 10U);
    EXPECT_EQ(net.tx_first[9], frames[9][0]);
}

TEST(cdc_ncm, feed_bulk_out_rejects_without_forwarding)
{
    recording_net net{};
    net.max_frame = 59U;
    ncm_config cfg{};
    cfg.params.w_ntb_out_max_datagrams = 4U;
    cfg.params.dw_ntb_out_max_size = 1024U;
    ncm_device ncm{net, cfg};
    ASSERT_EQ(ncm.on_interface_changed(1U, 1U), error::ok);

    const auto frames = make_frames();
    std::array<std::span<const uint8_t>, 2U> spans{frames[0], frames[1]};
    std::array<uint8_t, 2048U> ntb{};
    auto built = build_ntb16(ntb, 0U, frame_list(spans));
    ASSERT_TRUE(built.has_value());
    EXPECT_EQ(ncm.feed_bulk_out(std::span<const uint8_t>(ntb.data(), built.value())).err(),
              error::invalid_length);
    EXPECT_EQ(net.tx_count, 0U);

    net.max_frame = 1514U;
    std::array<std::span<const uint8_t>, 5U> five{frames[0], frames[1], frames[2], frames[3],
                                                  frames[4]};
    built = build_ntb16(ntb, 0U, frame_list(five));
    ASSERT_TRUE(built.has_value());
    EXPECT_EQ(ncm.feed_bulk_out(std::span<const uint8_t>(ntb.data(), built.value())).err(),
              error::overflow);
    EXPECT_EQ(net.tx_count, 0U);

    EXPECT_EQ(ncm.feed_bulk_out(std::span<const uint8_t>(ntb.data(), 1025U)).err(),
              error::invalid_length);

    built = build_ntb16(ntb, 0U, frame_list(spans), true); // NCM1 without CRC capability
    ASSERT_TRUE(built.has_value());
    EXPECT_EQ(ncm.feed_bulk_out(std::span<const uint8_t>(ntb.data(), built.value())).err(),
              error::unsupported);

    built = build_ntb16(ntb, 0U, frame_list(spans));
    ASSERT_TRUE(built.has_value());
    net.send_error = error::no_buffer;
    EXPECT_EQ(ncm.feed_bulk_out(std::span<const uint8_t>(ntb.data(), built.value())).err(),
              error::no_buffer);
}

TEST(cdc_ncm, feed_bulk_out_ntb32_and_crc)
{
    recording_net net{};
    ncm_config cfg{};
    cfg.bm_network_capabilities = k_ncm_cap_crc_mode;
    cfg.params.bm_ntb_formats_supported = k_ntb_formats_32;
    ncm_device ncm{net, cfg};
    ASSERT_TRUE(ncm.handle_request(out_req(k_request_set_ntb_format, 1U), {}).has_value());
    ASSERT_EQ(ncm.on_interface_changed(1U, 1U), error::ok);
    const auto frames = make_frames();
    std::array<std::span<const uint8_t>, 2U> spans{frames[6], frames[7]};
    std::array<uint8_t, 512U> ntb{};
    const auto built = build_ntb32(ntb, 0U, frame_list(spans), true);
    ASSERT_TRUE(built.has_value());
    const auto fed = ncm.feed_bulk_out(std::span<const uint8_t>(ntb.data(), built.value()));
    ASSERT_TRUE(fed.has_value());
    EXPECT_EQ(fed.value(), 2U);
    EXPECT_EQ(net.tx_len[1], 60U);
}

TEST(cdc_ncm, pull_bulk_in_builds_parseable_ntb16)
{
    recording_net net{};
    ncm_device ncm{net};
    std::array<uint8_t, 2048U> out{};
    EXPECT_EQ(ncm.pull_bulk_in(out).err(), error::invalid_state);
    ASSERT_EQ(ncm.on_interface_changed(1U, 1U), error::ok);
    EXPECT_EQ(ncm.pull_bulk_in(out).err(), error::would_block);

    std::array<uint8_t, 100U> frame{};
    fill_frame(frame, 0x55U);
    for (uint16_t seq = 0U; seq < 2U; ++seq)
    {
        net.queue_rx(frame);
        const auto n = ncm.pull_bulk_in(out);
        ASSERT_TRUE(n.has_value());
        const auto view = std::span<const uint8_t>(out.data(), n.value());
        const auto hdr = nth16::decode(view);
        ASSERT_TRUE(hdr.has_value());
        EXPECT_EQ(hdr.value().w_sequence, seq);
        std::array<uint8_t, 128U> parsed{};
        const auto len = parse_ntb16_first_datagram(view, parsed);
        ASSERT_TRUE(len.has_value());
        EXPECT_EQ(len.value(), 100U);
        EXPECT_EQ(parsed[99], static_cast<uint8_t>(0x55U + 99U));
    }
    // Re-entering alt 0 resets the sequence number.
    ASSERT_EQ(ncm.on_interface_changed(1U, 0U), error::ok);
    ASSERT_EQ(ncm.on_interface_changed(1U, 1U), error::ok);
    net.queue_rx(frame);
    ASSERT_TRUE(ncm.pull_bulk_in(out).has_value());
    EXPECT_EQ(out[6], 0U);
}

TEST(cdc_ncm, pull_bulk_in_ntb32_with_crc)
{
    recording_net net{};
    ncm_config cfg{};
    cfg.bm_network_capabilities = k_ncm_cap_crc_mode;
    cfg.params.bm_ntb_formats_supported = k_ntb_formats_32;
    ncm_device ncm{net, cfg};
    ASSERT_TRUE(ncm.handle_request(out_req(k_request_set_ntb_format, 1U), {}).has_value());
    ASSERT_TRUE(ncm.handle_request(out_req(k_request_set_crc_mode, 1U), {}).has_value());
    ASSERT_EQ(ncm.on_interface_changed(1U, 1U), error::ok);
    std::array<uint8_t, 64U> frame{};
    fill_frame(frame, 0x01U);
    net.queue_rx(frame);
    std::array<uint8_t, 2048U> out{};
    const auto n = ncm.pull_bulk_in(out);
    ASSERT_TRUE(n.has_value());
    ntb_parse_options crc{};
    crc.crc_mode = true;
    collector c{};
    const auto walked =
        for_each_ntb32_datagram(std::span<const uint8_t>(out.data(), n.value()), c, crc);
    ASSERT_TRUE(walked.has_value());
    EXPECT_EQ(c.count, 1U);
    EXPECT_EQ(c.lengths[0], 64U);
}

TEST(cdc_ncm, pull_bulk_in_respects_buffer_and_input_size)
{
    recording_net net{};
    ncm_device ncm{net};
    ASSERT_EQ(ncm.on_interface_changed(1U, 1U), error::ok);
    std::array<uint8_t, 1514U> small{};
    std::array<uint8_t, 60U> frame{};
    net.queue_rx(frame);
    EXPECT_EQ(ncm.pull_bulk_in(small).err(), error::no_buffer);
    EXPECT_EQ(net.rx_len, 60U); // frame not consumed

    net.max_frame = 200U;
    const auto n = ncm.pull_bulk_in(std::span<uint8_t>(small).first(300U));
    ASSERT_TRUE(n.has_value());
    EXPECT_LE(n.value(), 300U);
}
