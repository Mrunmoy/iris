// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file payload.hpp
/// @brief UVC video payload header framing (USB-UVC-003).
/// @note Spec: UVC 1.5 Class §2.4.3.3, Tables 2-5/2-6.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::uvc
{

inline constexpr uint8_t k_header_fid = 0x01U;         ///< D0 Frame ID.
inline constexpr uint8_t k_header_eof = 0x02U;         ///< D1 End of Frame.
inline constexpr uint8_t k_header_pts = 0x04U;         ///< D2 Presentation Time present.
inline constexpr uint8_t k_header_scr = 0x08U;         ///< D3 Source Clock Reference present.
inline constexpr uint8_t k_header_payload_bit = 0x10U; ///< D4 payload-specific.
inline constexpr uint8_t k_header_still = 0x20U;       ///< D5 Still Image.
inline constexpr uint8_t k_header_error = 0x40U;       ///< D6 Error.
inline constexpr uint8_t k_header_eoh = 0x80U;         ///< D7 End of header.

/// @brief Decoded payload header with optional PTS / SCR fields.
struct payload_header
{
    uint8_t bm_header_info{k_header_eoh};
    uint32_t dw_presentation_time{0U};
    uint32_t scr_source_time_clock{0U}; ///< SCR D31..D0.
    uint16_t scr_sof_counter{0U};       ///< SCR D42..D32 (11 bits).

    [[nodiscard]] constexpr bool fid() const noexcept
    {
        return (bm_header_info & k_header_fid) != 0U;
    }
    [[nodiscard]] constexpr bool eof() const noexcept
    {
        return (bm_header_info & k_header_eof) != 0U;
    }
    [[nodiscard]] constexpr bool has_pts() const noexcept
    {
        return (bm_header_info & k_header_pts) != 0U;
    }
    [[nodiscard]] constexpr bool has_scr() const noexcept
    {
        return (bm_header_info & k_header_scr) != 0U;
    }
    [[nodiscard]] constexpr bool error() const noexcept
    {
        return (bm_header_info & k_header_error) != 0U;
    }

    [[nodiscard]] constexpr uint8_t header_length() const noexcept
    {
        uint8_t length = 2U;
        if (has_pts())
        {
            length = static_cast<uint8_t>(length + 4U);
        }
        if (has_scr())
        {
            length = static_cast<uint8_t>(length + 6U);
        }
        return length;
    }

    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    [[nodiscard]] static core::result<payload_header>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief Toggle Frame ID for the next video frame (frame-based formats).
[[nodiscard]] constexpr uint8_t toggle_fid(const uint8_t bm_header_info) noexcept
{
    return static_cast<uint8_t>(bm_header_info ^ k_header_fid);
}

} // namespace iris::uvc
