// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file ecm.hpp
/// @brief CDC Ethernet Control Model framing and notifications (USB-ECM-001).
/// @note Spec: ECM120 §§3.3–3.4, 6.2.4, 6.3; CDC120 §6.3.1 / §6.3.3.

#pragma once

#include "iris/bridge/network_interface.hpp"
#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/device/control_handler.hpp"
#include "iris/usb/types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::cdc
{

inline constexpr uint8_t k_request_set_ethernet_packet_filter = 0x43U;
inline constexpr uint8_t k_notification_network_connection = 0x00U;
inline constexpr uint8_t k_notification_connection_speed_change = 0x2AU;

inline constexpr uint16_t k_packet_type_promiscuous = 0x0001U;
inline constexpr uint16_t k_packet_type_all_multicast = 0x0002U;
inline constexpr uint16_t k_packet_type_directed = 0x0004U;
inline constexpr uint16_t k_packet_type_broadcast = 0x0008U;
inline constexpr uint16_t k_packet_type_multicast = 0x0010U;

struct network_connection_notification
{
    static constexpr size_t k_size = 8U;
    uint8_t interface_number{0U};
    bool connected{false};

    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    [[nodiscard]] static core::result<network_connection_notification>
    decode(std::span<const uint8_t> bytes) noexcept;
};

struct connection_speed_change_notification
{
    static constexpr size_t k_size = 16U;
    uint8_t interface_number{0U};
    uint32_t dl_bit_rate{0U};
    uint32_t ul_bit_rate{0U};

    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    [[nodiscard]] static core::result<connection_speed_change_notification>
    decode(std::span<const uint8_t> bytes) noexcept;
};

[[nodiscard]] core::error ecm_validate_frame_excludes_fcs(std::span<const uint8_t> frame,
                                                          size_t max_segment) noexcept;

class ecm_device final : public device::control_handler
{
public:
    explicit ecm_device(bridge::network_interface& net, uint8_t interface_number = 0U) noexcept;

    [[nodiscard]] core::result<size_t> handle_request(const usb::setup_packet& setup,
                                                      std::span<uint8_t> data) noexcept override;

    [[nodiscard]] core::error on_interface_changed(uint8_t interface_number,
                                                   uint8_t alternate_setting) noexcept override;

    [[nodiscard]] core::error feed_bulk_out(std::span<const uint8_t> frame) noexcept;
    [[nodiscard]] core::result<size_t> pull_bulk_in(std::span<uint8_t> out) noexcept;

    [[nodiscard]] uint16_t packet_filter() const noexcept
    {
        return m_packet_filter;
    }
    [[nodiscard]] bool data_alt_active() const noexcept
    {
        return m_data_alt_active;
    }

private:
    bridge::network_interface& m_net;
    uint8_t m_interface{0U};
    uint16_t m_packet_filter{k_packet_type_directed | k_packet_type_broadcast |
                             k_packet_type_multicast};
    bool m_data_alt_active{false};
};

} // namespace iris::cdc
