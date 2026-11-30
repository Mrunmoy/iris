// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file report_parser.hpp
/// @brief HID Report Descriptor short/long item parser (USB-HID-002).
/// @note Spec: USB-HID-1.11 §§6.2.2.1–6.2.2.8. Bounded Push/Pop stack is Iris policy.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/fixed_vector.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::hid
{

inline constexpr size_t k_parser_stack_depth = 4U;
inline constexpr size_t k_parser_max_items = 128U;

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
    int32_t unit_exponent{0};
    uint32_t unit{0U};
    uint8_t report_size{0U};
    uint8_t report_id{0U};
    uint8_t report_count{0U};
};

/// @brief Parse result: flat item list plus final global state after Push/Pop.
/// @note Non-copyable because @ref items uses @ref core::fixed_vector.
struct parse_result
{
    core::fixed_vector<report_item, k_parser_max_items> items{};
    global_state globals{};
    size_t collection_depth{0U};
};

/// @brief Decode one short or long item at @p bytes[offset].
/// @param bytes Entire descriptor.
/// @param offset Current read offset; advanced past the item on success.
/// @param out Decoded item.
/// @return ok, or malformed / invalid_length.
[[nodiscard]] core::error decode_item(std::span<const uint8_t> bytes, size_t& offset,
                                      report_item& out) noexcept;

/// @brief Interpret @p raw as a signed HID datum of @p data_size bytes (1/2/4).
[[nodiscard]] int32_t signed_item_data(uint32_t raw, uint8_t data_size) noexcept;

/// @brief Parse a full Report Descriptor with a bounded Push/Pop stack.
/// @param descriptor Report descriptor bytes.
/// @param out Cleared then filled on success; unspecified on failure.
/// @return ok, or a parse error (malformed / invalid_length / overflow / table_full).
[[nodiscard]] core::error parse_report_descriptor(std::span<const uint8_t> descriptor,
                                                  parse_result& out) noexcept;

} // namespace iris::hid
