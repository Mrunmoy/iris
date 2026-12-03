// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file otg_descriptor.hpp
/// @brief OTG descriptor and feature selectors (OTG/EH 2.0 v1.1a §6.1–§6.2).
/// @note Frozen M3 contract.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/usb/ch9.hpp"

#include <cstdint>
#include <span>

namespace iris::otg
{

/// @brief OTG descriptor wire size including bcdOTG (Table 6-1).
inline constexpr uint8_t k_otg_descriptor_length = 5U;

/// @brief OTG descriptor type equals Chapter 9 OTG type (0x09).
inline constexpr uint8_t k_otg_descriptor_type = usb::ch9::k_descriptor_otg;

/// @brief bmAttributes D0: SRP support (Table 6-1).
inline constexpr uint8_t k_otg_attr_srp = 0x01U;
/// @brief bmAttributes D1: HNP support (Table 6-1).
inline constexpr uint8_t k_otg_attr_hnp = 0x02U;
/// @brief bmAttributes D2: ADP support (Table 6-1).
inline constexpr uint8_t k_otg_attr_adp = 0x04U;

/// @brief SetFeature(b_hnp_enable) — Table 6-2, selector 3.
inline constexpr uint16_t k_feature_b_hnp_enable = 3U;
/// @brief SetFeature(a_hnp_support) — Table 6-2, selector 4 (legacy compatibility).
inline constexpr uint16_t k_feature_a_hnp_support = 4U;
/// @brief SetFeature(a_alt_hnp_support) — Table 6-2, selector 5 (obsolete).
inline constexpr uint16_t k_feature_a_alt_hnp_support = 5U;

/// @brief Decoded OTG descriptor (OTG/EH 2.0 v1.1a Table 6-1, printed p.33).
struct otg_descriptor
{
    uint8_t bm_attributes{0U}; ///< SRP/HNP/ADP attribute bits.
    uint16_t bcd_otg{0U};      ///< Supplement release (BCD).

    [[nodiscard]] constexpr bool srp_supported() const noexcept
    {
        return (bm_attributes & k_otg_attr_srp) != 0U;
    }

    [[nodiscard]] constexpr bool hnp_supported() const noexcept
    {
        return (bm_attributes & k_otg_attr_hnp) != 0U;
    }

    [[nodiscard]] constexpr bool adp_supported() const noexcept
    {
        return (bm_attributes & k_otg_attr_adp) != 0U;
    }

    /// @brief Encode into a 5-byte buffer.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;

    /// @brief Decode from wire bytes (at least 5 bytes).
    [[nodiscard]] static core::result<otg_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};

} // namespace iris::otg
