// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file builder.hpp
/// @brief Allocation-free composite configuration builder with IAD grouping (USB-IAD-001).
#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/pal/device_controller.hpp"
#include "iris/usb/ch9.hpp"
#include "iris/usb/descriptors.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::usb::composite
{

/// @brief Apply Multi-Interface Function device class codes required when IADs are present.
/// @param device Host-order device descriptor to update.
/// @note USB-IAD-CLASS-1.0 Table 1-1: bDeviceClass/SubClass/Protocol = 0xEF / 0x02 / 0x01.
inline void apply_iad_device_codes(device_descriptor& device) noexcept
{
    device.b_device_class = ch9::k_iad_device_class;
    device.b_device_sub_class = ch9::k_iad_device_sub_class;
    device.b_device_protocol = ch9::k_iad_device_protocol;
}

/// @brief Endpoint layout keyed by interface alternate setting.
struct endpoint_binding
{
    uint8_t interface_number{0U};                          ///< bInterfaceNumber.
    uint8_t alternate_setting{0U};                         ///< bAlternateSetting.
    std::span<const pal::dcd_endpoint_config> endpoints{}; ///< Layout for the device stack.
};

/// @brief Builds a single configuration blob by concatenating IAD-grouped function descriptors.
/// @note Caller-owned endpoint spans must outlive the builder. Single-context use.
class configuration_builder
{
public:
    static constexpr size_t k_max_config_bytes = 512U;     ///< Encoded configuration capacity.
    static constexpr size_t k_max_endpoint_bindings = 32U; ///< Endpoint layout table capacity.

    // ── construction ─────────────────────────────────────────

    /// @brief Construct an empty builder with a reserved configuration header prefix.
    configuration_builder() noexcept;

    /// @brief Disabled to preserve buffer identity.
    configuration_builder(const configuration_builder&) = delete;
    /// @brief Disabled to preserve buffer identity.
    configuration_builder& operator=(const configuration_builder&) = delete;
    /// @brief Disabled to preserve buffer identity.
    configuration_builder(configuration_builder&&) = delete;
    /// @brief Disabled to preserve buffer identity.
    configuration_builder& operator=(configuration_builder&&) = delete;

    // ── functions ────────────────────────────────────────────

    /// @brief Append an IAD followed by the contiguous function descriptor body.
    /// @param iad Association fields; @c b_first_interface must equal the next free interface.
    /// @param body Interface (+ class-specific + endpoint) descriptors for the function.
    /// @return ok, invalid_argument for a non-contiguous IAD, or no_buffer / invalid_length.
    [[nodiscard]] core::error add_associated_function(const interface_association_descriptor& iad,
                                                      std::span<const uint8_t> body) noexcept;

    /// @brief Append a single-interface (or pre-numbered) group without emitting an IAD.
    /// @param body Interface (+ class-specific + endpoint) descriptors.
    /// @param interface_count Number of interfaces contributed by @p body.
    /// @return ok, invalid_argument for a zero count, or no_buffer / invalid_length.
    [[nodiscard]] core::error add_interface_group(std::span<const uint8_t> body,
                                                  uint8_t interface_count) noexcept;

    /// @brief Record endpoint layout for one interface alternate setting.
    /// @param binding Endpoint span; storage must outlive the builder / provider.
    /// @return ok, invalid_argument for a duplicate key, or table_full.
    [[nodiscard]] core::error bind_endpoints(const endpoint_binding& binding) noexcept;

    // ── finalize ─────────────────────────────────────────────

    /// @brief Write the configuration header and return the encoded blob.
    /// @param configuration_value Non-zero bConfigurationValue.
    /// @param i_configuration String index for this configuration.
    /// @param bm_attributes Configuration attribute bitmap.
    /// @param b_max_power Maximum bus power in units of 2 mA.
    /// @return Encoded configuration bytes, or invalid_state if no interfaces were added.
    [[nodiscard]] core::result<std::span<const uint8_t>> finish(uint8_t configuration_value,
                                                                uint8_t i_configuration,
                                                                uint8_t bm_attributes,
                                                                uint8_t b_max_power) noexcept;

    // ── observers ────────────────────────────────────────────

    /// @brief Whether at least one IAD was emitted.
    [[nodiscard]] bool uses_iad() const noexcept
    {
        return m_uses_iad;
    }

    /// @brief Total interfaces appended so far.
    [[nodiscard]] uint8_t interface_count() const noexcept
    {
        return m_interface_count;
    }

    /// @brief Next free bInterfaceNumber.
    [[nodiscard]] uint8_t next_interface_number() const noexcept
    {
        return m_interface_count;
    }

    /// @brief Endpoint bindings recorded so far.
    [[nodiscard]] std::span<const endpoint_binding> endpoint_bindings() const noexcept
    {
        return std::span<const endpoint_binding>{m_bindings.data(), m_binding_count};
    }

    /// @brief Encoded configuration length after a successful @ref finish (otherwise zero).
    [[nodiscard]] size_t encoded_size() const noexcept
    {
        return m_finished ? m_size : 0U;
    }

    /// @brief Encoded configuration bytes after a successful @ref finish.
    [[nodiscard]] std::span<const uint8_t> bytes() const noexcept
    {
        if (!m_finished)
        {
            return {};
        }
        return std::span<const uint8_t>{m_bytes.data(), m_size};
    }

    /// @brief bConfigurationValue written by @ref finish.
    [[nodiscard]] uint8_t configuration_value() const noexcept
    {
        return m_configuration_value;
    }

    /// @brief bmAttributes written by @ref finish.
    [[nodiscard]] uint8_t bm_attributes() const noexcept
    {
        return m_bm_attributes;
    }

private:
    [[nodiscard]] core::error append_bytes(std::span<const uint8_t> bytes) noexcept;

    std::array<uint8_t, k_max_config_bytes> m_bytes{};
    size_t m_size{configuration_descriptor::k_size};
    uint8_t m_interface_count{0U};
    uint8_t m_configuration_value{0U};
    uint8_t m_bm_attributes{0U};
    bool m_uses_iad{false};
    bool m_finished{false};
    std::array<endpoint_binding, k_max_endpoint_bindings> m_bindings{};
    size_t m_binding_count{0U};
};

} // namespace iris::usb::composite
