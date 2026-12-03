// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file vhci_interop.hpp
/// @brief Host-side UsbLab helpers documenting the Linux vhci_hcd interop path.
#pragma once

#include "iris/usbip/usbip_codec.hpp"
#include "iris/usbip/usbip_server.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace iris::usblab
{

/// @brief Documented steps to attach an Iris-exported device via Linux vhci_hcd.
/// @note Host-only tooling. Requires `vhci_hcd` and `usbip_core` kernel modules plus the
///       userspace `usbip` package. Iris networking is stubbed; this harness validates the
///       management/URB codecs that sit under a future TCP listener on @ref usbip::k_tcp_port.
struct vhci_attach_plan
{
    std::string remote_host{"127.0.0.1"}; ///< usbipd host address.
    std::string busid{};                  ///< Exported busid (from OP_REP_DEVLIST).
    uint16_t tcp_port{usbip::k_tcp_port}; ///< USB/IP TCP port (3240).
};

/// @brief Build the shell command line Linux `usbip attach` would use.
/// @param plan Attach parameters.
/// @return Command string suitable for documentation / dry-run harnesses.
[[nodiscard]] std::string make_usbip_attach_command(const vhci_attach_plan& plan);

/// @brief Build the shell command line for `usbip list -r <host>`.
[[nodiscard]] std::string make_usbip_list_command(std::string_view remote_host,
                                                  uint16_t tcp_port = usbip::k_tcp_port);

/// @brief Smoke-test: export a virtual device into an in-memory server and exercise DEVLIST/IMPORT.
/// @param busid Busid string to publish (for example "1-1").
/// @return true when DEVLIST lists the device and IMPORT succeeds.
[[nodiscard]] bool smoke_export_and_import(std::string_view busid);

/// @brief Kernel modules expected for vhci_hcd interop.
inline constexpr std::string_view k_required_modules[] = {"vhci_hcd", "usbip_core", "usbip_host"};

} // namespace iris::usblab
