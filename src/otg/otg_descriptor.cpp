// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file otg_descriptor.cpp
/// @brief OTG descriptor wire codec (OTG/EH 2.0 v1.1a Table 6-1, printed p.33).

#include "iris/otg/otg_descriptor.hpp"

#include "iris/core/byte_order.hpp"

// ── implementation ───────────────────────────────────────────

namespace iris::otg
{

core::error otg_descriptor::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_otg_descriptor_length)
    {
        return core::error::invalid_length;
    }
    if ((bm_attributes & ~0x07U) != 0U ||
        ((bm_attributes & 6U) != 0U && (bm_attributes & 1U) == 0U))
    {
        return core::error::malformed;
    }
    out[0] = k_otg_descriptor_length;
    out[1] = k_otg_descriptor_type;
    out[2] = bm_attributes;
    return core::store_le16(out, 3U, bcd_otg);
}

core::result<otg_descriptor> otg_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_otg_descriptor_length)
    {
        return core::error::invalid_length;
    }
    if (bytes[0] != k_otg_descriptor_length || bytes[1] != k_otg_descriptor_type)
    {
        return core::error::malformed;
    }
    if ((bytes[2] & ~0x07U) != 0U || ((bytes[2] & 6U) != 0U && (bytes[2] & 1U) == 0U))
    {
        return core::error::malformed;
    }
    const core::result<uint16_t> bcd = core::load_le16(bytes, 3U);
    if (!bcd.has_value())
    {
        return bcd.err();
    }
    otg_descriptor value{};
    value.bm_attributes = bytes[2];
    value.bcd_otg = bcd.value();
    return value;
}

} // namespace iris::otg
