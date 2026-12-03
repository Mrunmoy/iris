// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file uac.cpp
/// @brief UAC controls and explicit feedback (USB-UAC-002).

#include "iris/class/uac/uac.hpp"

#include "iris/core/byte_order.hpp"

#include <algorithm>
#include <array>

namespace iris::uac
{
// ── file-local ───────────────────────────────────────────────
namespace
{
[[nodiscard]] size_t copy_response(const usb::setup_packet& setup, std::span<uint8_t> data,
                                   std::span<const uint8_t> encoded) noexcept
{
    const size_t count =
        std::min({static_cast<size_t>(setup.w_length), data.size(), encoded.size()});
    std::copy_n(encoded.begin(), count, data.begin());
    return count;
}
template <typename Controls>
[[nodiscard]] core::result<size_t> feature_request(Controls& controls, bool uac2,
                                                   const usb::setup_packet& setup,
                                                   std::span<uint8_t> data) noexcept
{
    // USB-UAC-1.0 §5.2.2.4; USB-UAC-2.0 §5.2.2: validate before mutation.
    const bool get = setup.bm_request_type == 0xA1U;
    if ((!get && setup.bm_request_type != 0x21U) ||
        setup.w_index !=
            static_cast<uint16_t>((controls.entity_id << 8U) | controls.interface_number) ||
        (setup.w_value & 0xFFU) > controls.channel_count || controls.entity_id == 0U)
    {
        return core::error::stall;
    }
    const uint8_t cs = static_cast<uint8_t>(setup.w_value >> 8U);
    if (cs != k_fu_mute_control && cs != k_fu_volume_control)
    {
        return core::error::unsupported;
    }
    const bool mute_control = cs == k_fu_mute_control;
    const size_t length = mute_control ? 1U : 2U;
    if (!get)
    {
        if (setup.b_request != k_uac1_set_cur)
        {
            return core::error::stall;
        }
        if (setup.w_length != length || data.size() < length)
        {
            return core::error::invalid_length;
        }
        if (mute_control)
        {
            controls.mute = data[0] != 0U;
            return size_t{0};
        }
        if (controls.volume_min > controls.volume_max || controls.volume_res < 0)
        {
            return core::error::invalid_state;
        }
        const core::result<uint16_t> raw = core::load_le16(data, 0);
        if (!raw)
        {
            return raw.err();
        }
        const int16_t value = static_cast<int16_t>(raw.value());
        if (value == k_volume_silence)
        {
            controls.volume_cur = value;
        }
        else
        {
            int32_t quantized =
                std::clamp<int32_t>(value, controls.volume_min, controls.volume_max);
            if (controls.volume_res > 0)
            {
                quantized =
                    controls.volume_min +
                    ((quantized - controls.volume_min) / controls.volume_res) * controls.volume_res;
            }
            controls.volume_cur = static_cast<int16_t>(quantized);
        }
        return size_t{0};
    }
    std::array<uint8_t, 8> encoded{};
    if (mute_control)
    {
        if (setup.b_request != (uac2 ? k_uac2_cur : k_uac1_get_cur))
        {
            return core::error::stall;
        }
        encoded[0] = controls.mute ? 1U : 0U;
        return copy_response(setup, data, std::span<const uint8_t>{encoded}.first(1));
    }
    int16_t value = controls.volume_cur;
    size_t size = 2;
    if (uac2 && setup.b_request == k_uac2_range)
    {
        const core::error count = core::store_le16(encoded, 0, 1);
        const core::error min =
            core::store_le16(encoded, 2, static_cast<uint16_t>(controls.volume_min));
        const core::error max =
            core::store_le16(encoded, 4, static_cast<uint16_t>(controls.volume_max));
        const core::error res =
            core::store_le16(encoded, 6, static_cast<uint16_t>(controls.volume_res));
        if (count != core::error::ok)
        {
            return count;
        }
        if (min != core::error::ok)
        {
            return min;
        }
        if (max != core::error::ok)
        {
            return max;
        }
        if (res != core::error::ok)
        {
            return res;
        }
        size = 8;
    }
    else
    {
        if (uac2)
        {
            if (setup.b_request != k_uac2_cur)
            {
                return core::error::stall;
            }
        }
        else
        {
            switch (setup.b_request)
            {
                case k_uac1_get_cur: break;
                case k_uac1_get_min: value = controls.volume_min; break;
                case k_uac1_get_max: value = controls.volume_max; break;
                case k_uac1_get_res: value = controls.volume_res; break;
                default: return core::error::stall;
            }
        }
        const core::error err = core::store_le16(encoded, 0, static_cast<uint16_t>(value));
        if (err != core::error::ok)
        {
            return err;
        }
    }
    return copy_response(setup, data, std::span<const uint8_t>{encoded}.first(size));
}
} // namespace
// ── controls ─────────────────────────────────────────────────
core::result<size_t> feature_unit_controls_uac1::handle_request(const usb::setup_packet& setup,
                                                                std::span<uint8_t> data) noexcept
{
    return feature_request(*this, false, setup, data);
}
core::result<size_t> feature_unit_controls_uac2::handle_request(const usb::setup_packet& setup,
                                                                std::span<uint8_t> data) noexcept
{
    return feature_request(*this, true, setup, data);
}
core::result<size_t> clock_source_controls::handle_request(const usb::setup_packet& setup,
                                                           std::span<uint8_t> data) noexcept
{
    // USB-UAC-2.0 §5.2.5.1: Clock Source channel must be zero.
    const bool get = setup.bm_request_type == 0xA1U;
    if ((!get && setup.bm_request_type != 0x21U) || entity_id == 0U ||
        setup.w_index != static_cast<uint16_t>((entity_id << 8U) | interface_number) ||
        setup.w_value != 0x0100U)
    {
        return core::error::stall;
    }
    if (!get)
    {
        if (setup.b_request != k_uac2_cur)
        {
            return core::error::stall;
        }
        if (setup.w_length != 4U || data.size() < 4U)
        {
            return core::error::invalid_length;
        }
        if (sample_freq_min > sample_freq_max)
        {
            return core::error::invalid_state;
        }
        const core::result<uint32_t> value = core::load_le32(data, 0);
        if (!value)
        {
            return value.err();
        }
        sample_freq_cur = std::clamp(value.value(), sample_freq_min, sample_freq_max);
        if (sample_freq_res != 0U)
        {
            sample_freq_cur =
                sample_freq_min +
                ((sample_freq_cur - sample_freq_min) / sample_freq_res) * sample_freq_res;
        }
        return size_t{0};
    }
    std::array<uint8_t, 14> encoded{};
    size_t size = 4;
    if (setup.b_request == k_uac2_cur)
    {
        const core::error err = core::store_le32(encoded, 0, sample_freq_cur);
        if (err != core::error::ok)
        {
            return err;
        }
    }
    else if (setup.b_request == k_uac2_range)
    {
        const core::error count = core::store_le16(encoded, 0, 1);
        const core::error min = core::store_le32(encoded, 2, sample_freq_min);
        const core::error max = core::store_le32(encoded, 6, sample_freq_max);
        const core::error res = core::store_le32(encoded, 10, sample_freq_res);
        if (count != core::error::ok)
        {
            return count;
        }
        if (min != core::error::ok)
        {
            return min;
        }
        if (max != core::error::ok)
        {
            return max;
        }
        if (res != core::error::ok)
        {
            return res;
        }
        size = 14;
    }
    else
    {
        return core::error::stall;
    }
    return copy_response(setup, data, std::span<const uint8_t>{encoded}.first(size));
}
// ── feedback ─────────────────────────────────────────────────
core::error encode_feedback_fs(const feedback_value value, const std::span<uint8_t> out) noexcept
{
    if (out.size() < 3U)
    {
        return core::error::invalid_length;
    }
    if (value.integer_samples > 0x03FFU || value.fraction > 0x3FFFU)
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
    const iris::core::result<uint32_t> encoded = core::load_le32(bytes, 0U);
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
