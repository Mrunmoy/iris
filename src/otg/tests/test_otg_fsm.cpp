// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_otg_fsm.cpp
/// @brief OTG A/B FSM transitions (USB-OTG-001).
/// @note Spec: OTG/EH 2.0 v1.1a §5.1–§5.2, §6.2.2.1, §7 Figures 7-1 / 7-4.

#include "iris/core/error.hpp"
#include "iris/otg/otg_fsm.hpp"

#include <gtest/gtest.h>

// ── implementation ───────────────────────────────────────────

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
    in.a_set_b_hnp_en = true;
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
    in.b_se0_srp = true;
    fsm.step(in, 1U);
    fsm.step(in, 1500001U);
    EXPECT_EQ(fsm.b_current(), b_state::b_srp_init);
    EXPECT_TRUE(fsm.outputs().loc_conn);
    in.b_sess_vld = true;
    in.b_sess_end = false;
    fsm.step(in, 1500002U);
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

TEST(otg_fsm, exact_a_rise_fall_and_wait_bcon_boundaries)
{
    otg_fsm fsm;
    otg_inputs in{};
    in.a_bus_req = false;
    in.a_srp_det = true;
    fsm.step(in, 0U);
    fsm.step(in, 99999U);
    EXPECT_EQ(fsm.a_current(), a_state::a_wait_vrise);
    fsm.step(in, 100000U);
    EXPECT_EQ(fsm.a_current(), a_state::a_wait_vfall);
    fsm.step(in, 1099999U);
    EXPECT_EQ(fsm.a_current(), a_state::a_wait_vfall);
    fsm.step(in, 1100000U);
    EXPECT_EQ(fsm.a_current(), a_state::a_idle);
    fsm.reset(true);
    in.a_bus_req = true;
    in.a_vbus_vld = true;
    fsm.step(in, 0U);
    fsm.step(in, 1U);
    fsm.step(in, 1100000U);
    EXPECT_EQ(fsm.a_current(), a_state::a_wait_bcon);
    fsm.step(in, 1100001U);
    EXPECT_EQ(fsm.a_current(), a_state::a_wait_vfall);
}

TEST(otg_fsm, srp_requires_continuous_qualification_and_one_pulse_per_request)
{
    otg_fsm fsm{false};
    otg_inputs in{};
    in.id_pin_is_a = false;
    in.b_bus_req = true;
    in.b_se0_srp = true;
    fsm.step(in, 0U);
    fsm.step(in, 1499999U);
    EXPECT_EQ(fsm.b_current(), b_state::b_idle);
    in.b_se0_srp = false;
    fsm.step(in, 1500000U);
    in.b_se0_srp = true;
    fsm.step(in, 1500001U);
    fsm.step(in, 2500000U);
    EXPECT_EQ(fsm.b_current(), b_state::b_idle);
    fsm.step(in, 2500001U);
    EXPECT_EQ(fsm.b_current(), b_state::b_srp_init);
    fsm.step(in, 2510000U);
    EXPECT_TRUE(fsm.outputs().loc_conn);
    fsm.step(in, 2510001U);
    EXPECT_EQ(fsm.b_current(), b_state::b_idle);
    fsm.step(in, 9000000U);
    EXPECT_EQ(fsm.b_current(), b_state::b_idle);
    in.b_bus_req = false;
    fsm.step(in, 9000001U);
    in.b_bus_req = true;
    fsm.step(in, 9000002U);
    EXPECT_EQ(fsm.b_current(), b_state::b_srp_init);
}

TEST(otg_fsm, b_hnp_timeout_and_session_loss_clear_enable)
{
    otg_fsm fsm{false};
    otg_inputs in{};
    in.id_pin_is_a = false;
    in.b_sess_vld = true;
    in.b_bus_req = true;
    in.a_bus_suspend = true;
    fsm.step(in, 0U);
    ASSERT_EQ(fsm.enable_b_hnp(), error::ok);
    EXPECT_EQ(fsm.set_b_hnp_enable(false), error::unsupported);
    fsm.step(in, 1U);
    fsm.step(in, 155000U);
    EXPECT_EQ(fsm.b_current(), b_state::b_wait_acon);
    fsm.step(in, 155001U);
    EXPECT_EQ(fsm.b_current(), b_state::b_peripheral);
    fsm.step(in, 155002U);
    in.b_conn = true;
    fsm.step(in, 155003U);
    EXPECT_EQ(fsm.b_current(), b_state::b_host);
    in.b_sess_vld = false;
    fsm.step(in, 155004U);
    EXPECT_EQ(fsm.b_current(), b_state::b_idle);
    EXPECT_FALSE(fsm.b_hnp_enable());
}

TEST(otg_fsm, a_peripheral_requires_continuous_idle)
{
    otg_fsm fsm;
    otg_inputs in{};
    in.a_vbus_vld = true;
    in.a_conn = true;
    in.a_set_b_hnp_en = true;
    fsm.step(in, 0U);
    fsm.step(in, 1U);
    fsm.step(in, 2U);
    in.a_suspend_req = true;
    fsm.step(in, 3U);
    in.a_conn = false;
    fsm.step(in, 4U);
    in.a_suspend_req = false;
    fsm.step(in, 1000000U);
    EXPECT_EQ(fsm.a_current(), a_state::a_peripheral);
    in.a_bus_idle = true;
    fsm.step(in, 1000001U);
    fsm.step(in, 1155000U);
    EXPECT_EQ(fsm.a_current(), a_state::a_peripheral);
    fsm.step(in, 1155001U);
    EXPECT_EQ(fsm.a_current(), a_state::a_wait_bcon);
    in.a_vbus_vld = false;
    in.a_conn = true;
    fsm.step(in, 1155002U);
    EXPECT_EQ(fsm.a_current(), a_state::a_vbus_err);
}

TEST(otg_fsm, suspend_without_hnp_returns_to_connection_wait)
{
    otg_fsm fsm;
    otg_inputs in{};
    in.a_vbus_vld = true;
    in.a_conn = true;
    fsm.step(in, 0U);
    fsm.step(in, 1U);
    fsm.step(in, 2U);
    in.a_suspend_req = true;
    fsm.step(in, 3U);
    in.a_conn = false;
    fsm.step(in, 4U);
    EXPECT_EQ(fsm.a_current(), a_state::a_wait_bcon);
}

TEST(otg_fsm, b_host_disconnect_returns_to_peripheral_and_reset_clears_hnp)
{
    otg_fsm fsm{false};
    otg_inputs in{};
    in.id_pin_is_a = false;
    in.b_sess_vld = true;
    in.b_bus_req = true;
    in.a_bus_suspend = true;
    fsm.step(in, 0U);
    ASSERT_EQ(fsm.enable_b_hnp(), error::ok);
    fsm.step(in, 1U);
    in.b_conn = true;
    fsm.step(in, 2U);
    in.b_conn = false;
    fsm.step(in, 3U);
    EXPECT_EQ(fsm.b_current(), b_state::b_peripheral);
    EXPECT_TRUE(fsm.b_hnp_enable());
    fsm.on_bus_reset();
    EXPECT_FALSE(fsm.b_hnp_enable());
}

TEST(otg_fsm, a_hnp_disconnect_wait_expires_at_200ms)
{
    otg_fsm fsm;
    otg_inputs in{};
    in.a_vbus_vld = true;
    in.a_conn = true;
    in.a_set_b_hnp_en = true;
    fsm.step(in, 0U);
    fsm.step(in, 1U);
    fsm.step(in, 2U);
    in.a_suspend_req = true;
    fsm.step(in, 3U);
    fsm.step(in, 200002U);
    EXPECT_EQ(fsm.a_current(), a_state::a_suspend);
    fsm.step(in, 200003U);
    EXPECT_EQ(fsm.a_current(), a_state::a_wait_vfall);
}
