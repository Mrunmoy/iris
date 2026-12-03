// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/usb/composite/provider.hpp"

namespace iris::usb::composite
{
namespace
{
void copy_span(const std::span<uint8_t> dest, const std::span<const uint8_t> src) noexcept
{
    for (size_t i = 0U; i < src.size(); ++i)
    {
        dest[i] = src[i];
    }
}
} // namespace

// ── load ─────────────────────────────────────────────────────
core::error composite_provider::load(device_descriptor device,
                                     const configuration_builder& builder) noexcept
{
    const std::span<const uint8_t> config = builder.bytes();
    if (config.empty() || config.size() > k_max_config_bytes)
    {
        return core::error::invalid_state;
    }
    if (builder.endpoint_bindings().size() > k_max_endpoint_bindings)
    {
        return core::error::table_full;
    }

    if (builder.uses_iad())
    {
        apply_iad_device_codes(device);
    }
    device.b_num_configurations = 1U;

    const core::error device_error = device.encode(m_device_wire);
    if (device_error != core::error::ok)
    {
        return device_error;
    }

    copy_span(m_config, config);
    m_config_len = config.size();
    m_device_fields = device;
    m_configuration_value = builder.configuration_value();
    m_interface_count = builder.interface_count();
    m_bm_attributes = builder.bm_attributes();
    m_uses_iad = builder.uses_iad();

    const std::span<const endpoint_binding> bindings = builder.endpoint_bindings();
    m_binding_count = bindings.size();
    for (size_t i = 0U; i < m_binding_count; ++i)
    {
        m_bindings[i] = bindings[i];
    }

    m_loaded = true;
    return core::error::ok;
}

core::error composite_provider::set_string(const uint8_t index,
                                           const std::span<const uint8_t> encoded) noexcept
{
    if (index == 0U || index > k_max_strings || encoded.size() < 2U ||
        encoded.size() > k_max_string_bytes || encoded[0] != encoded.size() ||
        (encoded.size() & 1U) != 0U || encoded[1] != 3U)
    {
        return core::error::invalid_argument;
    }
    copy_span(m_strings[index - 1U], encoded);
    m_string_lengths[index - 1U] = encoded.size();
    return core::error::ok;
}

core::error composite_provider::set_string_zero(const std::span<const uint8_t> encoded) noexcept
{
    if (encoded.size() < 2U || encoded.size() > k_max_string_bytes ||
        encoded[0] != encoded.size() || (encoded.size() & 1U) != 0U || encoded[1] != 3U)
    {
        return core::error::invalid_length;
    }
    copy_span(m_string_zero, encoded);
    m_string_zero_len = encoded.size();
    return core::error::ok;
}

// ── descriptor_provider ──────────────────────────────────────
core::result<std::span<const uint8_t>>
composite_provider::descriptor(const uint8_t type, const uint8_t index,
                               const uint16_t /*language_id*/,
                               const usb::speed /*bus_speed*/) const noexcept
{
    if (!m_loaded)
    {
        return core::error::not_found;
    }
    switch (type)
    {
        case ch9::k_descriptor_device:
            if (index == 0U)
            {
                return std::span<const uint8_t>{m_device_wire};
            }
            break;
        case ch9::k_descriptor_configuration:
            if (index == 0U)
            {
                return std::span<const uint8_t>{m_config.data(), m_config_len};
            }
            break;
        case ch9::k_descriptor_string:
            if (index == 0U && m_string_zero_len > 0U)
            {
                return std::span<const uint8_t>{m_string_zero.data(), m_string_zero_len};
            }
            if (index > 0U && index <= k_max_strings && m_string_lengths[index - 1U] > 0U)
            {
                return std::span<const uint8_t>{m_strings[index - 1U].data(),
                                                m_string_lengths[index - 1U]};
            }
            break;
        default: break;
    }
    return core::error::not_found;
}

core::result<uint8_t>
composite_provider::interface_count(const uint8_t configuration_value) const noexcept
{
    if (!m_loaded || configuration_value != m_configuration_value)
    {
        return core::error::not_found;
    }
    return m_interface_count;
}

core::result<std::span<const pal::dcd_endpoint_config>>
composite_provider::endpoints(const uint8_t configuration_value, const uint8_t interface_number,
                              const uint8_t alternate_setting,
                              const usb::speed /*bus_speed*/) const noexcept
{
    if (!m_loaded || configuration_value != m_configuration_value)
    {
        return core::error::not_found;
    }
    for (size_t i = 0U; i < m_binding_count; ++i)
    {
        if (m_bindings[i].interface_number == interface_number &&
            m_bindings[i].alternate_setting == alternate_setting)
        {
            return m_bindings[i].endpoints;
        }
    }
    descriptor_walker walker(std::span<const uint8_t>{m_config.data(), m_config_len});
    while (true)
    {
        const core::result<std::span<const uint8_t>> entry = walker.next();
        if (!entry)
        {
            if (entry.err() != core::error::not_found)
            {
                return entry.err();
            }
            break;
        }
        const std::span<const uint8_t> bytes = entry.value();
        if (bytes[1] == 4U && bytes.size() == 9U && bytes[2] == interface_number &&
            bytes[3] == alternate_setting && bytes[4] == 0U)
        {
            return std::span<const pal::dcd_endpoint_config>{};
        }
    }
    return core::error::not_found;
}

bool composite_provider::self_powered(const uint8_t configuration_value) const noexcept
{
    if (!m_loaded)
    {
        return false;
    }
    if (configuration_value != 0U && configuration_value != m_configuration_value)
    {
        return false;
    }
    return (m_bm_attributes & 0x40U) != 0U;
}

bool composite_provider::remote_wakeup_supported(const uint8_t configuration_value) const noexcept
{
    if (!m_loaded)
    {
        return false;
    }
    if (configuration_value != 0U && configuration_value != m_configuration_value)
    {
        return false;
    }
    return (m_bm_attributes & 0x20U) != 0U;
}

} // namespace iris::usb::composite
