// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file control_handler.hpp
/// @brief Hook through which class and vendor drivers serve control requests.
/// @note Frozen M2 contract.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/pal/device_controller.hpp"
#include "iris/usb/types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::device
{

/// @brief Serves the control requests the standard Ch9 dispatcher does not own.
/// @note The device stack routes a request to a handler when its type is class or vendor, or
///       when it is a standard request addressed to an interface that the stack does not
///       implement itself (for example HID GET_DESCRIPTOR for a report descriptor).
///       Routing is by recipient: interface requests go to the handler that owns
///       wIndex[7:0]; endpoint requests go to the handler owning that endpoint; device
///       requests go to the device-level handler, if one is registered.
class control_handler
{
public:
    // ── requests ─────────────────────────────────────────────

    /// @brief Handle one control request.
    /// @param setup Decoded SETUP data.
    /// @param data For device-to-host requests: EP0 buffer to fill, already sized to
    ///        min(wLength, buffer capacity). For host-to-device requests with a Data stage:
    ///        the bytes received in that stage (called after it completes). Empty when
    ///        wLength is zero.
    /// @return Device-to-host: number of bytes written to @p data. Host-to-device: 0.
    ///         @ref core::error::unsupported (or any error) makes the stack return a protocol
    ///         STALL (USB 2.0 §8.5.3.4).
    [[nodiscard]] virtual core::result<size_t> handle_request(const usb::setup_packet& setup,
                                                              std::span<uint8_t> data) noexcept = 0;

    // ── notifications ────────────────────────────────────────

    /// @brief The device entered a configuration (non-zero) or left it (zero).
    /// @param configuration_value New bConfigurationValue.
    virtual void on_configuration_changed(uint8_t /*configuration_value*/) noexcept {}

    /// @brief SET_INTERFACE selected an alternate setting on an interface this handler owns.
    /// @param interface_number bInterfaceNumber.
    /// @param alternate_setting bAlternateSetting.
    /// @return @ref core::error::ok to accept, any error to STALL the request.
    [[nodiscard]] virtual core::error on_interface_changed(uint8_t /*interface_number*/,
                                                           uint8_t /*alternate_setting*/) noexcept
    {
        return core::error::ok;
    }

    /// @brief A transfer on an endpoint owned by this handler completed (DD-012).
    /// @param event The transfer_complete event as reported by the controller.
    /// @note The device stack calls the owning handler first, then @ref device_listener.
    virtual void on_transfer_complete(const pal::dcd_event& /*event*/) noexcept {}

    /// @brief CLEAR_FEATURE(ENDPOINT_HALT) reset an endpoint this handler owns (DD-012).
    /// @param address Endpoint whose halt was cleared.
    /// @note The device stack calls the owning handler first, then @ref device_listener.
    virtual void on_endpoint_halt_cleared(usb::endpoint_address /*address*/) noexcept {}

protected:
    ~control_handler() noexcept = default;
};

} // namespace iris::device
