// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file otg_fsm.hpp
/// @brief OTG A/B-device HNP/SRP state machines (OTG/EH 2.0 v1.1a §7).
/// @note Frozen M3 contract. Pure protocol FSM; PHY/controller hooks are injected.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/time.hpp"

#include <cstdint>

// ── implementation ───────────────────────────────────────────

namespace iris::otg
{

/// @brief Hardware / PHY inputs observed by the FSM.
struct otg_inputs
{
    bool id_pin_is_a{true}; ///< true = A-device (ID grounded); false = B-device.
    bool a_vbus_vld{false}; ///< A-device: VBUS valid.
    bool b_sess_vld{false}; ///< B-device: session valid on VBUS.
    bool b_sess_end{true};  ///< B-device: session ended (VBUS below B_SESS_END).
    bool a_conn{false};     ///< A-device sees B-device connect (pull-up).
    bool b_conn{false};     ///< B-device sees A-device connect (D+ pull-up while A is peripheral).
    bool a_bus_suspend{false};  ///< Bus suspended (A-device host suspended the bus).
    bool a_bus_resume{false};   ///< Resume signalling observed.
    bool a_suspend_req{false};  ///< Application requests A-device suspend (enable HNP).
    bool b_bus_req{false};      ///< B-device application wants the bus (HNP or SRP).
    bool a_bus_req{true};       ///< A-device application wants to keep host role.
    bool a_clr_err{false};      ///< Clear over-current / error.
    bool a_srp_det{false};      ///< SRP detected.
    bool a_set_b_hnp_en{false}; ///< A host enabled HNP on B.
    bool b_se0_srp{false};      ///< B sees SE0.
    bool a_bus_idle{false};     ///< A peripheral sees idle bus.
    bool adp_change{false};     ///< ADP change detected (optional).
};

/// @brief Outputs the FSM asserts toward the PHY / dual-role controller.
struct otg_outputs
{
    bool drv_vbus{false};    ///< Drive VBUS (A-device).
    bool loc_conn{false};    ///< Local D+/D− pull-up (connect).
    bool loc_sof{false};     ///< Generate SOFs as host.
    bool loc_suspend{false}; ///< Suspend as host.
};

/// @brief A-device states (subset of Figure 7-1 / Table 7-1).
enum class a_state : uint8_t
{
    a_idle,
    a_wait_vrise,
    a_wait_bcon,
    a_host,
    a_suspend,
    a_peripheral,
    a_wait_vfall,
    a_vbus_err,
};

/// @brief B-device states (subset of Figure 7-4 / Table 7-3).
enum class b_state : uint8_t
{
    b_idle,
    b_srp_init,
    b_peripheral,
    b_wait_acon,
    b_host,
};

/// @brief Dual-role OTG protocol state machine.
/// @note USB-OTG-001. Timers use @ref core::timestamp_us from the caller; the FSM is polled.
class otg_fsm
{
public:
    // Timing from OTG/EH 2.0 v1.1a Tables 4-1 / 5-1 / 7-2 / 7-4 (microseconds).
    static constexpr core::duration_us k_ta_vbus_rise_us = 100'000U;   ///< TA_VBUS_RISE max 100 ms.
    static constexpr core::duration_us k_ta_wait_bcon_us = 1'100'000U; ///< TA_WAIT_BCON.
    static constexpr core::duration_us k_tb_ssend_srp_us = 1'500'000U; ///< TB_SSEND_SRP.
    static constexpr core::duration_us k_tb_se0_srp_us =
        1'000'000U; ///< TB_SE0_SRP (data-line pulse).
    static constexpr core::duration_us k_tb_data_pls_us = 10'000U;      ///< TB_DATA_PLS.
    static constexpr core::duration_us k_tb_ase0_brst_us = 155'000U;    ///< Table 5-1.
    static constexpr core::duration_us k_ta_aidl_bdis_us = 200'000U;    ///< Table 5-1.
    static constexpr core::duration_us k_ta_bidl_adis_us = 155'000U;    ///< Table 5-1.
    static constexpr core::duration_us k_ta_wait_vfall_us = 1'000'000U; ///< Table 4-1.
    static constexpr core::duration_us k_tb_srp_fail_us = 5'000'000U;   ///< Table 5-1.

    /// @brief Construct in a_idle or b_idle based on the initial ID pin.
    explicit otg_fsm(bool id_is_a = true) noexcept;

    /// @brief Report whether this instance is currently the A-device (ID grounded).
    [[nodiscard]] bool is_a_device() const noexcept
    {
        return m_id_is_a;
    }

    /// @brief Inspect the A-device state.
    /// @return Current A-device state.
    [[nodiscard]] a_state a_current() const noexcept
    {
        return m_a;
    }

    /// @brief Inspect the B-device state.
    /// @return Current B-device state.
    [[nodiscard]] b_state b_current() const noexcept
    {
        return m_b;
    }

    /// @brief Inspect PHY output requests.
    /// @return Current output signals.
    [[nodiscard]] const otg_outputs& outputs() const noexcept
    {
        return m_out;
    }

    /// @brief True after SetFeature(b_hnp_enable) while acting as B-peripheral.
    [[nodiscard]] bool b_hnp_enable() const noexcept
    {
        return m_b_hnp_enable;
    }

    /// @brief Compatibility setter; disabling by ClearFeature is unsupported.
    /// @param enable Must be true.
    /// @return ok, invalid_state, or unsupported when HNP is not available.
    [[nodiscard]] core::error set_b_hnp_enable(bool enable) noexcept;

    /// @brief Enable HNP following SetFeature(b_hnp_enable).
    /// @return ok or invalid_state outside B peripheral/wait states.
    [[nodiscard]] core::error enable_b_hnp() noexcept;
    /// @brief Clear HNP authorization on USB reset or session end.
    void on_bus_reset() noexcept
    {
        m_b_hnp_enable = false;
    }

    /// @brief Advance the FSM with fresh inputs and the current time.
    /// @param in Observed inputs.
    /// @param now Monotonic timestamp.
    void step(const otg_inputs& in, core::timestamp_us now) noexcept;

    /// @brief Force idle for the current ID polarity (test helper / session end).
    void reset(bool id_is_a) noexcept;

private:
    void step_a(const otg_inputs& in, core::timestamp_us now) noexcept;
    void step_b(const otg_inputs& in, core::timestamp_us now) noexcept;
    void enter_a(a_state next, core::timestamp_us now) noexcept;
    void enter_b(b_state next, core::timestamp_us now) noexcept;

    bool m_id_is_a{true};
    bool m_b_hnp_enable{false};
    a_state m_a{a_state::a_idle};
    b_state m_b{b_state::b_idle};
    otg_outputs m_out{};
    core::timestamp_us m_state_entered{0U};
    core::timestamp_us m_session_end_since{0U};
    core::timestamp_us m_se0_since{0U};
    core::timestamp_us m_idle_since{0U};
    core::timestamp_us m_srp_started{0U};
    bool m_session_end_tracking{false};
    bool m_se0_tracking{false};
    bool m_idle_tracking{false};
    bool m_srp_consumed{false};
    bool m_srp_wait{false};
};

} // namespace iris::otg
