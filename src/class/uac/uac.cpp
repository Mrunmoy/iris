// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file uac.cpp
/// @brief UAC controls and explicit feedback (USB-UAC-002).

#include "iris/class/uac/uac.hpp"

#include "iris/core/byte_order.hpp"

namespace iris::uac
{
namespace
{

[[nodiscard]] uint8_t control_selector(const usb::setup_packet& setup) noexcept
{
    return static_cast<uint8_t>((setup.w_value >> 8U) & 0xFFU);
}

[[nodiscard]] bool is_interface_class_out(const usb::setup_packet& setup) noexcept
{
    return setup.bm_request_type == 0x21U;
}

[[nodiscard]] bool is_interface_class_in(const usb::setup_packet& setup) noexcept
{
    return setup.bm_request_type == 0xA1U;
}

[[nodiscard]] core::error write_i16(std::span<uint8_t> data, const int16_t value) noexcept
{
    if (data.size() < 2U)
    {
        return core::error::invalid_length;
    }
    return core::store_le16(data, 0U, static_cast<uint16_t>(value));
}

[[nodiscard]] core::result<int16_t> read_i16(std::span<const uint8_t> data) noexcept
{
    const auto v = core::load_le16(data, 0U);
    if (!v.has_value())
    {
        return core::error::invalid_length;
    }
    return static_cast<int16_t>(v.value());
}

} // namespace

core::result<size_t>
feature_unit_controls_uac1::handle_request(const usb::setup_packet& setup,
                                           const std::span<uint8_t> data) noexcept
{
    const uint8_t cs = control_selector(setup);
    if (cs == k_fu_mute_control)
    {
        if (setup.b_request == k_uac1_get_cur && is_interface_class_in(setup))
        {
            if (data.empty())
            {
                return core::error::invalid_length;
            }
            data[0] = mute ? 1U : 0U;
            return size_t{1U};
        }
        if (setup.b_request == k_uac1_set_cur && is_interface_class_out(setup))
        {
            if (data.empty())
            {
                return core::error::invalid_length;
            }
            mute = data[0] != 0U;
            return size_t{0U};
        }
        return core::error::stall;
    }
    if (cs == k_fu_volume_control)
    {
        if (!is_interface_class_in(setup) &&
            !(setup.b_request == k_uac1_set_cur && is_interface_class_out(setup)))
        {
            return core::error::stall;
        }
        switch (setup.b_request)
        {
            case k_uac1_get_cur:
                if (const auto e = write_i16(data, volume_cur); e != core::error::ok)
                {
                    return e;
                }
                return size_t{2U};
            case k_uac1_get_min:
                if (const auto e = write_i16(data, volume_min); e != core::error::ok)
                {
                    return e;
                }
                return size_t{2U};
            case k_uac1_get_max:
                if (const auto e = write_i16(data, volume_max); e != core::error::ok)
                {
                    return e;
                }
                return size_t{2U};
            case k_uac1_get_res:
                if (const auto e = write_i16(data, volume_res); e != core::error::ok)
                {
                    return e;
                }
                return size_t{2U};
            case k_uac1_set_cur:
            {
                const auto v = read_i16(data);
                if (!v.has_value())
                {
                    return v.err();
                }
                volume_cur = v.value();
                return size_t{0U};
            }
            default: return core::error::stall;
        }
    }
    return core::error::unsupported;
}

core::result<size_t>
feature_unit_controls_uac2::handle_request(const usb::setup_packet& setup,
                                           const std::span<uint8_t> data) noexcept
{
    const uint8_t cs = control_selector(setup);
    if (cs == k_fu_mute_control)
    {
        if (setup.b_request != k_uac2_cur)
        {
            return core::error::stall;
        }
        if (is_interface_class_in(setup))
        {
            if (data.empty())
            {
                return core::error::invalid_length;
            }
            data[0] = mute ? 1U : 0U;
            return size_t{1U};
        }
        if (is_interface_class_out(setup))
        {
            if (data.empty())
            {
                return core::error::invalid_length;
            }
            mute = data[0] != 0U;
            return size_t{0U};
        }
        return core::error::stall;
    }
    if (cs == k_fu_volume_control)
    {
        if (setup.b_request == k_uac2_cur)
        {
            if (is_interface_class_in(setup))
            {
                if (const auto e = write_i16(data, volume_cur); e != core::error::ok)
                {
                    return e;
                }
                return size_t{2U};
            }
            if (is_interface_class_out(setup))
            {
                const auto v = read_i16(data);
                if (!v.has_value())
                {
                    return v.err();
                }
                volume_cur = v.value();
                return size_t{0U};
            }
        }
        if (setup.b_request == k_uac2_range && is_interface_class_in(setup))
        {
            // Layout 2 RANGE: wNumSubRanges (2) + one triplet of MIN/MAX/RES (2 each) = 8.
            if (data.size() < 8U)
            {
                return core::error::invalid_length;
            }
            if (const auto e = core::store_le16(data, 0U, 1U); e != core::error::ok)
            {
                return e;
            }
            if (const auto e = write_i16(data.subspan(2U), volume_min); e != core::error::ok)
            {
                return e;
            }
            if (const auto e = write_i16(data.subspan(4U), volume_max); e != core::error::ok)
            {
                return e;
            }
            if (const auto e = write_i16(data.subspan(6U), volume_res); e != core::error::ok)
            {
                return e;
            }
            return size_t{8U};
        }
        return core::error::stall;
    }
    return core::error::unsupported;
}

core::result<size_t> clock_source_controls::handle_request(const usb::setup_packet& setup,
                                                           const std::span<uint8_t> data) noexcept
{
    if (control_selector(setup) != k_cs_sam_freq_control)
    {
        return core::error::unsupported;
    }
    if (setup.b_request == k_uac2_cur)
    {
        if (is_interface_class_in(setup))
        {
            if (const auto e = core::store_le32(data, 0U, sample_freq_cur); e != core::error::ok)
            {
                return e;
            }
            return size_t{4U};
        }
        if (is_interface_class_out(setup))
        {
            const auto v = core::load_le32(data, 0U);
            if (!v.has_value())
            {
                return core::error::invalid_length;
            }
            sample_freq_cur = v.value();
            return size_t{0U};
        }
    }
    if (setup.b_request == k_uac2_range && is_interface_class_in(setup))
    {
        // Layout 3 RANGE: wNumSubRanges (2) + MIN/MAX/RES (4 each) = 14.
        if (data.size() < 14U)
        {
            return core::error::invalid_length;
        }
        if (const auto e = core::store_le16(data, 0U, 1U); e != core::error::ok)
        {
            return e;
        }
        if (const auto e = core::store_le32(data, 2U, sample_freq_min); e != core::error::ok)
        {
            return e;
        }
        if (const auto e = core::store_le32(data, 6U, sample_freq_max); e != core::error::ok)
        {
            return e;
        }
        if (const auto e = core::store_le32(data, 10U, sample_freq_res); e != core::error::ok)
        {
            return e;
        }
        return size_t{14U};
    }
    return core::error::stall;
}

core::error encode_feedback_fs(const feedback_value value, const std::span<uint8_t> out) noexcept
{
    if (out.size() < 3U)
    {
        return core::error::invalid_length;
    }
    if (value.integer_samples > 0x03FFU)
    {
        return core::error::invalid_argument;
    }
    // 10.14 left-justified in 24 bits: integer in bits 23..14, fraction in bits 13..0.
    const uint32_t encoded =
        (static_cast<uint32_t>(value.integer_samples) << 14U) | (value.fraction & 0x3FFFU);
    out[0] = static_cast<uint8_t>(encoded);
    out[1] = static_cast<uint8_t>(encoded >> 8U);
    out[2] = static_cast<uint8_t>(encoded >> 16U);
    return core::error::ok;
}

core::result<feedback_value> decode_feedback_fs(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < 3U)
    {
        return core::error::invalid_length;
    }
    const uint32_t encoded = static_cast<uint32_t>(bytes[0]) |
                             (static_cast<uint32_t>(bytes[1]) << 8U) |
                             (static_cast<uint32_t>(bytes[2]) << 16U);
    feedback_value out{};
    out.integer_samples = static_cast<uint16_t>((encoded >> 14U) & 0x03FFU);
    out.fraction = static_cast<uint16_t>(encoded & 0x3FFFU);
    return out;
}

core::error encode_feedback_hs(const feedback_value value, const std::span<uint8_t> out) noexcept
{
    if (out.size() < 4U)
    {
        return core::error::invalid_length;
    }
    // 16.16 with MS 4 bits of the 32-bit word reported as zero (USB-2.0 §5.12.4.2).
    if (value.integer_samples > 0x0FFFU)
    {
        return core::error::invalid_argument;
    }
    const uint32_t encoded = (static_cast<uint32_t>(value.integer_samples) << 16U) |
                             static_cast<uint32_t>(value.fraction);
    return core::store_le32(out, 0U, encoded);
}

core::result<feedback_value> decode_feedback_hs(const std::span<const uint8_t> bytes) noexcept
{
    const auto encoded = core::load_le32(bytes, 0U);
    if (!encoded.has_value())
    {
        return core::error::invalid_length;
    }
    if ((encoded.value() & 0xF0000000U) != 0U)
    {
        return core::error::malformed;
    }
    feedback_value out{};
    out.integer_samples = static_cast<uint16_t>((encoded.value() >> 16U) & 0xFFFFU);
    out.fraction = static_cast<uint16_t>(encoded.value() & 0xFFFFU);
    return out;
}

} // namespace iris::uac
