// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file provider.hpp
/// @brief descriptor_provider backed by a composite configuration_builder (USB-IAD-001).
#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/device/descriptor_provider.hpp"
#include "iris/usb/ch9.hpp"
#include "iris/usb/composite/builder.hpp"
#include "iris/usb/descriptors.hpp"
#include "iris/usb/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::usb::composite
{

/// @brief Static descriptor table for a single-configuration composite device.
/// @note Call @ref load after finishing a @ref configuration_builder. Single-context use.
class composite_provider final : public device::descriptor_provider
{
public:
    static constexpr size_t k_max_config_bytes = configuration_builder::k_max_config_bytes;
    static constexpr size_t k_max_endpoint_bindings =
        configuration_builder::k_max_endpoint_bindings;
    static constexpr size_t k_max_strings = 16U;       ///< Nonzero string slots.
    static constexpr size_t k_max_string_bytes = 128U; ///< Encoded string descriptor capacity.

    // ── construction ─────────────────────────────────────────

    /// @brief Construct an empty provider (all queries return not_found until @ref load).
    composite_provider() noexcept = default;

    /// @brief Disabled to preserve buffer identity.
    composite_provider(const composite_provider&) = delete;
    /// @brief Disabled to preserve buffer identity.
    composite_provider& operator=(const composite_provider&) = delete;
    /// @brief Disabled to preserve buffer identity.
    composite_provider(composite_provider&&) = delete;
    /// @brief Disabled to preserve buffer identity.
    composite_provider& operator=(composite_provider&&) = delete;

    // ── load ─────────────────────────────────────────────────

    /// @brief Load device + finished configuration from a builder.
    /// @param device Host-order device fields; IAD class codes are applied when the builder used
    ///        IADs. @c b_num_configurations is forced to 1.
    /// @param builder Finished builder whose configuration and endpoint bindings are copied.
    /// @return ok, invalid_state if the builder was not finished, or invalid_length.
    [[nodiscard]] core::error load(device_descriptor device,
                                   const configuration_builder& builder) noexcept;

    /// @brief Install an optional encoded string descriptor (index 1..N).
    /// @param index Non-zero string index.
    /// @param encoded Full string descriptor bytes including header.
    /// @return ok or invalid_argument for invalid index or descriptor structure.
    [[nodiscard]] core::error set_string(uint8_t index, std::span<const uint8_t> encoded) noexcept;

    /// @brief Install descriptor-zero (language ID list).
    /// @param encoded Full string descriptor zero bytes.
    /// @return ok or invalid_length.
    [[nodiscard]] core::error set_string_zero(std::span<const uint8_t> encoded) noexcept;

    // ── descriptor_provider ──────────────────────────────────

    /// @brief Look up an installed wire descriptor.
    /// @param type Descriptor type. @param index Descriptor index.
    /// @param language_id Requested language. @param bus_speed Negotiated speed.
    /// @return Borrowed descriptor bytes or not_found.
    [[nodiscard]] core::result<std::span<const uint8_t>>
    descriptor(uint8_t type, uint8_t index, uint16_t language_id,
               usb::speed bus_speed) const noexcept override;

    /// @brief Query the loaded configuration interface count.
    /// @param configuration_value Configuration address. @return Count or not_found.
    [[nodiscard]] core::result<uint8_t>
    interface_count(uint8_t configuration_value) const noexcept override;

    /// @brief Query a layout, including valid zero-endpoint interfaces.
    /// @param configuration_value Configuration address. @param interface_number Interface.
    /// @param alternate_setting Alternate. @param bus_speed Negotiated speed.
    /// @return Borrowed endpoint layout or not_found.
    [[nodiscard]] core::result<std::span<const pal::dcd_endpoint_config>>
    endpoints(uint8_t configuration_value, uint8_t interface_number, uint8_t alternate_setting,
              usb::speed bus_speed) const noexcept override;

    /// @brief Read the configuration self-power flag.
    /// @param configuration_value Configuration address. @return Flag value.
    [[nodiscard]] bool self_powered(uint8_t configuration_value) const noexcept override;

    /// @brief Read the configuration remote-wakeup flag.
    /// @param configuration_value Configuration address. @return Flag value.
    [[nodiscard]] bool remote_wakeup_supported(uint8_t configuration_value) const noexcept override;

    // ── observers ────────────────────────────────────────────

    /// @brief Whether the loaded configuration emitted at least one IAD.
    [[nodiscard]] bool uses_iad() const noexcept
    {
        return m_uses_iad;
    }

    /// @brief Host-order device descriptor currently served.
    [[nodiscard]] const device_descriptor& device() const noexcept
    {
        return m_device_fields;
    }

private:
    device_descriptor m_device_fields{};
    std::array<uint8_t, device_descriptor::k_size> m_device_wire{};
    std::array<uint8_t, k_max_config_bytes> m_config{};
    size_t m_config_len{0U};
    uint8_t m_configuration_value{0U};
    uint8_t m_interface_count{0U};
    uint8_t m_bm_attributes{0U};
    bool m_uses_iad{false};
    bool m_loaded{false};

    std::array<endpoint_binding, k_max_endpoint_bindings> m_bindings{};
    size_t m_binding_count{0U};

    std::array<uint8_t, k_max_string_bytes> m_string_zero{};
    size_t m_string_zero_len{0U};
    std::array<std::array<uint8_t, k_max_string_bytes>, k_max_strings> m_strings{};
    std::array<size_t, k_max_strings> m_string_lengths{};
};

} // namespace iris::usb::composite
