// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/usbip/usbip_codec.hpp"

#include "iris/core/byte_order.hpp"

#include <algorithm>

namespace iris::usbip
{
namespace
{
void fill_zero(const std::span<uint8_t> bytes) noexcept
{
    for (uint8_t& b : bytes)
    {
        b = 0U;
    }
}

void copy_cstr_field(const std::span<uint8_t> dest, const std::span<const char> src) noexcept
{
    fill_zero(dest);
    const size_t n = src.size() < dest.size() ? src.size() : dest.size();
    for (size_t i = 0U; i < n; ++i)
    {
        dest[i] = static_cast<uint8_t>(src[i]);
        if (src[i] == '\0')
        {
            break;
        }
    }
    if (n == dest.size() && dest.size() > 0U)
    {
        dest[dest.size() - 1U] = 0U;
    }
}

void read_cstr_field(const std::span<const uint8_t> src, const std::span<char> dest) noexcept
{
    const size_t n = src.size() < dest.size() ? src.size() : dest.size();
    for (size_t i = 0U; i < n; ++i)
    {
        dest[i] = static_cast<char>(src[i]);
    }
    if (!dest.empty())
    {
        dest[dest.size() - 1U] = '\0';
    }
}

[[nodiscard]] core::error store_be16_checked(const std::span<uint8_t> bytes, const size_t offset,
                                             const uint16_t value) noexcept
{
    return core::store_be16(bytes, offset, value);
}

[[nodiscard]] core::error store_be32_checked(const std::span<uint8_t> bytes, const size_t offset,
                                             const uint32_t value) noexcept
{
    return core::store_be32(bytes, offset, value);
}
} // namespace

// ── encode / decode ──────────────────────────────────────────
core::error encode_op_common(const std::span<uint8_t> bytes, const op_common& value) noexcept
{
    if (bytes.size() < k_op_common_size)
    {
        return core::error::invalid_length;
    }
    core::error err = store_be16_checked(bytes, 0U, value.version);
    if (err != core::error::ok)
    {
        return err;
    }
    err = store_be16_checked(bytes, 2U, value.code);
    if (err != core::error::ok)
    {
        return err;
    }
    return store_be32_checked(bytes, 4U, value.status);
}

core::result<op_common> decode_op_common(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_op_common_size)
    {
        return core::error::invalid_length;
    }
    const iris::core::result<uint16_t> version = core::load_be16(bytes, 0U);
    if (!version)
    {
        return version.err();
    }
    const iris::core::result<uint16_t> code = core::load_be16(bytes, 2U);
    if (!code)
    {
        return code.err();
    }
    const iris::core::result<uint32_t> status = core::load_be32(bytes, 4U);
    if (!status)
    {
        return status.err();
    }
    op_common value{};
    value.version = version.value();
    value.code = code.value();
    value.status = status.value();
    return value;
}

core::error encode_op_req_devlist(const std::span<uint8_t> bytes) noexcept
{
    op_common common{};
    common.version = k_version;
    common.code = k_op_req_devlist;
    common.status = 0U;
    return encode_op_common(bytes, common);
}

core::error encode_op_req_import(const std::span<uint8_t> bytes,
                                 const std::span<const char> busid) noexcept
{
    if (bytes.size() < k_op_common_size + k_busid_size)
    {
        return core::error::invalid_length;
    }
    const auto terminator = std::find(busid.begin(), busid.end(), '\0');
    if (terminator == busid.end() || terminator == busid.begin() ||
        static_cast<size_t>(terminator - busid.begin()) >= k_busid_size)
    {
        return core::error::invalid_argument;
    }
    op_common common{};
    common.version = k_version;
    common.code = k_op_req_import;
    common.status = 0U;
    const core::error common_error = encode_op_common(bytes.first(k_op_common_size), common);
    if (common_error != core::error::ok)
    {
        return common_error;
    }
    copy_cstr_field(bytes.subspan(k_op_common_size, k_busid_size), busid);
    return core::error::ok;
}

core::result<std::array<char, k_busid_size>>
decode_op_req_import_busid(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_op_common_size + k_busid_size)
    {
        return core::error::invalid_length;
    }
    const iris::core::result<op_common> common = decode_op_common(bytes.first(k_op_common_size));
    if (!common)
    {
        return common.err();
    }
    if (common.value().code != k_op_req_import || common.value().version != k_version ||
        common.value().status != 0U)
    {
        return core::error::malformed;
    }
    const std::span<const uint8_t> field = bytes.subspan(k_op_common_size, k_busid_size);
    if (field[0] == 0U || std::find(field.begin(), field.end(), 0U) == field.end())
    {
        return core::error::malformed;
    }
    std::array<char, k_busid_size> busid{};
    read_cstr_field(bytes.subspan(k_op_common_size, k_busid_size), busid);
    return busid;
}

core::error encode_usb_device(const std::span<uint8_t> bytes, const usb_device& value) noexcept
{
    if (bytes.size() < k_usb_device_fixed_size)
    {
        return core::error::invalid_length;
    }
    fill_zero(bytes.first(k_usb_device_fixed_size));
    // Relative offsets within the 0x138-byte usb_device block (LINUX-USBIP RST).
    if (value.busid[0] == '\0' ||
        std::find(value.busid.begin(), value.busid.end(), '\0') == value.busid.end())
    {
        return core::error::invalid_argument;
    }
    copy_cstr_field(bytes.subspan(0U, k_path_size), value.path);
    copy_cstr_field(bytes.subspan(k_path_size, k_busid_size), value.busid);

    core::error err = store_be32_checked(bytes, 0x120U, value.busnum);
    if (err != core::error::ok)
    {
        return err;
    }
    err = store_be32_checked(bytes, 0x124U, value.devnum);
    if (err != core::error::ok)
    {
        return err;
    }
    err = store_be32_checked(bytes, 0x128U, value.speed);
    if (err != core::error::ok)
    {
        return err;
    }
    err = store_be16_checked(bytes, 0x12CU, value.id_vendor);
    if (err != core::error::ok)
    {
        return err;
    }
    err = store_be16_checked(bytes, 0x12EU, value.id_product);
    if (err != core::error::ok)
    {
        return err;
    }
    err = store_be16_checked(bytes, 0x130U, value.bcd_device);
    if (err != core::error::ok)
    {
        return err;
    }
    bytes[0x132U] = value.b_device_class;
    bytes[0x133U] = value.b_device_sub_class;
    bytes[0x134U] = value.b_device_protocol;
    bytes[0x135U] = value.b_configuration_value;
    bytes[0x136U] = value.b_num_configurations;
    bytes[0x137U] = value.b_num_interfaces;
    return core::error::ok;
}

core::result<usb_device> decode_usb_device(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_usb_device_fixed_size)
    {
        return core::error::invalid_length;
    }
    usb_device value{};
    const std::span<const uint8_t> busid_field = bytes.subspan(k_path_size, k_busid_size);
    if (busid_field[0] == 0U ||
        std::find(busid_field.begin(), busid_field.end(), 0U) == busid_field.end())
    {
        return core::error::malformed;
    }
    read_cstr_field(bytes.subspan(0U, k_path_size), value.path);
    read_cstr_field(bytes.subspan(k_path_size, k_busid_size), value.busid);

    const iris::core::result<uint32_t> busnum = core::load_be32(bytes, 0x120U);
    if (!busnum)
    {
        return busnum.err();
    }
    const iris::core::result<uint32_t> devnum = core::load_be32(bytes, 0x124U);
    if (!devnum)
    {
        return devnum.err();
    }
    const iris::core::result<uint32_t> speed = core::load_be32(bytes, 0x128U);
    if (!speed)
    {
        return speed.err();
    }
    const iris::core::result<uint16_t> id_vendor = core::load_be16(bytes, 0x12CU);
    if (!id_vendor)
    {
        return id_vendor.err();
    }
    const iris::core::result<uint16_t> id_product = core::load_be16(bytes, 0x12EU);
    if (!id_product)
    {
        return id_product.err();
    }
    const iris::core::result<uint16_t> bcd_device = core::load_be16(bytes, 0x130U);
    if (!bcd_device)
    {
        return bcd_device.err();
    }

    value.busnum = busnum.value();
    value.devnum = devnum.value();
    value.speed = speed.value();
    value.id_vendor = id_vendor.value();
    value.id_product = id_product.value();
    value.bcd_device = bcd_device.value();
    value.b_device_class = bytes[0x132U];
    value.b_device_sub_class = bytes[0x133U];
    value.b_device_protocol = bytes[0x134U];
    value.b_configuration_value = bytes[0x135U];
    value.b_num_configurations = bytes[0x136U];
    value.b_num_interfaces = bytes[0x137U];
    return value;
}

core::error encode_usb_interface(const std::span<uint8_t> bytes,
                                 const usb_interface& value) noexcept
{
    if (bytes.size() < k_usb_interface_size)
    {
        return core::error::invalid_length;
    }
    bytes[0] = value.b_interface_class;
    bytes[1] = value.b_interface_sub_class;
    bytes[2] = value.b_interface_protocol;
    bytes[3] = 0U;
    return core::error::ok;
}

core::result<usb_interface> decode_usb_interface(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_usb_interface_size)
    {
        return core::error::invalid_length;
    }
    usb_interface value{};
    value.b_interface_class = bytes[0];
    value.b_interface_sub_class = bytes[1];
    value.b_interface_protocol = bytes[2];
    value.padding = bytes[3];
    return value;
}

core::error encode_op_rep_devlist(const std::span<uint8_t> bytes, const uint32_t status,
                                  const std::span<const usb_device> devices,
                                  const std::span<const usb_interface> interfaces) noexcept
{
    size_t needed = k_op_common_size + 4U;
    size_t iface_offset = 0U;
    for (const usb_device& device : devices)
    {
        needed += k_usb_device_fixed_size;
        needed += static_cast<size_t>(device.b_num_interfaces) * k_usb_interface_size;
        iface_offset += device.b_num_interfaces;
    }
    if (iface_offset != interfaces.size())
    {
        return core::error::invalid_argument;
    }
    if (bytes.size() < needed)
    {
        return core::error::invalid_length;
    }

    op_common common{};
    common.version = k_version;
    common.code = k_op_rep_devlist;
    common.status = status;
    core::error err = encode_op_common(bytes.first(k_op_common_size), common);
    if (err != core::error::ok)
    {
        return err;
    }
    err = store_be32_checked(bytes, 8U, static_cast<uint32_t>(devices.size()));
    if (err != core::error::ok)
    {
        return err;
    }

    size_t offset = 12U;
    size_t iface_index = 0U;
    for (const usb_device& device : devices)
    {
        err = encode_usb_device(bytes.subspan(offset, k_usb_device_fixed_size), device);
        if (err != core::error::ok)
        {
            return err;
        }
        offset += k_usb_device_fixed_size;
        for (uint8_t i = 0U; i < device.b_num_interfaces; ++i)
        {
            err = encode_usb_interface(bytes.subspan(offset, k_usb_interface_size),
                                       interfaces[iface_index]);
            if (err != core::error::ok)
            {
                return err;
            }
            offset += k_usb_interface_size;
            ++iface_index;
        }
    }
    return core::error::ok;
}

core::error encode_op_rep_import(const std::span<uint8_t> bytes, const uint32_t status,
                                 const usb_device* const device) noexcept
{
    const size_t needed =
        status == 0U ? (k_op_common_size + k_usb_device_fixed_size) : k_op_common_size;
    if (bytes.size() < needed)
    {
        return core::error::invalid_length;
    }
    if (status == 0U && device == nullptr)
    {
        return core::error::invalid_argument;
    }

    op_common common{};
    common.version = k_version;
    common.code = k_op_rep_import;
    common.status = status;
    const core::error common_error = encode_op_common(bytes.first(k_op_common_size), common);
    if (common_error != core::error::ok)
    {
        return common_error;
    }
    if (status != 0U)
    {
        return core::error::ok;
    }
    return encode_usb_device(bytes.subspan(k_op_common_size, k_usb_device_fixed_size), *device);
}

core::error encode_submit_header(const std::span<uint8_t> bytes,
                                 const submit_header& value) noexcept
{
    if (bytes.size() < k_header_size)
    {
        return core::error::invalid_length;
    }
    fill_zero(bytes.first(k_header_size));
    if (value.basic.command != k_cmd_submit && value.basic.command != k_ret_submit)
    {
        return core::error::malformed;
    }
    core::error err = store_be32_checked(bytes, 0U, value.basic.command);
    if (err != core::error::ok)
    {
        return err;
    }
    err = store_be32_checked(bytes, 4U, value.basic.seqnum);
    if (err != core::error::ok)
    {
        return err;
    }
    err = store_be32_checked(bytes, 8U, value.basic.devid);
    if (err != core::error::ok)
    {
        return err;
    }
    err = store_be32_checked(bytes, 0x0CU, value.basic.direction);
    if (err != core::error::ok)
    {
        return err;
    }
    err = store_be32_checked(bytes, 0x10U, value.basic.ep);
    if (err != core::error::ok)
    {
        return err;
    }
    err = store_be32_checked(bytes, 0x14U, value.transfer_flags);
    if (err != core::error::ok)
    {
        return err;
    }
    err = store_be32_checked(bytes, 0x18U, value.transfer_buffer_length);
    if (err != core::error::ok)
    {
        return err;
    }
    err = store_be32_checked(bytes, 0x1CU, value.start_frame);
    if (err != core::error::ok)
    {
        return err;
    }
    err = store_be32_checked(bytes, 0x20U, value.number_of_packets);
    if (err != core::error::ok)
    {
        return err;
    }
    err = store_be32_checked(bytes, 0x24U, value.interval);
    if (err != core::error::ok)
    {
        return err;
    }
    for (size_t i = 0U; i < value.setup.size(); ++i)
    {
        bytes[0x28U + i] = value.basic.command == k_ret_submit ? 0U : value.setup[i];
    }
    return core::error::ok;
}

core::result<submit_header> decode_submit_header(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_header_size)
    {
        return core::error::invalid_length;
    }
    submit_header value{};
    const iris::core::result<uint32_t> command = core::load_be32(bytes, 0U);
    if (!command)
    {
        return command.err();
    }
    const iris::core::result<uint32_t> seqnum = core::load_be32(bytes, 4U);
    if (!seqnum)
    {
        return seqnum.err();
    }
    const iris::core::result<uint32_t> devid = core::load_be32(bytes, 8U);
    if (!devid)
    {
        return devid.err();
    }
    const iris::core::result<uint32_t> direction = core::load_be32(bytes, 0x0CU);
    if (!direction)
    {
        return direction.err();
    }
    const iris::core::result<uint32_t> ep = core::load_be32(bytes, 0x10U);
    if (!ep)
    {
        return ep.err();
    }
    const iris::core::result<uint32_t> transfer_flags = core::load_be32(bytes, 0x14U);
    if (!transfer_flags)
    {
        return transfer_flags.err();
    }
    const iris::core::result<uint32_t> transfer_buffer_length = core::load_be32(bytes, 0x18U);
    if (!transfer_buffer_length)
    {
        return transfer_buffer_length.err();
    }
    const iris::core::result<uint32_t> start_frame = core::load_be32(bytes, 0x1CU);
    if (!start_frame)
    {
        return start_frame.err();
    }
    const iris::core::result<uint32_t> number_of_packets = core::load_be32(bytes, 0x20U);
    if (!number_of_packets)
    {
        return number_of_packets.err();
    }
    const iris::core::result<uint32_t> interval = core::load_be32(bytes, 0x24U);
    if (!interval)
    {
        return interval.err();
    }

    if (command.value() != k_cmd_submit && command.value() != k_ret_submit)
    {
        return core::error::malformed;
    }
    value.basic.command = command.value();
    value.basic.seqnum = seqnum.value();
    value.basic.devid = devid.value();
    value.basic.direction = direction.value();
    value.basic.ep = ep.value();
    value.transfer_flags = transfer_flags.value();
    value.transfer_buffer_length = transfer_buffer_length.value();
    value.start_frame = start_frame.value();
    value.number_of_packets = number_of_packets.value();
    value.interval = interval.value();
    for (size_t i = 0U; i < value.setup.size(); ++i)
    {
        value.setup[i] = bytes[0x28U + i];
    }
    return value;
}

core::error encode_unlink_header(const std::span<uint8_t> bytes,
                                 const unlink_header& value) noexcept
{
    if (bytes.size() < k_header_size)
    {
        return core::error::invalid_length;
    }
    fill_zero(bytes.first(k_header_size));
    if (value.basic.command != k_cmd_unlink && value.basic.command != k_ret_unlink)
    {
        return core::error::malformed;
    }
    core::error err = store_be32_checked(bytes, 0U, value.basic.command);
    if (err != core::error::ok)
    {
        return err;
    }
    err = store_be32_checked(bytes, 4U, value.basic.seqnum);
    if (err != core::error::ok)
    {
        return err;
    }
    err = store_be32_checked(bytes, 8U, value.basic.devid);
    if (err != core::error::ok)
    {
        return err;
    }
    err = store_be32_checked(bytes, 0x0CU, value.basic.direction);
    if (err != core::error::ok)
    {
        return err;
    }
    err = store_be32_checked(bytes, 0x10U, value.basic.ep);
    if (err != core::error::ok)
    {
        return err;
    }
    return store_be32_checked(bytes, 0x14U, value.unlink_seqnum);
}

core::result<unlink_header> decode_unlink_header(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_header_size)
    {
        return core::error::invalid_length;
    }
    unlink_header value{};
    const iris::core::result<uint32_t> command = core::load_be32(bytes, 0U);
    if (!command)
    {
        return command.err();
    }
    const iris::core::result<uint32_t> seqnum = core::load_be32(bytes, 4U);
    if (!seqnum)
    {
        return seqnum.err();
    }
    const iris::core::result<uint32_t> devid = core::load_be32(bytes, 8U);
    if (!devid)
    {
        return devid.err();
    }
    const iris::core::result<uint32_t> direction = core::load_be32(bytes, 0x0CU);
    if (!direction)
    {
        return direction.err();
    }
    const iris::core::result<uint32_t> ep = core::load_be32(bytes, 0x10U);
    if (!ep)
    {
        return ep.err();
    }
    const iris::core::result<uint32_t> unlink_seqnum = core::load_be32(bytes, 0x14U);
    if (!unlink_seqnum)
    {
        return unlink_seqnum.err();
    }
    if (command.value() != k_cmd_unlink && command.value() != k_ret_unlink)
    {
        return core::error::malformed;
    }
    value.basic.command = command.value();
    value.basic.seqnum = seqnum.value();
    value.basic.devid = devid.value();
    value.basic.direction = direction.value();
    value.basic.ep = ep.value();
    value.unlink_seqnum = unlink_seqnum.value();
    return value;
}

core::error encode_iso_packet_descriptor(const std::span<uint8_t> bytes,
                                         const iso_packet_descriptor& value) noexcept
{
    if (bytes.size() < k_iso_packet_descriptor_size)
    {
        return core::error::invalid_length;
    }
    core::error err = store_be32_checked(bytes, 0U, value.offset);
    if (err != core::error::ok)
    {
        return err;
    }
    err = store_be32_checked(bytes, 4U, value.length);
    if (err != core::error::ok)
    {
        return err;
    }
    err = store_be32_checked(bytes, 8U, value.actual_length);
    if (err != core::error::ok)
    {
        return err;
    }
    return store_be32_checked(bytes, 12U, value.status);
}

core::result<iso_packet_descriptor>
decode_iso_packet_descriptor(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_iso_packet_descriptor_size)
    {
        return core::error::invalid_length;
    }
    const iris::core::result<uint32_t> offset = core::load_be32(bytes, 0U);
    if (!offset)
    {
        return offset.err();
    }
    const iris::core::result<uint32_t> length = core::load_be32(bytes, 4U);
    if (!length)
    {
        return length.err();
    }
    const iris::core::result<uint32_t> actual_length = core::load_be32(bytes, 8U);
    if (!actual_length)
    {
        return actual_length.err();
    }
    const iris::core::result<uint32_t> status = core::load_be32(bytes, 12U);
    if (!status)
    {
        return status.err();
    }
    iso_packet_descriptor value{};
    value.offset = offset.value();
    value.length = length.value();
    value.actual_length = actual_length.value();
    value.status = status.value();
    return value;
}

core::error
encode_iso_packet_descriptors(const std::span<uint8_t> bytes,
                              const std::span<const iso_packet_descriptor> values) noexcept
{
    const size_t needed = values.size() * k_iso_packet_descriptor_size;
    if (bytes.size() < needed)
    {
        return core::error::invalid_length;
    }
    for (size_t i = 0U; i < values.size(); ++i)
    {
        const core::error err = encode_iso_packet_descriptor(
            bytes.subspan(i * k_iso_packet_descriptor_size, k_iso_packet_descriptor_size),
            values[i]);
        if (err != core::error::ok)
        {
            return err;
        }
    }
    return core::error::ok;
}

core::error decode_iso_packet_descriptors(const std::span<const uint8_t> bytes,
                                          const std::span<iso_packet_descriptor> out) noexcept
{
    const size_t needed = out.size() * k_iso_packet_descriptor_size;
    if (bytes.size() < needed)
    {
        return core::error::invalid_length;
    }
    for (size_t i = 0U; i < out.size(); ++i)
    {
        const iris::core::result<iso_packet_descriptor> decoded = decode_iso_packet_descriptor(
            bytes.subspan(i * k_iso_packet_descriptor_size, k_iso_packet_descriptor_size));
        if (!decoded)
        {
            return decoded.err();
        }
        out[i] = decoded.value();
    }
    return core::error::ok;
}

} // namespace iris::usbip
