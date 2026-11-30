// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file usbip_codec.hpp
/// @brief Big-endian USB/IP management and URB header codecs (USB-IP-001 / USB-IP-002).
#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::usbip
{

// ── protocol constants ───────────────────────────────────────

/// @brief USB/IP wire protocol version 1.1.1 (LINUX-USBIP RST "Protocol Version").
inline constexpr uint16_t k_version = 0x0111U;

/// @brief Conventional USB/IP TCP listen port used by usbipd / vhci_hcd tooling.
/// @note Not stated in the local LINUX-USBIP RST; documented here for UsbLab interop.
inline constexpr uint16_t k_tcp_port = 3240U;

inline constexpr uint16_t k_op_req_devlist = 0x8005U; ///< OP_REQ_DEVLIST.
inline constexpr uint16_t k_op_rep_devlist = 0x0005U; ///< OP_REP_DEVLIST.
inline constexpr uint16_t k_op_req_import = 0x8003U;  ///< OP_REQ_IMPORT.
inline constexpr uint16_t k_op_rep_import = 0x0003U;  ///< OP_REP_IMPORT.

inline constexpr uint32_t k_cmd_submit = 0x00000001U; ///< USBIP_CMD_SUBMIT.
inline constexpr uint32_t k_cmd_unlink = 0x00000002U; ///< USBIP_CMD_UNLINK.
inline constexpr uint32_t k_ret_submit = 0x00000003U; ///< USBIP_RET_SUBMIT.
inline constexpr uint32_t k_ret_unlink = 0x00000004U; ///< USBIP_RET_UNLINK.

inline constexpr uint32_t k_dir_out = 0U; ///< USBIP_DIR_OUT.
inline constexpr uint32_t k_dir_in = 1U;  ///< USBIP_DIR_IN.

inline constexpr uint32_t k_iso_packet_count_none = 0xFFFFFFFFU; ///< Non-ISO number_of_packets.

inline constexpr size_t k_op_common_size = 8U;            ///< version + code + status.
inline constexpr size_t k_path_size = 256U;               ///< usb_device.path.
inline constexpr size_t k_busid_size = 32U;               ///< usb_device.busid.
inline constexpr size_t k_usb_device_fixed_size = 0x138U; ///< path..bNumInterfaces (312 bytes).
inline constexpr size_t k_usb_interface_size = 4U;        ///< One interface entry in DEVLIST.
inline constexpr size_t k_header_size = 48U;              ///< usbip_header before transfer_buffer.
inline constexpr size_t k_header_basic_size = 20U;        ///< usbip_header_basic.
inline constexpr size_t k_iso_packet_descriptor_size = 16U; ///< Best-effort iso descriptor size.

// ── management messages ──────────────────────────────────────

/// @brief Common 8-byte OP_REQ/OP_REP header (version, code, status).
struct op_common
{
    uint16_t version{k_version}; ///< USB/IP version (host order).
    uint16_t code{0U};           ///< Command or reply code (host order).
    uint32_t status{0U};         ///< Status (host order); unused on requests.
};

/// @brief USB interface summary appended to OP_REP_DEVLIST entries.
struct usb_interface
{
    uint8_t b_interface_class{0U};
    uint8_t b_interface_sub_class{0U};
    uint8_t b_interface_protocol{0U};
    uint8_t padding{0U};
};

/// @brief Exported USB device identity shared by DEVLIST and IMPORT replies.
struct usb_device
{
    std::array<char, k_path_size> path{};
    std::array<char, k_busid_size> busid{};
    uint32_t busnum{0U};
    uint32_t devnum{0U};
    uint32_t speed{0U};
    uint16_t id_vendor{0U};
    uint16_t id_product{0U};
    uint16_t bcd_device{0U};
    uint8_t b_device_class{0U};
    uint8_t b_device_sub_class{0U};
    uint8_t b_device_protocol{0U};
    uint8_t b_configuration_value{0U};
    uint8_t b_num_configurations{0U};
    uint8_t b_num_interfaces{0U};
};

/// @brief usbip_header_basic fields (20 bytes on the wire).
struct header_basic
{
    uint32_t command{0U};
    uint32_t seqnum{0U};
    uint32_t devid{0U};
    uint32_t direction{0U};
    uint32_t ep{0U};
};

/// @brief USBIP_CMD_SUBMIT / USBIP_RET_SUBMIT body after the basic header (48-byte total header).
struct submit_header
{
    header_basic basic{};
    uint32_t transfer_flags{0U};         ///< CMD only; RET reuses as status at same offset.
    uint32_t transfer_buffer_length{0U}; ///< CMD: requested; RET: actual_length at same offset.
    uint32_t start_frame{0U};
    uint32_t number_of_packets{k_iso_packet_count_none};
    uint32_t interval{0U}; ///< CMD: interval; RET: error_count at same offset.
    std::array<uint8_t, 8U> setup{};
};

/// @brief USBIP_CMD_UNLINK / USBIP_RET_UNLINK body after the basic header.
struct unlink_header
{
    header_basic basic{};
    uint32_t unlink_seqnum{0U}; ///< CMD: seqnum to unlink; RET: status at same offset.
};

/// @brief Best-effort iso_packet_descriptor (kernel uapi layout; fields not in local RST).
struct iso_packet_descriptor
{
    uint32_t offset{0U};
    uint32_t length{0U};
    uint32_t actual_length{0U};
    uint32_t status{0U};
};

// ── encode / decode ──────────────────────────────────────────

/// @brief Encode the 8-byte OP common header.
[[nodiscard]] core::error encode_op_common(std::span<uint8_t> bytes,
                                           const op_common& value) noexcept;

/// @brief Decode the 8-byte OP common header.
[[nodiscard]] core::result<op_common> decode_op_common(std::span<const uint8_t> bytes) noexcept;

/// @brief Encode OP_REQ_DEVLIST (8 bytes).
[[nodiscard]] core::error encode_op_req_devlist(std::span<uint8_t> bytes) noexcept;

/// @brief Encode OP_REQ_IMPORT with a busid string (40 bytes).
[[nodiscard]] core::error encode_op_req_import(std::span<uint8_t> bytes,
                                               std::span<const char> busid) noexcept;

/// @brief Decode the busid field of OP_REQ_IMPORT (after the common header).
[[nodiscard]] core::result<std::array<char, k_busid_size>>
decode_op_req_import_busid(std::span<const uint8_t> bytes) noexcept;

/// @brief Encode a usb_device fixed block (312 bytes, no interfaces).
[[nodiscard]] core::error encode_usb_device(std::span<uint8_t> bytes,
                                            const usb_device& value) noexcept;

/// @brief Decode a usb_device fixed block.
[[nodiscard]] core::result<usb_device> decode_usb_device(std::span<const uint8_t> bytes) noexcept;

/// @brief Encode one DEVLIST interface entry (4 bytes).
[[nodiscard]] core::error encode_usb_interface(std::span<uint8_t> bytes,
                                               const usb_interface& value) noexcept;

/// @brief Decode one DEVLIST interface entry.
[[nodiscard]] core::result<usb_interface>
decode_usb_interface(std::span<const uint8_t> bytes) noexcept;

/// @brief Encode OP_REP_DEVLIST for zero or more devices (interfaces follow each device).
/// @param bytes Destination buffer.
/// @param status Reply status (0 = OK).
/// @param devices Exported device fixed blocks; each @c b_num_interfaces selects how many
///        entries to consume from @p interfaces in order.
/// @param interfaces Flat interface table partitioned by each device's @c b_num_interfaces.
[[nodiscard]] core::error encode_op_rep_devlist(std::span<uint8_t> bytes, uint32_t status,
                                                std::span<const usb_device> devices,
                                                std::span<const usb_interface> interfaces) noexcept;

/// @brief Encode OP_REP_IMPORT (8 bytes on error; 8 + 312 bytes on success).
[[nodiscard]] core::error encode_op_rep_import(std::span<uint8_t> bytes, uint32_t status,
                                               const usb_device* device) noexcept;

/// @brief Encode a 48-byte CMD_SUBMIT / RET_SUBMIT header.
[[nodiscard]] core::error encode_submit_header(std::span<uint8_t> bytes,
                                               const submit_header& value) noexcept;

/// @brief Decode a 48-byte CMD_SUBMIT / RET_SUBMIT header.
[[nodiscard]] core::result<submit_header>
decode_submit_header(std::span<const uint8_t> bytes) noexcept;

/// @brief Encode a 48-byte CMD_UNLINK / RET_UNLINK header.
[[nodiscard]] core::error encode_unlink_header(std::span<uint8_t> bytes,
                                               const unlink_header& value) noexcept;

/// @brief Decode a 48-byte CMD_UNLINK / RET_UNLINK header.
[[nodiscard]] core::result<unlink_header>
decode_unlink_header(std::span<const uint8_t> bytes) noexcept;

/// @brief Encode one iso_packet_descriptor (best-effort 16-byte BE layout).
[[nodiscard]] core::error encode_iso_packet_descriptor(std::span<uint8_t> bytes,
                                                       const iso_packet_descriptor& value) noexcept;

/// @brief Decode one iso_packet_descriptor.
[[nodiscard]] core::result<iso_packet_descriptor>
decode_iso_packet_descriptor(std::span<const uint8_t> bytes) noexcept;

/// @brief Encode an array of iso_packet_descriptor values.
[[nodiscard]] core::error
encode_iso_packet_descriptors(std::span<uint8_t> bytes,
                              std::span<const iso_packet_descriptor> values) noexcept;

/// @brief Decode @p count iso_packet_descriptor values into @p out.
[[nodiscard]] core::error
decode_iso_packet_descriptors(std::span<const uint8_t> bytes,
                              std::span<iso_packet_descriptor> out) noexcept;

} // namespace iris::usbip
