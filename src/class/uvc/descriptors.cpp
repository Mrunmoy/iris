// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file descriptors.cpp
/// @brief UVC descriptor codecs (USB-UVC-001).

#include "iris/class/uvc/descriptors.hpp"

#include "iris/core/byte_order.hpp"

namespace iris::uvc
{
namespace
{

[[nodiscard]] core::error write_cs_header(std::span<uint8_t> out, const uint8_t length,
                                          const uint8_t subtype) noexcept
{
    if (out.size() < length)
    {
        return core::error::invalid_length;
    }
    out[0] = length;
    out[1] = k_cs_interface;
    out[2] = subtype;
    return core::error::ok;
}

[[nodiscard]] core::error check_cs_header(std::span<const uint8_t> bytes, const uint8_t length,
                                          const uint8_t subtype) noexcept
{
    if (bytes.size() < length)
    {
        return core::error::invalid_length;
    }
    if (bytes[0] != length || bytes[1] != k_cs_interface || bytes[2] != subtype)
    {
        return core::error::malformed;
    }
    return core::error::ok;
}

[[nodiscard]] core::error encode_frame_common(std::span<uint8_t> out, const uint8_t subtype,
                                              const uint8_t frame_index, const uint8_t caps,
                                              const uint16_t width, const uint16_t height,
                                              const uint32_t min_br, const uint32_t max_br,
                                              const uint32_t max_buf, const uint32_t def_iv,
                                              const uint32_t interval) noexcept
{
    constexpr size_t k_size = 30U;
    const auto err = write_cs_header(out, static_cast<uint8_t>(k_size), subtype);
    if (err != core::error::ok)
    {
        return err;
    }
    out[3] = frame_index;
    out[4] = caps;
    if (const auto e = core::store_le16(out, 5U, width); e != core::error::ok)
    {
        return e;
    }
    if (const auto e = core::store_le16(out, 7U, height); e != core::error::ok)
    {
        return e;
    }
    if (const auto e = core::store_le32(out, 9U, min_br); e != core::error::ok)
    {
        return e;
    }
    if (const auto e = core::store_le32(out, 13U, max_br); e != core::error::ok)
    {
        return e;
    }
    if (const auto e = core::store_le32(out, 17U, max_buf); e != core::error::ok)
    {
        return e;
    }
    if (const auto e = core::store_le32(out, 21U, def_iv); e != core::error::ok)
    {
        return e;
    }
    out[25] = 1U; // one discrete interval
    return core::store_le32(out, 26U, interval);
}

struct frame_fields
{
    uint8_t frame_index{0U};
    uint8_t caps{0U};
    uint16_t width{0U};
    uint16_t height{0U};
    uint32_t min_br{0U};
    uint32_t max_br{0U};
    uint32_t max_buf{0U};
    uint32_t def_iv{0U};
    uint32_t interval{0U};
};

[[nodiscard]] core::result<frame_fields> decode_frame_common(std::span<const uint8_t> bytes,
                                                             const uint8_t subtype) noexcept
{
    constexpr size_t k_size = 30U;
    const auto err = check_cs_header(bytes, static_cast<uint8_t>(k_size), subtype);
    if (err != core::error::ok)
    {
        return err;
    }
    if (bytes[25] != 1U)
    {
        return core::error::malformed;
    }
    const auto w = core::load_le16(bytes, 5U);
    const auto h = core::load_le16(bytes, 7U);
    const auto min_br = core::load_le32(bytes, 9U);
    const auto max_br = core::load_le32(bytes, 13U);
    const auto max_buf = core::load_le32(bytes, 17U);
    const auto def_iv = core::load_le32(bytes, 21U);
    const auto iv = core::load_le32(bytes, 26U);
    if (!w.has_value() || !h.has_value() || !min_br.has_value() || !max_br.has_value() ||
        !max_buf.has_value() || !def_iv.has_value() || !iv.has_value())
    {
        return core::error::invalid_length;
    }
    frame_fields out{};
    out.frame_index = bytes[3];
    out.caps = bytes[4];
    out.width = w.value();
    out.height = h.value();
    out.min_br = min_br.value();
    out.max_br = max_br.value();
    out.max_buf = max_buf.value();
    out.def_iv = def_iv.value();
    out.interval = iv.value();
    return out;
}

} // namespace

core::error vc_header_descriptor::encode(const std::span<uint8_t> out) const noexcept
{
    const auto err = write_cs_header(out, static_cast<uint8_t>(k_size),
                                     static_cast<uint8_t>(vc_subtype::header));
    if (err != core::error::ok)
    {
        return err;
    }
    if (const auto e = core::store_le16(out, 3U, bcd_uvc); e != core::error::ok)
    {
        return e;
    }
    if (const auto e = core::store_le16(out, 5U, w_total_length); e != core::error::ok)
    {
        return e;
    }
    if (const auto e = core::store_le32(out, 7U, dw_clock_frequency); e != core::error::ok)
    {
        return e;
    }
    out[11] = b_in_collection;
    out[12] = ba_interface_nr;
    return core::error::ok;
}

core::result<vc_header_descriptor>
vc_header_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    const auto err = check_cs_header(bytes, static_cast<uint8_t>(k_size),
                                     static_cast<uint8_t>(vc_subtype::header));
    if (err != core::error::ok)
    {
        return err;
    }
    const auto bcd = core::load_le16(bytes, 3U);
    const auto total = core::load_le16(bytes, 5U);
    const auto clock = core::load_le32(bytes, 7U);
    if (!bcd.has_value() || !total.has_value() || !clock.has_value())
    {
        return core::error::invalid_length;
    }
    vc_header_descriptor out{};
    out.bcd_uvc = bcd.value();
    out.w_total_length = total.value();
    out.dw_clock_frequency = clock.value();
    out.b_in_collection = bytes[11];
    out.ba_interface_nr = bytes[12];
    return out;
}

core::error camera_terminal_descriptor::encode(const std::span<uint8_t> out) const noexcept
{
    const auto err = write_cs_header(out, static_cast<uint8_t>(k_size),
                                     static_cast<uint8_t>(vc_subtype::input_terminal));
    if (err != core::error::ok)
    {
        return err;
    }
    out[3] = b_terminal_id;
    if (const auto e = core::store_le16(out, 4U, k_itt_camera); e != core::error::ok)
    {
        return e;
    }
    out[6] = b_assoc_terminal;
    out[7] = i_terminal;
    if (const auto e = core::store_le16(out, 8U, w_objective_focal_length_min);
        e != core::error::ok)
    {
        return e;
    }
    if (const auto e = core::store_le16(out, 10U, w_objective_focal_length_max);
        e != core::error::ok)
    {
        return e;
    }
    if (const auto e = core::store_le16(out, 12U, w_ocular_focal_length); e != core::error::ok)
    {
        return e;
    }
    out[14] = 3U;
    out[15] = bm_controls[0];
    out[16] = bm_controls[1];
    out[17] = bm_controls[2];
    return core::error::ok;
}

core::result<camera_terminal_descriptor>
camera_terminal_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    const auto err = check_cs_header(bytes, static_cast<uint8_t>(k_size),
                                     static_cast<uint8_t>(vc_subtype::input_terminal));
    if (err != core::error::ok)
    {
        return err;
    }
    const auto term = core::load_le16(bytes, 4U);
    if (!term.has_value() || term.value() != k_itt_camera || bytes[14] != 3U)
    {
        return core::error::malformed;
    }
    const auto lmin = core::load_le16(bytes, 8U);
    const auto lmax = core::load_le16(bytes, 10U);
    const auto loc = core::load_le16(bytes, 12U);
    if (!lmin.has_value() || !lmax.has_value() || !loc.has_value())
    {
        return core::error::invalid_length;
    }
    camera_terminal_descriptor out{};
    out.b_terminal_id = bytes[3];
    out.b_assoc_terminal = bytes[6];
    out.i_terminal = bytes[7];
    out.w_objective_focal_length_min = lmin.value();
    out.w_objective_focal_length_max = lmax.value();
    out.w_ocular_focal_length = loc.value();
    out.bm_controls = {bytes[15], bytes[16], bytes[17]};
    return out;
}

core::error processing_unit_descriptor::encode(const std::span<uint8_t> out) const noexcept
{
    const auto err = write_cs_header(out, static_cast<uint8_t>(k_size),
                                     static_cast<uint8_t>(vc_subtype::processing_unit));
    if (err != core::error::ok)
    {
        return err;
    }
    out[3] = b_unit_id;
    out[4] = b_source_id;
    if (const auto e = core::store_le16(out, 5U, w_max_multiplier); e != core::error::ok)
    {
        return e;
    }
    out[7] = 3U;
    out[8] = bm_controls[0];
    out[9] = bm_controls[1];
    out[10] = bm_controls[2];
    out[11] = i_processing;
    out[12] = bm_video_standards;
    return core::error::ok;
}

core::result<processing_unit_descriptor>
processing_unit_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    const auto err = check_cs_header(bytes, static_cast<uint8_t>(k_size),
                                     static_cast<uint8_t>(vc_subtype::processing_unit));
    if (err != core::error::ok)
    {
        return err;
    }
    if (bytes[7] != 3U)
    {
        return core::error::malformed;
    }
    const auto mult = core::load_le16(bytes, 5U);
    if (!mult.has_value())
    {
        return core::error::invalid_length;
    }
    processing_unit_descriptor out{};
    out.b_unit_id = bytes[3];
    out.b_source_id = bytes[4];
    out.w_max_multiplier = mult.value();
    out.bm_controls = {bytes[8], bytes[9], bytes[10]};
    out.i_processing = bytes[11];
    out.bm_video_standards = bytes[12];
    return out;
}

core::error output_terminal_descriptor::encode(const std::span<uint8_t> out) const noexcept
{
    const auto err = write_cs_header(out, static_cast<uint8_t>(k_size),
                                     static_cast<uint8_t>(vc_subtype::output_terminal));
    if (err != core::error::ok)
    {
        return err;
    }
    out[3] = b_terminal_id;
    if (const auto e = core::store_le16(out, 4U, w_terminal_type); e != core::error::ok)
    {
        return e;
    }
    out[6] = b_assoc_terminal;
    out[7] = b_source_id;
    out[8] = i_terminal;
    return core::error::ok;
}

core::result<output_terminal_descriptor>
output_terminal_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    const auto err = check_cs_header(bytes, static_cast<uint8_t>(k_size),
                                     static_cast<uint8_t>(vc_subtype::output_terminal));
    if (err != core::error::ok)
    {
        return err;
    }
    const auto term = core::load_le16(bytes, 4U);
    if (!term.has_value())
    {
        return core::error::invalid_length;
    }
    output_terminal_descriptor out{};
    out.b_terminal_id = bytes[3];
    out.w_terminal_type = term.value();
    out.b_assoc_terminal = bytes[6];
    out.b_source_id = bytes[7];
    out.i_terminal = bytes[8];
    return out;
}

core::error format_uncompressed_descriptor::encode(const std::span<uint8_t> out) const noexcept
{
    const auto err = write_cs_header(out, static_cast<uint8_t>(k_size),
                                     static_cast<uint8_t>(vs_subtype::format_uncompressed));
    if (err != core::error::ok)
    {
        return err;
    }
    out[3] = b_format_index;
    out[4] = b_num_frame_descriptors;
    for (size_t i = 0U; i < guid_format.size(); ++i)
    {
        out[5U + i] = guid_format[i];
    }
    out[21] = b_bits_per_pixel;
    out[22] = b_default_frame_index;
    out[23] = b_aspect_ratio_x;
    out[24] = b_aspect_ratio_y;
    out[25] = bm_interlace_flags;
    out[26] = b_copy_protect;
    return core::error::ok;
}

core::result<format_uncompressed_descriptor>
format_uncompressed_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    const auto err = check_cs_header(bytes, static_cast<uint8_t>(k_size),
                                     static_cast<uint8_t>(vs_subtype::format_uncompressed));
    if (err != core::error::ok)
    {
        return err;
    }
    format_uncompressed_descriptor out{};
    out.b_format_index = bytes[3];
    out.b_num_frame_descriptors = bytes[4];
    for (size_t i = 0U; i < out.guid_format.size(); ++i)
    {
        out.guid_format[i] = bytes[5U + i];
    }
    out.b_bits_per_pixel = bytes[21];
    out.b_default_frame_index = bytes[22];
    out.b_aspect_ratio_x = bytes[23];
    out.b_aspect_ratio_y = bytes[24];
    out.bm_interlace_flags = bytes[25];
    out.b_copy_protect = bytes[26];
    return out;
}

core::error frame_uncompressed_descriptor::encode(const std::span<uint8_t> out) const noexcept
{
    return encode_frame_common(out, static_cast<uint8_t>(vs_subtype::frame_uncompressed),
                               b_frame_index, bm_capabilities, w_width, w_height, dw_min_bit_rate,
                               dw_max_bit_rate, dw_max_video_frame_buffer_size,
                               dw_default_frame_interval, dw_frame_interval);
}

core::result<frame_uncompressed_descriptor>
frame_uncompressed_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    const auto fields =
        decode_frame_common(bytes, static_cast<uint8_t>(vs_subtype::frame_uncompressed));
    if (!fields.has_value())
    {
        return fields.err();
    }
    frame_uncompressed_descriptor out{};
    out.b_frame_index = fields.value().frame_index;
    out.bm_capabilities = fields.value().caps;
    out.w_width = fields.value().width;
    out.w_height = fields.value().height;
    out.dw_min_bit_rate = fields.value().min_br;
    out.dw_max_bit_rate = fields.value().max_br;
    out.dw_max_video_frame_buffer_size = fields.value().max_buf;
    out.dw_default_frame_interval = fields.value().def_iv;
    out.dw_frame_interval = fields.value().interval;
    return out;
}

core::error format_mjpeg_descriptor::encode(const std::span<uint8_t> out) const noexcept
{
    const auto err = write_cs_header(out, static_cast<uint8_t>(k_size),
                                     static_cast<uint8_t>(vs_subtype::format_mjpeg));
    if (err != core::error::ok)
    {
        return err;
    }
    out[3] = b_format_index;
    out[4] = b_num_frame_descriptors;
    out[5] = bm_flags;
    out[6] = b_default_frame_index;
    out[7] = b_aspect_ratio_x;
    out[8] = b_aspect_ratio_y;
    out[9] = bm_interlace_flags;
    out[10] = b_copy_protect;
    return core::error::ok;
}

core::result<format_mjpeg_descriptor>
format_mjpeg_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    const auto err = check_cs_header(bytes, static_cast<uint8_t>(k_size),
                                     static_cast<uint8_t>(vs_subtype::format_mjpeg));
    if (err != core::error::ok)
    {
        return err;
    }
    format_mjpeg_descriptor out{};
    out.b_format_index = bytes[3];
    out.b_num_frame_descriptors = bytes[4];
    out.bm_flags = bytes[5];
    out.b_default_frame_index = bytes[6];
    out.b_aspect_ratio_x = bytes[7];
    out.b_aspect_ratio_y = bytes[8];
    out.bm_interlace_flags = bytes[9];
    out.b_copy_protect = bytes[10];
    return out;
}

core::error frame_mjpeg_descriptor::encode(const std::span<uint8_t> out) const noexcept
{
    return encode_frame_common(out, static_cast<uint8_t>(vs_subtype::frame_mjpeg), b_frame_index,
                               bm_capabilities, w_width, w_height, dw_min_bit_rate, dw_max_bit_rate,
                               dw_max_video_frame_buffer_size, dw_default_frame_interval,
                               dw_frame_interval);
}

core::result<frame_mjpeg_descriptor>
frame_mjpeg_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    const auto fields = decode_frame_common(bytes, static_cast<uint8_t>(vs_subtype::frame_mjpeg));
    if (!fields.has_value())
    {
        return fields.err();
    }
    frame_mjpeg_descriptor out{};
    out.b_frame_index = fields.value().frame_index;
    out.bm_capabilities = fields.value().caps;
    out.w_width = fields.value().width;
    out.w_height = fields.value().height;
    out.dw_min_bit_rate = fields.value().min_br;
    out.dw_max_bit_rate = fields.value().max_br;
    out.dw_max_video_frame_buffer_size = fields.value().max_buf;
    out.dw_default_frame_interval = fields.value().def_iv;
    out.dw_frame_interval = fields.value().interval;
    return out;
}

} // namespace iris::uvc
