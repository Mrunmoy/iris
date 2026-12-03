// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file class_driver.hpp
/// @brief Host-side class driver binding hook for an enumerated interface.
/// @note Frozen M3 contract.

#pragma once

#include "iris/core/error.hpp"
#include "iris/pal/host_controller.hpp"
#include "iris/usb/types.hpp"

#include <cstdint>
#include <span>

namespace iris::host
{

/// @brief One bound interface presented to a class driver after SET_CONFIGURATION.
struct interface_binding
{
    uint8_t device_address{0U};                   ///< Assigned device address (1..127).
    uint8_t configuration_value{0U};              ///< Active bConfigurationValue.
    uint8_t interface_number{0U};                 ///< bInterfaceNumber.
    uint8_t alternate_setting{0U};                ///< Current bAlternateSetting (0 after config).
    uint8_t interface_class{0U};                  ///< bInterfaceClass.
    uint8_t interface_sub_class{0U};              ///< bInterfaceSubClass.
    uint8_t interface_protocol{0U};               ///< bInterfaceProtocol.
    usb::speed bus_speed{usb::speed::full};       ///< Negotiated device speed.
    uint8_t root_port{0U};                        ///< Physical root port.
    uint8_t ep0_mps{8U};                          ///< Control endpoint packet size.
    pal::hcd_split_route split{};                 ///< Transaction translator route.
    std::span<const uint8_t> config_descriptor{}; ///< Valid only during on_bound().
};

/// @brief Host class driver served by the enumerator after a device is configured.
/// @note The host stack calls @ref on_bound once per matching interface and @ref on_unbound when
///       the device is reset, reconfigured, or disconnected.
class class_driver
{
public:
    // ── class callbacks ──────────────────────────────────────

    /// @brief A matching interface became active.
    /// @param binding Interface identity and bus context.
    /// @return @ref core::error::ok to accept, any error to leave the interface unbound.
    [[nodiscard]] virtual core::error on_bound(const interface_binding& binding) noexcept = 0;

    /// @brief The interface is no longer active.
    /// @param binding Same identity previously passed to @ref on_bound.
    virtual void on_unbound(const interface_binding& /*binding*/) noexcept {}

    /// @brief Return ownership of a completed class transfer's buffers.
    /// @param handle Submitted handle.
    /// @param status Completion status.
    /// @param actual_length Bytes transferred.
    /// @note The ownership slot is released before this callback; resubmission is safe.
    virtual void on_transfer_complete(pal::hcd_transfer_handle /*handle*/,
                                      pal::hcd_transfer_status /*status*/,
                                      uint32_t /*actual_length*/) noexcept
    {
    }

protected:
    ~class_driver() noexcept = default;
};

} // namespace iris::host
