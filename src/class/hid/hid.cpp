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

} // namespace

core::error hid_descriptor::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    out[0] = static_cast<uint8_t>(k_size);
    out[1] = k_descriptor_type_hid;
    (void)core::store_le16(out, 2U, bcd_hid);
    out[4] = b_country_code;
    out[5] = b_num_descriptors;
    out[6] = b_descriptor_type;
    (void)core::store_le16(out, 7U, w_descriptor_length);
    return core::error::ok;
}

core::result<hid_descriptor> hid_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    if (bytes[0] != k_size || bytes[1] != k_descriptor_type_hid)
    {
        return core::error::malformed;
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
    if (out.b_num_descriptors < 1U)
    {
        return core::error::malformed;
    }
    return out;
}

hid_device::hid_device(const uint8_t interface_number, const bool boot_capable) noexcept
    : m_interface(interface_number)
    , m_boot_capable(boot_capable)
{
    m_idle_by_id.fill(0U);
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

core::error hid_device::copy_report(const std::span<const uint8_t> src,
                                    std::array<uint8_t, k_max_report>& dst, size_t& len) noexcept
{
    if (src.size() > dst.size())
    {
        return core::error::no_buffer;
    }
    if (!src.empty())
    {
        std::memcpy(dst.data(), src.data(), src.size());
    }
    len = src.size();
    return core::error::ok;
}

core::error hid_device::set_input_report(const std::span<const uint8_t> bytes) noexcept
{
    return copy_report(bytes, m_input, m_input_len);
}

core::error hid_device::set_feature_report(const std::span<const uint8_t> bytes) noexcept
{
    return copy_report(bytes, m_feature, m_feature_len);
}

uint8_t hid_device::idle_rate(const uint8_t report_id) const noexcept
{
    if (report_id == 0U)
    {
        return m_idle_all;
    }
    return m_idle_by_id[report_id];
}

std::span<const uint8_t> hid_device::input_report() const noexcept
{
    return std::span<const uint8_t>(m_input.data(), m_input_len);
}

std::span<const uint8_t> hid_device::output_report() const noexcept
{
    return std::span<const uint8_t>(m_output.data(), m_output_len);
}

std::span<const uint8_t> hid_device::feature_report() const noexcept
{
    return std::span<const uint8_t>(m_feature.data(), m_feature_len);
}

core::result<size_t> hid_device::handle_get_descriptor(const usb::setup_packet& setup,
                                                       const std::span<uint8_t> data) noexcept
{
    const uint8_t type = static_cast<uint8_t>((setup.w_value >> 8U) & 0xFFU);
    if (type == k_descriptor_type_hid)
    {
        std::array<uint8_t, hid_descriptor::k_size> buf{};
        const hid_descriptor desc = make_hid_descriptor();
        const core::error enc = desc.encode(buf);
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
    const uint8_t report_type = static_cast<uint8_t>((setup.w_value >> 8U) & 0xFFU);
    std::span<const uint8_t> src{};
    switch (report_type)
    {
        case k_report_type_input: src = input_report(); break;
        case k_report_type_output: src = output_report(); break;
        case k_report_type_feature: src = feature_report(); break;
        default: return core::error::unsupported;
    }
    return copy_min(data, src);
}

core::result<size_t> hid_device::handle_set_report(const usb::setup_packet& setup,
                                                   const std::span<uint8_t> data) noexcept
{
    const uint8_t report_type = static_cast<uint8_t>((setup.w_value >> 8U) & 0xFFU);
    switch (report_type)
    {
        case k_report_type_input:
            return copy_report(data, m_input, m_input_len) == core::error::ok
                       ? core::result<size_t>{0U}
                       : core::result<size_t>{core::error::no_buffer};
        case k_report_type_output:
            return copy_report(data, m_output, m_output_len) == core::error::ok
                       ? core::result<size_t>{0U}
                       : core::result<size_t>{core::error::no_buffer};
        case k_report_type_feature:
            return copy_report(data, m_feature, m_feature_len) == core::error::ok
                       ? core::result<size_t>{0U}
                       : core::result<size_t>{core::error::no_buffer};
        default: return core::error::unsupported;
    }
}

core::result<size_t> hid_device::handle_request(const usb::setup_packet& setup,
                                                const std::span<uint8_t> data) noexcept
{
    if (static_cast<uint8_t>(setup.w_index & 0xFFU) != m_interface)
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

    switch (setup.b_request)
    {
        case k_request_get_report:
            if (setup.bm_request_type != k_class_in)
            {
                return core::error::unsupported;
            }
            return handle_get_report(setup, data);

        case k_request_set_report:
            if (setup.bm_request_type != k_class_out)
            {
                return core::error::unsupported;
            }
            return handle_set_report(setup, data);

        case k_request_get_idle:
            if (setup.bm_request_type != k_class_in || data.empty())
            {
                return core::error::unsupported;
            }
            {
                const uint8_t report_id = static_cast<uint8_t>(setup.w_value & 0xFFU);
                data[0] = idle_rate(report_id);
            }
            return 1U;

        case k_request_set_idle:
            if (setup.bm_request_type != k_class_out)
            {
                return core::error::unsupported;
            }
            {
                const uint8_t duration = static_cast<uint8_t>((setup.w_value >> 8U) & 0xFFU);
                const uint8_t report_id = static_cast<uint8_t>(setup.w_value & 0xFFU);
                if (report_id == 0U)
                {
                    m_idle_all = duration;
                }
                else
                {
                    m_idle_by_id[report_id] = duration;
                }
            }
            return 0U;

        case k_request_get_protocol:
            if (!m_boot_capable || setup.bm_request_type != k_class_in || data.empty())
            {
                return core::error::unsupported;
            }
            data[0] = m_protocol;
            return 1U;

        case k_request_set_protocol:
            if (!m_boot_capable || setup.bm_request_type != k_class_out)
            {
                return core::error::unsupported;
            }
            if (setup.w_value != k_protocol_boot && setup.w_value != k_protocol_report)
            {
                return core::error::invalid_argument;
            }
            m_protocol = static_cast<uint8_t>(setup.w_value);
            return 0U;

        default: return core::error::unsupported;
    }
}

} // namespace iris::hid
