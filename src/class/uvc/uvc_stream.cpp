// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file uvc_stream.cpp
/// @brief Probe/Commit negotiation (USB-UVC-002).

#include "iris/class/uvc/uvc_stream.hpp"

#include "iris/core/byte_order.hpp"

namespace iris::uvc
{
namespace
{

[[nodiscard]] uint8_t control_selector(const usb::setup_packet& setup) noexcept
{
    return static_cast<uint8_t>((setup.w_value >> 8U) & 0xFFU);
}

[[nodiscard]] uint8_t interface_number(const usb::setup_packet& setup) noexcept
{
    return static_cast<uint8_t>(setup.w_index & 0xFFU);
}

} // namespace

core::error probe_commit_controls::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    if (const auto e = core::store_le16(out, 0U, bm_hint); e != core::error::ok)
    {
        return e;
    }
    out[2] = b_format_index;
    out[3] = b_frame_index;
    if (const auto e = core::store_le32(out, 4U, dw_frame_interval); e != core::error::ok)
    {
        return e;
    }
    if (const auto e = core::store_le16(out, 8U, w_key_frame_rate); e != core::error::ok)
    {
        return e;
    }
    if (const auto e = core::store_le16(out, 10U, w_p_frame_rate); e != core::error::ok)
    {
        return e;
    }
    if (const auto e = core::store_le16(out, 12U, w_comp_quality); e != core::error::ok)
    {
        return e;
    }
    if (const auto e = core::store_le16(out, 14U, w_comp_window_size); e != core::error::ok)
    {
        return e;
    }
    if (const auto e = core::store_le16(out, 16U, w_delay); e != core::error::ok)
    {
        return e;
    }
    if (const auto e = core::store_le32(out, 18U, dw_max_video_frame_size); e != core::error::ok)
    {
        return e;
    }
    if (const auto e = core::store_le32(out, 22U, dw_max_payload_transfer_size);
        e != core::error::ok)
    {
        return e;
    }
    if (const auto e = core::store_le32(out, 26U, dw_clock_frequency); e != core::error::ok)
    {
        return e;
    }
    out[30] = bm_framing_info;
    out[31] = b_prefered_version;
    out[32] = b_min_version;
    out[33] = b_max_version;
    for (size_t i = 34U; i < k_size; ++i)
    {
        out[i] = 0U;
    }
    return core::error::ok;
}

core::result<probe_commit_controls>
probe_commit_controls::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    const auto hint = core::load_le16(bytes, 0U);
    const auto interval = core::load_le32(bytes, 4U);
    const auto key = core::load_le16(bytes, 8U);
    const auto pfr = core::load_le16(bytes, 10U);
    const auto quality = core::load_le16(bytes, 12U);
    const auto window = core::load_le16(bytes, 14U);
    const auto delay = core::load_le16(bytes, 16U);
    const auto max_frame = core::load_le32(bytes, 18U);
    const auto max_payload = core::load_le32(bytes, 22U);
    const auto clock = core::load_le32(bytes, 26U);
    if (!hint.has_value() || !interval.has_value() || !key.has_value() || !pfr.has_value() ||
        !quality.has_value() || !window.has_value() || !delay.has_value() ||
        !max_frame.has_value() || !max_payload.has_value() || !clock.has_value())
    {
        return core::error::invalid_length;
    }
    probe_commit_controls out{};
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
    return out;
}

uvc_stream_negotiator::uvc_stream_negotiator(const uint8_t interface_number) noexcept
    : m_interface(interface_number)
{
    m_max.b_format_index = 1U;
    m_max.b_frame_index = 1U;
    m_max.dw_frame_interval = 333333U;
    m_max.dw_max_video_frame_size = 640U * 480U * 2U;
    m_max.dw_max_payload_transfer_size = 1024U;
    m_max.dw_clock_frequency = 48000000U;
    m_min = m_max;
    m_min.dw_frame_interval = 666666U;
    m_def = m_max;
    m_probe = m_def;
}

void uvc_stream_negotiator::set_defaults(const probe_commit_controls& defaults) noexcept
{
    m_def = defaults;
    m_probe = defaults;
    m_max = defaults;
    m_min = defaults;
}

core::result<size_t> uvc_stream_negotiator::handle_request(const usb::setup_packet& setup,
                                                           const std::span<uint8_t> data) noexcept
{
    if (interface_number(setup) != m_interface)
    {
        return core::error::unsupported;
    }
    const uint8_t cs = control_selector(setup);
    const bool is_probe = cs == k_vs_probe_control;
    const bool is_commit = cs == k_vs_commit_control;
    if (!is_probe && !is_commit)
    {
        return core::error::unsupported;
    }

    const bool host_to_device = (setup.bm_request_type & 0x80U) == 0U;
    if (setup.b_request == k_get_len)
    {
        if (data.size() < 2U)
        {
            return core::error::invalid_length;
        }
        if (const auto e =
                core::store_le16(data, 0U, static_cast<uint16_t>(probe_commit_controls::k_size));
            e != core::error::ok)
        {
            return e;
        }
        return size_t{2U};
    }
    if (setup.b_request == k_get_info)
    {
        if (data.empty())
        {
            return core::error::invalid_length;
        }
        // D0 Supports GET, D1 Supports SET.
        data[0] = 0x03U;
        return size_t{1U};
    }

    if (is_probe)
    {
        switch (setup.b_request)
        {
            case k_set_cur:
            {
                if (!host_to_device)
                {
                    return core::error::stall;
                }
                const auto decoded = probe_commit_controls::decode(data);
                if (!decoded.has_value())
                {
                    return decoded.err();
                }
                m_probe = decoded.value();
                // Device fills derived fields.
                if (m_probe.dw_max_video_frame_size == 0U)
                {
                    m_probe.dw_max_video_frame_size = m_def.dw_max_video_frame_size;
                }
                if (m_probe.dw_max_payload_transfer_size == 0U)
                {
                    m_probe.dw_max_payload_transfer_size = m_def.dw_max_payload_transfer_size;
                }
                if (m_probe.dw_clock_frequency == 0U)
                {
                    m_probe.dw_clock_frequency = m_def.dw_clock_frequency;
                }
                return size_t{0U};
            }
            case k_get_cur:
                if (const auto e = m_probe.encode(data); e != core::error::ok)
                {
                    return e;
                }
                return probe_commit_controls::k_size;
            case k_get_min:
                if (const auto e = m_min.encode(data); e != core::error::ok)
                {
                    return e;
                }
                return probe_commit_controls::k_size;
            case k_get_max:
                if (const auto e = m_max.encode(data); e != core::error::ok)
                {
                    return e;
                }
                return probe_commit_controls::k_size;
            case k_get_res:
                if (const auto e = m_min.encode(data); e != core::error::ok)
                {
                    return e;
                }
                return probe_commit_controls::k_size;
            case k_get_def:
                if (const auto e = m_def.encode(data); e != core::error::ok)
                {
                    return e;
                }
                return probe_commit_controls::k_size;
            default: return core::error::stall;
        }
    }

    // Commit: SET_CUR / GET_CUR / GET_LEN / GET_INFO only (Table 4-77).
    switch (setup.b_request)
    {
        case k_set_cur:
        {
            if (!host_to_device)
            {
                return core::error::stall;
            }
            const auto decoded = probe_commit_controls::decode(data);
            if (!decoded.has_value())
            {
                return decoded.err();
            }
            m_commit = decoded.value();
            m_committed = true;
            return size_t{0U};
        }
        case k_get_cur:
            if (const auto e = m_commit.encode(data); e != core::error::ok)
            {
                return e;
            }
            return probe_commit_controls::k_size;
        default: return core::error::stall;
    }
}

} // namespace iris::uvc
