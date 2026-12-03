// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_usblab_vhci.cpp
/// @brief UsbLab vhci_hcd interop harness smoke tests.

#include "iris/usbip/usbip_codec.hpp"
#include "iris/usblab/vhci_interop.hpp"

#include <gtest/gtest.h>

#include <string>

using iris::usbip::k_tcp_port;
using iris::usblab::k_required_modules;
using iris::usblab::make_usbip_attach_command;
using iris::usblab::make_usbip_list_command;
using iris::usblab::smoke_export_and_import;
using iris::usblab::vhci_attach_plan;

TEST(usblab_vhci, documents_default_tcp_port_and_modules)
{
    EXPECT_EQ(k_tcp_port, 3240U);
    EXPECT_STREQ(k_required_modules[0].data(), "vhci_hcd");
    EXPECT_STREQ(k_required_modules[1].data(), "usbip_core");
    EXPECT_STREQ(k_required_modules[2].data(), "usbip_host");
}

TEST(usblab_vhci, attach_and_list_command_lines)
{
    vhci_attach_plan plan{};
    plan.remote_host = "127.0.0.1";
    plan.busid = "1-1";
    plan.tcp_port = k_tcp_port;
    EXPECT_EQ(make_usbip_attach_command(plan),
              "usbip --tcp-port 3240 attach -r '127.0.0.1' -b '1-1'");
    EXPECT_EQ(make_usbip_list_command("127.0.0.1"), "usbip --tcp-port 3240 list -r '127.0.0.1'");

    plan.tcp_port = 3241U;
    EXPECT_EQ(make_usbip_attach_command(plan),
              "usbip --tcp-port 3241 attach -r '127.0.0.1' -b '1-1'");
}

TEST(usblab_vhci, smoke_export_and_import_in_memory)
{
    EXPECT_TRUE(smoke_export_and_import("1-1"));
    EXPECT_FALSE(smoke_export_and_import(""));
}

// ── shell argument regression ─────────────────────────────────
TEST(usblab_vhci, quotes_shell_metacharacters)
{
    EXPECT_EQ(make_usbip_list_command("a';$(id)", 1234),
              "usbip --tcp-port 1234 list -r 'a'\\'';$(id)'");
    EXPECT_FALSE(smoke_export_and_import(std::string(32, 'x')));
}
