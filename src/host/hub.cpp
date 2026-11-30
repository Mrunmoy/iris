// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file hub.cpp
/// @brief Hub descriptor and port-status codecs (USB-HUB-001).
/// @note Spec: USB-2.0 (`usb_20.pdf`) §11.23.2.1 Hub Descriptor (printed pp.445–446);
///       §11.24.2.7 Get Port Status (printed pp.453–455).

#include "iris/host/hub.hpp"

#include "iris/core/byte_order.hpp"

namespace iris::host
{

core::result<hub_descriptor> hub_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_min_size)
    {
        return core::error::invalid_length;
    }
    if (bytes[1] != k_hub_descriptor_type)
    {
        return core::error::malformed;
    }
    const core::result<uint16_t> characteristics = core::load_le16(bytes, 3U);
    if (!characteristics.has_value())
    {
        return characteristics.err();
    }
    hub_descriptor out{};
    out.b_nbr_ports = bytes[2];
    out.w_hub_characteristics = characteristics.value();
    out.b_pwr_on_2_good = bytes[5];
    out.b_hub_contr_current = bytes[6];
    return out;
}

core::result<port_status> port_status::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < 4U)
    {
        return core::error::invalid_length;
    }
    const core::result<uint16_t> status = core::load_le16(bytes, 0U);
    const core::result<uint16_t> change = core::load_le16(bytes, 2U);
    if (!status.has_value())
    {
        return status.err();
    }
    if (!change.has_value())
    {
        return change.err();
    }
    port_status out{};
    out.status = status.value();
    out.change = change.value();
    return out;
}

} // namespace iris::host
