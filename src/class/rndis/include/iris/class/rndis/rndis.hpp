// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file rndis.hpp
/// @brief RNDIS control and 44-byte PACKET_MSG framing (USB-RNDIS-001).
/// @note Spec: MS-RNDIS §§2.2.1–2.2.14; CDC SEND/GET_ENCAPSULATED_* 0x00/0x01.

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

inline constexpr uint8_t k_send_encapsulated_command = 0x00U;
inline constexpr uint8_t k_get_encapsulated_response = 0x01U;
inline constexpr uint8_t k_notification_response_available = 0x01U;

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

inline constexpr uint32_t k_status_success = 0x00000000U;
inline constexpr uint32_t k_status_failure = 0xC0000001U;
inline constexpr uint32_t k_status_not_supported = 0xC00000BBU;

inline constexpr size_t k_packet_msg_header_size = 44U;
inline constexpr uint32_t k_packet_data_offset = 36U; ///< From start of DataOffset field.

/// @brief REMOTE_NDIS_PACKET_MSG 44-byte header (payload follows).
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

    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    [[nodiscard]] static core::result<packet_msg_header>
    decode(std::span<const uint8_t> bytes) noexcept;
};

struct initialize_msg
{
    static constexpr size_t k_size = 24U;
    uint32_t request_id{0U};
    uint32_t major_version{1U};
    uint32_t minor_version{0U};
    uint32_t max_transfer_size{0U};

    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    [[nodiscard]] static core::result<initialize_msg>
    decode(std::span<const uint8_t> bytes) noexcept;
};

struct initialize_cmplt
{
    static constexpr size_t k_size = 52U;
    uint32_t request_id{0U};
    uint32_t status{k_status_success};
    uint32_t major_version{1U};
    uint32_t minor_version{0U};
    uint32_t device_flags{0x00000001U};
    uint32_t medium{0U}; ///< 802.3
    uint32_t max_packets_per_transfer{1U};
    uint32_t max_transfer_size{2048U};
    uint32_t packet_alignment_factor{0U};
    uint32_t af_list_offset{0U};
    uint32_t af_list_size{0U};

    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
};

struct keepalive_msg
{
    static constexpr size_t k_size = 12U;
    uint32_t request_id{0U};

    [[nodiscard]] static core::result<keepalive_msg>
    decode(std::span<const uint8_t> bytes) noexcept;
};

struct keepalive_cmplt
{
    static constexpr size_t k_size = 16U;
    uint32_t request_id{0U};
    uint32_t status{k_status_success};

    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
};

struct reset_cmplt
{
    static constexpr size_t k_size = 16U;
    uint32_t status{k_status_success};
    uint32_t addressing_reset{1U};

    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
};

/// @brief Wrap an Ethernet frame (no FCS) in a PACKET_MSG.
[[nodiscard]] core::result<size_t> build_packet_msg(std::span<uint8_t> out,
                                                    std::span<const uint8_t> frame) noexcept;

/// @brief Extract the Ethernet payload from a PACKET_MSG.
[[nodiscard]] core::result<size_t> parse_packet_msg(std::span<const uint8_t> msg,
                                                    std::span<uint8_t> frame_out) noexcept;

/// @brief Device-side RNDIS over CDC encapsulated command/response.
class rndis_device final : public device::control_handler
{
public:
    static constexpr size_t k_response_capacity = 64U;

    explicit rndis_device(bridge::network_interface& net, uint8_t interface_number = 0U) noexcept;

    [[nodiscard]] core::result<size_t> handle_request(const usb::setup_packet& setup,
                                                      std::span<uint8_t> data) noexcept override;

    [[nodiscard]] bool response_pending() const noexcept
    {
        return m_response_len > 0U;
    }

    [[nodiscard]] bridge::network_interface& net() noexcept
    {
        return m_net;
    }

private:
    [[nodiscard]] core::error process_command(std::span<const uint8_t> command) noexcept;

    bridge::network_interface& m_net;
    uint8_t m_interface{0U};
    size_t m_response_len{0U};
    std::array<uint8_t, k_response_capacity> m_response{};
    uint32_t m_max_transfer_size{2048U};
};

} // namespace iris::rndis
