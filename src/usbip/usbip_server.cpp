// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/usbip/usbip_server.hpp"

#include <algorithm>

namespace iris::usbip
{
namespace
{
[[nodiscard]] bool busid_equal(const std::span<const char> a,
                               const std::span<const char> b) noexcept
{
    const size_t n = a.size() < b.size() ? a.size() : b.size();
    for (size_t i = 0U; i < n; ++i)
    {
        if (a[i] != b[i])
        {
            return false;
        }
        if (a[i] == '\0')
        {
            return true;
        }
    }
    return false;
}

void copy_busid(std::array<char, k_busid_size>& dest, const std::span<const char> src) noexcept
{
    for (char& c : dest)
    {
        c = '\0';
    }
    const size_t n = src.size() < dest.size() ? src.size() : dest.size();
    for (size_t i = 0U; i < n; ++i)
    {
        dest[i] = src[i];
        if (src[i] == '\0')
        {
            break;
        }
    }
    dest[dest.size() - 1U] = '\0';
}
} // namespace

// ── export table ─────────────────────────────────────────────
core::error server::export_device(const exported_device& device) noexcept
{
    if (device.device.busid[0] == '\0' ||
        std::find(device.device.busid.begin(), device.device.busid.end(), '\0') ==
            device.device.busid.end())
    {
        return core::error::invalid_argument;
    }
    if (device.device.b_num_interfaces > device.interfaces.size())
    {
        return core::error::invalid_argument;
    }

    for (size_t i = 0U; i < m_count; ++i)
    {
        if (busid_equal(m_devices[i].device.busid, device.device.busid))
        {
            m_devices[i] = device;
            return core::error::ok;
        }
    }
    if (m_count >= k_max_devices)
    {
        return core::error::table_full;
    }
    m_devices[m_count] = device;
    ++m_count;
    return core::error::ok;
}

// ── management ───────────────────────────────────────────────
core::result<size_t> server::handle_devlist(const std::span<uint8_t> reply) const noexcept
{
    std::array<usb_device, k_max_devices> devices{};
    std::array<usb_interface, k_max_devices * 16U> interfaces{};
    size_t iface_count = 0U;
    for (size_t i = 0U; i < m_count; ++i)
    {
        devices[i] = m_devices[i].device;
        for (uint8_t j = 0U; j < m_devices[i].device.b_num_interfaces; ++j)
        {
            interfaces[iface_count] = m_devices[i].interfaces[j];
            ++iface_count;
        }
    }

    const core::error err =
        encode_op_rep_devlist(reply, 0U, std::span<const usb_device>{devices.data(), m_count},
                              std::span<const usb_interface>{interfaces.data(), iface_count});
    if (err != core::error::ok)
    {
        return err;
    }

    size_t size = k_op_common_size + 4U;
    for (size_t i = 0U; i < m_count; ++i)
    {
        size += k_usb_device_fixed_size;
        size += static_cast<size_t>(m_devices[i].device.b_num_interfaces) * k_usb_interface_size;
    }
    return size;
}

core::result<size_t> server::handle_import(const std::span<const uint8_t> request,
                                           const std::span<uint8_t> reply) noexcept
{
    const iris::core::result<std::array<char, k_busid_size>> busid =
        decode_op_req_import_busid(request);
    if (!busid)
    {
        return busid.err();
    }

    const exported_device* const found = find_by_busid(busid.value());
    if (found == nullptr || m_import_active)
    {
        const core::error err = encode_op_rep_import(reply, 1U, nullptr);
        if (err != core::error::ok)
        {
            return err;
        }
        return k_op_common_size;
    }

    const core::error err = encode_op_rep_import(reply, 0U, &found->device);
    if (err != core::error::ok)
    {
        return err;
    }
    copy_busid(m_imported_busid, found->device.busid);
    m_import_active = true;
    return k_op_common_size + k_usb_device_fixed_size;
}

std::span<const char> server::imported_busid() const noexcept
{
    if (!m_import_active)
    {
        return {};
    }
    return m_imported_busid;
}

// ── URB traffic ──────────────────────────────────────────────
core::result<size_t> server::handle_cmd_submit(const submit_header& cmd, const int32_t status,
                                               const uint32_t actual_length,
                                               const std::span<uint8_t> reply) const noexcept
{
    if (cmd.basic.command != k_cmd_submit)
    {
        return core::error::malformed;
    }
    submit_header ret{};
    ret.basic.command = k_ret_submit;
    ret.basic.seqnum = cmd.basic.seqnum;
    ret.basic.devid = 0U;
    ret.basic.direction = 0U;
    ret.basic.ep = 0U;
    ret.transfer_flags = static_cast<uint32_t>(status);
    ret.transfer_buffer_length = actual_length;
    ret.start_frame = cmd.start_frame;
    ret.number_of_packets = cmd.number_of_packets;
    ret.interval = 0U; // error_count
    const core::error err = encode_submit_header(reply, ret);
    if (err != core::error::ok)
    {
        return err;
    }
    return k_header_size;
}

core::result<size_t> server::handle_cmd_unlink(const unlink_header& cmd,
                                               const bool unlinked_pending,
                                               const std::span<uint8_t> reply) const noexcept
{
    if (cmd.basic.command != k_cmd_unlink)
    {
        return core::error::malformed;
    }
    unlink_header ret{};
    ret.basic.command = k_ret_unlink;
    ret.basic.seqnum = cmd.basic.seqnum;
    ret.basic.devid = 0U;
    ret.basic.direction = 0U;
    ret.basic.ep = 0U;
    // LINUX-USBIP RST: successful unlink of a pending URB reports -ECONNRESET.
    ret.unlink_seqnum = unlinked_pending ? static_cast<uint32_t>(-104) : 0U;
    const core::error err = encode_unlink_header(reply, ret);
    if (err != core::error::ok)
    {
        return err;
    }
    return k_header_size;
}

// ── session and execution ────────────────────────────────────
void server::disconnect() noexcept
{
    m_import_active = false;
    m_imported_busid.fill('\0');
    m_pending_used.fill(false);
}
core::error server::register_pending_urb(uint32_t seqnum) noexcept
{
    if (!m_import_active)
    {
        return core::error::invalid_state;
    }
    for (size_t i = 0; i < k_max_pending_urbs; ++i)
    {
        if (m_pending_used[i] && m_pending[i] == seqnum)
        {
            return core::error::already_exists;
        }
    }
    for (size_t i = 0; i < k_max_pending_urbs; ++i)
    {
        if (!m_pending_used[i])
        {
            m_pending[i] = seqnum;
            m_pending_used[i] = true;
            return core::error::ok;
        }
    }
    return core::error::table_full;
}
core::result<size_t> server::complete_urb(const submit_header& cmd, int32_t status,
                                          uint32_t actual_length, std::span<uint8_t> reply) noexcept
{
    if (cmd.basic.command != k_cmd_submit)
    {
        return core::error::malformed;
    }
    for (size_t i = 0; i < k_max_pending_urbs; ++i)
    {
        if (m_pending_used[i] && m_pending[i] == cmd.basic.seqnum)
        {
            const core::result<size_t> result =
                handle_cmd_submit(cmd, status, actual_length, reply);
            if (result)
            {
                m_pending_used[i] = false;
            }
            return result;
        }
    }
    return size_t{0};
}
core::result<size_t> server::complete_urb(uint32_t seqnum, int32_t status, uint32_t actual_length,
                                          std::span<uint8_t> reply) noexcept
{
    submit_header cmd;
    cmd.basic.command = k_cmd_submit;
    cmd.basic.seqnum = seqnum;
    return complete_urb(cmd, status, actual_length, reply);
}
core::result<size_t> server::handle_cmd_unlink(const unlink_header& cmd,
                                               std::span<uint8_t> reply) noexcept
{
    if (!m_import_active)
    {
        return core::error::invalid_state;
    }
    size_t slot = k_max_pending_urbs;
    for (size_t i = 0; i < k_max_pending_urbs; ++i)
    {
        if (m_pending_used[i] && m_pending[i] == cmd.unlink_seqnum)
        {
            slot = i;
            break;
        }
    }
    const core::result<size_t> result = handle_cmd_unlink(cmd, slot != k_max_pending_urbs, reply);
    if (result && slot != k_max_pending_urbs)
    {
        m_pending_used[slot] = false;
    }
    return result;
}
core::result<size_t> server::handle_cmd_submit(const submit_header& cmd, std::span<uint8_t> data,
                                               std::span<uint8_t> reply) noexcept
{
    if (cmd.basic.command != k_cmd_submit || cmd.basic.direction > 1U || cmd.basic.ep > 15U)
    {
        return core::error::malformed;
    }
    if (m_executor == nullptr || !m_import_active)
    {
        return core::error::invalid_state;
    }
    if (cmd.transfer_buffer_length > data.size() || reply.size() < k_header_size ||
        (cmd.basic.direction == 1U && cmd.transfer_buffer_length > reply.size() - k_header_size))
    {
        return core::error::invalid_length;
    }
    const core::error registered = register_pending_urb(cmd.basic.seqnum);
    if (registered != core::error::ok)
    {
        return registered;
    }
    const core::result<size_t> executed =
        m_executor->execute(cmd, data.first(cmd.transfer_buffer_length));
    const bool valid = executed && executed.value() <= cmd.transfer_buffer_length;
    const uint32_t actual = valid ? static_cast<uint32_t>(executed.value()) : 0U;
    const core::result<size_t> header = complete_urb(cmd, valid ? 0 : -32, actual, reply);
    if (!header || header.value() == 0U)
    {
        return header;
    }
    if (cmd.basic.direction == 1U)
    {
        std::copy_n(data.begin(), actual, reply.begin() + k_header_size);
        return k_header_size + actual;
    }
    return k_header_size;
}

// ── file-local ───────────────────────────────────────────────
const exported_device* server::find_by_busid(const std::span<const char> busid) const noexcept
{
    for (size_t i = 0U; i < m_count; ++i)
    {
        if (busid_equal(m_devices[i].device.busid, busid))
        {
            return &m_devices[i];
        }
    }
    return nullptr;
}

} // namespace iris::usbip
