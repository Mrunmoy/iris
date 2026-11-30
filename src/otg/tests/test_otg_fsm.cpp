// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_otg_fsm.cpp
/// @brief OTG A/B FSM transitions (USB-OTG-001).
/// @note Spec: OTG/EH 2.0 v1.1a §5.1–§5.2, §6.2.2.1, §7 Figures 7-1 / 7-4.

#include "iris/core/error.hpp"
#include "iris/otg/otg_fsm.hpp"

#include <gtest/gtest.h>

using iris::core::error;
using iris::otg::a_state;
using iris::otg::b_state;
using iris::otg::otg_fsm;
using iris::otg::otg_inputs;

TEST(otg_fsm, a_device_powers_and_hosts)
{
    otg_fsm fsm{true};
    otg_inputs in{};
    in.id_pin_is_a = true;
    in.a_bus_req = true;
    fsm.step(in, 0U);
    EXPECT_EQ(fsm.a_current(), a_state::a_wait_vrise);
    EXPECT_TRUE(fsm.outputs().drv_vbus);

    in.a_vbus_vld = true;
    fsm.step(in, 1U);
    EXPECT_EQ(fsm.a_current(), a_state::a_wait_bcon);

    in.a_conn = true;
    fsm.step(in, 2U);
    EXPECT_EQ(fsm.a_current(), a_state::a_host);
    EXPECT_TRUE(fsm.outputs().loc_sof);
}

TEST(otg_fsm, a_hnp_to_peripheral)
{
    otg_fsm fsm{true};
    otg_inputs in{};
    in.id_pin_is_a = true;
    in.a_bus_req = true;
    in.a_vbus_vld = true;
    in.a_conn = true;
    fsm.step(in, 0U); // idle -> wait_vrise
    fsm.step(in, 1U); // -> wait_bcon
    fsm.step(in, 2U); // -> host
    in.a_suspend_req = true;
    fsm.step(in, 3U);
    EXPECT_EQ(fsm.a_current(), a_state::a_suspend);
    in.a_conn = false; // B dropped pull-up
    fsm.step(in, 4U);
    EXPECT_EQ(fsm.a_current(), a_state::a_peripheral);
    EXPECT_TRUE(fsm.outputs().loc_conn);
}

TEST(otg_fsm, b_srp_then_peripheral)
{
    otg_fsm fsm{false};
    otg_inputs in{};
    in.id_pin_is_a = false;
    in.b_sess_end = true;
    in.b_bus_req = true;
    fsm.step(in, 0U);
    EXPECT_EQ(fsm.b_current(), b_state::b_srp_init);
    EXPECT_TRUE(fsm.outputs().loc_conn);
    in.b_sess_vld = true;
    in.b_sess_end = false;
    fsm.step(in, 1U);
    EXPECT_EQ(fsm.b_current(), b_state::b_peripheral);
}

TEST(otg_fsm, b_hnp_enable_and_role_swap)
{
    otg_fsm fsm{false};
    otg_inputs in{};
    in.id_pin_is_a = false;
    in.b_sess_vld = true;
    fsm.step(in, 0U);
    ASSERT_EQ(fsm.b_current(), b_state::b_peripheral);
    ASSERT_EQ(fsm.set_b_hnp_enable(true), error::ok);
    EXPECT_TRUE(fsm.b_hnp_enable());
    in.b_bus_req = true;
    in.a_bus_suspend = true;
    fsm.step(in, 1U);
    EXPECT_EQ(fsm.b_current(), b_state::b_wait_acon);
    EXPECT_FALSE(fsm.outputs().loc_conn);
    in.b_conn = true;
    fsm.step(in, 2U);
    EXPECT_EQ(fsm.b_current(), b_state::b_host);
    EXPECT_TRUE(fsm.outputs().loc_sof);
}
