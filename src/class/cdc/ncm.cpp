// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file ncm.cpp
/// @brief NCM NTB16 codecs and GetNtbParameters (USB-NCM-001).

#include "iris/class/cdc/ncm.hpp"

namespace iris::cdc
{

core::error nth16::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    (void)core::store_le32(out, 0U, dw_signature);
    (void)core::store_le16(out, 4U, w_header_length);
    (void)core::store_le16(out, 6U, w_sequence);
    (void)core::store_le16(out, 8U, w_block_length);
    (void)core::store_le16(out, 10U, w_ndp_index);
    return core::error::ok;
}

core::result<nth16> nth16::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    const auto signature = core::load_le32(bytes, 0U);
    const auto hdr = core::load_le16(bytes, 4U);
    const auto seq = core::load_le16(bytes, 6U);
    const auto block = core::load_le16(bytes, 8U);
    const auto ndp = core::load_le16(bytes, 10U);
    if (!signature.has_value() || !hdr.has_value() || !seq.has_value() || !block.has_value() ||
        !ndp.has_value())
    {
        return core::error::invalid_length;
    }
    if (signature.value() != k_nth16_signature || hdr.value() != k_nth16_header_length)
    {
        return core::error::malformed;
    }
    if ((ndp.value() % 4U) != 0U || ndp.value() < k_nth16_header_length)
    {
        return core::error::malformed;
    }
    nth16 out{};
    out.dw_signature = signature.value();
    out.w_header_length = hdr.value();
    out.w_sequence = seq.value();
    out.w_block_length = block.value();
    out.w_ndp_index = ndp.value();
    return out;
}

core::error ntb_parameters::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    (void)core::store_le16(out, 0U, w_length);
    (void)core::store_le16(out, 2U, bm_ntb_formats_supported);
    (void)core::store_le32(out, 4U, dw_ntb_in_max_size);
    (void)core::store_le16(out, 8U, w_ndp_in_divisor);
    (void)core::store_le16(out, 10U, w_ndp_in_payload_remainder);
    (void)core::store_le16(out, 12U, w_ndp_in_alignment);
    (void)core::store_le16(out, 14U, reserved14);
    (void)core::store_le32(out, 16U, dw_ntb_out_max_size);
    (void)core::store_le16(out, 20U, w_ndp_out_divisor);
    (void)core::store_le16(out, 22U, w_ndp_out_payload_remainder);
    (void)core::store_le16(out, 24U, w_ndp_out_alignment);
    (void)core::store_le16(out, 26U, w_ntb_out_max_datagrams);
    return core::error::ok;
}

core::result<ntb_parameters> ntb_parameters::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    ntb_parameters out{};
    const auto wlen = core::load_le16(bytes, 0U);
    const auto formats = core::load_le16(bytes, 2U);
    const auto in_max = core::load_le32(bytes, 4U);
    const auto in_div = core::load_le16(bytes, 8U);
    const auto in_rem = core::load_le16(bytes, 10U);
    const auto in_align = core::load_le16(bytes, 12U);
    const auto reserved = core::load_le16(bytes, 14U);
    const auto out_max = core::load_le32(bytes, 16U);
    const auto out_div = core::load_le16(bytes, 20U);
    const auto out_rem = core::load_le16(bytes, 22U);
    const auto out_align = core::load_le16(bytes, 24U);
    const auto max_dg = core::load_le16(bytes, 26U);
    if (!wlen.has_value() || !formats.has_value() || !in_max.has_value() || !in_div.has_value() ||
        !in_rem.has_value() || !in_align.has_value() || !reserved.has_value() ||
        !out_max.has_value() || !out_div.has_value() || !out_rem.has_value() ||
        !out_align.has_value() || !max_dg.has_value())
    {
        return core::error::invalid_length;
    }
    out.w_length = wlen.value();
    out.bm_ntb_formats_supported = formats.value();
    out.dw_ntb_in_max_size = in_max.value();
    out.w_ndp_in_divisor = in_div.value();
    out.w_ndp_in_payload_remainder = in_rem.value();
    out.w_ndp_in_alignment = in_align.value();
    out.reserved14 = reserved.value();
    out.dw_ntb_out_max_size = out_max.value();
    out.w_ndp_out_divisor = out_div.value();
    out.w_ndp_out_payload_remainder = out_rem.value();
    out.w_ndp_out_alignment = out_align.value();
    out.w_ntb_out_max_datagrams = max_dg.value();
    return out;
}

core::result<size_t> build_ntb16(const std::span<uint8_t> out, const uint16_t sequence,
                                 const std::span<const uint8_t> frame) noexcept
{
    // Layout: NTH16 | frame | NDP16(1 datagram + terminator). Align NDP to 4.
    if (frame.size() < 14U)
    {
        return core::error::invalid_length;
    }
    const size_t frame_off = nth16::k_size;
    size_t ndp_off = frame_off + frame.size();
    ndp_off = (ndp_off + 3U) & ~size_t{3U};
    ndp16<1U> ndp{};
    ndp.count = 1U;
    ndp.datagrams[0].index = static_cast<uint16_t>(frame_off);
    ndp.datagrams[0].length = static_cast<uint16_t>(frame.size());
    const size_t total = ndp_off + ndp.wire_length();
    if (out.size() < total || total > 0xFFFFU)
    {
        return core::error::invalid_length;
    }
    for (size_t i = nth16::k_size; i < ndp_off; ++i)
    {
        out[i] = 0U;
    }
    for (size_t i = 0U; i < frame.size(); ++i)
    {
        out[frame_off + i] = frame[i];
    }
    nth16 hdr{};
    hdr.w_sequence = sequence;
    hdr.w_block_length = static_cast<uint16_t>(total);
    hdr.w_ndp_index = static_cast<uint16_t>(ndp_off);
    const auto herr = hdr.encode(out);
    if (herr != core::error::ok)
    {
        return herr;
    }
    const auto nerr = ndp.encode(out.subspan(ndp_off));
    if (nerr != core::error::ok)
    {
        return nerr;
    }
    return total;
}

core::result<size_t> parse_ntb16_first_datagram(const std::span<const uint8_t> ntb,
                                                const std::span<uint8_t> frame_out) noexcept
{
    const auto hdr = nth16::decode(ntb);
    if (!hdr.has_value())
    {
        return hdr.err();
    }
    if (hdr.value().w_block_length != 0U && ntb.size() < hdr.value().w_block_length)
    {
        return core::error::invalid_length;
    }
    if (hdr.value().w_ndp_index >= ntb.size())
    {
        return core::error::malformed;
    }
    const auto ndp = ndp16<8U>::decode(ntb.subspan(hdr.value().w_ndp_index));
    if (!ndp.has_value())
    {
        return ndp.err();
    }
    if (ndp.value().count == 0U)
    {
        return core::error::malformed;
    }
    const auto& dg = ndp.value().datagrams[0];
    if (dg.index < nth16::k_size || dg.length < 14U)
    {
        return core::error::malformed;
    }
    if (static_cast<size_t>(dg.index) + dg.length > ntb.size())
    {
        return core::error::malformed;
    }
    if (frame_out.size() < dg.length)
    {
        return core::error::no_buffer;
    }
    for (uint16_t i = 0U; i < dg.length; ++i)
    {
        frame_out[i] = ntb[static_cast<size_t>(dg.index) + i];
    }
    return size_t{dg.length};
}

ncm_device::ncm_device(bridge::network_interface& net, const uint8_t interface_number,
                       const ntb_parameters params) noexcept
    : m_net(net)
    , m_interface(interface_number)
    , m_params(params)
{
    m_params.w_length = ntb_parameters::k_size;
    m_params.bm_ntb_formats_supported =
        static_cast<uint16_t>(m_params.bm_ntb_formats_supported | 0x0001U);
}

core::result<size_t> ncm_device::handle_request(const usb::setup_packet& setup,
                                                const std::span<uint8_t> data) noexcept
{
    constexpr uint8_t k_class_in = 0xA1U;
    if (setup.bm_request_type != k_class_in ||
        static_cast<uint8_t>(setup.w_index & 0xFFU) != m_interface)
    {
        return core::error::unsupported;
    }
    if (setup.b_request != k_request_get_ntb_parameters || setup.w_value != 0U)
    {
        return core::error::unsupported;
    }
    const auto err = m_params.encode(data);
    if (err != core::error::ok)
    {
        return err;
    }
    const size_t n = data.size() < ntb_parameters::k_size ? data.size() : ntb_parameters::k_size;
    return n;
}

} // namespace iris::cdc
