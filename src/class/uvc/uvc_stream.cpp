// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file uvc_stream.cpp
/// @brief Probe/Commit negotiation (USB-UVC-002).

#include "iris/class/uvc/uvc_stream.hpp"

#include "iris/core/byte_order.hpp"

#include <algorithm>
#include <array>

namespace iris::uvc
{
namespace
{

[[nodiscard]] uint8_t control_selector(const usb::setup_packet& setup) noexcept
{
    return static_cast<uint8_t>((setup.w_value >> 8U) & 0xFFU);
}

} // namespace

core::error probe_commit_controls::encode(const std::span<uint8_t> out) const noexcept
{
    if (version != uvc_version::v1_1 && version != uvc_version::v1_5)
    {
        return core::error::invalid_argument;
    }
    if (out.size() < wire_size())
    {
        return core::error::invalid_length;
    }
    if (const iris::core::error e = core::store_le16(out, 0U, bm_hint); e != core::error::ok)
    {
        return e;
    }
    out[2] = b_format_index;
    out[3] = b_frame_index;
    if (const iris::core::error e = core::store_le32(out, 4U, dw_frame_interval);
        e != core::error::ok)
    {
        return e;
    }
    if (const iris::core::error e = core::store_le16(out, 8U, w_key_frame_rate);
        e != core::error::ok)
    {
        return e;
    }
    if (const iris::core::error e = core::store_le16(out, 10U, w_p_frame_rate);
        e != core::error::ok)
    {
        return e;
    }
    if (const iris::core::error e = core::store_le16(out, 12U, w_comp_quality);
        e != core::error::ok)
    {
        return e;
    }
    if (const iris::core::error e = core::store_le16(out, 14U, w_comp_window_size);
        e != core::error::ok)
    {
        return e;
    }
    if (const iris::core::error e = core::store_le16(out, 16U, w_delay); e != core::error::ok)
    {
        return e;
    }
    if (const iris::core::error e = core::store_le32(out, 18U, dw_max_video_frame_size);
        e != core::error::ok)
    {
        return e;
    }
    if (const iris::core::error e = core::store_le32(out, 22U, dw_max_payload_transfer_size);
        e != core::error::ok)
    {
        return e;
    }
    if (const iris::core::error e = core::store_le32(out, 26U, dw_clock_frequency);
        e != core::error::ok)
    {
        return e;
    }
    out[30] = bm_framing_info;
    out[31] = b_prefered_version;
    out[32] = b_min_version;
    out[33] = b_max_version;
    if (version == uvc_version::v1_5)
    {
        out[34] = b_usage;
        out[35] = b_bit_depth_luma;
        out[36] = bm_settings;
        out[37] = b_max_number_of_ref_frames_plus1;
        const core::error rate = core::store_le16(out, 38, bm_rate_control_modes);
        if (rate != core::error::ok)
        {
            return rate;
        }
        for (size_t i = 0; i < 4; ++i)
        {
            const core::error layout = core::store_le16(out, 40 + 2 * i, bm_layout_per_stream[i]);
            if (layout != core::error::ok)
            {
                return layout;
            }
        }
    }
    return core::error::ok;
}

core::result<probe_commit_controls>
probe_commit_controls::decode(const std::span<const uint8_t> bytes, uvc_version version) noexcept
{
    if (version != uvc_version::v1_1 && version != uvc_version::v1_5)
    {
        return core::error::invalid_argument;
    }
    if (bytes.size() != static_cast<size_t>(version))
    {
        return core::error::invalid_length;
    }
    const iris::core::result<uint16_t> hint = core::load_le16(bytes, 0U);
    const iris::core::result<uint32_t> interval = core::load_le32(bytes, 4U);
    const iris::core::result<uint16_t> key = core::load_le16(bytes, 8U);
    const iris::core::result<uint16_t> pfr = core::load_le16(bytes, 10U);
    const iris::core::result<uint16_t> quality = core::load_le16(bytes, 12U);
    const iris::core::result<uint16_t> window = core::load_le16(bytes, 14U);
    const iris::core::result<uint16_t> delay = core::load_le16(bytes, 16U);
    const iris::core::result<uint32_t> max_frame = core::load_le32(bytes, 18U);
    const iris::core::result<uint32_t> max_payload = core::load_le32(bytes, 22U);
    const iris::core::result<uint32_t> clock = core::load_le32(bytes, 26U);
    if (!hint.has_value() || !interval.has_value() || !key.has_value() || !pfr.has_value() ||
        !quality.has_value() || !window.has_value() || !delay.has_value() ||
        !max_frame.has_value() || !max_payload.has_value() || !clock.has_value())
    {
        return core::error::invalid_length;
    }
    probe_commit_controls out{};
    out.version = version;
    out.bm_hint = hint.value();
    out.b_format_index = bytes[2];
    out.b_frame_index = bytes[3];
    out.dw_frame_interval = interval.value();
    out.w_key_frame_rate = key.value();
    out.w_p_frame_rate = pfr.value();
    out.w_comp_quality = quality.value();
    out.w_comp_window_size = window.value();
    out.w_delay = delay.value();
    out.dw_max_video_frame_size = max_frame.value();
    out.dw_max_payload_transfer_size = max_payload.value();
    out.dw_clock_frequency = clock.value();
    out.bm_framing_info = bytes[30];
    out.b_prefered_version = bytes[31];
    out.b_min_version = bytes[32];
    out.b_max_version = bytes[33];
    if (version == uvc_version::v1_5)
    {
        out.b_usage = bytes[34];
        out.b_bit_depth_luma = bytes[35];
        out.bm_settings = bytes[36];
        out.b_max_number_of_ref_frames_plus1 = bytes[37];
        const core::result<uint16_t> rate = core::load_le16(bytes, 38);
        if (!rate)
        {
            return rate.err();
        }
        out.bm_rate_control_modes = rate.value();
        for (size_t i = 0; i < 4; ++i)
        {
            const core::result<uint16_t> layout = core::load_le16(bytes, 40 + 2 * i);
            if (!layout)
            {
                return layout.err();
            }
            out.bm_layout_per_stream[i] = layout.value();
        }
    }

    return out;
}

// ── negotiation ──────────────────────────────────────────────
uvc_stream_negotiator::uvc_stream_negotiator(uint8_t interface_number, uvc_version version) noexcept
    : m_version(version)
    , m_interface(interface_number)
{
    m_def.version = version;
    m_def.dw_frame_interval = 666666U;
    m_def.dw_max_video_frame_size = 320U * 240U * 2U;
    m_def.dw_max_payload_transfer_size = 1024U;
    set_defaults(m_def);
    m_min.dw_frame_interval = 333333U;
}
void uvc_stream_negotiator::set_defaults(const probe_commit_controls& defaults) noexcept
{
    m_def = defaults;
    m_def.version = m_version;
    m_min = m_def;
    m_max = m_def;
    m_probe = m_def;
    m_commit = m_def;
    m_res = {};
    m_res.version = m_version;
    m_res.b_format_index = 0;
    m_res.b_frame_index = 0;
    m_res.dw_frame_interval = 1;
    m_res.dw_clock_frequency = 0;
    m_committed = false;
}
core::result<size_t> uvc_stream_negotiator::handle_request(const usb::setup_packet& setup,
                                                           std::span<uint8_t> data) noexcept
{
    // USB-UVC-1.1/1.5 §4.3.1.1: VS controls address entity zero.
    const auto fail = [this](core::error error, uint8_t code) -> core::result<size_t>
    {
        m_last_error = code;
        return error;
    };
    const bool set = setup.b_request == k_set_cur;
    if (setup.bm_request_type != (set ? 0x21U : 0xA1U) || setup.w_index != m_interface ||
        (setup.w_value & 255U) != 0U)
    {
        return fail(core::error::stall, 7U);
    }
    const uint8_t cs = control_selector(setup);
    if (cs != k_vs_probe_control && cs != k_vs_commit_control)
    {
        return fail(core::error::unsupported, 6U);
    }
    const size_t length = m_def.wire_size();
    const size_t expected =
        setup.b_request == k_get_len ? 2U : (setup.b_request == k_get_info ? 1U : length);
    if (setup.w_length != expected || data.size() < expected)
    {
        return fail(core::error::invalid_length, 7U);
    }
    if (set)
    {
        const core::result<probe_commit_controls> decoded =
            probe_commit_controls::decode(data.first(length), m_version);
        if (!decoded)
        {
            return fail(decoded.err(), 7U);
        }
        probe_commit_controls candidate = decoded.value();
        if (cs == k_vs_probe_control)
        {
            candidate.b_format_index =
                std::clamp<uint8_t>(candidate.b_format_index, 1U, m_max.b_format_index);
            candidate.b_frame_index =
                std::clamp<uint8_t>(candidate.b_frame_index, 1U, m_max.b_frame_index);
            candidate.dw_frame_interval = std::clamp(
                candidate.dw_frame_interval, m_min.dw_frame_interval, m_max.dw_frame_interval);
            candidate.dw_max_video_frame_size = m_def.dw_max_video_frame_size;
            candidate.dw_max_payload_transfer_size = m_def.dw_max_payload_transfer_size;
            candidate.dw_clock_frequency = m_def.dw_clock_frequency;
            m_probe = candidate;
        }
        else
        {
            if (candidate.b_format_index != m_probe.b_format_index ||
                candidate.b_frame_index != m_probe.b_frame_index ||
                candidate.dw_frame_interval != m_probe.dw_frame_interval ||
                candidate.dw_max_video_frame_size != m_probe.dw_max_video_frame_size ||
                candidate.dw_max_payload_transfer_size != m_probe.dw_max_payload_transfer_size ||
                candidate.dw_clock_frequency != m_probe.dw_clock_frequency)
            {
                return fail(core::error::stall, 4U);
            }
            m_commit = m_probe;
            m_committed = true;
        }
        m_last_error = 0;
        return size_t{0};
    }
    if (setup.b_request == k_get_len)
    {
        const core::error err = core::store_le16(data, 0, static_cast<uint16_t>(length));
        if (err != core::error::ok)
        {
            return fail(err, 7U);
        }
        m_last_error = 0;
        return size_t{2};
    }
    if (setup.b_request == k_get_info)
    {
        data[0] = 3;
        m_last_error = 0;
        return size_t{1};
    }
    const probe_commit_controls* response = nullptr;
    if (setup.b_request == k_get_cur)
    {
        response = cs == k_vs_probe_control ? &m_probe : &m_commit;
    }
    else if (cs == k_vs_probe_control)
    {
        switch (setup.b_request)
        {
            case k_get_min: response = &m_min; break;
            case k_get_max: response = &m_max; break;
            case k_get_res: response = &m_res; break;
            case k_get_def: response = &m_def; break;
            default: break;
        }
    }
    if (response == nullptr)
    {
        return fail(core::error::stall, 7U);
    }
    const core::error err = response->encode(data);
    if (err != core::error::ok)
    {
        return fail(err, 7U);
    }
    m_last_error = 0;
    return length;
}
} // namespace iris::uvc
