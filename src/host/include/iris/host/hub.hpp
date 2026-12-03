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

#include <array>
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
    /// @brief Whether port overcurrent is asserted.
    [[nodiscard]] constexpr bool overcurrent() const noexcept
    {
        return (status & 8U) != 0U;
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

// ── hub requests and downstream state ─────────────────────────

/// @brief Build GetHubDescriptor (USB-2.0 Table 11-16).
/// @param length Maximum response size.
/// @return Class/device IN setup packet.
[[nodiscard]] constexpr usb::setup_packet make_get_hub_descriptor(uint16_t length) noexcept
{
    return {0xA0U, 6U, 0x2900U, 0U, length};
}
/// @brief Build GetHubStatus.
/// @return Class/device IN request for four bytes.
[[nodiscard]] constexpr usb::setup_packet make_get_hub_status() noexcept
{
    return {0xA0U, 0U, 0U, 0U, 4U};
}
/// @brief Build GetPortStatus.
/// @param port One-based downstream port.
/// @return Class/other IN request for four bytes.
[[nodiscard]] constexpr usb::setup_packet make_get_port_status(uint8_t port) noexcept
{
    return {0xA3U, 0U, 0U, port, 4U};
}
/// @brief Build SetPortFeature.
/// @param port One-based downstream port.
/// @param feature Table 11-17 selector.
/// @return Class/other OUT setup packet.
[[nodiscard]] constexpr usb::setup_packet make_set_port_feature(uint8_t port,
                                                                uint16_t feature) noexcept
{
    return {0x23U, 3U, feature, port, 0U};
}
/// @brief Build ClearPortFeature.
/// @param port One-based downstream port.
/// @param feature Table 11-17 selector.
/// @return Class/other OUT setup packet.
[[nodiscard]] constexpr usb::setup_packet make_clear_port_feature(uint8_t port,
                                                                  uint16_t feature) noexcept
{
    return {0x23U, 1U, feature, port, 0U};
}

/// @brief Decode hub bit 0 and port bits 1..N (USB-2.0 §11.12.4).
/// @param bytes Interrupt-IN payload.
/// @param ports Number of downstream ports, 1..31.
/// @return Mask or invalid_argument/invalid_length; padding bits are ignored.
[[nodiscard]] core::result<uint32_t> decode_status_change_bitmap(std::span<const uint8_t> bytes,
                                                                 uint8_t ports) noexcept;

/// @brief Bounded state for up to 31 downstream ports (USB-HUB-002).
class hub_port_tracker
{
public:
    /// @brief Configure port count and power-good deadline; clears previous state.
    /// @param descriptor Validated hub descriptor.
    /// @param now_us Time when port power was applied.
    /// @return ok or invalid_argument for unsupported port counts.
    [[nodiscard]] core::error configure(const hub_descriptor& descriptor, uint64_t now_us) noexcept;
    /// @brief Report whether the power-on settling delay elapsed.
    /// @param now_us Current monotonic time.
    /// @return True once 2*bPwrOn2PwrGood ms elapsed.
    [[nodiscard]] bool power_ready(uint64_t now_us) const noexcept
    {
        return m_ports != 0U && now_us >= m_ready;
    }
    /// @brief Accumulate interrupt change bits until acknowledged.
    /// @param bytes Interrupt-IN bitmap.
    /// @return ok or bitmap decoding error.
    [[nodiscard]] core::error observe_changes(std::span<const uint8_t> bytes) noexcept;
    /// @brief Update connection, enable, reset, overcurrent and change state.
    /// @param port One-based port.
    /// @param status GetPortStatus result.
    /// @return ok or invalid_argument.
    [[nodiscard]] core::error update(uint8_t port, port_status status) noexcept;
    /// @brief Read stored port status.
    /// @param port One-based port.
    /// @return Status or invalid_argument.
    [[nodiscard]] core::result<port_status> status(uint8_t port) const noexcept;
    /// @brief Read outstanding hub/port changes.
    /// @return Bit zero denotes hub; bits 1..N denote ports.
    [[nodiscard]] uint32_t pending_changes() const noexcept
    {
        return m_pending;
    }
    /// @brief Clear changes after successful class requests acknowledge them.
    /// @param mask Bits to clear.
    void acknowledge(uint32_t mask) noexcept
    {
        m_pending &= ~mask;
    }

private:
    std::array<port_status, 31U> m_status{};
    uint8_t m_ports{0U};
    uint32_t m_pending{0U};
    uint64_t m_ready{0U};
};

} // namespace iris::host
