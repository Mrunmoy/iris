// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file hid.hpp
/// @brief HID descriptor and class requests (USB-HID-001).
/// @note Spec: USB-HID-1.11 §§6.2.1, 7.1.1, 7.2.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/device/control_handler.hpp"
#include "iris/usb/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::hid
{

inline constexpr uint8_t k_class_hid = 0x03U;
inline constexpr uint8_t k_subclass_none = 0x00U;
inline constexpr uint8_t k_subclass_boot = 0x01U;
inline constexpr uint8_t k_protocol_none = 0x00U;
inline constexpr uint8_t k_protocol_keyboard = 0x01U;
inline constexpr uint8_t k_protocol_mouse = 0x02U;

inline constexpr uint8_t k_descriptor_type_hid = 0x21U;
inline constexpr uint8_t k_descriptor_type_report = 0x22U;
inline constexpr uint8_t k_descriptor_type_physical = 0x23U;

inline constexpr uint8_t k_request_get_report = 0x01U;
inline constexpr uint8_t k_request_get_idle = 0x02U;
inline constexpr uint8_t k_request_get_protocol = 0x03U;
inline constexpr uint8_t k_request_set_report = 0x09U;
inline constexpr uint8_t k_request_set_idle = 0x0AU;
inline constexpr uint8_t k_request_set_protocol = 0x0BU;

inline constexpr uint8_t k_report_type_input = 0x01U;
inline constexpr uint8_t k_report_type_output = 0x02U;
inline constexpr uint8_t k_report_type_feature = 0x03U;

inline constexpr uint8_t k_protocol_boot = 0x00U;
inline constexpr uint8_t k_protocol_report = 0x01U;

inline constexpr uint8_t k_get_descriptor = 0x06U;

inline constexpr size_t k_max_report_bytes = 64U;

/// @brief HID class descriptor (§6.2.1) with a single subordinate Report descriptor entry.
struct hid_descriptor
{
    static constexpr size_t k_size = 9U;
    uint16_t bcd_hid{0x0111U};
    uint8_t b_country_code{0U};
    uint8_t b_num_descriptors{1U};
    uint8_t b_descriptor_type{k_descriptor_type_report};
    uint16_t w_descriptor_length{0U};

    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    [[nodiscard]] static core::result<hid_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief HID interface control handler: descriptors and class requests.
class hid_device final : public device::control_handler
{
public:
    static constexpr size_t k_max_report = k_max_report_bytes;

    /// @brief Construct a HID interface handler.
    /// @param interface_number Owned interface number (wIndex low byte).
    /// @param boot_capable When true, GET/SET_PROTOCOL are accepted (Boot subclass).
    explicit hid_device(uint8_t interface_number = 0U, bool boot_capable = false) noexcept;

    /// @brief Install the Report descriptor bytes served by GET_DESCRIPTOR(Report).
    /// @param bytes Descriptor image; copied into internal storage (truncated to capacity).
    /// @return ok, or invalid_length / no_buffer.
    [[nodiscard]] core::error set_report_descriptor(std::span<const uint8_t> bytes) noexcept;

    /// @brief Report descriptor currently installed.
    [[nodiscard]] std::span<const uint8_t> report_descriptor() const noexcept;

    /// @brief Encode the 9-byte HID descriptor for the installed Report descriptor.
    [[nodiscard]] hid_descriptor make_hid_descriptor() const noexcept;

    [[nodiscard]] core::result<size_t> handle_request(const usb::setup_packet& setup,
                                                      std::span<uint8_t> data) noexcept override;

    [[nodiscard]] uint8_t protocol() const noexcept
    {
        return m_protocol;
    }
    [[nodiscard]] uint8_t idle_rate(uint8_t report_id = 0U) const noexcept;
    [[nodiscard]] std::span<const uint8_t> input_report() const noexcept;
    [[nodiscard]] std::span<const uint8_t> output_report() const noexcept;
    [[nodiscard]] std::span<const uint8_t> feature_report() const noexcept;

    /// @brief Replace the Input report buffer returned by GET_REPORT(Input).
    [[nodiscard]] core::error set_input_report(std::span<const uint8_t> bytes) noexcept;
    /// @brief Replace the Feature report buffer returned by GET_REPORT(Feature).
    [[nodiscard]] core::error set_feature_report(std::span<const uint8_t> bytes) noexcept;

private:
    [[nodiscard]] core::result<size_t> handle_get_descriptor(const usb::setup_packet& setup,
                                                             std::span<uint8_t> data) noexcept;
    [[nodiscard]] core::result<size_t> handle_get_report(const usb::setup_packet& setup,
                                                         std::span<uint8_t> data) noexcept;
    [[nodiscard]] core::result<size_t> handle_set_report(const usb::setup_packet& setup,
                                                         std::span<uint8_t> data) noexcept;

    [[nodiscard]] static core::error copy_report(std::span<const uint8_t> src,
                                                 std::array<uint8_t, k_max_report>& dst,
                                                 size_t& len) noexcept;

    uint8_t m_interface{0U};
    bool m_boot_capable{false};
    uint8_t m_protocol{k_protocol_report};
    uint8_t m_idle_all{0U}; ///< Default idle for report ID 0 (all reports).
    std::array<uint8_t, 256U> m_idle_by_id{};
    std::array<uint8_t, 256U> m_report_desc{};
    size_t m_report_desc_len{0U};
    std::array<uint8_t, k_max_report> m_input{};
    size_t m_input_len{0U};
    std::array<uint8_t, k_max_report> m_output{};
    size_t m_output_len{0U};
    std::array<uint8_t, k_max_report> m_feature{};
    size_t m_feature_len{0U};
};

} // namespace iris::hid
