// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file report_parser.cpp
/// @brief HID Report Descriptor item parser with bounded Push/Pop stack.

#include "iris/class/hid/report_parser.hpp"

#include <array>

namespace iris::hid
{
namespace
{

[[nodiscard]] uint32_t read_le(const std::span<const uint8_t> bytes, const size_t offset,
                               const uint8_t size) noexcept
{
    uint32_t value = 0U;
    for (uint8_t i = 0U; i < size; ++i)
    {
        value |= static_cast<uint32_t>(bytes[offset + i]) << (i * 8U);
    }
    return value;
}

[[nodiscard]] core::error apply_global(global_state& g, const report_item& item,
                                       std::array<global_state, k_parser_stack_depth>& stack,
                                       size_t& stack_depth) noexcept
{
    const auto tag = static_cast<global_tag>(item.tag);
    switch (tag)
    {
        case global_tag::usage_page:
            g.usage_page = static_cast<uint16_t>(item.data & 0xFFFFU);
            break;
        case global_tag::logical_minimum:
            g.logical_minimum = signed_item_data(item.data, item.data_size);
            break;
        case global_tag::logical_maximum:
            g.logical_maximum = signed_item_data(item.data, item.data_size);
            break;
        case global_tag::physical_minimum:
            g.physical_minimum = signed_item_data(item.data, item.data_size);
            break;
        case global_tag::physical_maximum:
            g.physical_maximum = signed_item_data(item.data, item.data_size);
            break;
        case global_tag::unit_exponent:
            g.unit_exponent = signed_item_data(item.data, item.data_size);
            break;
        case global_tag::unit: g.unit = item.data; break;
        case global_tag::report_size:
            g.report_size = static_cast<uint8_t>(item.data & 0xFFU);
            break;
        case global_tag::report_id: g.report_id = static_cast<uint8_t>(item.data & 0xFFU); break;
        case global_tag::report_count:
            g.report_count = static_cast<uint8_t>(item.data & 0xFFU);
            break;
        case global_tag::push:
            if (stack_depth >= k_parser_stack_depth)
            {
                return core::error::overflow;
            }
            stack[stack_depth] = g;
            ++stack_depth;
            break;
        case global_tag::pop:
            if (stack_depth == 0U)
            {
                return core::error::invalid_state;
            }
            --stack_depth;
            g = stack[stack_depth];
            break;
        default:
            // Reserved global tags: ignore per forward-compat.
            break;
    }
    return core::error::ok;
}

} // namespace

int32_t signed_item_data(const uint32_t raw, const uint8_t data_size) noexcept
{
    if (data_size == 0U)
    {
        return 0;
    }
    if (data_size == 1U)
    {
        const auto u = static_cast<uint8_t>(raw & 0xFFU);
        return static_cast<int32_t>(static_cast<int8_t>(u));
    }
    if (data_size == 2U)
    {
        const auto u = static_cast<uint16_t>(raw & 0xFFFFU);
        return static_cast<int32_t>(static_cast<int16_t>(u));
    }
    return static_cast<int32_t>(raw);
}

core::error decode_item(const std::span<const uint8_t> bytes, size_t& offset,
                        report_item& out) noexcept
{
    if (offset >= bytes.size())
    {
        return core::error::invalid_length;
    }
    const uint8_t prefix = bytes[offset];
    const uint8_t size_code = static_cast<uint8_t>(prefix & 0x03U);
    const uint8_t type_code = static_cast<uint8_t>((prefix >> 2U) & 0x03U);
    const uint8_t tag = static_cast<uint8_t>((prefix >> 4U) & 0x0FU);

    // Long item: bSize=2, bType=3 (Reserved), bTag=0xF → prefix 0xFE (§6.2.2.3).
    if (size_code == 2U && type_code == 3U && tag == 0x0FU)
    {
        if (bytes.size() - offset < 3U)
        {
            return core::error::invalid_length;
        }
        const uint8_t data_size = bytes[offset + 1U];
        const uint8_t long_tag = bytes[offset + 2U];
        const size_t total = 3U + static_cast<size_t>(data_size);
        if (bytes.size() - offset < total)
        {
            return core::error::invalid_length;
        }
        out = report_item{};
        out.type = item_type::reserved;
        out.tag = 0x0FU;
        out.data_size = data_size;
        out.is_long = true;
        out.long_tag = long_tag;
        const uint8_t copy = data_size > 4U ? 4U : data_size;
        out.data = read_le(bytes, offset + 3U, copy);
        offset += total;
        return core::error::ok;
    }

    static constexpr uint8_t k_short_sizes[4] = {0U, 1U, 2U, 4U};
    const uint8_t data_size = k_short_sizes[size_code];
    const size_t total = 1U + static_cast<size_t>(data_size);
    if (bytes.size() - offset < total)
    {
        return core::error::invalid_length;
    }
    out = report_item{};
    out.type = static_cast<item_type>(type_code);
    out.tag = tag;
    out.data_size = data_size;
    out.is_long = false;
    out.data = data_size == 0U ? 0U : read_le(bytes, offset + 1U, data_size);
    offset += total;
    return core::error::ok;
}

core::error parse_report_descriptor(const std::span<const uint8_t> descriptor,
                                    parse_result& out) noexcept
{
    out.items.clear();
    out.globals = global_state{};
    out.collection_depth = 0U;

    std::array<global_state, k_parser_stack_depth> stack{};
    size_t stack_depth = 0U;
    size_t offset = 0U;

    while (offset < descriptor.size())
    {
        report_item item{};
        const core::error dec = decode_item(descriptor, offset, item);
        if (dec != core::error::ok)
        {
            return dec;
        }
        if (out.items.push_back(item) != core::error::ok)
        {
            return core::error::table_full;
        }

        if (item.is_long)
        {
            // No long-item tags defined in HID 1.11; accept and skip semantics.
            continue;
        }

        if (item.type == item_type::global)
        {
            const core::error gerr = apply_global(out.globals, item, stack, stack_depth);
            if (gerr != core::error::ok)
            {
                return gerr;
            }
        }
        else if (item.type == item_type::main)
        {
            if (item.tag == static_cast<uint8_t>(main_tag::collection))
            {
                ++out.collection_depth;
            }
            else if (item.tag == static_cast<uint8_t>(main_tag::end_collection))
            {
                if (out.collection_depth == 0U)
                {
                    return core::error::malformed;
                }
                --out.collection_depth;
            }
        }
    }

    if (stack_depth != 0U)
    {
        return core::error::malformed;
    }
    if (out.collection_depth != 0U)
    {
        return core::error::malformed;
    }
    return core::error::ok;
}

} // namespace iris::hid
