// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file report_parser.hpp
/// @brief HID Report Descriptor short/long item parser (USB-HID-002).
/// @note Spec: USB-HID-1.11 §§6.2.2.1–6.2.2.8. Bounded Push/Pop stack is Iris policy.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/fixed_vector.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::hid
{

// ── limits ───────────────────────────────────────────────────

inline constexpr size_t k_parser_stack_depth = 4U; ///< Push/Pop nesting depth.
inline constexpr size_t k_parser_max_items = 128U; ///< Items retained in @ref parse_result.
inline constexpr size_t k_parser_max_usages = 16U; ///< Usage items per Main item.
inline constexpr size_t k_parser_max_fields = 32U; ///< Input/Output/Feature items recorded.
inline constexpr uint32_t k_max_report_id = 255U;  ///< Highest Report ID (§6.2.2.7).

// ── item model ───────────────────────────────────────────────

/// @brief Short-item type field (bType) from the item prefix byte.
enum class item_type : uint8_t
{
    main = 0U,
    global = 1U,
    local = 2U,
    reserved = 3U,
};

/// @brief Main item tags (§6.2.2.4); values are the 4-bit bTag field.
enum class main_tag : uint8_t
{
    input = 0x08U,
    output = 0x09U,
    collection = 0x0AU,
    feature = 0x0BU,
    end_collection = 0x0CU,
};

/// @brief Global item tags (§6.2.2.7).
enum class global_tag : uint8_t
{
    usage_page = 0x00U,
    logical_minimum = 0x01U,
    logical_maximum = 0x02U,
    physical_minimum = 0x03U,
    physical_maximum = 0x04U,
    unit_exponent = 0x05U,
    unit = 0x06U,
    report_size = 0x07U,
    report_id = 0x08U,
    report_count = 0x09U,
    push = 0x0AU,
    pop = 0x0BU,
};

/// @brief Local item tags (§6.2.2.8).
enum class local_tag : uint8_t
{
    usage = 0x00U,
    usage_minimum = 0x01U,
    usage_maximum = 0x02U,
    designator_index = 0x03U,
    designator_minimum = 0x04U,
    designator_maximum = 0x05U,
    string_index = 0x07U,
    string_minimum = 0x08U,
    string_maximum = 0x09U,
    delimiter = 0x0AU,
};

/// @brief One decoded Report Descriptor item (short or long).
struct report_item
{
    item_type type{item_type::main};
    uint8_t tag{0U};       ///< 4-bit short tag, or long-item tag when @ref is_long.
    uint8_t data_size{0U}; ///< 0, 1, 2, or 4 for short; long payload length (0..255).
    uint32_t data{0U};     ///< Little-endian payload (short items; first 4 bytes of long).
    bool is_long{false};
    uint8_t long_tag{0U}; ///< bLongItemTag when @ref is_long.
};

/// @brief Global item state table (§6.2.2.7) saved by Push / restored by Pop.
struct global_state
{
    uint16_t usage_page{0U};
    int32_t logical_minimum{0};
    int32_t logical_maximum{0};
    int32_t physical_minimum{0};
    int32_t physical_maximum{0};
    int32_t unit_exponent{0}; ///< Decoded base-10 exponent (4-bit nibble sign-extended).
    uint32_t unit{0U};
    uint32_t report_size{0U};  ///< Field size in bits (unsigned, up to 32 bits of item data).
    uint8_t report_id{0U};     ///< 0 means "no Report ID item seen"; items carry 1..255.
    uint32_t report_count{0U}; ///< Number of fields (unsigned, up to 32 bits of item data).
};

/// @brief One Usage local item as written (§6.2.2.8).
struct local_usage
{
    uint32_t value{0U};   ///< Raw item data.
    bool extended{false}; ///< True when a 4-byte item carried Usage Page in bits 31..16.
};

/// @brief Local item state (§6.2.2.8); cleared after every Main item.
struct local_state
{
    std::array<local_usage, k_parser_max_usages> usages{};
    size_t usage_count{0U};
    local_usage usage_minimum{};
    local_usage usage_maximum{};
    bool has_usage_minimum{false};
    bool has_usage_maximum{false};
};

/// @brief One Input/Output/Feature main item with the state that described it.
struct report_field
{
    main_tag tag{main_tag::input}; ///< Input, Output, or Feature.
    uint32_t flags{0U};            ///< Main item data (Data/Constant, Variable/Array, ...).
    uint16_t usage_page{0U};       ///< Usage Page of @ref usage_minimum.
    uint32_t usage_minimum{0U};    ///< Extended usage (page << 16 | id) of the first usage.
    uint32_t usage_maximum{0U};    ///< Extended usage of the last usage.
    size_t usage_count{0U};        ///< Explicit Usage items (0 when a range or none was given).
    uint8_t report_id{0U};
    uint32_t report_size{0U};
    uint32_t report_count{0U};
    int32_t logical_minimum{0};
    int32_t logical_maximum{0};
};

/// @brief Parse result: flat item list, parsed fields, and final global state.
/// @note Non-copyable because @ref items uses @ref core::fixed_vector.
struct parse_result
{
    core::fixed_vector<report_item, k_parser_max_items> items{};
    core::fixed_vector<report_field, k_parser_max_fields> fields{};
    global_state globals{};
    size_t collection_depth{0U};
};

// ── item decoding ────────────────────────────────────────────

/// @brief Decode one short or long item at @p bytes[offset].
/// @param bytes Entire descriptor.
/// @param offset Current read offset; advanced past the item on success.
/// @param out Decoded item.
/// @return ok, or malformed / invalid_length.
[[nodiscard]] core::error decode_item(std::span<const uint8_t> bytes, size_t& offset,
                                      report_item& out) noexcept;

/// @brief Interpret @p raw as a signed HID datum of @p data_size bytes (1/2/4).
/// @param raw Little-endian item payload.
/// @param data_size Payload size in bytes (0, 1, 2, or 4).
/// @return Two's-complement sign-extended value (0 when @p data_size is 0).
[[nodiscard]] int32_t signed_item_data(uint32_t raw, uint8_t data_size) noexcept;

/// @brief Decode a Unit Exponent item payload.
/// @param raw Little-endian item payload.
/// @param data_size Payload size in bytes.
/// @return Exponent in -8..7 when the payload fits a nibble (HID 1.11 §6.2.2.7 table:
///         0x0E encodes -2); otherwise the sign-extended @ref signed_item_data value.
[[nodiscard]] int32_t unit_exponent_data(uint32_t raw, uint8_t data_size) noexcept;

// ── descriptor parsing ───────────────────────────────────────

/// @brief Parse a full Report Descriptor with a bounded Push/Pop stack.
/// @param descriptor Report descriptor bytes.
/// @param out Cleared then filled on success; unspecified on failure.
/// @return ok; malformed (Pop underflow, Report ID 0 or above 255, unbalanced collections,
///         unpaired usage range); invalid_length; overflow (Push depth); or table_full
///         (item, usage, or field table exhausted).
[[nodiscard]] core::error parse_report_descriptor(std::span<const uint8_t> descriptor,
                                                  parse_result& out) noexcept;

} // namespace iris::hid
