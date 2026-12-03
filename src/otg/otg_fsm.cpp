// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file otg_fsm.cpp
/// @brief Dual-role OTG A/B state machines (USB-OTG-001).
/// @note Spec: OTG/EH 2.0 v1.1a §7 (Figures 7-1 / 7-4), §5.1–§5.2 SRP/HNP, §6.2.2.1
///       b_hnp_enable. Timers from Tables 4-1 / 5-1 / 7-2 / 7-4.

#include "iris/otg/otg_fsm.hpp"

// ── implementation ───────────────────────────────────────────

namespace iris::otg
{
namespace
{

[[nodiscard]] constexpr bool timed_out(const core::timestamp_us now,
                                       const core::timestamp_us entered,
                                       const core::duration_us limit) noexcept
{
    return (now - entered) >= limit;
}

} // namespace

otg_fsm::otg_fsm(const bool id_is_a) noexcept
{
    reset(id_is_a);
}

void otg_fsm::reset(const bool id_is_a) noexcept
{
    m_id_is_a = id_is_a;
    m_b_hnp_enable = false;
    m_session_end_tracking = m_se0_tracking = m_idle_tracking = false;
    m_srp_consumed = m_srp_wait = false;
    m_out = {};
    m_state_entered = 0U;
    m_a = a_state::a_idle;
    m_b = b_state::b_idle;
}

core::error otg_fsm::set_b_hnp_enable(const bool enable) noexcept
{
    if (!enable)
    {
        return core::error::unsupported;
    }
    return enable_b_hnp();
}

core::error otg_fsm::enable_b_hnp() noexcept
{
    if (m_id_is_a)
    {
        return core::error::invalid_state;
    }
    if (m_b != b_state::b_peripheral && m_b != b_state::b_wait_acon)
    {
        return core::error::invalid_state;
    }
    m_b_hnp_enable = true;
    return core::error::ok;
}

void otg_fsm::step(const otg_inputs& in, const core::timestamp_us now) noexcept
{
    if (in.id_pin_is_a != m_id_is_a)
    {
        reset(in.id_pin_is_a);
        m_state_entered = now;
    }
    if (m_id_is_a)
    {
        step_a(in, now);
    }
    else
    {
        step_b(in, now);
    }
}

void otg_fsm::enter_a(const a_state next, const core::timestamp_us now) noexcept
{
    m_idle_tracking = false;
    m_a = next;
    m_state_entered = now;
    m_out = {};
    switch (next)
    {
        case a_state::a_idle: break;
        case a_state::a_wait_vrise: m_out.drv_vbus = true; break;
        case a_state::a_wait_bcon: m_out.drv_vbus = true; break;
        case a_state::a_host:
            m_out.drv_vbus = true;
            m_out.loc_sof = true;
            break;
        case a_state::a_suspend:
            m_out.drv_vbus = true;
            m_out.loc_suspend = true;
            break;
        case a_state::a_peripheral:
            m_out.drv_vbus = true;
            m_out.loc_conn = true;
            break;
        case a_state::a_wait_vfall: break;
        case a_state::a_vbus_err: break;
    }
}

void otg_fsm::enter_b(const b_state next, const core::timestamp_us now) noexcept
{
    m_b = next;
    m_state_entered = now;
    m_out = {};
    switch (next)
    {
        case b_state::b_idle: break;
        case b_state::b_srp_init: m_out.loc_conn = true; break;
        case b_state::b_peripheral: m_out.loc_conn = true; break;
        case b_state::b_wait_acon: break;
        case b_state::b_host: m_out.loc_sof = true; break;
    }
}

void otg_fsm::step_a(const otg_inputs& in, const core::timestamp_us now) noexcept
{
    if (m_a == a_state::a_peripheral && in.a_bus_idle)
    {
        if (!m_idle_tracking)
        {
            m_idle_since = now;
            m_idle_tracking = true;
        }
    }
    else
    {
        m_idle_tracking = false;
    }
    switch (m_a)
    {
        case a_state::a_idle:
            if (in.a_bus_req || in.a_srp_det || in.adp_change)
            {
                enter_a(a_state::a_wait_vrise, now);
            }
            break;
        case a_state::a_wait_vrise:
            m_out.drv_vbus = true;
            if (in.a_vbus_vld)
            {
                enter_a(a_state::a_wait_bcon, now);
            }
            else if (timed_out(now, m_state_entered, k_ta_vbus_rise_us))
            {
                enter_a(a_state::a_wait_vfall, now);
            }
            break;
        case a_state::a_wait_bcon:
            m_out.drv_vbus = true;
            if (!in.a_vbus_vld)
            {
                enter_a(a_state::a_vbus_err, now);
            }
            else if (in.a_conn)
            {
                enter_a(a_state::a_host, now);
            }
            else if (!in.a_bus_req || timed_out(now, m_state_entered, k_ta_wait_bcon_us))
            {
                enter_a(a_state::a_wait_vfall, now);
            }
            break;
        case a_state::a_host:
            m_out.drv_vbus = true;
            m_out.loc_sof = true;
            if (!in.a_vbus_vld)
            {
                enter_a(a_state::a_vbus_err, now);
            }
            else if (!in.a_conn)
            {
                enter_a(a_state::a_wait_bcon, now);
            }
            else if (in.a_suspend_req || !in.a_bus_req)
            {
                enter_a(a_state::a_suspend, now);
            }
            break;
        case a_state::a_suspend:
            m_out.drv_vbus = true;
            m_out.loc_suspend = true;
            if (!in.a_vbus_vld)
            {
                enter_a(a_state::a_vbus_err, now);
            }
            else if (!in.a_conn)
            {
                // B-device dropped pull-up during suspend → HNP: A becomes peripheral.
                enter_a(in.a_set_b_hnp_en ? a_state::a_peripheral : a_state::a_wait_bcon, now);
            }
            else if (in.a_set_b_hnp_en && timed_out(now, m_state_entered, k_ta_aidl_bdis_us))
            {
                enter_a(a_state::a_wait_vfall, now);
            }
            else if (in.a_bus_req && !in.a_suspend_req)
            {
                enter_a(a_state::a_host, now);
            }
            break;
        case a_state::a_peripheral:
            m_out.drv_vbus = true;
            m_out.loc_conn = true;
            if (!in.a_vbus_vld)
            {
                enter_a(a_state::a_vbus_err, now);
            }
            else if (in.a_bus_idle && m_idle_tracking &&
                     timed_out(now, m_idle_since, k_ta_bidl_adis_us))
            {
                enter_a(a_state::a_wait_bcon, now);
            }
            break;
        case a_state::a_wait_vfall:
            if (timed_out(now, m_state_entered, k_ta_wait_vfall_us))
            {
                enter_a(a_state::a_idle, now);
            }
            break;
        case a_state::a_vbus_err:
            if (in.a_clr_err)
            {
                enter_a(a_state::a_wait_vfall, now);
            }
            break;
    }
}

void otg_fsm::step_b(const otg_inputs& in, const core::timestamp_us now) noexcept
{
    if (!in.b_bus_req)
    {
        m_srp_consumed = false;
    }
    if (in.b_sess_end)
    {
        if (!m_session_end_tracking)
        {
            m_session_end_since = now;
            m_session_end_tracking = true;
        }
    }
    else
    {
        m_session_end_tracking = false;
    }
    if (in.b_se0_srp)
    {
        if (!m_se0_tracking)
        {
            m_se0_since = now;
            m_se0_tracking = true;
        }
    }
    else
    {
        m_se0_tracking = false;
    }
    if (m_srp_wait && timed_out(now, m_srp_started, k_tb_srp_fail_us))
    {
        m_srp_wait = false;
    }
    if (in.b_sess_vld)
    {
        m_srp_wait = false;
    }

    switch (m_b)
    {
        case b_state::b_idle:
            if (in.b_sess_vld)
            {
                enter_b(b_state::b_peripheral, now);
            }
            else if (in.b_bus_req && !m_srp_consumed && !m_srp_wait && m_session_end_tracking &&
                     m_se0_tracking && timed_out(now, m_session_end_since, k_tb_ssend_srp_us) &&
                     timed_out(now, m_se0_since, k_tb_se0_srp_us))
            {
                m_srp_consumed = true;
                m_srp_wait = true;
                m_srp_started = now;
                enter_b(b_state::b_srp_init, now);
            }
            break;
        case b_state::b_srp_init:
            m_out.loc_conn = true;
            if (in.b_sess_vld)
            {
                enter_b(b_state::b_peripheral, now);
            }
            else if (timed_out(now, m_state_entered, k_tb_data_pls_us))
            {
                enter_b(b_state::b_idle, now);
            }
            break;
        case b_state::b_peripheral:
            m_out.loc_conn = true;
            if (!in.b_sess_vld)
            {
                m_b_hnp_enable = false;
                enter_b(b_state::b_idle, now);
            }
            else if (m_b_hnp_enable && in.b_bus_req && in.a_bus_suspend)
            {
                enter_b(b_state::b_wait_acon, now);
            }
            break;
        case b_state::b_wait_acon:
            if (!in.b_sess_vld)
            {
                m_b_hnp_enable = false;
                enter_b(b_state::b_idle, now);
            }
            else if (in.b_conn)
            {
                enter_b(b_state::b_host, now);
            }
            else if (in.a_bus_resume || timed_out(now, m_state_entered, k_tb_ase0_brst_us))
            {
                enter_b(b_state::b_peripheral, now);
            }
            break;
        case b_state::b_host:
            m_out.loc_sof = true;
            if (!in.b_sess_vld)
            {
                on_bus_reset();
                enter_b(b_state::b_idle, now);
            }
            else if (!in.b_conn || !in.b_bus_req)
            {
                enter_b(b_state::b_peripheral, now);
            }
            break;
    }
}

} // namespace iris::otg
