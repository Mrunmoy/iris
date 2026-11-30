// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file device_state.hpp
/// @brief Visible USB device states (USB 2.0 §9.1.1, Figure 9-1, Table 9-1).

#pragma once

#include <cstdint>
#include <string_view>

namespace iris::device
{

/// @brief Visible device state as seen by the host (USB 2.0 §9.1.1).
/// @note @ref device_state::suspended overlays Powered, Default, Address, and Configured; the
///       device returns to the state it was suspended from on bus activity (Figure 9-1).
enum class device_state : uint8_t
{
    detached,   ///< Not attached to the bus (pull-up off); outside the specification's scope.
    attached,   ///< Attached, VBUS not (yet) reported.
    powered,    ///< Attached and VBUS present, no bus reset seen.
    default_,   ///< Reset, answering at the default address 0.
    address,    ///< Unique address assigned, not configured.
    configured, ///< Non-zero configuration selected.
    suspended,  ///< No bus activity for 3 ms; address and configuration retained.
};

/// @brief Return a static name for a device state.
/// @param state State to name.
/// @return Non-owning lower-case name.
[[nodiscard]] constexpr std::string_view to_string(const device_state state) noexcept
{
    switch (state)
    {
        case device_state::detached: return "detached";
        case device_state::attached: return "attached";
        case device_state::powered: return "powered";
        case device_state::default_: return "default";
        case device_state::address: return "address";
        case device_state::configured: return "configured";
        case device_state::suspended: return "suspended";
    }
    return "unknown";
}

} // namespace iris::device
