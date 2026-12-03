// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file report_parser.cpp
/// @brief HID Report Descriptor item parser with bounded Push/Pop stack.

#include "iris/class/hid/report_parser.hpp"

namespace iris::hid
{
namespace
{

// ── file-local ───────────────────────────────────────────────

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
            g.unit_exponent = unit_exponent_data(item.data, item.data_size);
            break;
        case global_tag::unit: g.unit = item.data; break;
        case global_tag::report_size: g.report_size = item.data; break;
        case global_tag::report_id:
            // §6.2.2.7: Report ID zero is reserved; the field is one byte wide on the wire.
            if (item.data == 0U || item.data > k_max_report_id)
            {
                return core::error::malformed;
            }
            g.report_id = static_cast<uint8_t>(item.data);
            break;
        case global_tag::report_count: g.report_count = item.data; break;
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
                return core::error::malformed;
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

[[nodiscard]] core::error apply_local(local_state& l, const report_item& item) noexcept
{
    const local_usage usage{item.data, item.data_size == 4U};
    switch (static_cast<local_tag>(item.tag))
    {
        case local_tag::usage:
            if (l.usage_count >= l.usages.size())
            {
                return core::error::table_full;
            }
            l.usages[l.usage_count] = usage;
            ++l.usage_count;
            break;
        case local_tag::usage_minimum:
            l.usage_minimum = usage;
            l.has_usage_minimum = true;
            break;
        case local_tag::usage_maximum:
            l.usage_maximum = usage;
            l.has_usage_maximum = true;
            break;
        default:
            // Designator/string/delimiter items carry no state the field table records.
            break;
    }
    return core::error::ok;
}

// §6.2.2.8: a 4-byte Usage carries its own page; shorter ones use the current Usage Page.
[[nodiscard]] uint32_t resolve_usage(const local_usage& usage, const uint16_t usage_page) noexcept
{
    if (usage.extended)
    {
        return usage.value;
    }
    return (static_cast<uint32_t>(usage_page) << 16U) | (usage.value & 0xFFFFU);
}

[[nodiscard]] core::error record_field(parse_result& out, const report_item& item,
                                       const local_state& l) noexcept
{
    if (l.has_usage_minimum != l.has_usage_maximum)
    {
        return core::error::malformed;
    }
    report_field field{};
    field.tag = static_cast<main_tag>(item.tag);
    field.flags = item.data;
    field.report_id = out.globals.report_id;
    field.report_size = out.globals.report_size;
    field.report_count = out.globals.report_count;
    field.logical_minimum = out.globals.logical_minimum;
    field.logical_maximum = out.globals.logical_maximum;
    if (l.has_usage_minimum)
    {
        field.usage_minimum = resolve_usage(l.usage_minimum, out.globals.usage_page);
        field.usage_maximum = resolve_usage(l.usage_maximum, out.globals.usage_page);
        if (field.usage_minimum > field.usage_maximum)
        {
            return core::error::malformed;
        }
    }
    else if (l.usage_count > 0U)
    {
        field.usage_minimum = resolve_usage(l.usages[0], out.globals.usage_page);
        field.usage_maximum = resolve_usage(l.usages[l.usage_count - 1U], out.globals.usage_page);
        field.usage_count = l.usage_count;
    }
    else
    {
        field.usage_minimum = resolve_usage(local_usage{}, out.globals.usage_page);
        field.usage_maximum = field.usage_minimum;
    }
    field.usage_page = static_cast<uint16_t>(field.usage_minimum >> 16U);
    if (out.fields.push_back(field) != core::error::ok)
    {
        return core::error::table_full;
    }
    return core::error::ok;
}

[[nodiscard]] core::error apply_main(parse_result& out, const report_item& item,
                                     const local_state& l) noexcept
{
    switch (static_cast<main_tag>(item.tag))
    {
        case main_tag::input:
        case main_tag::output:
        case main_tag::feature: return record_field(out, item, l);
        case main_tag::collection: ++out.collection_depth; return core::error::ok;
        case main_tag::end_collection:
            if (out.collection_depth == 0U)
            {
                return core::error::malformed;
            }
            --out.collection_depth;
            return core::error::ok;
        default: return core::error::ok;
    }
}

} // namespace

// ── item decoding ────────────────────────────────────────────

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

int32_t unit_exponent_data(const uint32_t raw, const uint8_t data_size) noexcept
{
    // HID 1.11 §6.2.2.7 encodes the exponent as a 4-bit two's-complement nibble (0x0E = -2).
    if (data_size == 1U && raw <= 0x0FU)
    {
        const int32_t nibble = static_cast<int32_t>(raw);
        return nibble >= 8 ? nibble - 16 : nibble;
    }
    return signed_item_data(raw, data_size);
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

// ── descriptor parsing ───────────────────────────────────────

core::error parse_report_descriptor(const std::span<const uint8_t> descriptor,
                                    parse_result& out) noexcept
{
    out.items.clear();
    out.fields.clear();
    out.globals = global_state{};
    out.collection_depth = 0U;

    std::array<global_state, k_parser_stack_depth> stack{};
    size_t stack_depth = 0U;
    local_state locals{};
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

        core::error err = core::error::ok;
        switch (item.type)
        {
            case item_type::global:
                err = apply_global(out.globals, item, stack, stack_depth);
                break;
            case item_type::local: err = apply_local(locals, item); break;
            case item_type::main:
                err = apply_main(out, item, locals);
                // §6.2.2.8: Local items only describe the next Main item.
                locals = local_state{};
                break;
            default: break;
        }
        if (err != core::error::ok)
        {
            return err;
        }
    }

    if (stack_depth != 0U || out.collection_depth != 0U)
    {
        return core::error::malformed;
    }
    return core::error::ok;
}

} // namespace iris::hid
