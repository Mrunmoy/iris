// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file hid.cpp
/// @brief HID descriptor and class request handling (USB-HID-001).

#include "iris/class/hid/hid.hpp"

#include "iris/core/byte_order.hpp"

#include <algorithm>
#include <cstring>

namespace iris::hid
{
namespace
{

// ── file-local ───────────────────────────────────────────────

constexpr uint8_t k_std_interface_in = 0x81U;
constexpr uint8_t k_class_out = 0x21U;
constexpr uint8_t k_class_in = 0xA1U;

[[nodiscard]] size_t copy_min(const std::span<uint8_t> dst,
                              const std::span<const uint8_t> src) noexcept
{
    const size_t n = std::min(dst.size(), src.size());
    if (n > 0U)
    {
        std::memcpy(dst.data(), src.data(), n);
    }
    return n;
}

[[nodiscard]] constexpr bool valid_report_type(const uint8_t report_type) noexcept
{
    return report_type == k_report_type_input || report_type == k_report_type_output ||
           report_type == k_report_type_feature;
}

[[nodiscard]] constexpr uint8_t high_byte(const uint16_t value) noexcept
{
    return static_cast<uint8_t>((value >> 8U) & 0xFFU);
}

[[nodiscard]] constexpr uint8_t low_byte(const uint16_t value) noexcept
{
    return static_cast<uint8_t>(value & 0xFFU);
}

[[nodiscard]] core::result<size_t> status_to_result(const core::error err) noexcept
{
    if (err != core::error::ok)
    {
        return err;
    }
    return size_t{0U};
}

} // namespace

// ── descriptors ──────────────────────────────────────────────

core::error hid_descriptor::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    // The 9-byte layout has room for exactly one subordinate descriptor entry.
    if (b_num_descriptors != 1U)
    {
        return core::error::invalid_argument;
    }
    out[0] = static_cast<uint8_t>(k_size);
    out[1] = k_descriptor_type_hid;
    const core::error bcd_err = core::store_le16(out, 2U, bcd_hid);
    if (bcd_err != core::error::ok)
    {
        return bcd_err;
    }
    out[4] = b_country_code;
    out[5] = b_num_descriptors;
    out[6] = b_descriptor_type;
    return core::store_le16(out, 7U, w_descriptor_length);
}

core::result<hid_descriptor> hid_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    if (bytes[1] != k_descriptor_type_hid || bytes[5] < 1U)
    {
        return core::error::malformed;
    }
    // §6.2.1: each subordinate descriptor adds a 3-byte (type, length) pair.
    const size_t expected =
        k_hid_descriptor_fixed + (k_hid_descriptor_entry * static_cast<size_t>(bytes[5]));
    if (bytes[0] != expected)
    {
        return core::error::malformed;
    }
    if (bytes.size() < expected)
    {
        return core::error::invalid_length;
    }
    const auto bcd = core::load_le16(bytes, 2U);
    const auto len = core::load_le16(bytes, 7U);
    if (!bcd.has_value() || !len.has_value())
    {
        return core::error::invalid_length;
    }
    hid_descriptor out{};
    out.bcd_hid = bcd.value();
    out.b_country_code = bytes[4];
    out.b_num_descriptors = bytes[5];
    out.b_descriptor_type = bytes[6];
    out.w_descriptor_length = len.value();
    return out;
}

// ── device ───────────────────────────────────────────────────

hid_device::hid_device(const uint8_t interface_number, const bool boot_capable,
                       const uint8_t default_idle) noexcept
    : m_interface(interface_number)
    , m_boot_capable(boot_capable)
    , m_default_idle(default_idle)
{
    reset_idle(m_default_idle);
}

core::error hid_device::set_report_descriptor(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.empty())
    {
        return core::error::invalid_length;
    }
    if (bytes.size() > m_report_desc.size())
    {
        return core::error::no_buffer;
    }
    std::memcpy(m_report_desc.data(), bytes.data(), bytes.size());
    m_report_desc_len = bytes.size();
    return core::error::ok;
}

std::span<const uint8_t> hid_device::report_descriptor() const noexcept
{
    return std::span<const uint8_t>(m_report_desc.data(), m_report_desc_len);
}

hid_descriptor hid_device::make_hid_descriptor() const noexcept
{
    hid_descriptor d{};
    d.w_descriptor_length = static_cast<uint16_t>(m_report_desc_len);
    return d;
}

// ── control requests ─────────────────────────────────────────

void hid_device::on_configuration_changed(const uint8_t /*configuration_value*/) noexcept
{
    // §7.2.6: the device returns to the Report protocol after (re)configuration; idle
    // rates likewise revert to their power-on defaults.
    m_protocol = k_protocol_report;
    reset_idle(m_default_idle);
}

core::result<size_t> hid_device::handle_get_descriptor(const usb::setup_packet& setup,
                                                       const std::span<uint8_t> data) noexcept
{
    const uint8_t type = high_byte(setup.w_value);
    if (type == k_descriptor_type_hid)
    {
        std::array<uint8_t, hid_descriptor::k_size> buf{};
        const core::error enc = make_hid_descriptor().encode(buf);
        if (enc != core::error::ok)
        {
            return enc;
        }
        return copy_min(data, buf);
    }
    if (type == k_descriptor_type_report)
    {
        if (m_report_desc_len == 0U)
        {
            return core::error::not_found;
        }
        return copy_min(data, report_descriptor());
    }
    return core::error::unsupported;
}

core::result<size_t> hid_device::handle_get_report(const usb::setup_packet& setup,
                                                   const std::span<uint8_t> data) noexcept
{
    const auto stored = report(high_byte(setup.w_value), low_byte(setup.w_value));
    if (!stored.has_value())
    {
        return stored.err();
    }
    return copy_min(data, stored.value());
}

core::result<size_t> hid_device::handle_set_report(const usb::setup_packet& setup,
                                                   const std::span<uint8_t> data) noexcept
{
    return status_to_result(set_report(high_byte(setup.w_value), low_byte(setup.w_value), data));
}

core::result<size_t> hid_device::handle_set_idle(const usb::setup_packet& setup) noexcept
{
    const uint8_t duration = high_byte(setup.w_value);
    const uint8_t report_id = low_byte(setup.w_value);
    if (report_id == 0U)
    {
        // §7.2.4: Report ID 0 applies the duration to every report, overriding per-ID rates.
        reset_idle(duration);
    }
    else
    {
        m_idle_by_id[report_id] = duration;
    }
    return size_t{0U};
}

core::result<size_t> hid_device::handle_request(const usb::setup_packet& setup,
                                                const std::span<uint8_t> data) noexcept
{
    if (low_byte(setup.w_index) != m_interface)
    {
        return core::error::unsupported;
    }

    if (setup.bm_request_type == k_std_interface_in && setup.b_request == k_get_descriptor)
    {
        return handle_get_descriptor(setup, data);
    }

    if (setup.bm_request_type != k_class_out && setup.bm_request_type != k_class_in)
    {
        return core::error::unsupported;
    }
    const bool is_in = setup.bm_request_type == k_class_in;

    switch (setup.b_request)
    {
        case k_request_get_report:
            if (!is_in)
            {
                return core::error::unsupported;
            }
            return handle_get_report(setup, data);

        case k_request_set_report:
            if (is_in)
            {
                return core::error::unsupported;
            }
            return handle_set_report(setup, data);

        case k_request_get_idle:
            if (!is_in || data.empty())
            {
                return core::error::unsupported;
            }
            data[0] = idle_rate(low_byte(setup.w_value));
            return size_t{1U};

        case k_request_set_idle:
            if (is_in)
            {
                return core::error::unsupported;
            }
            return handle_set_idle(setup);

        case k_request_get_protocol:
            if (!m_boot_capable || !is_in || data.empty())
            {
                return core::error::unsupported;
            }
            data[0] = m_protocol;
            return size_t{1U};

        case k_request_set_protocol:
            if (!m_boot_capable || is_in)
            {
                return core::error::unsupported;
            }
            if (setup.w_value != k_protocol_boot && setup.w_value != k_protocol_report)
            {
                return core::error::invalid_argument;
            }
            m_protocol = static_cast<uint8_t>(setup.w_value);
            return size_t{0U};

        default: return core::error::unsupported;
    }
}

// ── state ────────────────────────────────────────────────────

uint8_t hid_device::idle_rate(const uint8_t report_id) const noexcept
{
    if (report_id == 0U)
    {
        return m_idle_all;
    }
    return m_idle_by_id[report_id];
}

void hid_device::reset_idle(const uint8_t duration) noexcept
{
    m_idle_all = duration;
    m_idle_by_id.fill(duration);
}

// ── report buffers ───────────────────────────────────────────

const hid_device::report_entry* hid_device::find_report(const uint8_t report_type,
                                                        const uint8_t report_id) const noexcept
{
    for (const report_entry& entry : m_reports)
    {
        if (entry.type == report_type && entry.id == report_id)
        {
            return &entry;
        }
    }
    return nullptr;
}

core::error hid_device::set_report(const uint8_t report_type, const uint8_t report_id,
                                   const std::span<const uint8_t> bytes) noexcept
{
    if (!valid_report_type(report_type))
    {
        return core::error::invalid_argument;
    }
    if (bytes.size() > k_max_report)
    {
        return core::error::no_buffer;
    }
    report_entry* slot = nullptr;
    report_entry* free_slot = nullptr;
    for (report_entry& entry : m_reports)
    {
        if (entry.type == report_type && entry.id == report_id)
        {
            slot = &entry;
            break;
        }
        if (entry.type == 0U && free_slot == nullptr)
        {
            free_slot = &entry;
        }
    }
    if (slot == nullptr)
    {
        if (free_slot == nullptr)
        {
            return core::error::table_full;
        }
        slot = free_slot;
        slot->type = report_type;
        slot->id = report_id;
    }
    if (!bytes.empty())
    {
        std::memcpy(slot->data.data(), bytes.data(), bytes.size());
    }
    slot->length = bytes.size();
    return core::error::ok;
}

core::result<std::span<const uint8_t>> hid_device::report(const uint8_t report_type,
                                                          const uint8_t report_id) const noexcept
{
    if (!valid_report_type(report_type))
    {
        return core::error::invalid_argument;
    }
    const report_entry* entry = find_report(report_type, report_id);
    if (entry == nullptr)
    {
        return core::error::not_found;
    }
    return std::span<const uint8_t>(entry->data.data(), entry->length);
}

std::span<const uint8_t> hid_device::report_or_empty(const uint8_t report_type) const noexcept
{
    const report_entry* entry = find_report(report_type, 0U);
    if (entry == nullptr)
    {
        return {};
    }
    return std::span<const uint8_t>(entry->data.data(), entry->length);
}

std::span<const uint8_t> hid_device::input_report() const noexcept
{
    return report_or_empty(k_report_type_input);
}

std::span<const uint8_t> hid_device::output_report() const noexcept
{
    return report_or_empty(k_report_type_output);
}

std::span<const uint8_t> hid_device::feature_report() const noexcept
{
    return report_or_empty(k_report_type_feature);
}

core::error hid_device::set_input_report(const std::span<const uint8_t> bytes) noexcept
{
    return set_report(k_report_type_input, 0U, bytes);
}

core::error hid_device::set_feature_report(const std::span<const uint8_t> bytes) noexcept
{
    return set_report(k_report_type_feature, 0U, bytes);
}

} // namespace iris::hid
