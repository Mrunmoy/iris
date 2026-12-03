// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/usb/composite/builder.hpp"

namespace iris::usb::composite
{
// ── file-local ───────────────────────────────────────────────
namespace
{
[[nodiscard]] core::error validate_body(std::span<const uint8_t> body, uint8_t first,
                                        uint8_t count) noexcept
{
    std::array<bool, 256> seen{};
    descriptor_walker walker(body);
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
        if (bytes[1] == 4U)
        {
            if (bytes.size() != 9U || bytes[2] < first ||
                static_cast<uint16_t>(bytes[2]) >= static_cast<uint16_t>(first) + count)
            {
                return core::error::malformed;
            }
            if (bytes[3] == 0U)
            {
                if (seen[bytes[2]])
                {
                    return core::error::malformed;
                }
                seen[bytes[2]] = true;
            }
        }
        if (bytes[1] == 11U && (bytes.size() != 8U || bytes[4] == 0U))
        {
            return core::error::malformed;
        }
    }
    for (uint16_t i = first; i < static_cast<uint16_t>(first) + count; ++i)
    {
        if (!seen[i])
        {
            return core::error::malformed;
        }
    }
    return core::error::ok;
}
} // namespace
// ── construction ─────────────────────────────────────────────
configuration_builder::configuration_builder() noexcept = default;

// ── functions ────────────────────────────────────────────────
core::error
configuration_builder::add_associated_function(const interface_association_descriptor& iad,
                                               const std::span<const uint8_t> body) noexcept
{
    if (m_finished)
    {
        return core::error::invalid_state;
    }
    if (iad.b_interface_count == 0U || iad.b_function_class == 0U || body.empty())
    {
        return core::error::invalid_argument;
    }
    if (iad.b_first_interface != m_interface_count)
    {
        return core::error::invalid_argument;
    }
    if (static_cast<uint16_t>(m_interface_count) + iad.b_interface_count > 255U)
    {
        return core::error::overflow;
    }

    if (k_max_config_bytes - m_size < 8U || body.size() > k_max_config_bytes - m_size - 8U)
    {
        return core::error::no_buffer;
    }
    const core::error body_error = validate_body(body, m_interface_count, iad.b_interface_count);
    if (body_error != core::error::ok)
    {
        return body_error;
    }
    std::array<uint8_t, interface_association_descriptor::k_size> iad_wire{};
    const core::error iad_error = iad.encode(iad_wire);
    if (iad_error != core::error::ok)
    {
        return iad_error;
    }
    const core::error append_iad = append_bytes(iad_wire);
    if (append_iad != core::error::ok)
    {
        return append_iad;
    }
    const core::error append_body = append_bytes(body);
    if (append_body != core::error::ok)
    {
        return append_body;
    }

    m_interface_count = static_cast<uint8_t>(m_interface_count + iad.b_interface_count);
    m_uses_iad = true;
    return core::error::ok;
}

core::error configuration_builder::add_interface_group(const std::span<const uint8_t> body,
                                                       const uint8_t interface_count) noexcept
{
    if (m_finished)
    {
        return core::error::invalid_state;
    }
    if (interface_count == 0U || body.empty())
    {
        return core::error::invalid_argument;
    }
    if (static_cast<uint16_t>(m_interface_count) + interface_count > 255U)
    {
        return core::error::overflow;
    }
    const core::error body_error = validate_body(body, m_interface_count, interface_count);
    if (body_error != core::error::ok)
    {
        return body_error;
    }
    const core::error append_body = append_bytes(body);
    if (append_body != core::error::ok)
    {
        return append_body;
    }
    m_interface_count = static_cast<uint8_t>(m_interface_count + interface_count);
    return core::error::ok;
}

core::error configuration_builder::bind_endpoints(const endpoint_binding& binding) noexcept
{
    if (m_binding_count >= k_max_endpoint_bindings)
    {
        return core::error::table_full;
    }
    for (size_t i = 0U; i < m_binding_count; ++i)
    {
        if (m_bindings[i].interface_number == binding.interface_number &&
            m_bindings[i].alternate_setting == binding.alternate_setting)
        {
            return core::error::already_exists;
        }
    }
    m_bindings[m_binding_count] = binding;
    ++m_binding_count;
    return core::error::ok;
}

// ── finalize ─────────────────────────────────────────────────
core::result<std::span<const uint8_t>>
configuration_builder::finish(const uint8_t configuration_value, const uint8_t i_configuration,
                              const uint8_t bm_attributes, const uint8_t b_max_power) noexcept
{
    if (m_finished)
    {
        return core::error::invalid_state;
    }
    if (m_interface_count == 0U || configuration_value == 0U || (bm_attributes & 0x80U) == 0U ||
        (bm_attributes & 0x1FU) != 0U)
    {
        return core::error::invalid_argument;
    }
    if (m_size > 0xFFFFU)
    {
        return core::error::overflow;
    }

    configuration_descriptor header{};
    header.w_total_length = static_cast<uint16_t>(m_size);
    header.b_num_interfaces = m_interface_count;
    header.b_configuration_value = configuration_value;
    header.i_configuration = i_configuration;
    header.bm_attributes = bm_attributes;
    header.b_max_power = b_max_power;
    const core::error encode_error =
        header.encode(std::span<uint8_t>{m_bytes.data(), configuration_descriptor::k_size});
    if (encode_error != core::error::ok)
    {
        return encode_error;
    }

    m_configuration_value = configuration_value;
    m_bm_attributes = bm_attributes;
    m_finished = true;
    return std::span<const uint8_t>{m_bytes.data(), m_size};
}

// ── file-local helpers ───────────────────────────────────────
core::error configuration_builder::append_bytes(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() > k_max_config_bytes - m_size)
    {
        return core::error::no_buffer;
    }
    for (size_t i = 0U; i < bytes.size(); ++i)
    {
        m_bytes[m_size + i] = bytes[i];
    }
    m_size += bytes.size();
    return core::error::ok;
}

} // namespace iris::usb::composite
