// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_xhci_seams.cpp
/// @brief Layout / constant sanity for xHCI forward-compat seams.
/// @note Spec: USB-HC-XHCI-1.2b Tables 5-9, 5-18, 6-91. Forward-compat only.

#include "iris/drivers/xhci/xhci_seams.hpp"
#include "iris/host/xhci_seams.hpp"

#include <gtest/gtest.h>

// ── implementation ───────────────────────────────────────────

using namespace iris::drivers::xhci;

TEST(xhci_seams, capability_register_offsets)
{
    EXPECT_EQ(k_cap_caplength, 0x00U);
    EXPECT_EQ(k_cap_hciversion, 0x02U);
    EXPECT_EQ(k_cap_hcsparams1, 0x04U);
    EXPECT_EQ(k_cap_dboff, 0x14U);
    EXPECT_EQ(k_cap_rtsoff, 0x18U);
    EXPECT_EQ(k_cap_hccparams2, 0x1CU);
}

TEST(xhci_seams, operational_register_offsets)
{
    EXPECT_EQ(k_op_usbcmd, 0x00U);
    EXPECT_EQ(k_op_usbsts, 0x04U);
    EXPECT_EQ(k_op_crcr, 0x18U);
    EXPECT_EQ(k_op_dcbaap, 0x30U);
    EXPECT_EQ(k_op_config, 0x38U);
    EXPECT_EQ(k_op_portsc_base, 0x400U);
    EXPECT_EQ(portsc_offset(1U), 0x400U);
    EXPECT_EQ(portsc_offset(2U), 0x410U);
}

TEST(xhci_seams, usbcmd_bits)
{
    EXPECT_EQ(k_usbcmd_run_stop, 0x1U);
    EXPECT_EQ(k_usbcmd_hcrst, 0x2U);
    EXPECT_EQ(k_usbcmd_inte, 0x4U);
}

TEST(xhci_seams, trb_type_table_6_91)
{
    EXPECT_EQ(static_cast<uint8_t>(trb_type::normal), 1U);
    EXPECT_EQ(static_cast<uint8_t>(trb_type::setup_stage), 2U);
    EXPECT_EQ(static_cast<uint8_t>(trb_type::enable_slot_command), 9U);
    EXPECT_EQ(static_cast<uint8_t>(trb_type::no_op_command), 23U);
    EXPECT_EQ(static_cast<uint8_t>(trb_type::transfer_event), 32U);
    EXPECT_EQ(static_cast<uint8_t>(trb_type::command_completion_event), 33U);
    EXPECT_EQ(static_cast<uint8_t>(trb_type::port_status_change_event), 34U);
    EXPECT_EQ(static_cast<uint8_t>(trb_type::mfindex_wrap_event), 39U);
    EXPECT_EQ(k_trb_size, 16U);

    const uint32_t control = pack_trb_type(trb_type::setup_stage);
    EXPECT_EQ(unpack_trb_type(control), trb_type::setup_stage);
    EXPECT_EQ((control >> 10U) & 0x3FU, 2U);
}

TEST(xhci_seams, host_reexport)
{
    EXPECT_EQ(iris::host::xhci::k_op_usbcmd, k_op_usbcmd);
    EXPECT_EQ(iris::host::xhci::pack_trb_type(iris::host::xhci::trb_type::normal),
              pack_trb_type(trb_type::normal));
}

TEST(xhci_seams, port_zero_is_invalid_sentinel)
{
    EXPECT_EQ(iris::drivers::xhci::portsc_offset(0U), 0U);
}
