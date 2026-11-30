// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file descriptor_provider.hpp
/// @brief Source of encoded descriptors and endpoint layout for the device stack.
/// @note Frozen M2 contract. The device stack never builds descriptors itself; an application
///       or the composite builder (M8) implements this interface over constant tables.

#pragma once

#include "iris/core/result.hpp"
#include "iris/pal/device_controller.hpp"
#include "iris/usb/types.hpp"

#include <cstdint>
#include <span>

namespace iris::device
{

/// @brief Supplies wire-encoded descriptors and per-interface endpoint layouts.
/// @note All returned spans must refer to storage that outlives the device stack.
class descriptor_provider
{
public:
    // ── descriptors ──────────────────────────────────────────

    /// @brief Return the encoded descriptor answering GET_DESCRIPTOR (USB 2.0 §9.4.3).
    /// @param type Descriptor type (high byte of wValue, Table 9-5). The stack asks for device
    ///        (1), configuration (2), string (3), device qualifier (6), other-speed
    ///        configuration (7), and BOS (15). Other types are refused before this call.
    /// @param index Descriptor index (low byte of wValue).
    /// @param language_id wIndex: language ID for string descriptors, otherwise zero.
    /// @param bus_speed Speed the device is operating at; selects full- or high-speed variants
    ///        of configuration, device qualifier, and other-speed configuration descriptors.
    /// @return The full descriptor bytes (for a configuration, all wTotalLength bytes), or
    ///         @ref core::error::not_found. The stack truncates to wLength itself.
    [[nodiscard]] virtual core::result<std::span<const uint8_t>>
    descriptor(uint8_t type, uint8_t index, uint16_t language_id,
               usb::speed bus_speed) const noexcept = 0;

    // ── configuration layout ─────────────────────────────────

    /// @brief Return the number of interfaces in a configuration.
    /// @param configuration_value bConfigurationValue (non-zero).
    /// @return Interface count, or @ref core::error::not_found for an unknown configuration.
    [[nodiscard]] virtual core::result<uint8_t>
    interface_count(uint8_t configuration_value) const noexcept = 0;

    /// @brief Return the endpoints of one interface alternate setting.
    /// @param configuration_value bConfigurationValue (non-zero).
    /// @param interface_number bInterfaceNumber.
    /// @param alternate_setting bAlternateSetting.
    /// @param bus_speed Operating speed (max packet sizes differ between speeds).
    /// @return Endpoint configs (possibly empty), or @ref core::error::not_found when the
    ///         configuration, interface, or alternate setting does not exist.
    [[nodiscard]] virtual core::result<std::span<const pal::dcd_endpoint_config>>
    endpoints(uint8_t configuration_value, uint8_t interface_number, uint8_t alternate_setting,
              usb::speed bus_speed) const noexcept = 0;

    // ── status ───────────────────────────────────────────────

    /// @brief Report the Self Powered bit for GET_STATUS(device) (USB 2.0 §9.4.5).
    /// @param configuration_value Current configuration (0 when unconfigured).
    [[nodiscard]] virtual bool self_powered(uint8_t configuration_value) const noexcept = 0;

    /// @brief Report whether a configuration declares remote wakeup support (bmAttributes D5).
    /// @param configuration_value Configuration to query. Zero means "does any configuration of
    ///        this device declare remote wakeup?", used while the device is in the Address state
    ///        (no current configuration) for SET/CLEAR_FEATURE(DEVICE_REMOTE_WAKEUP) and
    ///        GET_STATUS(device).
    [[nodiscard]] virtual bool
    remote_wakeup_supported(uint8_t configuration_value) const noexcept = 0;

protected:
    ~descriptor_provider() noexcept = default;
};

} // namespace iris::device
