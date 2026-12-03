// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file payload.cpp
/// @brief UVC payload header framing (USB-UVC-003).

#include "iris/class/uvc/payload.hpp"

#include "iris/core/byte_order.hpp"

namespace iris::uvc
{
// ── protocol implementation ─────────────────────────────────

core::error payload_header::encode(const std::span<uint8_t> out) const noexcept
{
    if ((bm_header_info & k_header_eoh) == 0U)
    {
        return core::error::unsupported;
    }
    const uint8_t length = header_length();
    if (out.size() < length)
    {
        return core::error::invalid_length;
    }
    out[0] = length;
    out[1] = bm_header_info;
    size_t offset = 2U;
    if (has_pts())
    {
        if (const iris::core::error e = core::store_le32(out, offset, dw_presentation_time);
            e != core::error::ok)
        {
            return e;
        }
        offset += 4U;
    }
    if (has_scr())
    {
        if ((scr_sof_counter & ~0x07FFU) != 0U)
        {
            return core::error::invalid_argument;
        }
        if (const iris::core::error e = core::store_le32(out, offset, scr_source_time_clock);
            e != core::error::ok)
        {
            return e;
        }
        // D42..D32 in the next 16 bits (only 11 significant; D47..D43 reserved 0).
        const uint16_t scr_hi = static_cast<uint16_t>(scr_sof_counter & 0x07FFU);
        if (const iris::core::error e = core::store_le16(out, offset + 4U, scr_hi);
            e != core::error::ok)
        {
            return e;
        }
    }
    return core::error::ok;
}

core::result<payload_header> payload_header::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < 2U)
    {
        return core::error::invalid_length;
    }
    const uint8_t length = bytes[0];
    if (length < 2U || bytes.size() < length)
    {
        return core::error::invalid_length;
    }
    payload_header out{};
    out.bm_header_info = bytes[1];
    size_t offset = 2U;
    if (out.has_pts())
    {
        if (offset + 4U > length)
        {
            return core::error::malformed;
        }
        const iris::core::result<uint32_t> pts = core::load_le32(bytes, offset);
        if (!pts.has_value())
        {
            return core::error::invalid_length;
        }
        out.dw_presentation_time = pts.value();
        offset += 4U;
    }
    if (out.has_scr())
    {
        if (offset + 6U > length)
        {
            return core::error::malformed;
        }
        const iris::core::result<uint32_t> stc = core::load_le32(bytes, offset);
        const iris::core::result<uint16_t> sof = core::load_le16(bytes, offset + 4U);
        if (!stc.has_value() || !sof.has_value())
        {
            return core::error::invalid_length;
        }
        if ((sof.value() & 0xF800U) != 0U)
        {
            return core::error::malformed;
        }
        out.scr_source_time_clock = stc.value();
        out.scr_sof_counter = static_cast<uint16_t>(sof.value() & 0x07FFU);
        offset += 6U;
    }
    if ((out.bm_header_info & k_header_eoh) == 0U)
    {
        return core::error::unsupported;
    }
    if (offset != length)
    {
        return core::error::malformed;
    }
    return out;
}

} // namespace iris::uvc
