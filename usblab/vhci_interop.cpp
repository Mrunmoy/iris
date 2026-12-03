// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/usblab/vhci_interop.hpp"

#include "iris/core/error.hpp"
#include "iris/usbip/usbip_codec.hpp"
#include "iris/usbip/usbip_server.hpp"

#include <array>
#include <sstream>

namespace iris::usblab
{
namespace
{
// ── shell arguments ──────────────────────────────────────────
[[nodiscard]] std::string shell_quote(std::string_view value)
{
    std::string result = "'";
    for (char c : value)
    {
        if (c == '\'')
        {
            result += "'\\''";
        }
        else
        {
            result += c;
        }
    }
    result += "'";
    return result;
}
void set_cstr(std::span<char> dest, const std::string_view text) noexcept
{
    for (char& c : dest)
    {
        c = '\0';
    }
    const size_t n = text.size() < dest.size() ? text.size() : dest.size() - 1U;
    for (size_t i = 0U; i < n; ++i)
    {
        dest[i] = text[i];
    }
}
} // namespace

std::string make_usbip_attach_command(const vhci_attach_plan& plan)
{
    std::ostringstream out;
    out << "usbip --tcp-port " << plan.tcp_port << " attach -r " << shell_quote(plan.remote_host)
        << " -b " << shell_quote(plan.busid);
    return out.str();
}

std::string make_usbip_list_command(const std::string_view remote_host, const uint16_t tcp_port)
{
    std::ostringstream out;
    out << "usbip --tcp-port " << tcp_port << " list -r " << shell_quote(remote_host);
    return out.str();
}

bool smoke_export_and_import(const std::string_view busid)
{
    if (busid.empty() || busid.size() >= usbip::k_busid_size)
    {
        return false;
    }

    usbip::exported_device slot{};
    set_cstr(slot.device.path, "/sys/devices/virtual/usb/usbip/iris-0");
    set_cstr(slot.device.busid, busid);
    slot.device.busnum = 1U;
    slot.device.devnum = 1U;
    slot.device.speed = 2U; // full
    slot.device.id_vendor = 0x1209U;
    slot.device.id_product = 0x0008U;
    slot.device.bcd_device = 0x0100U;
    slot.device.b_configuration_value = 1U;
    slot.device.b_num_configurations = 1U;
    slot.device.b_num_interfaces = 1U;
    slot.interfaces[0] = usbip::usb_interface{0xFFU, 0U, 0U, 0U};

    usbip::server srv{};
    if (srv.export_device(slot) != iris::core::error::ok)
    {
        return false;
    }

    std::array<uint8_t, 1024U> reply{};
    const iris::core::result<size_t> list_len = srv.handle_devlist(reply);
    if (!list_len.has_value() || list_len.value() < usbip::k_op_common_size + 4U)
    {
        return false;
    }

    std::array<uint8_t, 40U> import_req{};
    std::array<char, usbip::k_busid_size> busid_buf{};
    set_cstr(busid_buf, busid);
    if (usbip::client::encode_import_request(import_req, busid_buf) != iris::core::error::ok)
    {
        return false;
    }

    std::array<uint8_t, 400U> import_reply{};
    const iris::core::result<size_t> import_len = srv.handle_import(import_req, import_reply);
    return import_len.has_value() && srv.import_active();
}

} // namespace iris::usblab
