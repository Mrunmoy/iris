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

// ── constants ────────────────────────────────────────────────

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

inline constexpr size_t k_max_report_bytes = 64U;    ///< Bytes stored per report entry.
inline constexpr size_t k_max_report_entries = 8U;   ///< (type, ID) pairs held by @ref hid_device.
inline constexpr size_t k_hid_descriptor_fixed = 6U; ///< bLength..bNumDescriptors (§6.2.1).
inline constexpr size_t k_hid_descriptor_entry = 3U; ///< bDescriptorType + wDescriptorLength.

// ── descriptors ──────────────────────────────────────────────

/// @brief HID class descriptor (§6.2.1) with a single subordinate Report descriptor entry.
/// @note @ref decode accepts any bNumDescriptors >= 1 (bLength must equal 6 + 3 * N) and
///       reports the first subordinate entry; @ref encode emits the 9-byte, N == 1 layout.
struct hid_descriptor
{
    static constexpr size_t k_size = 9U; ///< Encoded size with one subordinate descriptor.
    uint16_t bcd_hid{0x0111U};
    uint8_t b_country_code{0U};
    uint8_t b_num_descriptors{1U};
    uint8_t b_descriptor_type{k_descriptor_type_report};
    uint16_t w_descriptor_length{0U};

    /// @brief Encode the 9-byte descriptor.
    /// @param out Destination, at least @ref k_size bytes.
    /// @return ok; invalid_length if @p out is short; invalid_argument unless
    ///         @ref b_num_descriptors is 1.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;

    /// @brief Decode a HID descriptor.
    /// @param bytes Descriptor bytes starting at bLength.
    /// @return Decoded descriptor, invalid_length if truncated, or malformed when the type is
    ///         wrong, bNumDescriptors is 0, or bLength != 6 + 3 * bNumDescriptors.
    [[nodiscard]] static core::result<hid_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};

// ── device ───────────────────────────────────────────────────

/// @brief HID interface control handler: descriptors and class requests.
/// @note GET_REPORT / SET_REPORT buffers are keyed by (report type, report ID) (§7.2.1).
class hid_device final : public device::control_handler
{
public:
    static constexpr size_t k_max_report = k_max_report_bytes;

    /// @brief Construct a HID interface handler.
    /// @param interface_number Owned interface number (wIndex low byte).
    /// @param boot_capable When true, GET/SET_PROTOCOL are accepted (Boot subclass).
    /// @param default_idle Idle duration (4 ms units) restored on configuration (§7.2.4
    ///        recommends 125 / 500 ms for keyboards, 0 for mice and joysticks).
    explicit hid_device(uint8_t interface_number = 0U, bool boot_capable = false,
                        uint8_t default_idle = 0U) noexcept;

    // ── descriptors ──────────────────────────────────────────

    /// @brief Install the Report descriptor bytes served by GET_DESCRIPTOR(Report).
    /// @param bytes Descriptor image; copied into internal storage.
    /// @return ok, or invalid_length (empty) / no_buffer (too large).
    [[nodiscard]] core::error set_report_descriptor(std::span<const uint8_t> bytes) noexcept;

    /// @brief Report descriptor currently installed.
    /// @return View of the installed descriptor (empty if none).
    [[nodiscard]] std::span<const uint8_t> report_descriptor() const noexcept;

    /// @brief Build the 9-byte HID descriptor for the installed Report descriptor.
    /// @return HID descriptor with one Report subordinate entry.
    [[nodiscard]] hid_descriptor make_hid_descriptor() const noexcept;

    // ── control requests ─────────────────────────────────────

    /// @brief Serve HID standard GET_DESCRIPTOR and class requests (§7.1, §7.2).
    /// @param setup Decoded SETUP packet.
    /// @param data Data stage buffer.
    /// @return Bytes written (IN) or 0 (OUT); any error STALLs the request.
    [[nodiscard]] core::result<size_t> handle_request(const usb::setup_packet& setup,
                                                      std::span<uint8_t> data) noexcept override;

    /// @brief Reset protocol to Report and idle rates to the default (§7.2.5, §7.2.6).
    /// @param configuration_value New bConfigurationValue (any value resets state).
    void on_configuration_changed(uint8_t configuration_value) noexcept override;

    // ── state ────────────────────────────────────────────────

    /// @brief Current protocol (@ref k_protocol_boot or @ref k_protocol_report).
    /// @return Protocol value.
    [[nodiscard]] uint8_t protocol() const noexcept
    {
        return m_protocol;
    }

    /// @brief Idle duration for a report ID (4 ms units).
    /// @param report_id Report ID; 0 returns the rate applied to all reports.
    /// @return Idle duration.
    [[nodiscard]] uint8_t idle_rate(uint8_t report_id = 0U) const noexcept;

    // ── report buffers ───────────────────────────────────────

    /// @brief Store a report for GET_REPORT(@p report_type, @p report_id).
    /// @param report_type Input, Output, or Feature.
    /// @param report_id Report ID (0 when the descriptor declares no Report IDs).
    /// @param bytes Report payload, at most @ref k_max_report bytes.
    /// @return ok; invalid_argument for a bad type; no_buffer if too long; table_full when
    ///         all @ref k_max_report_entries slots hold other (type, ID) pairs.
    [[nodiscard]] core::error set_report(uint8_t report_type, uint8_t report_id,
                                         std::span<const uint8_t> bytes) noexcept;

    /// @brief Stored report for (@p report_type, @p report_id).
    /// @param report_type Input, Output, or Feature.
    /// @param report_id Report ID.
    /// @return View of the stored bytes, or not_found.
    [[nodiscard]] core::result<std::span<const uint8_t>> report(uint8_t report_type,
                                                                uint8_t report_id) const noexcept;

    /// @brief Input report with ID 0 (empty if none stored).
    /// @return View of the report bytes.
    [[nodiscard]] std::span<const uint8_t> input_report() const noexcept;
    /// @brief Output report with ID 0 (empty if none stored).
    /// @return View of the report bytes.
    [[nodiscard]] std::span<const uint8_t> output_report() const noexcept;
    /// @brief Feature report with ID 0 (empty if none stored).
    /// @return View of the report bytes.
    [[nodiscard]] std::span<const uint8_t> feature_report() const noexcept;

    /// @brief Replace the ID-0 Input report returned by GET_REPORT(Input).
    /// @param bytes Report payload.
    /// @return As @ref set_report.
    [[nodiscard]] core::error set_input_report(std::span<const uint8_t> bytes) noexcept;
    /// @brief Replace the ID-0 Feature report returned by GET_REPORT(Feature).
    /// @param bytes Report payload.
    /// @return As @ref set_report.
    [[nodiscard]] core::error set_feature_report(std::span<const uint8_t> bytes) noexcept;

private:
    struct report_entry
    {
        uint8_t type{0U}; ///< 0 marks a free slot.
        uint8_t id{0U};
        size_t length{0U};
        std::array<uint8_t, k_max_report> data{};
    };

    [[nodiscard]] core::result<size_t> handle_get_descriptor(const usb::setup_packet& setup,
                                                             std::span<uint8_t> data) noexcept;
    [[nodiscard]] core::result<size_t> handle_get_report(const usb::setup_packet& setup,
                                                         std::span<uint8_t> data) noexcept;
    [[nodiscard]] core::result<size_t> handle_set_report(const usb::setup_packet& setup,
                                                         std::span<uint8_t> data) noexcept;
    [[nodiscard]] core::result<size_t> handle_set_idle(const usb::setup_packet& setup) noexcept;

    [[nodiscard]] const report_entry* find_report(uint8_t report_type,
                                                  uint8_t report_id) const noexcept;
    [[nodiscard]] std::span<const uint8_t> report_or_empty(uint8_t report_type) const noexcept;
    void reset_idle(uint8_t duration) noexcept;

    uint8_t m_interface{0U};
    bool m_boot_capable{false};
    uint8_t m_default_idle{0U};
    uint8_t m_protocol{k_protocol_report};
    uint8_t m_idle_all{0U}; ///< Idle applied to all reports (report ID 0).
    std::array<uint8_t, 256U> m_idle_by_id{};
    std::array<uint8_t, 256U> m_report_desc{};
    size_t m_report_desc_len{0U};
    std::array<report_entry, k_max_report_entries> m_reports{};
};

} // namespace iris::hid
