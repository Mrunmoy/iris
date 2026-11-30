// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file hub.hpp
/// @brief Hub class request vocabulary and TT route bookkeeping (USB 2.0 Ch. 11).
/// @note Frozen M3 contract for hub/TT types used by the host stack and drivers.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/pal/host_controller.hpp"
#include "iris/usb/types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::host
{

/// @brief Hub descriptor type (USB 2.0 Table 11-13): bDescriptorType = 0x29.
inline constexpr uint8_t k_hub_descriptor_type = 0x29U;

/// @brief Hub class request codes (USB 2.0 Table 11-15).
inline constexpr uint8_t k_hub_request_get_status = 0U;
inline constexpr uint8_t k_hub_request_clear_feature = 1U;
inline constexpr uint8_t k_hub_request_set_feature = 3U;
inline constexpr uint8_t k_hub_request_get_descriptor = 6U;
inline constexpr uint8_t k_hub_request_set_descriptor = 7U;
inline constexpr uint8_t k_hub_request_clear_tt_buffer = 8U;
inline constexpr uint8_t k_hub_request_reset_tt = 9U;
inline constexpr uint8_t k_hub_request_get_tt_state = 10U;
inline constexpr uint8_t k_hub_request_stop_tt = 11U;

/// @brief Port feature selectors (USB 2.0 Table 11-17).
inline constexpr uint16_t k_port_connection = 0U;
inline constexpr uint16_t k_port_enable = 1U;
inline constexpr uint16_t k_port_suspend = 2U;
inline constexpr uint16_t k_port_over_current = 3U;
inline constexpr uint16_t k_port_reset = 4U;
inline constexpr uint16_t k_port_power = 8U;
inline constexpr uint16_t k_port_low_speed = 9U;
inline constexpr uint16_t k_c_port_connection = 16U;
inline constexpr uint16_t k_c_port_enable = 17U;
inline constexpr uint16_t k_c_port_suspend = 18U;
inline constexpr uint16_t k_c_port_over_current = 19U;
inline constexpr uint16_t k_c_port_reset = 20U;

/// @brief Decoded hub descriptor fields used by the host (USB 2.0 §11.23.2.1).
struct hub_descriptor
{
    static constexpr size_t k_min_size = 7U; ///< Bytes before DeviceRemovable/PortPwrCtrlMask.
    uint8_t b_nbr_ports{0U};                 ///< Number of downstream ports.
    uint16_t w_hub_characteristics{0U};      ///< Hub characteristics word.
    uint8_t b_pwr_on_2_good{0U};             ///< Power-on to power-good time (2 ms units).
    uint8_t b_hub_contr_current{0U};         ///< Max hub controller current (mA).

    /// @brief Decode the fixed hub-descriptor header.
    /// @param bytes Wire bytes including bLength/bDescriptorType.
    [[nodiscard]] static core::result<hub_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief Port status and change bits (USB 2.0 §11.24.2.7).
struct port_status
{
    uint16_t status{0U}; ///< wPortStatus.
    uint16_t change{0U}; ///< wPortChange.

    [[nodiscard]] constexpr bool connected() const noexcept
    {
        return (status & 0x0001U) != 0U;
    }
    [[nodiscard]] constexpr bool enabled() const noexcept
    {
        return (status & 0x0002U) != 0U;
    }
    [[nodiscard]] constexpr bool reset() const noexcept
    {
        return (status & 0x0010U) != 0U;
    }
    [[nodiscard]] constexpr bool power() const noexcept
    {
        return (status & 0x0100U) != 0U;
    }
    [[nodiscard]] constexpr bool low_speed() const noexcept
    {
        return (status & 0x0200U) != 0U;
    }
    [[nodiscard]] constexpr bool high_speed() const noexcept
    {
        return (status & 0x0400U) != 0U;
    }

    /// @brief Decode a 4-byte GetPortStatus payload.
    [[nodiscard]] static core::result<port_status> decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief Build a split-transaction route for a full/low-speed device behind a HS hub.
/// @param hub_address Address of the high-speed hub owning the TT.
/// @param hub_port Downstream port number on that hub (1-based).
[[nodiscard]] constexpr pal::hcd_split_route make_tt_route(const uint8_t hub_address,
                                                           const uint8_t hub_port) noexcept
{
    return pal::hcd_split_route{hub_address, hub_port};
}

} // namespace iris::host
