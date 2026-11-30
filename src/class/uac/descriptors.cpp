// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file descriptors.cpp
/// @brief UAC descriptor codecs (USB-UAC-001).

#include "iris/class/uac/descriptors.hpp"

#include "iris/core/byte_order.hpp"

namespace iris::uac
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

[[nodiscard]] core::error store_le24(std::span<uint8_t> out, const size_t offset,
                                     const uint32_t value) noexcept
{
    if (offset > out.size() || out.size() - offset < 3U || (value & 0xFF000000U) != 0U)
    {
        return core::error::invalid_length;
    }
    out[offset] = static_cast<uint8_t>(value);
    out[offset + 1U] = static_cast<uint8_t>(value >> 8U);
    out[offset + 2U] = static_cast<uint8_t>(value >> 16U);
    return core::error::ok;
}

[[nodiscard]] core::result<uint32_t> load_le24(std::span<const uint8_t> bytes,
                                               const size_t offset) noexcept
{
    if (offset > bytes.size() || bytes.size() - offset < 3U)
    {
        return core::error::invalid_length;
    }
    const uint32_t value = static_cast<uint32_t>(bytes[offset]) |
                           (static_cast<uint32_t>(bytes[offset + 1U]) << 8U) |
                           (static_cast<uint32_t>(bytes[offset + 2U]) << 16U);
    return value;
}

} // namespace

core::error ac_header_descriptor_uac1::encode(const std::span<uint8_t> out) const noexcept
{
    const auto err = write_cs_header(out, static_cast<uint8_t>(k_size),
                                     static_cast<uint8_t>(ac_subtype::header));
    if (err != core::error::ok)
    {
        return err;
    }
    if (const auto e = core::store_le16(out, 3U, bcd_adc); e != core::error::ok)
    {
        return e;
    }
    if (const auto e = core::store_le16(out, 5U, w_total_length); e != core::error::ok)
    {
        return e;
    }
    out[7] = b_in_collection;
    out[8] = ba_interface_nr;
    return core::error::ok;
}

core::result<ac_header_descriptor_uac1>
ac_header_descriptor_uac1::decode(const std::span<const uint8_t> bytes) noexcept
{
    const auto err = check_cs_header(bytes, static_cast<uint8_t>(k_size),
                                     static_cast<uint8_t>(ac_subtype::header));
    if (err != core::error::ok)
    {
        return err;
    }
    const auto bcd = core::load_le16(bytes, 3U);
    const auto total = core::load_le16(bytes, 5U);
    if (!bcd.has_value() || !total.has_value())
    {
        return core::error::invalid_length;
    }
    ac_header_descriptor_uac1 out{};
    out.bcd_adc = bcd.value();
    out.w_total_length = total.value();
    out.b_in_collection = bytes[7];
    out.ba_interface_nr = bytes[8];
    return out;
}

core::error input_terminal_descriptor::encode(const std::span<uint8_t> out) const noexcept
{
    const auto err = write_cs_header(out, static_cast<uint8_t>(k_size),
                                     static_cast<uint8_t>(ac_subtype::input_terminal));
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
    out[7] = b_nr_channels;
    if (const auto e = core::store_le16(out, 8U, w_channel_config); e != core::error::ok)
    {
        return e;
    }
    out[10] = i_channel_names;
    out[11] = i_terminal;
    return core::error::ok;
}

core::result<input_terminal_descriptor>
input_terminal_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    const auto err = check_cs_header(bytes, static_cast<uint8_t>(k_size),
                                     static_cast<uint8_t>(ac_subtype::input_terminal));
    if (err != core::error::ok)
    {
        return err;
    }
    const auto term = core::load_le16(bytes, 4U);
    const auto cfg = core::load_le16(bytes, 8U);
    if (!term.has_value() || !cfg.has_value())
    {
        return core::error::invalid_length;
    }
    input_terminal_descriptor out{};
    out.b_terminal_id = bytes[3];
    out.w_terminal_type = term.value();
    out.b_assoc_terminal = bytes[6];
    out.b_nr_channels = bytes[7];
    out.w_channel_config = cfg.value();
    out.i_channel_names = bytes[10];
    out.i_terminal = bytes[11];
    return out;
}

core::error output_terminal_descriptor::encode(const std::span<uint8_t> out) const noexcept
{
    const auto err = write_cs_header(out, static_cast<uint8_t>(k_size),
                                     static_cast<uint8_t>(ac_subtype::output_terminal));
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
                                     static_cast<uint8_t>(ac_subtype::output_terminal));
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

core::error feature_unit_descriptor_uac1::encode(const std::span<uint8_t> out) const noexcept
{
    const auto err = write_cs_header(out, static_cast<uint8_t>(k_size),
                                     static_cast<uint8_t>(ac_subtype::feature_unit));
    if (err != core::error::ok)
    {
        return err;
    }
    out[3] = b_unit_id;
    out[4] = b_source_id;
    out[5] = k_control_size;
    out[6] = bma_controls_master;
    out[7] = bma_controls_ch1;
    out[8] = i_feature;
    return core::error::ok;
}

core::result<feature_unit_descriptor_uac1>
feature_unit_descriptor_uac1::decode(const std::span<const uint8_t> bytes) noexcept
{
    const auto err = check_cs_header(bytes, static_cast<uint8_t>(k_size),
                                     static_cast<uint8_t>(ac_subtype::feature_unit));
    if (err != core::error::ok)
    {
        return err;
    }
    if (bytes[5] != k_control_size)
    {
        return core::error::malformed;
    }
    feature_unit_descriptor_uac1 out{};
    out.b_unit_id = bytes[3];
    out.b_source_id = bytes[4];
    out.bma_controls_master = bytes[6];
    out.bma_controls_ch1 = bytes[7];
    out.i_feature = bytes[8];
    return out;
}

core::error clock_source_descriptor::encode(const std::span<uint8_t> out) const noexcept
{
    const auto err = write_cs_header(out, static_cast<uint8_t>(k_size),
                                     static_cast<uint8_t>(ac_subtype::clock_source));
    if (err != core::error::ok)
    {
        return err;
    }
    out[3] = b_clock_id;
    out[4] = bm_attributes;
    out[5] = bm_controls;
    out[6] = b_assoc_terminal;
    out[7] = i_clock_source;
    return core::error::ok;
}

core::result<clock_source_descriptor>
clock_source_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    const auto err = check_cs_header(bytes, static_cast<uint8_t>(k_size),
                                     static_cast<uint8_t>(ac_subtype::clock_source));
    if (err != core::error::ok)
    {
        return err;
    }
    clock_source_descriptor out{};
    out.b_clock_id = bytes[3];
    out.bm_attributes = bytes[4];
    out.bm_controls = bytes[5];
    out.b_assoc_terminal = bytes[6];
    out.i_clock_source = bytes[7];
    return out;
}

core::error as_general_descriptor_uac1::encode(const std::span<uint8_t> out) const noexcept
{
    const auto err = write_cs_header(out, static_cast<uint8_t>(k_size),
                                     static_cast<uint8_t>(as_subtype::general));
    if (err != core::error::ok)
    {
        return err;
    }
    out[3] = b_terminal_link;
    out[4] = b_delay;
    return core::store_le16(out, 5U, w_format_tag);
}

core::result<as_general_descriptor_uac1>
as_general_descriptor_uac1::decode(const std::span<const uint8_t> bytes) noexcept
{
    const auto err = check_cs_header(bytes, static_cast<uint8_t>(k_size),
                                     static_cast<uint8_t>(as_subtype::general));
    if (err != core::error::ok)
    {
        return err;
    }
    const auto tag = core::load_le16(bytes, 5U);
    if (!tag.has_value())
    {
        return core::error::invalid_length;
    }
    as_general_descriptor_uac1 out{};
    out.b_terminal_link = bytes[3];
    out.b_delay = bytes[4];
    out.w_format_tag = tag.value();
    return out;
}

core::error type_i_format_descriptor::encode(const std::span<uint8_t> out) const noexcept
{
    const auto err = write_cs_header(out, static_cast<uint8_t>(k_size),
                                     static_cast<uint8_t>(as_subtype::format_type));
    if (err != core::error::ok)
    {
        return err;
    }
    out[3] = k_format_type_i;
    out[4] = b_nr_channels;
    out[5] = b_subframe_size;
    out[6] = b_bit_resolution;
    out[7] = 1U; // one discrete frequency
    return store_le24(out, 8U, t_sam_freq);
}

core::result<type_i_format_descriptor>
type_i_format_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    const auto err = check_cs_header(bytes, static_cast<uint8_t>(k_size),
                                     static_cast<uint8_t>(as_subtype::format_type));
    if (err != core::error::ok)
    {
        return err;
    }
    if (bytes[3] != k_format_type_i || bytes[7] != 1U)
    {
        return core::error::malformed;
    }
    const auto freq = load_le24(bytes, 8U);
    if (!freq.has_value())
    {
        return core::error::invalid_length;
    }
    type_i_format_descriptor out{};
    out.b_nr_channels = bytes[4];
    out.b_subframe_size = bytes[5];
    out.b_bit_resolution = bytes[6];
    out.t_sam_freq = freq.value();
    return out;
}

bool has_zero_bandwidth_alt0_pattern(const std::span<const as_alternate_setting_info> alts) noexcept
{
    bool saw_alt0_zb = false;
    bool saw_active = false;
    for (const as_alternate_setting_info& alt : alts)
    {
        if (alt.alternate_setting == 0U && alt.num_endpoints == 0U)
        {
            saw_alt0_zb = true;
        }
        if (alt.alternate_setting != 0U && alt.num_endpoints >= 1U)
        {
            saw_active = true;
        }
    }
    return saw_alt0_zb && saw_active;
}

} // namespace iris::uac
