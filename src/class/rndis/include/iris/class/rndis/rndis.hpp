// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file rndis.hpp
/// @brief RNDIS control engine, OID handling and PACKET_MSG data plane (USB-RNDIS-001).
/// @note Spec: MS-RNDIS §§2.2.1–2.2.14, §3.2 (device state machine); CDC
///       SEND_ENCAPSULATED_COMMAND (0x00) / GET_ENCAPSULATED_RESPONSE (0x01) and the
///       RESPONSE_AVAILABLE (0x01) notification (USB-CDC-1.2-PACKAGE CDC120 §6.2, §6.3).

#pragma once

#include "iris/bridge/network_interface.hpp"
#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/device/control_handler.hpp"
#include "iris/usb/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::rndis
{

// ── CDC encapsulation ────────────────────────────────────────

inline constexpr uint8_t k_send_encapsulated_command = 0x00U;       ///< CDC120 Table 19.
inline constexpr uint8_t k_get_encapsulated_response = 0x01U;       ///< CDC120 Table 19.
inline constexpr uint8_t k_notification_response_available = 0x01U; ///< CDC120 Table 20.
inline constexpr size_t k_notification_size = 8U; ///< RESPONSE_AVAILABLE has no data stage.

// ── message types (MS-RNDIS §2.2.1.1) ────────────────────────

inline constexpr uint32_t k_msg_packet = 0x00000001U;
inline constexpr uint32_t k_msg_initialize = 0x00000002U;
inline constexpr uint32_t k_msg_initialize_cmplt = 0x80000002U;
inline constexpr uint32_t k_msg_halt = 0x00000003U;
inline constexpr uint32_t k_msg_query = 0x00000004U;
inline constexpr uint32_t k_msg_query_cmplt = 0x80000004U;
inline constexpr uint32_t k_msg_set = 0x00000005U;
inline constexpr uint32_t k_msg_set_cmplt = 0x80000005U;
inline constexpr uint32_t k_msg_reset = 0x00000006U;
inline constexpr uint32_t k_msg_reset_cmplt = 0x80000006U;
inline constexpr uint32_t k_msg_indicate_status = 0x00000007U;
inline constexpr uint32_t k_msg_keepalive = 0x00000008U;
inline constexpr uint32_t k_msg_keepalive_cmplt = 0x80000008U;

// ── status values (MS-RNDIS §2.2.1.2) ────────────────────────

inline constexpr uint32_t k_status_success = 0x00000000U;
inline constexpr uint32_t k_status_failure = 0xC0000001U;
inline constexpr uint32_t k_status_invalid_data = 0xC0010015U;
inline constexpr uint32_t k_status_not_supported = 0xC00000BBU;
inline constexpr uint32_t k_status_media_connect = 0x4001000BU;
inline constexpr uint32_t k_status_media_disconnect = 0x4001000CU;

// ── OIDs (minimal 802.3 miniport set) ────────────────────────

inline constexpr uint32_t k_oid_gen_supported_list = 0x00010101U;
inline constexpr uint32_t k_oid_gen_hardware_status = 0x00010102U;
inline constexpr uint32_t k_oid_gen_media_supported = 0x00010103U;
inline constexpr uint32_t k_oid_gen_media_in_use = 0x00010104U;
inline constexpr uint32_t k_oid_gen_maximum_frame_size = 0x00010106U;
inline constexpr uint32_t k_oid_gen_link_speed = 0x00010107U;
inline constexpr uint32_t k_oid_gen_transmit_block_size = 0x0001010AU;
inline constexpr uint32_t k_oid_gen_receive_block_size = 0x0001010BU;
inline constexpr uint32_t k_oid_gen_vendor_id = 0x0001010CU;
inline constexpr uint32_t k_oid_gen_vendor_description = 0x0001010DU;
inline constexpr uint32_t k_oid_gen_current_packet_filter = 0x0001010EU;
inline constexpr uint32_t k_oid_gen_maximum_total_size = 0x00010111U;
inline constexpr uint32_t k_oid_gen_media_connect_status = 0x00010114U;
inline constexpr uint32_t k_oid_802_3_permanent_address = 0x01010101U;
inline constexpr uint32_t k_oid_802_3_current_address = 0x01010102U;
inline constexpr uint32_t k_oid_802_3_multicast_list = 0x01010103U;
inline constexpr uint32_t k_oid_802_3_maximum_list_size = 0x01010104U;
inline constexpr uint32_t k_oid_802_3_rcv_error_alignment = 0x01020101U;
inline constexpr uint32_t k_oid_802_3_xmit_one_collision = 0x01020102U;
inline constexpr uint32_t k_oid_802_3_xmit_more_collisions = 0x01020103U;

/// @brief Every OID answered by @ref rndis_device, in OID_GEN_SUPPORTED_LIST order.
inline constexpr std::array<uint32_t, 20U> k_supported_oids{
    k_oid_gen_supported_list,
    k_oid_gen_hardware_status,
    k_oid_gen_media_supported,
    k_oid_gen_media_in_use,
    k_oid_gen_maximum_frame_size,
    k_oid_gen_link_speed,
    k_oid_gen_transmit_block_size,
    k_oid_gen_receive_block_size,
    k_oid_gen_vendor_id,
    k_oid_gen_vendor_description,
    k_oid_gen_current_packet_filter,
    k_oid_gen_maximum_total_size,
    k_oid_gen_media_connect_status,
    k_oid_802_3_permanent_address,
    k_oid_802_3_current_address,
    k_oid_802_3_multicast_list,
    k_oid_802_3_maximum_list_size,
    k_oid_802_3_rcv_error_alignment,
    k_oid_802_3_xmit_one_collision,
    k_oid_802_3_xmit_more_collisions,
};

inline constexpr uint32_t k_media_state_connected = 0U;      ///< NdisMediaStateConnected.
inline constexpr uint32_t k_media_state_disconnected = 1U;   ///< NdisMediaStateDisconnected.
inline constexpr uint32_t k_medium_802_3 = 0U;               ///< NdisMedium802_3.
inline constexpr uint32_t k_df_connectionless = 0x00000001U; ///< RNDIS_DF_CONNECTIONLESS.

// ── PACKET_MSG framing ───────────────────────────────────────

inline constexpr size_t k_packet_msg_header_size = 44U;
inline constexpr uint32_t k_packet_data_offset = 36U; ///< From start of DataOffset field.
inline constexpr size_t k_data_offset_field = 8U;     ///< Byte offset of the DataOffset field.

/// @brief Device protocol state (MS-RNDIS §3.2.1.1).
/// @note RNDIS_BUS_INITIALIZED is implicit: the function exists only once configured.
enum class rndis_state : uint8_t
{
    uninitialized,    ///< Only REMOTE_NDIS_INITIALIZE_MSG is accepted.
    initialized,      ///< Control messages accepted; no data transfer.
    data_initialized, ///< Packet filter non-zero; PACKET_MSG exchanged on the data channel.
};

// ── message codecs ───────────────────────────────────────────

/// @brief REMOTE_NDIS_PACKET_MSG 44-byte header (payload follows, MS-RNDIS §2.2.14).
struct packet_msg_header
{
    static constexpr size_t k_size = k_packet_msg_header_size;
    uint32_t message_type{k_msg_packet};
    uint32_t message_length{k_size};
    uint32_t data_offset{k_packet_data_offset};
    uint32_t data_length{0U};
    uint32_t oob_data_offset{0U};
    uint32_t oob_data_length{0U};
    uint32_t num_oob_elements{0U};
    uint32_t per_packet_info_offset{0U};
    uint32_t per_packet_info_length{0U};
    uint32_t reserved0{0U};
    uint32_t reserved1{0U};

    /// @brief Serialise the 44-byte header.
    /// @param out Destination, at least @ref k_size bytes.
    /// @return ok, or invalid_length when @p out is too small.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;

    /// @brief Parse the 44-byte header without validating payload bounds.
    /// @param bytes Source message.
    /// @return Header, invalid_length if truncated, or malformed if MessageType is not PACKET.
    [[nodiscard]] static core::result<packet_msg_header>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief REMOTE_NDIS_INITIALIZE_MSG (MS-RNDIS §2.2.2).
struct initialize_msg
{
    static constexpr size_t k_size = 24U;
    uint32_t request_id{0U};
    uint32_t major_version{1U};
    uint32_t minor_version{0U};
    uint32_t max_transfer_size{0U};

    /// @brief Serialise the message.
    /// @param out Destination, at least @ref k_size bytes.
    /// @return ok, or invalid_length when @p out is too small.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;

    /// @brief Parse the message.
    /// @param bytes Source message.
    /// @return Message, invalid_length if truncated, or malformed on type/length mismatch.
    [[nodiscard]] static core::result<initialize_msg>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief REMOTE_NDIS_INITIALIZE_CMPLT (MS-RNDIS §2.2.9).
struct initialize_cmplt
{
    static constexpr size_t k_size = 52U;
    uint32_t request_id{0U};
    uint32_t status{k_status_success};
    uint32_t major_version{1U};
    uint32_t minor_version{0U};
    uint32_t device_flags{k_df_connectionless};
    uint32_t medium{k_medium_802_3};
    uint32_t max_packets_per_transfer{1U};
    uint32_t max_transfer_size{2048U};
    uint32_t packet_alignment_factor{0U};
    uint32_t af_list_offset{0U};
    uint32_t af_list_size{0U};

    /// @brief Serialise the message.
    /// @param out Destination, at least @ref k_size bytes.
    /// @return ok, or invalid_length when @p out is too small.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
};

/// @brief REMOTE_NDIS_KEEPALIVE_MSG (MS-RNDIS §2.2.8).
struct keepalive_msg
{
    static constexpr size_t k_size = 12U;
    uint32_t request_id{0U};

    /// @brief Parse the message.
    /// @param bytes Source message.
    /// @return Message, invalid_length if truncated, or malformed if MessageType is wrong or
    ///         MessageLength is below 12.
    [[nodiscard]] static core::result<keepalive_msg>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief REMOTE_NDIS_KEEPALIVE_CMPLT (MS-RNDIS §2.2.13).
struct keepalive_cmplt
{
    static constexpr size_t k_size = 16U;
    uint32_t request_id{0U};
    uint32_t status{k_status_success};

    /// @brief Serialise the message.
    /// @param out Destination, at least @ref k_size bytes.
    /// @return ok, or invalid_length when @p out is too small.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
};

/// @brief REMOTE_NDIS_RESET_CMPLT (MS-RNDIS §2.2.12).
struct reset_cmplt
{
    static constexpr size_t k_size = 16U;
    uint32_t status{k_status_success};
    uint32_t addressing_reset{1U};

    /// @brief Serialise the message.
    /// @param out Destination, at least @ref k_size bytes.
    /// @return ok, or invalid_length when @p out is too small.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
};

/// @brief REMOTE_NDIS_QUERY_MSG / REMOTE_NDIS_SET_MSG (MS-RNDIS §§2.2.4, 2.2.5).
/// @note Both messages share the 28-byte layout; @ref info views the caller's buffer.
struct oid_request
{
    static constexpr size_t k_header_size = 28U;
    uint32_t message_type{k_msg_query};
    uint32_t request_id{0U};
    uint32_t oid{0U};
    uint32_t reserved{0U};
    std::span<const uint8_t> info{}; ///< InformationBuffer (empty when length is zero).

    /// @brief Serialise header plus @ref info (placed immediately after the header).
    /// @param out Destination buffer.
    /// @return Bytes written, or invalid_length when @p out is too small.
    [[nodiscard]] core::result<size_t> encode(std::span<uint8_t> out) const noexcept;

    /// @brief Parse a QUERY or SET message, bounds-checking the information buffer.
    /// @param bytes Message bytes, exactly MessageLength long or longer.
    /// @param expected_type @ref k_msg_query or @ref k_msg_set.
    /// @return Request whose @ref info aliases @p bytes; invalid_length if truncated; malformed
    ///         on type mismatch or an information buffer outside MessageLength.
    [[nodiscard]] static core::result<oid_request> decode(std::span<const uint8_t> bytes,
                                                          uint32_t expected_type) noexcept;
};

/// @brief Build a REMOTE_NDIS_QUERY_CMPLT (MS-RNDIS §2.2.10).
/// @param out Destination buffer.
/// @param request_id RequestID copied from the QUERY_MSG.
/// @param status Completion status.
/// @param info Response information buffer (may be empty).
/// @return Bytes written, or invalid_length when @p out is too small.
[[nodiscard]] core::result<size_t> build_query_cmplt(std::span<uint8_t> out, uint32_t request_id,
                                                     uint32_t status,
                                                     std::span<const uint8_t> info) noexcept;

/// @brief Build a 16-byte REMOTE_NDIS_SET_CMPLT (MS-RNDIS §2.2.11).
/// @param out Destination buffer.
/// @param request_id RequestID copied from the SET_MSG.
/// @param status Completion status.
/// @return Bytes written (16), or invalid_length when @p out is too small.
[[nodiscard]] core::result<size_t> build_set_cmplt(std::span<uint8_t> out, uint32_t request_id,
                                                   uint32_t status) noexcept;

/// @brief Build a 20-byte REMOTE_NDIS_INDICATE_STATUS_MSG without a status buffer (§2.2.7).
/// @param out Destination buffer.
/// @param status Indicated status (media connect/disconnect or an error code).
/// @return Bytes written (20), or invalid_length when @p out is too small.
[[nodiscard]] core::result<size_t> build_indicate_status(std::span<uint8_t> out,
                                                         uint32_t status) noexcept;

// ── PACKET_MSG data ──────────────────────────────────────────

/// @brief Wrap an Ethernet frame (no FCS) in a PACKET_MSG.
/// @param out Destination; must hold 44 + @p frame bytes.
/// @param frame Ethernet frame.
/// @return Total message length, or invalid_length when @p out is too small.
[[nodiscard]] core::result<size_t> build_packet_msg(std::span<uint8_t> out,
                                                    std::span<const uint8_t> frame) noexcept;

/// @brief Validate a PACKET_MSG and return a view of its payload.
/// @param msg Message bytes (may be followed by further messages or padding).
/// @return Payload view aliasing @p msg; invalid_length if shorter than the header; malformed
///         when MessageLength, DataOffset, or DataLength violate MS-RNDIS §2.2.14.
/// @note All bound checks are subtraction-based so they cannot wrap on 32-bit @c size_t.
[[nodiscard]] core::result<std::span<const uint8_t>>
packet_msg_payload(std::span<const uint8_t> msg) noexcept;

/// @brief Extract the Ethernet payload from a PACKET_MSG.
/// @param msg Message bytes.
/// @param frame_out Destination for the payload.
/// @return Payload length; errors as @ref packet_msg_payload, or no_buffer if
///         @p frame_out is too small.
[[nodiscard]] core::result<size_t> parse_packet_msg(std::span<const uint8_t> msg,
                                                    std::span<uint8_t> frame_out) noexcept;

// ── device ───────────────────────────────────────────────────

/// @brief Device-side RNDIS function over CDC encapsulated command/response.
/// @note Not reentrant: serialize EP0, notification, and bulk calls on one context.
class rndis_device final : public device::control_handler
{
public:
    /// @brief Bytes per queued control response (fits OID_GEN_SUPPORTED_LIST and multicast list).
    static constexpr size_t k_response_capacity = 256U;
    /// @brief Bounded control-response queue depth.
    static constexpr size_t k_response_queue_depth = 4U;
    /// @brief Entries held for OID_802_3_MULTICAST_LIST.
    static constexpr size_t k_max_multicast = 32U;
    /// @brief Default OID_GEN_LINK_SPEED (units of 100 bit/s): 100 Mbit/s.
    static constexpr uint32_t k_default_link_speed_100bps = 1000000U;
    /// @brief OID_GEN_VENDOR_ID: no IEEE OUI assigned.
    static constexpr uint32_t k_vendor_id = 0x00FFFFFFU;
    /// @brief OID_GEN_VENDOR_DESCRIPTION (NUL-terminated).
    static constexpr std::array<uint8_t, 11U> k_vendor_description{'i', 'r', 'i', 's', ' ', 'R',
                                                                   'N', 'D', 'I', 'S', '\0'};

    static_assert(24U + k_supported_oids.size() * 4U <= k_response_capacity,
                  "QUERY_CMPLT for OID_GEN_SUPPORTED_LIST must fit one response slot");
    static_assert(24U + k_max_multicast * 6U <= k_response_capacity,
                  "QUERY_CMPLT for OID_802_3_MULTICAST_LIST must fit one response slot");

    // ── construction ─────────────────────────────────────────

    /// @brief Bind the function to a network interface.
    /// @param net Ethernet MAC; must outlive this object.
    /// @param interface_number Communication-class interface (matched against wIndex[7:0]).
    explicit rndis_device(bridge::network_interface& net, uint8_t interface_number = 0U) noexcept;

    rndis_device(const rndis_device&) = delete;
    rndis_device& operator=(const rndis_device&) = delete;

    // ── control requests ─────────────────────────────────────

    /// @brief Serve SEND_ENCAPSULATED_COMMAND and GET_ENCAPSULATED_RESPONSE.
    /// @param setup SETUP packet.
    /// @param data Data stage buffer.
    /// @return 0 for SEND, response bytes for GET (1-byte 0x00 when nothing is pending); errors
    ///         STALL only for wrong recipient/direction, a full response queue, or messages other
    ///         than INITIALIZE/HALT while uninitialized.
    [[nodiscard]] core::result<size_t> handle_request(const usb::setup_packet& setup,
                                                      std::span<uint8_t> data) noexcept override;

    /// @brief Bus reset / configuration change: acts as a Halt (MS-RNDIS §3.2.1.2).
    /// @param configuration_value New bConfigurationValue.
    void on_configuration_changed(uint8_t configuration_value) noexcept override;

    // ── notifications ────────────────────────────────────────

    /// @brief True while at least one RESPONSE_AVAILABLE notification awaits the interrupt EP.
    /// @return Notification pending flag.
    [[nodiscard]] bool has_response_available() const noexcept
    {
        return m_notifications_pending > 0U;
    }

    /// @brief Dequeue one 8-byte RESPONSE_AVAILABLE notification.
    /// @param out Destination, at least @ref k_notification_size bytes.
    /// @return 8, would_block when none is pending, or invalid_length if @p out is too small.
    [[nodiscard]] core::result<size_t> pop_response_available(std::span<uint8_t> out) noexcept;

    /// @brief True while a control response awaits GET_ENCAPSULATED_RESPONSE.
    /// @return Response pending flag.
    [[nodiscard]] bool response_pending() const noexcept
    {
        return m_response_count > 0U;
    }

    // ── link ─────────────────────────────────────────────────

    /// @brief Report media connect/disconnect (MS-RNDIS §3.2.4).
    /// @param connected New media state.
    /// @return ok; queue_full if the INDICATE_STATUS_MSG cannot be queued.
    /// @note The indication is queued only when the state is not uninitialized.
    [[nodiscard]] core::error set_media_connected(bool connected) noexcept;

    /// @brief Set the value reported by OID_GEN_LINK_SPEED.
    /// @param speed_100bps Link speed in units of 100 bit/s.
    void set_link_speed(uint32_t speed_100bps) noexcept
    {
        m_link_speed_100bps = speed_100bps;
    }

    // ── data plane ───────────────────────────────────────────

    /// @brief Consume one bulk OUT transfer of concatenated PACKET_MSGs.
    /// @param transfer Bytes received on the bulk OUT endpoint.
    /// @return ok; invalid_state unless data-initialized; invalid_length if the transfer
    ///         exceeds @ref device_max_transfer_size or a frame is outside [14, max_frame_bytes];
    ///         malformed on bad framing; otherwise the network interface error.
    [[nodiscard]] core::error feed_bulk_out(std::span<const uint8_t> transfer) noexcept;

    /// @brief Produce one bulk IN transfer carrying a single PACKET_MSG.
    /// @param out Bulk IN buffer (clamped to the host's MaxTransferSize).
    /// @return Message length; invalid_state unless data-initialized; no_buffer if @p out cannot
    ///         hold a header; would_block when no frame is available; or the interface error.
    [[nodiscard]] core::result<size_t> pull_bulk_in(std::span<uint8_t> out) noexcept;

    // ── observers ────────────────────────────────────────────

    /// @brief Current protocol state.
    /// @return State.
    [[nodiscard]] rndis_state state() const noexcept
    {
        return m_state;
    }

    /// @brief OID_GEN_CURRENT_PACKET_FILTER as last set by the host.
    /// @return NDIS packet filter bits.
    [[nodiscard]] uint32_t packet_filter() const noexcept
    {
        return m_packet_filter;
    }

    /// @brief Largest message the host accepts (INITIALIZE_MSG MaxTransferSize).
    /// @return Bytes; 0 before INITIALIZE.
    [[nodiscard]] uint32_t host_max_transfer_size() const noexcept
    {
        return m_host_max_transfer;
    }

    /// @brief Largest message the device accepts (INITIALIZE_CMPLT MaxTransferSize).
    /// @return Bytes (44 + max_frame_bytes).
    [[nodiscard]] uint32_t device_max_transfer_size() const noexcept
    {
        return m_device_max_transfer;
    }

    /// @brief Number of multicast addresses last set by the host.
    /// @return Entry count.
    [[nodiscard]] size_t multicast_count() const noexcept
    {
        return m_multicast_count;
    }

    /// @brief Result of the last link_up()/link_down() issued from a context that cannot return it.
    /// @return Error from on_configuration_changed's implicit link-down.
    [[nodiscard]] core::error last_link_error() const noexcept
    {
        return m_last_link_error;
    }

    /// @brief Bound network interface.
    /// @return Interface reference.
    [[nodiscard]] bridge::network_interface& net() noexcept
    {
        return m_net;
    }

private:
    struct response_slot
    {
        std::array<uint8_t, k_response_capacity> bytes{};
        size_t length{0U};
    };

    [[nodiscard]] core::error process_command(std::span<const uint8_t> command) noexcept;
    [[nodiscard]] core::error handle_initialize(std::span<const uint8_t> command) noexcept;
    [[nodiscard]] core::error handle_halt(std::span<const uint8_t> command) noexcept;
    [[nodiscard]] core::error handle_query(std::span<const uint8_t> command) noexcept;
    [[nodiscard]] core::error handle_set(std::span<const uint8_t> command) noexcept;
    [[nodiscard]] core::error handle_reset(std::span<const uint8_t> command) noexcept;
    [[nodiscard]] core::error handle_keepalive(std::span<const uint8_t> command) noexcept;
    [[nodiscard]] core::error indicate_status(uint32_t status) noexcept;
    [[nodiscard]] core::result<size_t> query_oid(uint32_t oid, std::span<uint8_t> info,
                                                 uint32_t& status) const noexcept;
    [[nodiscard]] uint32_t set_oid(uint32_t oid, std::span<const uint8_t> info) noexcept;

    [[nodiscard]] response_slot* reserve_response() noexcept;
    void commit_response(size_t length) noexcept;
    void clear_responses() noexcept;
    void reset_session() noexcept;

    bridge::network_interface& m_net;
    uint8_t m_interface{0U};
    rndis_state m_state{rndis_state::uninitialized};
    uint32_t m_host_max_transfer{0U};
    uint32_t m_device_max_transfer{0U};
    uint32_t m_packet_filter{0U};
    uint32_t m_link_speed_100bps{k_default_link_speed_100bps};
    bool m_media_connected{true};
    core::error m_last_link_error{core::error::ok};
    std::array<response_slot, k_response_queue_depth> m_responses{};
    size_t m_response_head{0U};
    size_t m_response_count{0U};
    size_t m_notifications_pending{0U};
    std::array<std::array<uint8_t, 6U>, k_max_multicast> m_multicast{};
    size_t m_multicast_count{0U};
};

} // namespace iris::rndis
