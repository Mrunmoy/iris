// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file 09_otg_dual_role.cpp
/// @brief Example 09: USB OTG 2.0 Dual-Role State Machine (A-device <-> B-device HNP role swap).
///
/// Feed PHY / ID-pin / VBUS signals into `iris::otg::otg_fsm::step(inputs, now_us)` and apply
/// `fsm.outputs()` (`drv_vbus`, `loc_conn`, `loc_sof`, `loc_suspend`) to your board PHY.

#include "iris/otg/otg_fsm.hpp"

#include <cstdint>
#include <cstdio>

int main()
{
    using namespace iris::otg;

    // 1. A-device (ID grounded) powers VBUS, sees B connect, enters a_host, then hands role to B.
    otg_fsm a_fsm{true};
    otg_inputs a_in{};
    a_in.id_pin_is_a = true;
    a_in.a_bus_req = true;

    a_fsm.step(a_in, 0U); // a_idle -> a_wait_vrise (asserts drv_vbus)
    if (a_fsm.a_current() != a_state::a_wait_vrise || !a_fsm.outputs().drv_vbus)
    {
        return 1;
    }

    a_in.a_vbus_vld = true;
    a_fsm.step(a_in, 20'000U); // a_wait_vrise -> a_wait_bcon
    a_in.a_conn = true;
    a_fsm.step(a_in, 30'000U); // a_wait_bcon -> a_host (asserts loc_sof)
    if (a_fsm.a_current() != a_state::a_host || !a_fsm.outputs().loc_sof)
    {
        return 1;
    }

    // Suspend bus with HNP enabled so B can take over as host.
    a_in.a_set_b_hnp_en = true;
    a_in.a_suspend_req = true;
    a_in.a_bus_req = false;
    a_fsm.step(a_in, 40'000U); // a_host -> a_suspend
    a_in.a_conn = false;       // B disconnects D+ pull-up to request HNP
    a_fsm.step(a_in, 50'000U); // a_suspend -> a_peripheral (asserts loc_conn)
    if (a_fsm.a_current() != a_state::a_peripheral || !a_fsm.outputs().loc_conn)
    {
        return 1;
    }

    // 2. B-device (ID floating) starts as peripheral, gets b_hnp_enable, and swaps to b_host.
    otg_fsm b_fsm{false};
    otg_inputs b_in{};
    b_in.id_pin_is_a = false;
    b_in.b_sess_vld = true;
    b_in.b_sess_end = false;

    b_fsm.step(b_in, 0U); // b_idle -> b_peripheral
    if (b_fsm.b_current() != b_state::b_peripheral || b_fsm.enable_b_hnp() != iris::core::error::ok)
    {
        return 1;
    }

    b_in.b_bus_req = true;
    b_in.a_bus_suspend = true;
    b_fsm.step(b_in, 10'000U); // b_peripheral -> b_wait_acon
    b_in.b_conn = true;        // Sees A-device pull-up
    b_fsm.step(b_in, 20'000U); // b_wait_acon -> b_host
    if (b_fsm.b_current() != b_state::b_host || !b_fsm.outputs().loc_sof)
    {
        return 1;
    }

    std::printf(
        "[09_otg_dual_role] OTG 2.0 HNP role swap verified (A->a_peripheral, B->b_host)!\n");
    return 0;
}
