// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file descriptors.cpp
/// @brief CDC functional descriptor codecs (USB-CDC-001).

#include "iris/class/cdc/descriptors.hpp"

#include "iris/class/cdc/wire.hpp"
#include "iris/core/byte_order.hpp"

namespace iris::cdc
{

// ── file-local ───────────────────────────────────────────────

namespace
{

[[nodiscard]] core::error write_header(std::span<uint8_t> out, const uint8_t length,
                                       const functional_subtype subtype) noexcept
{
    if (out.size() < length)
    {
        return core::error::invalid_length;
    }
    out[0] = length;
    out[1] = k_cs_interface;
    out[2] = static_cast<uint8_t>(subtype);
    return core::error::ok;
}

[[nodiscard]] core::error check_header(std::span<const uint8_t> bytes, const uint8_t length,
                                       const functional_subtype subtype) noexcept
{
    if (bytes.size() < length)
    {
        return core::error::invalid_length;
    }
    if (bytes[0] != length || bytes[1] != k_cs_interface ||
        bytes[2] != static_cast<uint8_t>(subtype))
    {
        return core::error::malformed;
    }
    return core::error::ok;
}

} // namespace

// ── header ───────────────────────────────────────────────────

core::error header_functional_descriptor::encode(const std::span<uint8_t> out) const noexcept
{
    const auto err = write_header(out, static_cast<uint8_t>(k_size), functional_subtype::header);
    if (err != core::error::ok)
    {
        return err;
    }
    return core::store_le16(out, 3U, bcd_cdc);
}

core::result<header_functional_descriptor>
header_functional_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    const auto err = check_header(bytes, static_cast<uint8_t>(k_size), functional_subtype::header);
    if (err != core::error::ok)
    {
        return err;
    }
    const auto bcd = core::load_le16(bytes, 3U);
    if (!bcd.has_value())
    {
        return core::error::invalid_length;
    }
    header_functional_descriptor out{};
    out.bcd_cdc = bcd.value();
    return out;
}

// ── call management ──────────────────────────────────────────

core::error
call_management_functional_descriptor::encode(const std::span<uint8_t> out) const noexcept
{
    const auto err =
        write_header(out, static_cast<uint8_t>(k_size), functional_subtype::call_management);
    if (err != core::error::ok)
    {
        return err;
    }
    out[3] = bm_capabilities;
    out[4] = b_data_interface;
    return core::error::ok;
}

core::result<call_management_functional_descriptor>
call_management_functional_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    const auto err =
        check_header(bytes, static_cast<uint8_t>(k_size), functional_subtype::call_management);
    if (err != core::error::ok)
    {
        return err;
    }
    call_management_functional_descriptor out{};
    out.bm_capabilities = bytes[3];
    out.b_data_interface = bytes[4];
    return out;
}

// ── abstract control management ──────────────────────────────

core::error acm_functional_descriptor::encode(const std::span<uint8_t> out) const noexcept
{
    const auto err = write_header(out, static_cast<uint8_t>(k_size),
                                  functional_subtype::abstract_control_management);
    if (err != core::error::ok)
    {
        return err;
    }
    out[3] = bm_capabilities;
    return core::error::ok;
}

core::result<acm_functional_descriptor>
acm_functional_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    const auto err = check_header(bytes, static_cast<uint8_t>(k_size),
                                  functional_subtype::abstract_control_management);
    if (err != core::error::ok)
    {
        return err;
    }
    acm_functional_descriptor out{};
    out.bm_capabilities = bytes[3];
    return out;
}

// ── union ────────────────────────────────────────────────────

core::error union_functional_descriptor::encode(const std::span<uint8_t> out) const noexcept
{
    if (subordinate_count == 0U || subordinate_count > k_max_subordinates)
    {
        return core::error::invalid_argument;
    }
    const auto length = static_cast<uint8_t>(wire_length());
    const auto err = write_header(out, length, functional_subtype::union_function);
    if (err != core::error::ok)
    {
        return err;
    }
    out[3] = b_control_interface;
    for (size_t i = 0U; i < subordinate_count; ++i)
    {
        out[4U + i] = b_subordinate_interface[i];
    }
    return core::error::ok;
}

core::result<union_functional_descriptor>
union_functional_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    // CDC120 Table 16: bFunctionLength is 4 + N with at least one subordinate interface.
    if (bytes.size() < k_min_size)
    {
        return core::error::invalid_length;
    }
    const uint8_t length = bytes[0];
    if (length < k_min_size)
    {
        return core::error::malformed;
    }
    const auto err = check_header(bytes, length, functional_subtype::union_function);
    if (err != core::error::ok)
    {
        return err;
    }
    const size_t count = static_cast<size_t>(length) - 4U;
    if (count > k_max_subordinates)
    {
        return core::error::overflow;
    }
    union_functional_descriptor out{};
    out.b_control_interface = bytes[3];
    out.subordinate_count = static_cast<uint8_t>(count);
    for (size_t i = 0U; i < count; ++i)
    {
        out.b_subordinate_interface[i] = bytes[4U + i];
    }
    return out;
}

// ── ethernet networking ──────────────────────────────────────

core::error
ethernet_networking_functional_descriptor::encode(const std::span<uint8_t> out) const noexcept
{
    const auto err =
        write_header(out, static_cast<uint8_t>(k_size), functional_subtype::ethernet_networking);
    if (err != core::error::ok)
    {
        return err;
    }
    wire_writer w{out};
    w.u8(3U, i_mac_address);
    w.le32(4U, bm_ethernet_statistics);
    w.le16(8U, w_max_segment_size);
    w.le16(10U, w_number_mc_filters);
    w.u8(12U, b_number_power_filters);
    return w.status();
}

core::result<ethernet_networking_functional_descriptor>
ethernet_networking_functional_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    const auto err =
        check_header(bytes, static_cast<uint8_t>(k_size), functional_subtype::ethernet_networking);
    if (err != core::error::ok)
    {
        return err;
    }
    const auto stats = core::load_le32(bytes, 4U);
    const auto mss = core::load_le16(bytes, 8U);
    const auto mc = core::load_le16(bytes, 10U);
    if (!stats.has_value() || !mss.has_value() || !mc.has_value())
    {
        return core::error::invalid_length;
    }
    ethernet_networking_functional_descriptor out{};
    out.i_mac_address = bytes[3];
    out.bm_ethernet_statistics = stats.value();
    out.w_max_segment_size = mss.value();
    out.w_number_mc_filters = mc.value();
    out.b_number_power_filters = bytes[12];
    return out;
}

// ── network control model ────────────────────────────────────

core::error ncm_functional_descriptor::encode(const std::span<uint8_t> out) const noexcept
{
    const auto err = write_header(out, static_cast<uint8_t>(k_size), functional_subtype::ncm);
    if (err != core::error::ok)
    {
        return err;
    }
    wire_writer w{out};
    w.le16(3U, bcd_ncm_version);
    w.u8(5U, bm_network_capabilities);
    return w.status();
}

core::result<ncm_functional_descriptor>
ncm_functional_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    const auto err = check_header(bytes, static_cast<uint8_t>(k_size), functional_subtype::ncm);
    if (err != core::error::ok)
    {
        return err;
    }
    const auto ver = core::load_le16(bytes, 3U);
    if (!ver.has_value())
    {
        return core::error::invalid_length;
    }
    ncm_functional_descriptor out{};
    out.bcd_ncm_version = ver.value();
    out.bm_network_capabilities = bytes[5];
    return out;
}

} // namespace iris::cdc
