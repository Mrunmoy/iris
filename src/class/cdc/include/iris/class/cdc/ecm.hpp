// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file ecm.hpp
/// @brief CDC Ethernet Control Model framing and notifications (USB-ECM-001).
/// @note Spec: USB-CDC-1.2-PACKAGE ECM120 §§3.3–3.4, 5.4, 6.2.4, 6.3; CDC120 §6.3.

#pragma once

#include "iris/bridge/network_interface.hpp"
#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/core/ring_buffer.hpp"
#include "iris/device/control_handler.hpp"
#include "iris/usb/types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::cdc
{

// ── constants ────────────────────────────────────────────────

inline constexpr uint8_t k_request_set_ethernet_packet_filter = 0x43U;   ///< ECM120 Table 6.
inline constexpr uint8_t k_notification_network_connection = 0x00U;      ///< ECM120 Table 11.
inline constexpr uint8_t k_notification_connection_speed_change = 0x2AU; ///< ECM120 Table 11.

inline constexpr uint16_t k_packet_type_promiscuous = 0x0001U;   ///< PACKET_TYPE_PROMISCUOUS.
inline constexpr uint16_t k_packet_type_all_multicast = 0x0002U; ///< PACKET_TYPE_ALL_MULTICAST.
inline constexpr uint16_t k_packet_type_directed = 0x0004U;      ///< PACKET_TYPE_DIRECTED.
inline constexpr uint16_t k_packet_type_broadcast = 0x0008U;     ///< PACKET_TYPE_BROADCAST.
inline constexpr uint16_t k_packet_type_multicast = 0x0010U;     ///< PACKET_TYPE_MULTICAST.
inline constexpr uint16_t k_packet_type_mask = 0x001FU;          ///< D15..D5 are reserved.

// ── notifications ────────────────────────────────────────────

/// @brief NETWORK_CONNECTION notification (CDC120 §6.3.1).
struct network_connection_notification
{
    static constexpr size_t k_size = 8U; ///< Header only; wLength = 0.
    uint8_t interface_number{0U};        ///< wIndex: communications interface.
    bool connected{false};               ///< wValue: 1 connected, 0 disconnected.

    /// @brief Serialise into @p out.
    /// @param out Destination; must hold @ref k_size bytes.
    /// @return ok, or invalid_length if @p out is too small.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;

    /// @brief Parse from @p bytes.
    /// @param bytes At least @ref k_size bytes.
    /// @return Decoded notification, invalid_length if truncated, malformed on bad fields.
    [[nodiscard]] static core::result<network_connection_notification>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief CONNECTION_SPEED_CHANGE notification (CDC120 §6.3.3, Table 21).
struct connection_speed_change_notification
{
    static constexpr size_t k_size = 16U; ///< 8-byte header + DLBitRate + ULBitRate.
    uint8_t interface_number{0U};         ///< wIndex: communications interface.
    uint32_t dl_bit_rate{0U};             ///< Downstream (device to host) bit rate.
    uint32_t ul_bit_rate{0U};             ///< Upstream (host to device) bit rate.

    /// @brief Serialise into @p out.
    /// @param out Destination; must hold @ref k_size bytes.
    /// @return ok, or invalid_length if @p out is too small.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;

    /// @brief Parse from @p bytes.
    /// @param bytes At least @ref k_size bytes.
    /// @return Decoded notification, invalid_length if truncated, malformed if wValue != 0 or
    ///         wLength != 8.
    [[nodiscard]] static core::result<connection_speed_change_notification>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief Bounded queue of link-state notifications for a CDC networking function.
/// @note A new link state supersedes notifications not yet delivered, so repeated alternate
///       setting toggles never overflow the queue.
class link_notification_queue
{
public:
    /// @brief Ordering of the notifications emitted on connect.
    enum class connect_order : uint8_t
    {
        connection_then_speed, ///< ECM120 §6.3 ordering.
        speed_then_connection, ///< NCM10 §7.1 ordering (speed first).
    };

    static constexpr size_t k_depth = 4U; ///< Bounded number of pending notifications.
    static constexpr size_t k_max_notification_size = 16U; ///< Largest encoded notification.

    /// @brief Create an empty queue.
    /// @param interface_number Communications interface reported in wIndex.
    /// @param link_speed_bps Bit rate reported in CONNECTION_SPEED_CHANGE (both directions).
    /// @param order Ordering used when the link connects.
    constexpr link_notification_queue(const uint8_t interface_number, const uint32_t link_speed_bps,
                                      const connect_order order) noexcept
        : m_interface(interface_number)
        , m_link_speed_bps(link_speed_bps)
        , m_order(order)
    {
    }

    /// @brief Replace pending notifications with the sequence for a new link state.
    /// @param connected New link state.
    /// @return ok, or queue_full (unreachable with @ref k_depth >= 2).
    /// @note On connect both NETWORK_CONNECTION and CONNECTION_SPEED_CHANGE are queued; on
    ///       disconnect only NETWORK_CONNECTION(0).
    [[nodiscard]] core::error queue_link_state(bool connected) noexcept;

    /// @brief Whether a notification is pending.
    /// @return true if @ref pop would produce bytes.
    [[nodiscard]] bool has_pending() const noexcept
    {
        return !m_pending.empty();
    }

    /// @brief Encode and dequeue the oldest notification.
    /// @param out Destination (8 or 16 bytes needed).
    /// @return Bytes written, would_block if empty, invalid_length if @p out is too small (the
    ///         notification stays queued).
    [[nodiscard]] core::result<size_t> pop(std::span<uint8_t> out) noexcept;

    /// @brief Drop every pending notification.
    void clear() noexcept
    {
        m_pending.clear();
    }

private:
    enum class kind : uint8_t
    {
        connected,
        disconnected,
        speed_change,
    };

    uint8_t m_interface{0U};
    uint32_t m_link_speed_bps{0U};
    connect_order m_order{connect_order::connection_then_speed};
    core::ring_buffer<kind, k_depth> m_pending{};
};

// ── framing ──────────────────────────────────────────────────

/// @brief Validate an ECM bulk frame (no FCS on the wire, ECM120 §3.3.1).
/// @param frame Frame bytes from destination address to end of data.
/// @param max_frame_bytes Largest permitted frame (bridge::network_interface::max_frame_bytes).
/// @return ok, or invalid_length if shorter than the 14-byte MAC header or too long.
[[nodiscard]] core::error ecm_validate_frame_excludes_fcs(std::span<const uint8_t> frame,
                                                          size_t max_frame_bytes) noexcept;

// ── device ───────────────────────────────────────────────────

/// @brief ECM function: communications interface requests, data alt setting, notifications.
class ecm_device final : public device::control_handler
{
public:
    /// @brief Largest notification produced by @ref pop_notification.
    static constexpr size_t k_max_notification_size =
        link_notification_queue::k_max_notification_size;

    /// @brief Create an ECM function.
    /// @param net Bridge the data interface forwards frames to and from.
    /// @param comm_interface Communications interface number (SET_ETHERNET_PACKET_FILTER wIndex).
    /// @param data_interface Data interface number (SET_INTERFACE target, alt 0 or 1).
    /// @param link_speed_bps Bit rate reported in CONNECTION_SPEED_CHANGE (both directions).
    explicit ecm_device(bridge::network_interface& net, uint8_t comm_interface = 0U,
                        uint8_t data_interface = 1U,
                        uint32_t link_speed_bps = 100'000'000U) noexcept;

    // ── requests ─────────────────────────────────────────────

    /// @brief Serve SET_ETHERNET_PACKET_FILTER on the communications interface.
    /// @param setup SETUP packet.
    /// @param data Unused (request has no data stage).
    /// @return 0 on success, unsupported for foreign requests, stall if wLength != 0.
    [[nodiscard]] core::result<size_t> handle_request(const usb::setup_packet& setup,
                                                      std::span<uint8_t> data) noexcept override;

    /// @brief SET_INTERFACE on one of this function's interfaces.
    /// @param interface_number bInterfaceNumber.
    /// @param alternate_setting 0 (no data endpoints) or 1 (bulk endpoints active) on the data
    ///        interface; only 0 on the communications interface.
    /// @return ok, invalid_argument for an undefined alternate setting, or the bridge's
    ///         link_up()/link_down() error (state is unchanged on failure).
    /// @note Queues NETWORK_CONNECTION (and CONNECTION_SPEED_CHANGE when connecting).
    [[nodiscard]] core::error on_interface_changed(uint8_t interface_number,
                                                   uint8_t alternate_setting) noexcept override;

    // ── data plane ───────────────────────────────────────────

    /// @brief Forward one host-to-device frame to the bridge.
    /// @param frame Frame received on bulk OUT.
    /// @return ok, invalid_state if alt 1 is not active, invalid_length on bad size, or the
    ///         bridge send error.
    [[nodiscard]] core::error feed_bulk_out(std::span<const uint8_t> frame) noexcept;

    /// @brief Pull one device-to-host frame from the bridge.
    /// @param out Destination for bulk IN.
    /// @return Bytes written, invalid_state if alt 1 is not active, or the bridge error.
    [[nodiscard]] core::result<size_t> pull_bulk_in(std::span<uint8_t> out) noexcept;

    // ── notifications ────────────────────────────────────────

    /// @brief Whether a notification is waiting for the interrupt IN endpoint.
    /// @return true if @ref pop_notification would produce bytes.
    [[nodiscard]] bool has_pending_notification() const noexcept
    {
        return m_notifications.has_pending();
    }

    /// @brief Dequeue the oldest notification.
    /// @param out Destination; must hold the notification (8 or 16 bytes).
    /// @return Bytes written, would_block if nothing is queued, or invalid_length if @p out is
    ///         too small (the notification stays queued).
    [[nodiscard]] core::result<size_t> pop_notification(std::span<uint8_t> out) noexcept;

    // ── observers ────────────────────────────────────────────

    /// @brief Current packet filter with reserved bits cleared.
    /// @return ECM120 Table 8 bitmap.
    [[nodiscard]] uint16_t packet_filter() const noexcept
    {
        return m_packet_filter;
    }

    /// @brief Whether the data interface is in alternate setting 1.
    /// @return true while bulk endpoints are active.
    [[nodiscard]] bool data_alt_active() const noexcept
    {
        return m_data_alt_active;
    }

private:
    bridge::network_interface& m_net;
    uint8_t m_comm_interface{0U};
    uint8_t m_data_interface{1U};
    uint16_t m_packet_filter{k_packet_type_directed | k_packet_type_broadcast |
                             k_packet_type_multicast};
    bool m_data_alt_active{false};
    link_notification_queue m_notifications;
};

} // namespace iris::cdc
