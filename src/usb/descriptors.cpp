// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/usb/descriptors.hpp"

#include "iris/core/byte_order.hpp"
#include "iris/usb/ch9.hpp"

namespace iris::usb
{
// ── file-local ────────────────────────────────────────────────
namespace
{
[[nodiscard]] core::error check_header(std::span<const uint8_t> bytes, size_t length,
                                       uint8_t type) noexcept
{
    if (bytes.size() < length)
    {
        return core::error::invalid_length;
    }
    if (bytes[0] != length || bytes[1] != type)
    {
        return core::error::malformed;
    }
    return core::error::ok;
}
} // namespace
// ── fixed descriptors ─────────────────────────────────────────
// USB-CH9-004/005: USB-2.0 Tables 9-8..14, PDF pp.290-301.
// USB-IAD-001: USB-2.0 IAD ECN §9.X.Y, Table 9-Z, PDF pp.3-5.
// USB-LPM-001: USB-2.0 LPM ECN §3, Table 3-1 p.9; errata pp.2-3.
// LPM delegates BOS to Wireless USB (not in local corpus). BOS layout and
// numeric types verified in local USB-3.2 Rev 1.1 §9.6.2, Tables 9-6/12,
// PDF pp.363/381 (printed pp.332/350).
core::error device_descriptor::encode(const std::span<uint8_t> bytes) const noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    bytes[0] = k_size;
    bytes[1] = ch9::k_descriptor_device;
    const core::error bcd_usb_error = core::store_le16(bytes, 2U, bcd_usb);
    if (bcd_usb_error != core::error::ok)
    {
        return bcd_usb_error;
    }
    bytes[4] = b_device_class;
    bytes[5] = b_device_sub_class;
    bytes[6] = b_device_protocol;
    bytes[7] = b_max_packet_size0;
    const core::error id_vendor_error = core::store_le16(bytes, 8U, id_vendor);
    if (id_vendor_error != core::error::ok)
    {
        return id_vendor_error;
    }
    const core::error id_product_error = core::store_le16(bytes, 10U, id_product);
    if (id_product_error != core::error::ok)
    {
        return id_product_error;
    }
    const core::error bcd_device_error = core::store_le16(bytes, 12U, bcd_device);
    if (bcd_device_error != core::error::ok)
    {
        return bcd_device_error;
    }
    bytes[14] = i_manufacturer;
    bytes[15] = i_product;
    bytes[16] = i_serial_number;
    bytes[17] = b_num_configurations;
    return core::error::ok;
}
core::result<device_descriptor>
device_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    const core::error header_error = check_header(bytes, k_size, ch9::k_descriptor_device);
    if (header_error != core::error::ok)
    {
        return header_error;
    }
    device_descriptor value{};
    const core::result<uint16_t> bcd_usb = core::load_le16(bytes, 2U);
    if (!bcd_usb)
    {
        return bcd_usb.err();
    }
    value.bcd_usb = bcd_usb.value();
    value.b_device_class = bytes[4];
    value.b_device_sub_class = bytes[5];
    value.b_device_protocol = bytes[6];
    value.b_max_packet_size0 = bytes[7];
    const core::result<uint16_t> id_vendor = core::load_le16(bytes, 8U);
    if (!id_vendor)
    {
        return id_vendor.err();
    }
    value.id_vendor = id_vendor.value();
    const core::result<uint16_t> id_product = core::load_le16(bytes, 10U);
    if (!id_product)
    {
        return id_product.err();
    }
    value.id_product = id_product.value();
    const core::result<uint16_t> bcd_device = core::load_le16(bytes, 12U);
    if (!bcd_device)
    {
        return bcd_device.err();
    }
    value.bcd_device = bcd_device.value();
    value.i_manufacturer = bytes[14];
    value.i_product = bytes[15];
    value.i_serial_number = bytes[16];
    value.b_num_configurations = bytes[17];
    return value;
}
core::error device_qualifier_descriptor::encode(const std::span<uint8_t> bytes) const noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    bytes[0] = k_size;
    bytes[1] = ch9::k_descriptor_device_qualifier;
    const core::error bcd_usb_error = core::store_le16(bytes, 2U, bcd_usb);
    if (bcd_usb_error != core::error::ok)
    {
        return bcd_usb_error;
    }
    bytes[4] = b_device_class;
    bytes[5] = b_device_sub_class;
    bytes[6] = b_device_protocol;
    bytes[7] = b_max_packet_size0;
    bytes[8] = b_num_configurations;
    bytes[9] = b_reserved;
    return core::error::ok;
}
core::result<device_qualifier_descriptor>
device_qualifier_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    const core::error header_error =
        check_header(bytes, k_size, ch9::k_descriptor_device_qualifier);
    if (header_error != core::error::ok)
    {
        return header_error;
    }
    device_qualifier_descriptor value{};
    const core::result<uint16_t> bcd_usb = core::load_le16(bytes, 2U);
    if (!bcd_usb)
    {
        return bcd_usb.err();
    }
    value.bcd_usb = bcd_usb.value();
    value.b_device_class = bytes[4];
    value.b_device_sub_class = bytes[5];
    value.b_device_protocol = bytes[6];
    value.b_max_packet_size0 = bytes[7];
    value.b_num_configurations = bytes[8];
    value.b_reserved = bytes[9];
    return value;
}
core::error configuration_descriptor::encode(const std::span<uint8_t> bytes) const noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    bytes[0] = k_size;
    bytes[1] = ch9::k_descriptor_configuration;
    const core::error w_total_length_error = core::store_le16(bytes, 2U, w_total_length);
    if (w_total_length_error != core::error::ok)
    {
        return w_total_length_error;
    }
    bytes[4] = b_num_interfaces;
    bytes[5] = b_configuration_value;
    bytes[6] = i_configuration;
    bytes[7] = bm_attributes;
    bytes[8] = b_max_power;
    return core::error::ok;
}
core::result<configuration_descriptor>
configuration_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    const core::error header_error = check_header(bytes, k_size, ch9::k_descriptor_configuration);
    if (header_error != core::error::ok)
    {
        return header_error;
    }
    configuration_descriptor value{};
    const core::result<uint16_t> w_total_length = core::load_le16(bytes, 2U);
    if (!w_total_length)
    {
        return w_total_length.err();
    }
    value.w_total_length = w_total_length.value();
    value.b_num_interfaces = bytes[4];
    value.b_configuration_value = bytes[5];
    value.i_configuration = bytes[6];
    value.bm_attributes = bytes[7];
    value.b_max_power = bytes[8];
    return value;
}
core::error
other_speed_configuration_descriptor::encode(const std::span<uint8_t> bytes) const noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    bytes[0] = k_size;
    bytes[1] = ch9::k_descriptor_other_speed_configuration;
    const core::error w_total_length_error = core::store_le16(bytes, 2U, w_total_length);
    if (w_total_length_error != core::error::ok)
    {
        return w_total_length_error;
    }
    bytes[4] = b_num_interfaces;
    bytes[5] = b_configuration_value;
    bytes[6] = i_configuration;
    bytes[7] = bm_attributes;
    bytes[8] = b_max_power;
    return core::error::ok;
}
core::result<other_speed_configuration_descriptor>
other_speed_configuration_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    const core::error header_error =
        check_header(bytes, k_size, ch9::k_descriptor_other_speed_configuration);
    if (header_error != core::error::ok)
    {
        return header_error;
    }
    other_speed_configuration_descriptor value{};
    const core::result<uint16_t> w_total_length = core::load_le16(bytes, 2U);
    if (!w_total_length)
    {
        return w_total_length.err();
    }
    value.w_total_length = w_total_length.value();
    value.b_num_interfaces = bytes[4];
    value.b_configuration_value = bytes[5];
    value.i_configuration = bytes[6];
    value.bm_attributes = bytes[7];
    value.b_max_power = bytes[8];
    return value;
}
core::error interface_descriptor::encode(const std::span<uint8_t> bytes) const noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    bytes[0] = k_size;
    bytes[1] = ch9::k_descriptor_interface;
    bytes[2] = b_interface_number;
    bytes[3] = b_alternate_setting;
    bytes[4] = b_num_endpoints;
    bytes[5] = b_interface_class;
    bytes[6] = b_interface_sub_class;
    bytes[7] = b_interface_protocol;
    bytes[8] = i_interface;
    return core::error::ok;
}
core::result<interface_descriptor>
interface_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    const core::error header_error = check_header(bytes, k_size, ch9::k_descriptor_interface);
    if (header_error != core::error::ok)
    {
        return header_error;
    }
    interface_descriptor value{};
    value.b_interface_number = bytes[2];
    value.b_alternate_setting = bytes[3];
    value.b_num_endpoints = bytes[4];
    value.b_interface_class = bytes[5];
    value.b_interface_sub_class = bytes[6];
    value.b_interface_protocol = bytes[7];
    value.i_interface = bytes[8];
    return value;
}
core::error endpoint_descriptor::encode(const std::span<uint8_t> bytes) const noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    bytes[0] = k_size;
    bytes[1] = ch9::k_descriptor_endpoint;
    bytes[2] = b_endpoint_address;
    bytes[3] = bm_attributes;
    const core::error w_max_packet_size_error = core::store_le16(bytes, 4U, w_max_packet_size);
    if (w_max_packet_size_error != core::error::ok)
    {
        return w_max_packet_size_error;
    }
    bytes[6] = b_interval;
    return core::error::ok;
}
core::result<endpoint_descriptor>
endpoint_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    const core::error header_error = check_header(bytes, k_size, ch9::k_descriptor_endpoint);
    if (header_error != core::error::ok)
    {
        return header_error;
    }
    endpoint_descriptor value{};
    value.b_endpoint_address = bytes[2];
    value.bm_attributes = bytes[3];
    const core::result<uint16_t> w_max_packet_size = core::load_le16(bytes, 4U);
    if (!w_max_packet_size)
    {
        return w_max_packet_size.err();
    }
    value.w_max_packet_size = w_max_packet_size.value();
    value.b_interval = bytes[6];
    return value;
}
core::error interface_association_descriptor::encode(const std::span<uint8_t> bytes) const noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    bytes[0] = k_size;
    bytes[1] = ch9::k_descriptor_interface_association;
    bytes[2] = b_first_interface;
    bytes[3] = b_interface_count;
    bytes[4] = b_function_class;
    bytes[5] = b_function_sub_class;
    bytes[6] = b_function_protocol;
    bytes[7] = i_function;
    return core::error::ok;
}
core::result<interface_association_descriptor>
interface_association_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    const core::error header_error =
        check_header(bytes, k_size, ch9::k_descriptor_interface_association);
    if (header_error != core::error::ok)
    {
        return header_error;
    }
    interface_association_descriptor value{};
    value.b_first_interface = bytes[2];
    value.b_interface_count = bytes[3];
    value.b_function_class = bytes[4];
    value.b_function_sub_class = bytes[5];
    value.b_function_protocol = bytes[6];
    value.i_function = bytes[7];
    return value;
}
core::error bos_descriptor::encode(const std::span<uint8_t> bytes) const noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    bytes[0] = k_size;
    bytes[1] = ch9::k_descriptor_bos;
    const core::error w_total_length_error = core::store_le16(bytes, 2U, w_total_length);
    if (w_total_length_error != core::error::ok)
    {
        return w_total_length_error;
    }
    bytes[4] = b_num_device_caps;
    return core::error::ok;
}
core::result<bos_descriptor> bos_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    const core::error header_error = check_header(bytes, k_size, ch9::k_descriptor_bos);
    if (header_error != core::error::ok)
    {
        return header_error;
    }
    bos_descriptor value{};
    const core::result<uint16_t> w_total_length = core::load_le16(bytes, 2U);
    if (!w_total_length)
    {
        return w_total_length.err();
    }
    value.w_total_length = w_total_length.value();
    value.b_num_device_caps = bytes[4];
    return value;
}
core::error usb20_extension_descriptor::encode(const std::span<uint8_t> bytes) const noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    if (b_dev_capability_type != ch9::k_capability_usb20_extension)
    {
        return core::error::malformed;
    }
    bytes[0] = k_size;
    bytes[1] = ch9::k_descriptor_device_capability;
    bytes[2] = b_dev_capability_type;
    const core::error bm_attributes_error = core::store_le32(bytes, 3U, bm_attributes);
    if (bm_attributes_error != core::error::ok)
    {
        return bm_attributes_error;
    }
    return core::error::ok;
}
core::result<usb20_extension_descriptor>
usb20_extension_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    const core::error header_error =
        check_header(bytes, k_size, ch9::k_descriptor_device_capability);
    if (header_error != core::error::ok)
    {
        return header_error;
    }
    if (bytes[2] != ch9::k_capability_usb20_extension)
    {
        return core::error::malformed;
    }
    usb20_extension_descriptor value{};
    value.b_dev_capability_type = bytes[2];
    const core::result<uint32_t> bm_attributes = core::load_le32(bytes, 3U);
    if (!bm_attributes)
    {
        return bm_attributes.err();
    }
    value.bm_attributes = bm_attributes.value();
    return value;
}
// ── strings ──────────────────────────────────────────────────
// USB-CH9-004: USB-2.0 §9.6.7, Tables 9-15/16, PDF pp.301-302;
// USB-2.0 Unicode ECN p.2 requires UTF-16LE (not host-endian bytes).
core::error string_zero_descriptor::encode(const std::span<uint8_t> bytes) const noexcept
{
    if (count > k_capacity || bytes.size() < 2U + count * 2U)
    {
        return core::error::invalid_length;
    }
    bytes[0] = static_cast<uint8_t>(2U + count * 2U);
    bytes[1] = ch9::k_descriptor_string;
    for (size_t i = 0; i < count; ++i)
    {
        const core::error err = core::store_le16(bytes, 2U + i * 2U, langids[i]);
        if (err != core::error::ok)
        {
            return err;
        }
    }
    return core::error::ok;
}
core::result<string_zero_descriptor>
string_zero_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < 2U)
    {
        return core::error::invalid_length;
    }
    if (bytes[0] < 2U || (bytes[0] & 1U) != 0U || bytes[1] != ch9::k_descriptor_string)
    {
        return core::error::malformed;
    }
    if (bytes.size() < bytes[0])
    {
        return core::error::invalid_length;
    }
    string_zero_descriptor value{};
    value.count = (static_cast<size_t>(bytes[0]) - 2U) / 2U;
    for (size_t i = 0; i < value.count; ++i)
    {
        const core::result<uint16_t> unit = core::load_le16(bytes, 2U + i * 2U);
        if (!unit)
        {
            return unit.err();
        }
        value.langids[i] = unit.value();
    }
    return value;
}
core::error string_descriptor::encode(const std::span<uint8_t> bytes) const noexcept
{
    if (count > k_capacity)
    {
        return core::error::invalid_length;
    }
    return encode_utf16(std::span<const uint16_t>(code_units).first(count), bytes);
}
core::result<string_descriptor>
string_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    const core::result<string_zero_descriptor> decoded = string_zero_descriptor::decode(bytes);
    if (!decoded)
    {
        return decoded.err();
    }
    string_descriptor value{};
    value.count = decoded.value().count;
    value.code_units = decoded.value().langids;
    // Validate using the same bounded UTF-16 path as encoding; no input buffer is retained.
    std::array<uint8_t, 254> scratch{};
    const core::error err = value.encode(scratch);
    if (err != core::error::ok)
    {
        return err;
    }
    return value;
}
core::error string_descriptor::encode_ascii(const std::string_view text,
                                            const std::span<uint8_t> bytes) noexcept
{
    if (text.size() > k_capacity || bytes.size() < 2U + text.size() * 2U)
    {
        return core::error::invalid_length;
    }
    string_descriptor value{};
    value.count = text.size();
    for (size_t i = 0; i < text.size(); ++i)
    {
        const unsigned char character = static_cast<unsigned char>(text[i]);
        if (character > 0x7fU)
        {
            return core::error::invalid_argument;
        }
        value.code_units[i] = character;
    }
    return value.encode(bytes);
}
core::error string_descriptor::encode_utf16(const std::span<const uint16_t> units,
                                            const std::span<uint8_t> bytes) noexcept
{
    if (units.size() > k_capacity || bytes.size() < 2U + units.size() * 2U)
    {
        return core::error::invalid_length;
    }
    for (size_t i = 0; i < units.size(); ++i)
    {
        if (units[i] >= 0xd800U && units[i] <= 0xdbffU)
        {
            if (i + 1U >= units.size() || units[i + 1U] < 0xdc00U || units[i + 1U] > 0xdfffU)
            {
                return core::error::malformed;
            }
            ++i;
        }
        else if (units[i] >= 0xdc00U && units[i] <= 0xdfffU)
        {
            return core::error::malformed;
        }
    }
    bytes[0] = static_cast<uint8_t>(2U + units.size() * 2U);
    bytes[1] = ch9::k_descriptor_string;
    for (size_t i = 0; i < units.size(); ++i)
    {
        const core::error err = core::store_le16(bytes, 2U + i * 2U, units[i]);
        if (err != core::error::ok)
        {
            return err;
        }
    }
    return core::error::ok;
}
// ── configuration traversal ──────────────────────────────────
// USB-CH9-004: USB-2.0 §9.6.3, Table 9-10, PDF pp.293-294.
configuration_walker::configuration_walker(const std::span<const uint8_t> bytes) noexcept
    : m_bytes(bytes)
{
}
core::result<configuration_walker>
configuration_walker::create(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < configuration_descriptor::k_size)
    {
        return core::error::invalid_length;
    }
    if (bytes[0] != configuration_descriptor::k_size ||
        (bytes[1] != ch9::k_descriptor_configuration &&
         bytes[1] != ch9::k_descriptor_other_speed_configuration))
    {
        return core::error::malformed;
    }
    const core::result<uint16_t> total = core::load_le16(bytes, 2U);
    if (!total)
    {
        return total.err();
    }
    if (total.value() != bytes.size())
    {
        return core::error::invalid_length;
    }
    for (size_t offset = 0; offset < bytes.size();)
    {
        if (bytes.size() - offset < 2U)
        {
            return core::error::invalid_length;
        }
        const size_t length = bytes[offset];
        if (length < 2U)
        {
            return core::error::malformed;
        }
        if (length > bytes.size() - offset)
        {
            return core::error::invalid_length;
        }
        offset += length;
    }
    return configuration_walker(bytes);
}
core::result<std::span<const uint8_t>> configuration_walker::next() noexcept
{
    if (m_offset == m_bytes.size())
    {
        return core::error::not_found;
    }
    const size_t length = m_bytes[m_offset];
    const std::span<const uint8_t> descriptor = m_bytes.subspan(m_offset, length);
    m_offset += length;
    return descriptor;
}
// ── endpoint validation ──────────────────────────────────────
// USB-XFER-001/004/005/006: USB-2.0 §§5.5.3/5.6.3/5.7.3/5.8.3,
// PDF pp.67/72/76/81. Table 9-13/14, pp.297-301; §§5.6.4/5.7.4 pp.75/80.
core::error validate_endpoint(const endpoint_descriptor& endpoint, const speed bus_speed) noexcept
{
    if (bus_speed != speed::low && bus_speed != speed::full && bus_speed != speed::high)
    {
        return core::error::invalid_argument;
    }
    const uint16_t packet = endpoint.w_max_packet_size & 0x07ffU;
    const uint16_t extra = (endpoint.w_max_packet_size >> 11U) & 3U;
    const transfer_type type = static_cast<transfer_type>(endpoint.bm_attributes & 3U);
    const bool periodic = type == transfer_type::isochronous || type == transfer_type::interrupt;
    if ((endpoint.w_max_packet_size & 0xe000U) != 0U ||
        !endpoint_address(endpoint.b_endpoint_address).is_valid() || extra == 3U ||
        (extra != 0U && (bus_speed != speed::high || !periodic)))
    {
        return core::error::malformed;
    }
    if (extra != 0U && (endpoint.b_interval != 1U || packet < (extra == 1U ? 513U : 683U)))
    {
        return core::error::malformed;
    }
    if (periodic && (endpoint.b_interval == 0U ||
                     ((bus_speed == speed::high || type == transfer_type::isochronous) &&
                      endpoint.b_interval > 16U)))
    {
        return core::error::malformed;
    }
    bool valid = false;
    switch (type)
    {
        case transfer_type::control:
            valid = bus_speed == speed::low ? packet == 8U
                    : bus_speed == speed::high
                        ? packet == 64U
                        : packet == 8U || packet == 16U || packet == 32U || packet == 64U;
            break;
        case transfer_type::bulk:
            valid = bus_speed == speed::high
                        ? packet == 512U
                        : bus_speed == speed::full &&
                              (packet == 8U || packet == 16U || packet == 32U || packet == 64U);
            break;
        case transfer_type::isochronous:
            valid = bus_speed != speed::low && packet <= (bus_speed == speed::full ? 1023U : 1024U);
            break;
        case transfer_type::interrupt:
            valid = packet <= (bus_speed == speed::low    ? 8U
                               : bus_speed == speed::full ? 64U
                                                          : 1024U);
            break;
    }
    return valid ? core::error::ok : core::error::malformed;
}
} // namespace iris::usb
