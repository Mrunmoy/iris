// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file host_listener.hpp
/// @brief Application notifications from the host enumerator.
/// @note Frozen M3 contract.

#pragma once

#include "iris/core/error.hpp"
#include "iris/usb/types.hpp"

#include <cstdint>

namespace iris::host
{

/// @brief Visible host-side device attachment state after enumeration progress.
enum class device_attach_state : uint8_t
{
    attached,   ///< Debounced attach; not yet reset.
    defaulted,  ///< Reset complete; answering at address 0.
    addressed,  ///< SET_ADDRESS committed.
    configured, ///< SET_CONFIGURATION succeeded.
    detached,   ///< Port disconnect or failed enumeration.
};

/// @brief Optional application hook for host enumeration events.
/// @note Every method has a no-op default. Called from the host stack poll path only.
class host_listener
{
public:
    /// @brief Enumeration state for one root-port device changed.
    /// @param root_port 1-based root port.
    /// @param address Device address (0 before SET_ADDRESS completes).
    /// @param state New attach state.
    /// @param speed Negotiated speed (meaningful from defaulted onward).
    virtual void on_device_state(uint8_t /*root_port*/, uint8_t /*address*/,
                                 device_attach_state /*state*/, usb::speed /*speed*/) noexcept
    {
    }

    /// @brief Enumeration failed on a root port.
    /// @param root_port 1-based root port.
    /// @param reason Failure code (timeout, stall, malformed, table_full, ...).
    virtual void on_enumeration_failed(uint8_t /*root_port*/, core::error /*reason*/) noexcept {}

protected:
    ~host_listener() noexcept = default;
};

} // namespace iris::host
