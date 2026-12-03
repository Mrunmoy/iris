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

// ── status tracking ──────────────────────────────────────────
core::result<uint32_t> decode_status_change_bitmap(const std::span<const uint8_t> bytes,
                                                   const uint8_t ports) noexcept
{
    if (ports == 0U || ports > 31U)
    {
        return core::error::invalid_argument;
    }
    const size_t length = (static_cast<size_t>(ports) + 8U) / 8U;
    if (bytes.size() < length)
    {
        return core::error::invalid_length;
    }
    uint32_t mask = 0U;
    for (size_t i = 0; i < length; ++i)
    {
        mask |= static_cast<uint32_t>(bytes[i]) << (i * 8U);
    }
    return mask & (ports == 31U ? UINT32_MAX : (1U << (ports + 1U)) - 1U);
}
core::error hub_port_tracker::configure(const hub_descriptor& descriptor,
                                        const uint64_t now_us) noexcept
{
    if (descriptor.b_nbr_ports == 0U || descriptor.b_nbr_ports > m_status.size())
    {
        return core::error::invalid_argument;
    }
    m_ports = descriptor.b_nbr_ports;
    m_ready = now_us + static_cast<uint64_t>(descriptor.b_pwr_on_2_good) * 2000U;
    m_status = {};
    m_pending = 0U;
    return core::error::ok;
}
core::error hub_port_tracker::observe_changes(const std::span<const uint8_t> bytes) noexcept
{
    const core::result<uint32_t> mask = decode_status_change_bitmap(bytes, m_ports);
    if (!mask.has_value())
    {
        return mask.err();
    }
    m_pending |= mask.value();
    return core::error::ok;
}
core::error hub_port_tracker::update(const uint8_t port, const port_status value) noexcept
{
    if (port == 0U || port > m_ports)
    {
        return core::error::invalid_argument;
    }
    m_status[port - 1U] = value;
    if (value.change != 0U)
    {
        m_pending |= 1U << port;
    }
    return core::error::ok;
}
core::result<port_status> hub_port_tracker::status(const uint8_t port) const noexcept
{
    if (port == 0U || port > m_ports)
    {
        return core::error::invalid_argument;
    }
    return m_status[port - 1U];
}
} // namespace iris::host
