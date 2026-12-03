// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file ncm.cpp
/// @brief NCM NTB16/NTB32 codecs, streaming parser, requests and data plane (USB-NCM-001).

#include "iris/class/cdc/ncm.hpp"

#include <algorithm>
#include <array>

namespace iris::cdc
{

// ── file-local ───────────────────────────────────────────────

namespace
{

constexpr uint8_t k_class_out = 0x21U;
constexpr uint8_t k_class_in = 0xA1U;
constexpr uint8_t k_alt_idle = 0U;
constexpr uint8_t k_alt_active = 1U;
constexpr size_t k_min_datagram = bridge::network_interface::k_ethernet_header_bytes;
constexpr size_t k_ntb_input_size_short = 4U;
constexpr size_t k_ntb_input_size_full = 8U;

/// Per-format field widths and signatures; NTB16 and NTB32 are architecturally identical
/// (NCM10 §3.3) and differ only in these quantities.
struct ntb_layout
{
    size_t nth_size;
    size_t ndp_header_size;
    size_t entry_size;
    size_t ndp_min_length;
    size_t ndp_length_multiple;
    uint32_t nth_signature;
    uint32_t ndp_signature_plain;
    uint32_t ndp_signature_crc;
    size_t max_block;
};

constexpr ntb_layout k_layout16{
    nth16::k_size,          8U,     4U, 16U, 4U, k_nth16_signature, k_ndp16_signature_ncm0,
    k_ndp16_signature_ncm1, 0xFFFFU};
constexpr ntb_layout k_layout32{
    nth32::k_size,          16U,        8U, 32U, 8U, k_nth32_signature, k_ndp32_signature_ncm0,
    k_ndp32_signature_ncm1, 0xFFFFFFFFU};

[[nodiscard]] constexpr const ntb_layout& layout_for(const ntb_format format) noexcept
{
    return format == ntb_format::ntb16 ? k_layout16 : k_layout32;
}

[[nodiscard]] constexpr size_t align4(const size_t value) noexcept
{
    return (value + 3U) & ~size_t{3U};
}

/// Header fields common to NTH16 and NTH32 after decoding.
struct nth_view
{
    size_t header_length;
    size_t block_length;
    size_t ndp_index;
};

[[nodiscard]] core::result<nth_view> decode_nth(const std::span<const uint8_t> ntb,
                                                const ntb_format format) noexcept
{
    if (format == ntb_format::ntb16)
    {
        const auto h = nth16::decode(ntb);
        if (!h.has_value())
        {
            return h.err();
        }
        return nth_view{h.value().w_header_length, h.value().w_block_length, h.value().w_ndp_index};
    }
    const auto h = nth32::decode(ntb);
    if (!h.has_value())
    {
        return h.err();
    }
    return nth_view{h.value().w_header_length, h.value().dw_block_length, h.value().dw_ndp_index};
}

/// One decoded NDP header plus the location of its entry table.
struct ndp_view
{
    size_t offset;
    size_t length;
    size_t next;
    bool crc;
};

[[nodiscard]] core::result<ndp_view> decode_ndp_header(const std::span<const uint8_t> block,
                                                       const ntb_layout& layout,
                                                       const nth_view& nth, const size_t offset,
                                                       const ntb_parse_options& options) noexcept
{
    // NCM10 Tables 3-1/3-2: NDPs are 4-byte aligned and lie entirely after the NTH, inside
    // the block.
    if ((offset % 4U) != 0U || offset < nth.header_length || offset >= block.size() ||
        block.size() - offset < layout.ndp_min_length)
    {
        return core::error::malformed;
    }
    wire_reader r{block};
    const uint32_t signature = r.le32(offset);
    const uint16_t length = r.le16(offset + 4U);
    const size_t next = layout.entry_size == 4U ? r.le16(offset + 6U) : r.le32(offset + 8U);
    if (r.status() != core::error::ok)
    {
        return r.status();
    }
    if (signature != layout.ndp_signature_plain && signature != layout.ndp_signature_crc)
    {
        return core::error::malformed;
    }
    const bool crc = signature == layout.ndp_signature_crc;
    if (crc && !options.crc_mode)
    {
        return core::error::unsupported;
    }
    if (length < layout.ndp_min_length || (length % layout.ndp_length_multiple) != 0U ||
        length > block.size() - offset)
    {
        return core::error::malformed;
    }
    return ndp_view{offset, length, next, crc};
}

[[nodiscard]] constexpr bool ranges_overlap(const size_t a_begin, const size_t a_len,
                                            const size_t b_begin, const size_t b_len) noexcept
{
    return a_begin < b_begin + b_len && b_begin < a_begin + a_len;
}

/// Validates or delivers every datagram of one NDP. With @p sink == nullptr it only validates.
[[nodiscard]] core::result<size_t> scan_ndp(const std::span<const uint8_t> block,
                                            const ntb_layout& layout, const nth_view& nth,
                                            const ndp_view& ndp, ntb_datagram_sink sink,
                                            void* context) noexcept
{
    wire_reader r{block};
    const size_t entries = (ndp.length - layout.ndp_header_size) / layout.entry_size;
    const size_t min_length = k_min_datagram + (ndp.crc ? k_ncm_crc_size : 0U);
    size_t delivered = 0U;
    for (size_t i = 0U; i < entries; ++i)
    {
        const size_t off = ndp.offset + layout.ndp_header_size + i * layout.entry_size;
        const size_t index = layout.entry_size == 4U ? r.le16(off) : r.le32(off);
        const size_t length =
            layout.entry_size == 4U ? r.le16(off + 2U) : r.le32(off + layout.entry_size / 2U);
        if (r.status() != core::error::ok)
        {
            return r.status();
        }
        if (ndp_entry_is_null(static_cast<uint32_t>(index), static_cast<uint32_t>(length)))
        {
            return delivered;
        }
        if (index < nth.header_length || index > block.size() || length < min_length ||
            length > block.size() - index || ranges_overlap(index, length, ndp.offset, ndp.length))
        {
            return core::error::malformed;
        }
        std::span<const uint8_t> datagram = block.subspan(index, length);
        if (ndp.crc)
        {
            const size_t payload = length - k_ncm_crc_size;
            wire_reader cr{datagram};
            const uint32_t received = cr.le32(payload);
            if (cr.status() != core::error::ok)
            {
                return cr.status();
            }
            datagram = datagram.first(payload);
            if (crc32_ieee(datagram) != received)
            {
                return core::error::crc_error;
            }
        }
        if (sink != nullptr)
        {
            const auto err = sink(context, datagram);
            if (err != core::error::ok)
            {
                return err;
            }
        }
        ++delivered;
    }
    // NCM10 §3.7: an NDP without a terminating Null entry is discarded.
    return core::error::malformed;
}

/// Places @p frames after the NTH, then a single NDP at the end, and writes both headers.
[[nodiscard]] core::result<size_t> build_ntb(const std::span<uint8_t> out, const ntb_format format,
                                             const uint16_t sequence,
                                             const std::span<const std::span<const uint8_t>> frames,
                                             const bool append_crc) noexcept
{
    const ntb_layout& layout = layout_for(format);
    if (frames.empty() || frames.size() > k_max_ntb_build_datagrams)
    {
        return core::error::invalid_argument;
    }
    std::array<ndp32_datagram, k_max_ntb_build_datagrams> entries{};
    size_t cursor = layout.nth_size;
    for (size_t i = 0U; i < frames.size(); ++i)
    {
        const auto frame = frames[i];
        if (frame.size() < k_min_datagram)
        {
            return core::error::invalid_length;
        }
        const size_t start = align4(cursor);
        const size_t length = frame.size() + (append_crc ? k_ncm_crc_size : 0U);
        if (start > out.size() || length > out.size() - start)
        {
            return core::error::invalid_length;
        }
        std::fill(out.begin() + static_cast<std::ptrdiff_t>(cursor),
                  out.begin() + static_cast<std::ptrdiff_t>(start), uint8_t{0U});
        // pull_bulk_in receives the frame in place; skip the self-copy in that case.
        if (frame.data() != out.data() + start)
        {
            std::copy(frame.begin(), frame.end(), out.begin() + static_cast<std::ptrdiff_t>(start));
        }
        if (append_crc)
        {
            wire_writer w{out};
            w.le32(start + frame.size(), crc32_ieee(frame));
            if (w.status() != core::error::ok)
            {
                return w.status();
            }
        }
        entries[i].index = static_cast<uint32_t>(start);
        entries[i].length = static_cast<uint32_t>(length);
        cursor = start + length;
    }
    const size_t ndp_off = align4(cursor);
    const size_t ndp_len = layout.ndp_header_size + (frames.size() + 1U) * layout.entry_size;
    if (ndp_off > out.size() || ndp_len > out.size() - ndp_off)
    {
        return core::error::invalid_length;
    }
    const size_t total = ndp_off + ndp_len;
    if (total > layout.max_block)
    {
        return core::error::invalid_length;
    }
    std::fill(out.begin() + static_cast<std::ptrdiff_t>(cursor),
              out.begin() + static_cast<std::ptrdiff_t>(ndp_off), uint8_t{0U});

    const uint32_t signature = append_crc ? layout.ndp_signature_crc : layout.ndp_signature_plain;
    core::error err = core::error::ok;
    if (format == ntb_format::ntb16)
    {
        ndp16<k_max_ntb_build_datagrams> ndp{};
        ndp.dw_signature = signature;
        ndp.count = static_cast<uint16_t>(frames.size());
        for (size_t i = 0U; i < frames.size(); ++i)
        {
            ndp.datagrams[i].index = static_cast<uint16_t>(entries[i].index);
            ndp.datagrams[i].length = static_cast<uint16_t>(entries[i].length);
        }
        err = ndp.encode(out.subspan(ndp_off));
        if (err == core::error::ok)
        {
            nth16 hdr{};
            hdr.w_sequence = sequence;
            hdr.w_block_length = static_cast<uint16_t>(total);
            hdr.w_ndp_index = static_cast<uint16_t>(ndp_off);
            err = hdr.encode(out);
        }
    }
    else
    {
        ndp32<k_max_ntb_build_datagrams> ndp{};
        ndp.dw_signature = signature;
        ndp.count = static_cast<uint16_t>(frames.size());
        for (size_t i = 0U; i < frames.size(); ++i)
        {
            ndp.datagrams[i] = entries[i];
        }
        err = ndp.encode(out.subspan(ndp_off));
        if (err == core::error::ok)
        {
            nth32 hdr{};
            hdr.w_sequence = sequence;
            hdr.dw_block_length = static_cast<uint32_t>(total);
            hdr.dw_ndp_index = static_cast<uint32_t>(ndp_off);
            err = hdr.encode(out);
        }
    }
    if (err != core::error::ok)
    {
        return err;
    }
    return total;
}

/// Copies at most @p limit bytes of @p src into @p dst; used for IN requests whose wLength
/// may be shorter than the structure (USB 2.0 §9.3.5).
[[nodiscard]] size_t copy_truncated(const std::span<const uint8_t> src,
                                    const std::span<uint8_t> dst, const size_t limit) noexcept
{
    const size_t n = std::min({src.size(), dst.size(), limit});
    std::copy_n(src.begin(), n, dst.begin());
    return n;
}

} // namespace

// ── transfer headers ─────────────────────────────────────────

core::error nth16::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    wire_writer w{out};
    w.le32(0U, dw_signature);
    w.le16(4U, w_header_length);
    w.le16(6U, w_sequence);
    w.le16(8U, w_block_length);
    w.le16(10U, w_ndp_index);
    return w.status();
}

core::result<nth16> nth16::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    wire_reader r{bytes};
    nth16 out{};
    out.dw_signature = r.le32(0U);
    out.w_header_length = r.le16(4U);
    out.w_sequence = r.le16(6U);
    out.w_block_length = r.le16(8U);
    out.w_ndp_index = r.le16(10U);
    if (r.status() != core::error::ok)
    {
        return r.status();
    }
    if (out.dw_signature != k_nth16_signature || out.w_header_length != k_nth16_header_length)
    {
        return core::error::malformed;
    }
    if ((out.w_ndp_index % 4U) != 0U || out.w_ndp_index < k_nth16_header_length)
    {
        return core::error::malformed;
    }
    if (out.w_block_length != 0U && out.w_block_length < k_nth16_header_length)
    {
        return core::error::malformed;
    }
    return out;
}

core::error nth32::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    wire_writer w{out};
    w.le32(0U, dw_signature);
    w.le16(4U, w_header_length);
    w.le16(6U, w_sequence);
    w.le32(8U, dw_block_length);
    w.le32(12U, dw_ndp_index);
    return w.status();
}

core::result<nth32> nth32::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    wire_reader r{bytes};
    nth32 out{};
    out.dw_signature = r.le32(0U);
    out.w_header_length = r.le16(4U);
    out.w_sequence = r.le16(6U);
    out.dw_block_length = r.le32(8U);
    out.dw_ndp_index = r.le32(12U);
    if (r.status() != core::error::ok)
    {
        return r.status();
    }
    if (out.dw_signature != k_nth32_signature || out.w_header_length != k_nth32_header_length)
    {
        return core::error::malformed;
    }
    if ((out.dw_ndp_index % 4U) != 0U || out.dw_ndp_index < k_nth32_header_length)
    {
        return core::error::malformed;
    }
    if (out.dw_block_length != 0U && out.dw_block_length < k_nth32_header_length)
    {
        return core::error::malformed;
    }
    return out;
}

// ── ntb parameters ───────────────────────────────────────────

core::error ntb_parameters::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    wire_writer w{out};
    w.le16(0U, w_length);
    w.le16(2U, bm_ntb_formats_supported);
    w.le32(4U, dw_ntb_in_max_size);
    w.le16(8U, w_ndp_in_divisor);
    w.le16(10U, w_ndp_in_payload_remainder);
    w.le16(12U, w_ndp_in_alignment);
    w.le16(14U, reserved14);
    w.le32(16U, dw_ntb_out_max_size);
    w.le16(20U, w_ndp_out_divisor);
    w.le16(22U, w_ndp_out_payload_remainder);
    w.le16(24U, w_ndp_out_alignment);
    w.le16(26U, w_ntb_out_max_datagrams);
    return w.status();
}

core::result<ntb_parameters> ntb_parameters::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    wire_reader r{bytes};
    ntb_parameters out{};
    out.w_length = r.le16(0U);
    out.bm_ntb_formats_supported = r.le16(2U);
    out.dw_ntb_in_max_size = r.le32(4U);
    out.w_ndp_in_divisor = r.le16(8U);
    out.w_ndp_in_payload_remainder = r.le16(10U);
    out.w_ndp_in_alignment = r.le16(12U);
    out.reserved14 = r.le16(14U);
    out.dw_ntb_out_max_size = r.le32(16U);
    out.w_ndp_out_divisor = r.le16(20U);
    out.w_ndp_out_payload_remainder = r.le16(22U);
    out.w_ndp_out_alignment = r.le16(24U);
    out.w_ntb_out_max_datagrams = r.le16(26U);
    if (r.status() != core::error::ok)
    {
        return r.status();
    }
    return out;
}

// ── ntb builder ──────────────────────────────────────────────

core::result<size_t> build_ntb16(const std::span<uint8_t> out, const uint16_t sequence,
                                 const std::span<const std::span<const uint8_t>> frames,
                                 const bool append_crc) noexcept
{
    return build_ntb(out, ntb_format::ntb16, sequence, frames, append_crc);
}

core::result<size_t> build_ntb16(const std::span<uint8_t> out, const uint16_t sequence,
                                 const std::span<const uint8_t> frame) noexcept
{
    const std::array<std::span<const uint8_t>, 1U> frames{frame};
    return build_ntb(out, ntb_format::ntb16, sequence, frames, false);
}

core::result<size_t> build_ntb16(std::span<uint8_t> out, uint16_t sequence,
                                 std::span<const uint8_t> frame,
                                 const ntb_parameters& parameters) noexcept
{
    // USB-CDC-NCM-1.0 §3.3: payload follows the Ethernet MAC header.
    const size_t divisor = parameters.w_ndp_out_divisor;
    const size_t remainder = parameters.w_ndp_out_payload_remainder;
    const size_t alignment = parameters.w_ndp_out_alignment;
    if (divisor == 0 || remainder >= divisor || alignment < 4 ||
        (alignment & (alignment - 1U)) != 0)
        return core::error::invalid_argument;
    const size_t start = 12U + (remainder + divisor - (26U % divisor)) % divisor;
    const size_t limit = std::min<size_t>(out.size(), parameters.dw_ntb_out_max_size);
    if (frame.size() < 14 || start > limit || frame.size() > limit - start)
        return core::error::invalid_length;
    const size_t end = start + frame.size();
    const size_t ndp_offset = (end + alignment - 1U) & ~(alignment - 1U);
    constexpr size_t table_size = 16U;
    if (ndp_offset > limit || table_size > limit - ndp_offset || ndp_offset + table_size > 0xFFFFU)
        return core::error::invalid_length;
    const size_t total = ndp_offset + table_size;
    std::fill_n(out.begin(), total, uint8_t{0});
    std::copy(frame.begin(), frame.end(), out.begin() + static_cast<ptrdiff_t>(start));
    ndp16<1U> table{};
    table.count = 1;
    table.datagrams[0] = {static_cast<uint16_t>(start), static_cast<uint16_t>(frame.size())};
    const core::error encoded = table.encode(out.subspan(ndp_offset));
    if (encoded != core::error::ok)
        return encoded;
    nth16 header{};
    header.w_sequence = sequence;
    header.w_block_length = static_cast<uint16_t>(total);
    header.w_ndp_index = static_cast<uint16_t>(ndp_offset);
    const core::error result = header.encode(out);
    if (result != core::error::ok)
        return result;
    return total;
}

core::result<size_t> build_ntb32(const std::span<uint8_t> out, const uint16_t sequence,
                                 const std::span<const std::span<const uint8_t>> frames,
                                 const bool append_crc) noexcept
{
    return build_ntb(out, ntb_format::ntb32, sequence, frames, append_crc);
}

core::result<size_t> build_ntb32(const std::span<uint8_t> out, const uint16_t sequence,
                                 const std::span<const uint8_t> frame) noexcept
{
    const std::array<std::span<const uint8_t>, 1U> frames{frame};
    return build_ntb(out, ntb_format::ntb32, sequence, frames, false);
}

// ── ntb parser ───────────────────────────────────────────────

core::result<size_t> walk_ntb(const std::span<const uint8_t> ntb, const ntb_format format,
                              const ntb_parse_options& options, const ntb_datagram_sink sink,
                              void* const context) noexcept
{
    if (sink == nullptr)
    {
        return core::error::invalid_argument;
    }
    const ntb_layout& layout = layout_for(format);
    const auto nth = decode_nth(ntb, format);
    if (!nth.has_value())
    {
        return nth.err();
    }
    // A zero block length means the transfer's short packet ends the NTB (Tables 3-1/3-2);
    // otherwise never look past either the declared or the received length.
    const size_t declared = nth.value().block_length;
    const size_t effective = declared == 0U ? ntb.size() : std::min(ntb.size(), declared);
    const std::span<const uint8_t> block = ntb.first(effective);

    const size_t max_ndps = std::min(options.max_ndps, k_max_ndp_chain);
    std::array<size_t, k_max_ndp_chain> visited{};
    std::array<size_t, k_max_ndp_chain> visited_length{};
    size_t visited_count = 0U;
    size_t delivered = 0U;
    size_t offset = nth.value().ndp_index;
    while (offset != 0U)
    {
        if (visited_count >= max_ndps)
        {
            return core::error::malformed;
        }
        for (size_t i = 0U; i < visited_count; ++i)
        {
            if (visited[i] == offset)
            {
                return core::error::malformed; // wNextNdpIndex cycle
            }
        }
        const auto ndp = decode_ndp_header(block, layout, nth.value(), offset, options);
        if (!ndp.has_value())
        {
            return ndp.err();
        }
        for (size_t i = 0U; i < visited_count; ++i)
        {
            if (ranges_overlap(offset, ndp.value().length, visited[i], visited_length[i]))
            {
                return core::error::malformed; // NDPs sharing bytes
            }
        }
        visited[visited_count] = offset;
        visited_length[visited_count] = ndp.value().length;
        ++visited_count;
        const auto count = scan_ndp(block, layout, nth.value(), ndp.value(), nullptr, nullptr);
        if (!count.has_value())
        {
            return count.err();
        }
        if (options.max_datagrams != 0U && count.value() > options.max_datagrams - delivered)
        {
            return core::error::overflow;
        }
        const auto sent = scan_ndp(block, layout, nth.value(), ndp.value(), sink, context);
        if (!sent.has_value())
        {
            return sent.err();
        }
        delivered += sent.value();
        offset = ndp.value().next;
    }
    return delivered;
}

core::result<size_t> parse_ntb16_first_datagram(const std::span<const uint8_t> ntb,
                                                const std::span<uint8_t> frame_out,
                                                const ntb_parse_options& options) noexcept
{
    size_t copied = 0U;
    bool found = false;
    auto first = [&](const std::span<const uint8_t> datagram) noexcept -> core::error
    {
        if (found)
        {
            return core::error::ok;
        }
        if (frame_out.size() < datagram.size())
        {
            return core::error::no_buffer;
        }
        std::copy(datagram.begin(), datagram.end(), frame_out.begin());
        copied = datagram.size();
        found = true;
        return core::error::ok;
    };
    const auto walked = for_each_ntb16_datagram(ntb, first, options);
    if (!walked.has_value())
    {
        return walked.err();
    }
    if (!found)
    {
        return core::error::not_found;
    }
    return copied;
}

// ── device ───────────────────────────────────────────────────

ncm_device::ncm_device(bridge::network_interface& net, const ncm_config& config) noexcept
    : m_net(net)
    , m_config(config)
    , m_notifications(config.comm_interface, config.link_speed_bps,
                      link_notification_queue::connect_order::speed_then_connection)
{
    // NCM10 Table 6-3: wLength is fixed and NTB16 support is mandatory.
    m_config.params.w_length = ntb_parameters::k_size;
    m_config.params.bm_ntb_formats_supported =
        static_cast<uint16_t>(m_config.params.bm_ntb_formats_supported | k_ntb_formats_16);
    m_config.params.reserved14 = 0U;
    reset_function();
}

// ── requests ─────────────────────────────────────────────────

core::result<size_t> ncm_device::handle_request(const usb::setup_packet& setup,
                                                const std::span<uint8_t> data) noexcept
{
    if (static_cast<uint8_t>(setup.w_index & 0xFFU) != m_config.comm_interface)
    {
        return core::error::unsupported;
    }
    if (setup.bm_request_type == k_class_in)
    {
        return handle_in(setup, data);
    }
    if (setup.bm_request_type == k_class_out)
    {
        return handle_out(setup, data);
    }
    return core::error::unsupported;
}

core::result<size_t> ncm_device::handle_in(const usb::setup_packet& setup,
                                           const std::span<uint8_t> data) noexcept
{
    const size_t limit = setup.w_length;
    switch (setup.b_request)
    {
        case k_request_get_ntb_parameters:
        {
            if (setup.w_value != 0U)
            {
                return core::error::stall;
            }
            std::array<uint8_t, ntb_parameters::k_size> buf{};
            const auto err = m_config.params.encode(buf);
            if (err != core::error::ok)
            {
                return err;
            }
            return copy_truncated(buf, data, limit);
        }

        case k_request_get_ntb_format:
        {
            if (!ntb32_supported())
            {
                return core::error::unsupported;
            }
            std::array<uint8_t, 2U> buf{};
            wire_writer w{buf};
            w.le16(0U, static_cast<uint16_t>(m_format));
            if (w.status() != core::error::ok)
            {
                return w.status();
            }
            return copy_truncated(buf, data, limit);
        }

        case k_request_get_ntb_input_size:
        {
            std::array<uint8_t, k_ntb_input_size_full> buf{};
            wire_writer w{buf};
            w.le32(0U, m_ntb_in_max_size);
            w.le16(4U, m_ntb_in_max_datagrams);
            w.le16(6U, 0U);
            if (w.status() != core::error::ok)
            {
                return w.status();
            }
            // 6.2.6: never more than 4 bytes unless bmNetworkCapabilities D5 is set.
            const size_t size = (m_config.bm_network_capabilities & k_ncm_cap_ntb_input_8) != 0U
                                    ? k_ntb_input_size_full
                                    : k_ntb_input_size_short;
            return copy_truncated(std::span<const uint8_t>(buf).first(size), data, limit);
        }

        case k_request_get_crc_mode:
        {
            if ((m_config.bm_network_capabilities & k_ncm_cap_crc_mode) == 0U)
            {
                return core::error::unsupported;
            }
            std::array<uint8_t, 2U> buf{};
            wire_writer w{buf};
            w.le16(0U, m_crc_mode ? uint16_t{1U} : uint16_t{0U});
            if (w.status() != core::error::ok)
            {
                return w.status();
            }
            return copy_truncated(buf, data, limit);
        }

        default: return core::error::unsupported;
    }
}

core::result<size_t> ncm_device::handle_out(const usb::setup_packet& setup,
                                            const std::span<const uint8_t> data) noexcept
{
    switch (setup.b_request)
    {
        case k_request_set_ntb_format:
            if (!ntb32_supported())
            {
                return core::error::unsupported;
            }
            // 6.2.5: only while the data interface is idle; unsupported values STALL and leave
            // the format unchanged.
            if (m_data_alt_active || setup.w_length != 0U ||
                setup.w_value > static_cast<uint16_t>(ntb_format::ntb32))
            {
                return core::error::stall;
            }
            m_format = static_cast<ntb_format>(setup.w_value);
            return size_t{0U};

        case k_request_set_ntb_input_size:
        {
            const bool full_allowed =
                (m_config.bm_network_capabilities & k_ncm_cap_ntb_input_8) != 0U;
            const bool length_ok = setup.w_length == k_ntb_input_size_short ||
                                   (full_allowed && setup.w_length == k_ntb_input_size_full);
            if (!length_ok || data.size() < setup.w_length)
            {
                return core::error::stall;
            }
            wire_reader r{data};
            const uint32_t size = r.le32(0U);
            const uint16_t datagrams =
                setup.w_length == k_ntb_input_size_full ? r.le16(4U) : uint16_t{0U};
            if (r.status() != core::error::ok)
            {
                return core::error::stall;
            }
            // 6.2.7 / Table 6-4: at least 2048 and no larger than dwNtbInMaxSize.
            if (size < k_ntb_min_in_size || size > m_config.params.dw_ntb_in_max_size)
            {
                return core::error::stall;
            }
            m_ntb_in_max_size = size;
            m_ntb_in_max_datagrams = datagrams;
            return size_t{0U};
        }

        case k_request_set_crc_mode:
            if ((m_config.bm_network_capabilities & k_ncm_cap_crc_mode) == 0U)
            {
                return core::error::unsupported;
            }
            if (m_data_alt_active || setup.w_length != 0U || setup.w_value > 1U)
            {
                return core::error::stall;
            }
            m_crc_mode = setup.w_value == 1U;
            return size_t{0U};

        default: return core::error::unsupported;
    }
}

core::error ncm_device::on_interface_changed(const uint8_t interface_number,
                                             const uint8_t alternate_setting) noexcept
{
    if (interface_number == m_config.comm_interface && interface_number != m_config.data_interface)
    {
        return alternate_setting == k_alt_idle ? core::error::ok : core::error::invalid_argument;
    }
    if (interface_number != m_config.data_interface)
    {
        return core::error::ok;
    }
    if (alternate_setting > k_alt_active)
    {
        return core::error::invalid_argument;
    }
    if (alternate_setting == k_alt_active)
    {
        const auto err = m_net.link_up();
        if (err != core::error::ok)
        {
            return err;
        }
        m_data_alt_active = true;
        return m_notifications.queue_link_state(true);
    }
    const bool was_active = m_data_alt_active;
    const auto err = m_net.link_down();
    if (err != core::error::ok)
    {
        return err;
    }
    m_data_alt_active = false;
    reset_function();
    return was_active ? m_notifications.queue_link_state(false) : core::error::ok;
}

// ── data plane ───────────────────────────────────────────────

core::result<size_t> ncm_device::feed_bulk_out(const std::span<const uint8_t> ntb) noexcept
{
    if (!m_data_alt_active)
    {
        return core::error::invalid_state;
    }
    if (ntb.size() > m_config.params.dw_ntb_out_max_size)
    {
        return core::error::invalid_length;
    }
    ntb_parse_options options{};
    options.crc_mode = (m_config.bm_network_capabilities & k_ncm_cap_crc_mode) != 0U;
    options.max_datagrams = m_config.params.w_ntb_out_max_datagrams;

    // Validate every datagram first so a bad NTB forwards nothing.
    const size_t max_frame = m_net.max_frame_bytes();
    auto check = [max_frame](const std::span<const uint8_t> frame) noexcept -> core::error
    { return frame.size() > max_frame ? core::error::invalid_length : core::error::ok; };
    const auto validated = m_format == ntb_format::ntb16
                               ? for_each_ntb16_datagram(ntb, check, options)
                               : for_each_ntb32_datagram(ntb, check, options);
    if (!validated.has_value())
    {
        return validated.err();
    }

    bridge::network_interface& net = m_net;
    auto forward = [&net](const std::span<const uint8_t> frame) noexcept -> core::error
    { return net.send_frame(frame); };
    return m_format == ntb_format::ntb16 ? for_each_ntb16_datagram(ntb, forward, options)
                                         : for_each_ntb32_datagram(ntb, forward, options);
}

core::result<size_t> ncm_device::pull_bulk_in(const std::span<uint8_t> out) noexcept
{
    if (!m_data_alt_active)
    {
        return core::error::invalid_state;
    }
    const ntb_layout& layout = layout_for(m_format);
    const size_t budget = std::min(out.size(), static_cast<size_t>(m_ntb_in_max_size));
    const size_t crc = m_crc_mode ? k_ncm_crc_size : 0U;
    const size_t ndp_len = layout.ndp_header_size + 2U * layout.entry_size;
    // Worst case: max frame + CRC + up to 3 alignment bytes before the NDP.
    const size_t overhead = layout.nth_size + crc + 3U + ndp_len;
    const size_t max_frame = m_net.max_frame_bytes();
    if (budget < overhead || budget - overhead < max_frame)
    {
        return core::error::no_buffer;
    }

    // Receive in place right after the NTH so no intermediate frame buffer is needed.
    const auto frame_area = out.subspan(layout.nth_size, max_frame);
    const auto polled = m_net.poll_rx(frame_area);
    if (!polled.has_value())
    {
        return polled.err();
    }
    const size_t frame_len = polled.value();
    if (frame_len < k_min_datagram || frame_len > max_frame)
    {
        return core::error::invalid_length;
    }
    const auto frame = std::span<const uint8_t>(frame_area.data(), frame_len);
    const std::array<std::span<const uint8_t>, 1U> frames{frame};
    const auto built = build_ntb(out.first(budget), m_format, m_in_sequence, frames, m_crc_mode);
    if (!built.has_value())
    {
        return built.err();
    }
    m_in_sequence = static_cast<uint16_t>(m_in_sequence + 1U);
    return built.value();
}

// ── notifications ────────────────────────────────────────────

core::result<size_t> ncm_device::pop_notification(const std::span<uint8_t> out) noexcept
{
    return m_notifications.pop(out);
}

// ── private helpers ──────────────────────────────────────────

bool ncm_device::ntb32_supported() const noexcept
{
    return (m_config.params.bm_ntb_formats_supported & k_ntb_formats_32) != 0U;
}

void ncm_device::reset_function() noexcept
{
    // NCM10 §7.2: alternate setting 0 restores every negotiated parameter.
    m_format = ntb_format::ntb16;
    m_ntb_in_max_size = m_config.params.dw_ntb_in_max_size;
    m_ntb_in_max_datagrams = 0U;
    m_in_sequence = 0U;
    m_crc_mode = false;
}

} // namespace iris::cdc
