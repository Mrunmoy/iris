// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file descriptors.hpp
/// @brief Allocation-free USB descriptor codecs and bounded configuration traversal.
#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/usb/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace iris::usb
{
// ── fixed descriptors ─────────────────────────────────────────
/// @brief Host-order device fields; wire header is implicit.
/// @note Value-owned and reentrant; no buffers are retained.
struct device_descriptor
{
    static constexpr size_t k_size = 18U; ///< Encoded header size in bytes.
    uint16_t bcd_usb{0U};                 ///< Host-order bcd_usb field.
    uint8_t b_device_class{0U};           ///< Host-order b_device_class field.
    uint8_t b_device_sub_class{0U};       ///< Host-order b_device_sub_class field.
    uint8_t b_device_protocol{0U};        ///< Host-order b_device_protocol field.
    uint8_t b_max_packet_size0{0U};       ///< Host-order b_max_packet_size0 field.
    uint16_t id_vendor{0U};               ///< Host-order id_vendor field.
    uint16_t id_product{0U};              ///< Host-order id_product field.
    uint16_t bcd_device{0U};              ///< Host-order bcd_device field.
    uint8_t i_manufacturer{0U};           ///< Host-order i_manufacturer field.
    uint8_t i_product{0U};                ///< Host-order i_product field.
    uint8_t i_serial_number{0U};          ///< Host-order i_serial_number field.
    uint8_t b_num_configurations{0U};     ///< Host-order b_num_configurations field.
    // ── encoding and decoding ────────────────────────────────────

    /// @brief Encode fields into the beginning of a caller-owned buffer.
    /// @param bytes Destination; trailing bytes are unchanged.
    /// @return ok or invalid_length for insufficient space.
    [[nodiscard]] core::error encode(std::span<uint8_t> bytes) const noexcept;
    /// @brief Decode a descriptor; trailing bytes are ignored.
    /// @param bytes Source descriptor, including its two-byte header.
    /// @return Value, invalid_length for truncation, or malformed for a wrong header/type.
    [[nodiscard]] static core::result<device_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
    /// @brief Compare all host-order fields.
    [[nodiscard]] constexpr bool operator==(const device_descriptor&) const noexcept = default;
};
/// @brief Host-order device qualifier fields; wire header is implicit.
/// @note Value-owned and reentrant; no buffers are retained.
struct device_qualifier_descriptor
{
    static constexpr size_t k_size = 10U; ///< Encoded header size in bytes.
    uint16_t bcd_usb{0U};                 ///< Host-order bcd_usb field.
    uint8_t b_device_class{0U};           ///< Host-order b_device_class field.
    uint8_t b_device_sub_class{0U};       ///< Host-order b_device_sub_class field.
    uint8_t b_device_protocol{0U};        ///< Host-order b_device_protocol field.
    uint8_t b_max_packet_size0{0U};       ///< Host-order b_max_packet_size0 field.
    uint8_t b_num_configurations{0U};     ///< Host-order b_num_configurations field.
    uint8_t b_reserved{0U};               ///< Host-order b_reserved field.
    // ── encoding and decoding ────────────────────────────────────

    /// @brief Encode fields into the beginning of a caller-owned buffer.
    /// @param bytes Destination; trailing bytes are unchanged.
    /// @return ok or invalid_length for insufficient space.
    [[nodiscard]] core::error encode(std::span<uint8_t> bytes) const noexcept;
    /// @brief Decode a descriptor; trailing bytes are ignored.
    /// @param bytes Source descriptor, including its two-byte header.
    /// @return Value, invalid_length for truncation, or malformed for a wrong header/type.
    [[nodiscard]] static core::result<device_qualifier_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
    /// @brief Compare all host-order fields.
    [[nodiscard]] constexpr bool
    operator==(const device_qualifier_descriptor&) const noexcept = default;
};
/// @brief Host-order configuration fields; wire header is implicit.
/// @note Value-owned and reentrant; no buffers are retained.
struct configuration_descriptor
{
    static constexpr size_t k_size = 9U; ///< Encoded header size in bytes.
    uint16_t w_total_length{0U};         ///< Host-order w_total_length field.
    uint8_t b_num_interfaces{0U};        ///< Host-order b_num_interfaces field.
    uint8_t b_configuration_value{0U};   ///< Host-order b_configuration_value field.
    uint8_t i_configuration{0U};         ///< Host-order i_configuration field.
    uint8_t bm_attributes{0U}; ///< Attribute bitmap, preserved without semantic validation.
    uint8_t b_max_power{0U};   ///< Maximum bus power in units of 2 mA.
    // ── encoding and decoding ────────────────────────────────────

    /// @brief Encode fields into the beginning of a caller-owned buffer.
    /// @param bytes Destination; trailing bytes are unchanged.
    /// @return ok or invalid_length for insufficient space.
    [[nodiscard]] core::error encode(std::span<uint8_t> bytes) const noexcept;
    /// @brief Decode a descriptor; trailing bytes are ignored.
    /// @param bytes Source descriptor, including its two-byte header.
    /// @return Value, invalid_length for truncation, or malformed for a wrong header/type.
    [[nodiscard]] static core::result<configuration_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
    /// @brief Compare all host-order fields.
    [[nodiscard]] constexpr bool
    operator==(const configuration_descriptor&) const noexcept = default;
};
/// @brief Host-order other speed configuration fields; wire header is implicit.
/// @note Value-owned and reentrant; no buffers are retained.
struct other_speed_configuration_descriptor
{
    static constexpr size_t k_size = 9U; ///< Encoded header size in bytes.
    uint16_t w_total_length{0U};         ///< Host-order w_total_length field.
    uint8_t b_num_interfaces{0U};        ///< Host-order b_num_interfaces field.
    uint8_t b_configuration_value{0U};   ///< Host-order b_configuration_value field.
    uint8_t i_configuration{0U};         ///< Host-order i_configuration field.
    uint8_t bm_attributes{0U}; ///< Attribute bitmap, preserved without semantic validation.
    uint8_t b_max_power{0U};   ///< Maximum bus power in units of 2 mA.
    // ── encoding and decoding ────────────────────────────────────

    /// @brief Encode fields into the beginning of a caller-owned buffer.
    /// @param bytes Destination; trailing bytes are unchanged.
    /// @return ok or invalid_length for insufficient space.
    [[nodiscard]] core::error encode(std::span<uint8_t> bytes) const noexcept;
    /// @brief Decode a descriptor; trailing bytes are ignored.
    /// @param bytes Source descriptor, including its two-byte header.
    /// @return Value, invalid_length for truncation, or malformed for a wrong header/type.
    [[nodiscard]] static core::result<other_speed_configuration_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
    /// @brief Compare all host-order fields.
    [[nodiscard]] constexpr bool
    operator==(const other_speed_configuration_descriptor&) const noexcept = default;
};
/// @brief Host-order interface fields; wire header is implicit.
/// @note Value-owned and reentrant; no buffers are retained.
struct interface_descriptor
{
    static constexpr size_t k_size = 9U; ///< Encoded header size in bytes.
    uint8_t b_interface_number{0U};      ///< Host-order b_interface_number field.
    uint8_t b_alternate_setting{0U};     ///< Host-order b_alternate_setting field.
    uint8_t b_num_endpoints{0U};         ///< Host-order b_num_endpoints field.
    uint8_t b_interface_class{0U};       ///< Host-order b_interface_class field.
    uint8_t b_interface_sub_class{0U};   ///< Host-order b_interface_sub_class field.
    uint8_t b_interface_protocol{0U};    ///< Host-order b_interface_protocol field.
    uint8_t i_interface{0U};             ///< Host-order i_interface field.
    // ── encoding and decoding ────────────────────────────────────

    /// @brief Encode fields into the beginning of a caller-owned buffer.
    /// @param bytes Destination; trailing bytes are unchanged.
    /// @return ok or invalid_length for insufficient space.
    [[nodiscard]] core::error encode(std::span<uint8_t> bytes) const noexcept;
    /// @brief Decode a descriptor; trailing bytes are ignored.
    /// @param bytes Source descriptor, including its two-byte header.
    /// @return Value, invalid_length for truncation, or malformed for a wrong header/type.
    [[nodiscard]] static core::result<interface_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
    /// @brief Compare all host-order fields.
    [[nodiscard]] constexpr bool operator==(const interface_descriptor&) const noexcept = default;
};
/// @brief Host-order endpoint fields; wire header is implicit.
/// @note Value-owned and reentrant; no buffers are retained.
struct endpoint_descriptor
{
    static constexpr size_t k_size = 7U; ///< Encoded header size in bytes.
    uint8_t b_endpoint_address{0U};      ///< Host-order b_endpoint_address field.
    uint8_t bm_attributes{0U}; ///< Attribute bitmap, preserved without semantic validation.
    uint16_t w_max_packet_size{
        0U};                ///< Packet bytes in bits 10..0; extra transactions in bits 12..11.
    uint8_t b_interval{0U}; ///< Host-order b_interval field.
    // ── encoding and decoding ────────────────────────────────────

    /// @brief Encode fields into the beginning of a caller-owned buffer.
    /// @param bytes Destination; trailing bytes are unchanged.
    /// @return ok or invalid_length for insufficient space.
    [[nodiscard]] core::error encode(std::span<uint8_t> bytes) const noexcept;
    /// @brief Decode a descriptor; trailing bytes are ignored.
    /// @param bytes Source descriptor, including its two-byte header.
    /// @return Value, invalid_length for truncation, or malformed for a wrong header/type.
    [[nodiscard]] static core::result<endpoint_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
    /// @brief Compare all host-order fields.
    [[nodiscard]] constexpr bool operator==(const endpoint_descriptor&) const noexcept = default;
};
/// @brief Host-order interface association fields; wire header is implicit.
/// @note Value-owned and reentrant; no buffers are retained.
struct interface_association_descriptor
{
    static constexpr size_t k_size = 8U; ///< Encoded header size in bytes.
    uint8_t b_first_interface{0U};       ///< Host-order b_first_interface field.
    uint8_t b_interface_count{0U};       ///< Host-order b_interface_count field.
    uint8_t b_function_class{0U};        ///< Host-order b_function_class field.
    uint8_t b_function_sub_class{0U};    ///< Host-order b_function_sub_class field.
    uint8_t b_function_protocol{0U};     ///< Host-order b_function_protocol field.
    uint8_t i_function{0U};              ///< Host-order i_function field.
    // ── encoding and decoding ────────────────────────────────────

    /// @brief Encode fields into the beginning of a caller-owned buffer.
    /// @param bytes Destination; trailing bytes are unchanged.
    /// @return ok or invalid_length for insufficient space.
    [[nodiscard]] core::error encode(std::span<uint8_t> bytes) const noexcept;
    /// @brief Decode a descriptor; trailing bytes are ignored.
    /// @param bytes Source descriptor, including its two-byte header.
    /// @return Value, invalid_length for truncation, or malformed for a wrong header/type.
    [[nodiscard]] static core::result<interface_association_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
    /// @brief Compare all host-order fields.
    [[nodiscard]] constexpr bool
    operator==(const interface_association_descriptor&) const noexcept = default;
};
/// @brief Host-order bos fields; wire header is implicit.
/// @note Value-owned and reentrant; no buffers are retained.
struct bos_descriptor
{
    static constexpr size_t k_size = 5U; ///< Encoded header size in bytes.
    uint16_t w_total_length{0U};         ///< Host-order w_total_length field.
    uint8_t b_num_device_caps{0U};       ///< Host-order b_num_device_caps field.
    // ── encoding and decoding ────────────────────────────────────

    /// @brief Encode fields into the beginning of a caller-owned buffer.
    /// @param bytes Destination; trailing bytes are unchanged.
    /// @return ok or invalid_length for insufficient space.
    [[nodiscard]] core::error encode(std::span<uint8_t> bytes) const noexcept;
    /// @brief Decode a descriptor; trailing bytes are ignored.
    /// @param bytes Source descriptor, including its two-byte header.
    /// @return Value, invalid_length for truncation, or malformed for a wrong header/type.
    [[nodiscard]] static core::result<bos_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
    /// @brief Compare all host-order fields.
    [[nodiscard]] constexpr bool operator==(const bos_descriptor&) const noexcept = default;
};
/// @brief Host-order usb20 extension fields; wire header is implicit.
/// @note Value-owned and reentrant; no buffers are retained.
struct usb20_extension_descriptor
{
    static constexpr size_t k_size = 7U; ///< Encoded header size in bytes.
    uint8_t b_dev_capability_type{2U};   ///< Host-order b_dev_capability_type field.
    uint32_t bm_attributes{0U}; ///< Attribute bitmap, preserved without semantic validation.
    // ── encoding and decoding ────────────────────────────────────

    /// @brief Encode fields into the beginning of a caller-owned buffer.
    /// @param bytes Destination; trailing bytes are unchanged.
    /// @return ok, invalid_length for insufficient space, or malformed for an invalid capability
    /// type.
    [[nodiscard]] core::error encode(std::span<uint8_t> bytes) const noexcept;
    /// @brief Decode a descriptor; trailing bytes are ignored.
    /// @param bytes Source descriptor, including its two-byte header.
    /// @return Value, invalid_length for truncation, or malformed for a wrong header/type.
    [[nodiscard]] static core::result<usb20_extension_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
    /// @brief Compare all host-order fields.
    [[nodiscard]] constexpr bool
    operator==(const usb20_extension_descriptor&) const noexcept = default;
};
// ── strings ──────────────────────────────────────────────────
/// @brief Descriptor zero containing a bounded list of language identifiers.
/// @note Owns its values; unused array elements are ignored. Reentrant.
struct string_zero_descriptor
{
    static constexpr size_t k_capacity = 126U;  ///< Maximum entries in a one-byte even length.
    std::array<uint16_t, k_capacity> langids{}; ///< Host-order language identifiers.
    size_t count{0U};                           ///< Number of active language identifiers.
    /// @brief Encode the active language identifiers.
    /// @param bytes Caller-owned destination; trailing bytes are unchanged.
    /// @return ok or invalid_length for count/capacity violations.
    [[nodiscard]] core::error encode(std::span<uint8_t> bytes) const noexcept;
    /// @brief Decode a descriptor-zero list, ignoring trailing input bytes.
    /// @param bytes Source descriptor bytes.
    /// @return Owned list, invalid_length on truncation, or malformed on invalid header.
    [[nodiscard]] static core::result<string_zero_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};
/// @brief Bounded UTF-16 string descriptor, without a terminator.
/// @note Owns its values. Unpaired surrogates are rejected. Reentrant.
struct string_descriptor
{
    static constexpr size_t k_capacity = 126U;     ///< Maximum UTF-16 code units on the wire.
    std::array<uint16_t, k_capacity> code_units{}; ///< Host-order UTF-16 code units.
    size_t count{0U}; ///< Number of active code units, including surrogate pairs.
    /// @brief Encode the active UTF-16 code units.
    /// @param bytes Caller-owned destination; trailing bytes are unchanged.
    /// @return ok, invalid_length for insufficient space/count, or malformed for invalid UTF-16.
    [[nodiscard]] core::error encode(std::span<uint8_t> bytes) const noexcept;
    /// @brief Decode UTF-16LE, ignoring trailing bytes.
    /// @param bytes Source descriptor bytes.
    /// @return Owned string, invalid_length on truncation, or malformed for header/UTF-16 errors.
    [[nodiscard]] static core::result<string_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
    /// @brief Encode ASCII text as UTF-16LE without a terminator.
    /// @param text ASCII characters, including embedded zero if present.
    /// @param bytes Caller-owned destination; must not overlap text.
    /// @return ok, invalid_length, or invalid_argument for non-ASCII input.
    [[nodiscard]] static core::error encode_ascii(std::string_view text,
                                                  std::span<uint8_t> bytes) noexcept;
    /// @brief Encode host-order UTF-16 code units as UTF-16LE.
    /// @param units Source units; must not overlap bytes.
    /// @param bytes Caller-owned destination.
    /// @return ok, invalid_length, or malformed for an unpaired surrogate.
    [[nodiscard]] static core::error encode_utf16(std::span<const uint16_t> units,
                                                  std::span<uint8_t> bytes) noexcept;
};
// ── configuration traversal ──────────────────────────────────
/// @brief Forward-only traversal of a completely validated configuration blob.
/// @note Borrows the blob: caller must keep it alive and immutable during traversal.
/// Each instance is single-context; creation is bounded by the 16-bit total length.
class configuration_walker
{
public:
    /// @brief Validate total length and every descriptor before exposing the blob.
    /// @param bytes Entire configuration or other-speed configuration, with no trailing bytes.
    /// @return Walker or invalid_length/malformed for invalid framing.
    [[nodiscard]] static core::result<configuration_walker>
    create(std::span<const uint8_t> bytes) noexcept;
    /// @brief Return the next descriptor, starting with the configuration header.
    /// @return Borrowed span, or not_found at the end; each successful call advances by at least
    /// two.
    [[nodiscard]] core::result<std::span<const uint8_t>> next() noexcept;

private:
    explicit configuration_walker(std::span<const uint8_t> bytes) noexcept;
    std::span<const uint8_t> m_bytes;
    size_t m_offset{0U};
};
// ── endpoint validation ──────────────────────────────────────
/// @brief Validate packet size, transaction count, address, and interval for a bus speed.
/// @param endpoint Host-order endpoint fields; bmAttributes reserved bits are ignored as required
/// of hosts.
/// @param bus_speed Actual operating speed (use the opposite speed for other-speed descriptors).
/// @return ok, malformed for a violated rule, or invalid_argument for an unknown speed.
/// @note Stateless and reentrant. Does not validate interface-wide endpoint associations.
[[nodiscard]] core::error validate_endpoint(const endpoint_descriptor& endpoint,
                                            speed bus_speed) noexcept;
// ── raw descriptor walking ───────────────────────────────────
/// @brief Bounded walker for raw descriptor bodies without a configuration header.
class descriptor_walker
{
public:
    /// @brief Select the bounded body to walk.
    /// @param bytes Raw descriptors; caller retains storage.
    explicit descriptor_walker(std::span<const uint8_t> bytes) noexcept
        : m_bytes(bytes)
    {
    }
    /// @brief Read one structurally complete descriptor.
    /// @return Descriptor, not_found at end, or malformed for invalid lengths.
    [[nodiscard]] core::result<std::span<const uint8_t>> next() noexcept
    {
        if (m_bytes.empty())
        {
            return core::error::not_found;
        }
        if (m_bytes.size() < 2U || m_bytes[0] < 2U || m_bytes[0] > m_bytes.size())
        {
            return core::error::malformed;
        }
        const std::span<const uint8_t> out = m_bytes.first(m_bytes[0]);
        m_bytes = m_bytes.subspan(out.size());
        return out;
    }

private:
    std::span<const uint8_t> m_bytes;
};

} // namespace iris::usb
