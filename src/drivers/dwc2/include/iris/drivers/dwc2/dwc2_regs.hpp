// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file dwc2_regs.hpp
/// @brief Synopsys DWC2 core / host-channel / device-endpoint register offsets.
/// @note Offsets follow the DWC2 databook programming model used by ChipIdea-adjacent
///       Synopsys cores; verified against local EHCI/host bring-up notes and common
///       DWC2 layouts. Full DWC2 PDF is not separately packaged in references/.

#pragma once

#include <cstdint>

namespace iris::drivers::dwc2
{

inline constexpr uint32_t k_gotgctl = 0x000U;
inline constexpr uint32_t k_gahbcfg = 0x008U;
inline constexpr uint32_t k_gusbcfg = 0x00CU;
inline constexpr uint32_t k_grstctl = 0x010U;
inline constexpr uint32_t k_gintsts = 0x014U;
inline constexpr uint32_t k_gintmsk = 0x018U;

inline constexpr uint32_t k_hcfg = 0x400U;
inline constexpr uint32_t k_hfir = 0x404U;
inline constexpr uint32_t k_hfnum = 0x408U;
inline constexpr uint32_t k_hptxsts = 0x410U;
inline constexpr uint32_t k_haint = 0x414U;
inline constexpr uint32_t k_haintmsk = 0x418U;

[[nodiscard]] constexpr uint32_t hcchar(const uint8_t channel) noexcept
{
    return 0x500U + static_cast<uint32_t>(channel) * 0x20U;
}
[[nodiscard]] constexpr uint32_t hcint(const uint8_t channel) noexcept
{
    return 0x508U + static_cast<uint32_t>(channel) * 0x20U;
}
[[nodiscard]] constexpr uint32_t hctsiz(const uint8_t channel) noexcept
{
    return 0x510U + static_cast<uint32_t>(channel) * 0x20U;
}
[[nodiscard]] constexpr uint32_t hcdma(const uint8_t channel) noexcept
{
    return 0x514U + static_cast<uint32_t>(channel) * 0x20U;
}

inline constexpr uint32_t k_dcfg = 0x800U;
inline constexpr uint32_t k_dctl = 0x804U;
inline constexpr uint32_t k_dsts = 0x808U;

[[nodiscard]] constexpr uint32_t diepctl(const uint8_t ep) noexcept
{
    return 0x900U + static_cast<uint32_t>(ep) * 0x20U;
}
[[nodiscard]] constexpr uint32_t doepctl(const uint8_t ep) noexcept
{
    return 0xB00U + static_cast<uint32_t>(ep) * 0x20U;
}

// HCCHAR bits
inline constexpr uint32_t k_hcchar_epdir_in = 1U << 15U;
inline constexpr uint32_t k_hcchar_chena = 1U << 31U;

} // namespace iris::drivers::dwc2
