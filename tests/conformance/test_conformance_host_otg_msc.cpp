// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_conformance_host_otg_msc.cpp
/// @brief End-to-end conformance: host bandwidth, hubs, OTG, EHCI / DWC2 host-controller
///        seams, and Mass Storage Bulk-Only Transport with the SCSI block engine.
/// @note Requirement IDs: USB-HOST-002, USB-HUB-001, USB-HUB-002, USB-OTG-001, USB-HC-001,
///       DWC2 driver seam, USB-BOT-001, USB-BOT-002, USB-BOT-003, USB-SCSI-001
///       (docs/SPEC_TRACEABILITY.md).

#include "iris/class/msc/bot.hpp"
#include "iris/class/msc/scsi_block.hpp"
#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/drivers/chipidea/ehci_mmio.hpp"
#include "iris/drivers/chipidea/ehci_regs.hpp"
#include "iris/drivers/chipidea/ehci_structures.hpp"
#include "iris/drivers/dwc2/dwc2_host_channel.hpp"
#include "iris/drivers/dwc2/dwc2_regs.hpp"
#include "iris/host/bandwidth_scheduler.hpp"
#include "iris/host/hub.hpp"
#include "iris/otg/otg_descriptor.hpp"
#include "iris/otg/otg_fsm.hpp"
#include "iris/usb/types.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>

namespace
{

using iris::core::error;
using iris::core::result;
using iris::usb::speed;
using iris::usb::transfer_type;

// ── file-local ───────────────────────────────────────────────

/// USB-2.0 §5.11.3 bus-time equations evaluated literally (ns), worst of IN/OUT direction.
/// Floor() and BitStuffTime(Data_bc) = 1.1667 * 8 * Data_bc are applied as printed.
double spec_bus_time_ns(const speed bus_speed, const transfer_type type, const uint32_t data_bc,
                        const double hub_ls_setup_ns)
{
    const double stuffed = std::floor(3.167 + (1.1667 * 8.0 * static_cast<double>(data_bc)));
    const bool isoc = type == transfer_type::isochronous;
    switch (bus_speed)
    {
        case speed::high: return ((isoc ? 38.0 : 55.0) * 8.0 * 2.083) + (2.083 * stuffed);
        case speed::full: return (isoc ? 7268.0 : 9107.0) + (83.54 * stuffed);
        case speed::low:
        {
            const double in_time = 64060.0 + (2.0 * hub_ls_setup_ns) + (676.67 * stuffed);
            const double out_time = 64107.0 + (2.0 * hub_ls_setup_ns) + (667.0 * stuffed);
            return std::max(in_time, out_time);
        }
    }
    return 0.0;
}

} // namespace

// ═════════════════════════════════════════════════════════════
// ── USB-HOST-002: periodic bandwidth ─────────────────────────
// ═════════════════════════════════════════════════════════════

// USB-HOST-002 — USB-2.0 §5.10 (90% FS/LS frame, 80% HS microframe periodic cap),
// §5.6.4 / §5.7.4 (no low-speed isochronous; LS interrupt <= 8 bytes),
// §5.11.3 (bus-time equations; implementations may round coarser but never below).
TEST(ConformanceHostBandwidth, USB_HOST_002_PeriodicCapsAndConservativeRounding)
{
    using iris::host::bandwidth_claim;
    using iris::host::bandwidth_scheduler;

    // §5.10: 90% of a 1 ms frame and 80% of a 125 µs microframe.
    EXPECT_EQ(bandwidth_scheduler::k_fs_frame_ns, 1'000'000U);
    EXPECT_EQ(bandwidth_scheduler::k_hs_microframe_ns, 125'000U);
    EXPECT_EQ(bandwidth_scheduler::k_fs_periodic_limit_ns * 10U,
              bandwidth_scheduler::k_fs_frame_ns * 9U);
    EXPECT_EQ(bandwidth_scheduler::k_hs_periodic_limit_ns * 10U,
              bandwidth_scheduler::k_hs_microframe_ns * 8U);

    // Full-speed frame: fill with 1023-byte isochronous claims until rejection.
    {
        bandwidth_scheduler sched;
        bandwidth_claim claim{};
        claim.bus_speed = speed::full;
        claim.type = transfer_type::isochronous;
        claim.max_packet_size = 1023U;
        const uint32_t cost = bandwidth_scheduler::estimate_ns(claim);
        ASSERT_GT(cost, 0U);
        size_t admitted = 0U;
        error last = error::ok;
        for (size_t guard = 0U; guard < 64U; ++guard)
        {
            last = sched.reserve(claim);
            if (last != error::ok)
            {
                break;
            }
            ++admitted;
        }
        EXPECT_EQ(last, error::bandwidth_exceeded);
        EXPECT_GT(admitted, 0U);
        EXPECT_LE(sched.fs_reserved_ns(), bandwidth_scheduler::k_fs_periodic_limit_ns);
        // Rejected only because the remainder cannot hold another transaction.
        EXPECT_LT(bandwidth_scheduler::k_fs_periodic_limit_ns - sched.fs_reserved_ns(), cost);
        // A rejected reservation leaves the budget untouched.
        const uint32_t before = sched.fs_reserved_ns();
        EXPECT_EQ(sched.reserve(claim), error::bandwidth_exceeded);
        EXPECT_EQ(sched.fs_reserved_ns(), before);

        // Low-speed traffic shares the same 1 ms frame budget.
        bandwidth_claim ls{};
        ls.bus_speed = speed::low;
        ls.type = transfer_type::interrupt;
        ls.max_packet_size = 8U;
        const uint32_t ls_cost = bandwidth_scheduler::estimate_ns(ls);
        ASSERT_GT(ls_cost, 0U);
        const bool ls_fits =
            ls_cost <= bandwidth_scheduler::k_fs_periodic_limit_ns - sched.fs_reserved_ns();
        EXPECT_EQ(sched.reserve(ls) == error::ok, ls_fits);
        EXPECT_LE(sched.fs_reserved_ns(), bandwidth_scheduler::k_fs_periodic_limit_ns);
    }

    // High-speed microframe: 3 x 1024-byte high-bandwidth isochronous.
    {
        bandwidth_scheduler sched;
        bandwidth_claim claim{};
        claim.bus_speed = speed::high;
        claim.type = transfer_type::isochronous;
        claim.max_packet_size = 1024U;
        claim.transactions_per_microframe = 3U;
        const uint32_t cost = bandwidth_scheduler::estimate_ns(claim);
        ASSERT_GT(cost, 0U);
        size_t admitted = 0U;
        for (size_t guard = 0U; guard < 64U && sched.reserve(claim) == error::ok; ++guard)
        {
            ++admitted;
        }
        EXPECT_GT(admitted, 0U);
        EXPECT_LE(sched.hs_reserved_ns(), bandwidth_scheduler::k_hs_periodic_limit_ns);
        EXPECT_LT(bandwidth_scheduler::k_hs_periodic_limit_ns - sched.hs_reserved_ns(), cost);
        // Full-speed budget is an independent domain.
        EXPECT_EQ(sched.fs_reserved_ns(), 0U);
        sched.release(claim);
        EXPECT_EQ(sched.reserve(claim), error::ok);
        sched.reset();
        EXPECT_EQ(sched.hs_reserved_ns(), 0U);
    }

    // §5.6.4 / §5.7.4 / §5.5: illegal periodic claims are rejected, not admitted.
    {
        bandwidth_scheduler sched;
        bandwidth_claim ls_isoc{};
        ls_isoc.bus_speed = speed::low;
        ls_isoc.type = transfer_type::isochronous;
        ls_isoc.max_packet_size = 8U;
        EXPECT_EQ(sched.reserve(ls_isoc), error::invalid_argument);

        bandwidth_claim ls_big{};
        ls_big.bus_speed = speed::low;
        ls_big.type = transfer_type::interrupt;
        ls_big.max_packet_size = 9U;
        EXPECT_EQ(sched.reserve(ls_big), error::invalid_argument);

        bandwidth_claim fs_int{};
        fs_int.bus_speed = speed::full;
        fs_int.type = transfer_type::interrupt;
        fs_int.max_packet_size = 65U;
        EXPECT_EQ(sched.reserve(fs_int), error::invalid_argument);

        bandwidth_claim bulk{};
        bulk.bus_speed = speed::full;
        bulk.type = transfer_type::bulk;
        bulk.max_packet_size = 64U;
        EXPECT_EQ(sched.reserve(bulk), error::invalid_argument);

        bandwidth_claim hs_four{};
        hs_four.bus_speed = speed::high;
        hs_four.type = transfer_type::isochronous;
        hs_four.max_packet_size = 1024U;
        hs_four.transactions_per_microframe = 4U;
        EXPECT_EQ(sched.reserve(hs_four), error::invalid_argument);
        EXPECT_EQ(sched.fs_reserved_ns(), 0U);
        EXPECT_EQ(sched.hs_reserved_ns(), 0U);
    }

    // §5.11.3: the estimate never undercuts the specification's equations.
    struct sweep
    {
        speed bus_speed;
        transfer_type type;
        uint16_t max_bytes;
    };
    const std::array<sweep, 5U> sweeps{{
        {speed::high, transfer_type::isochronous, 1024U},
        {speed::high, transfer_type::interrupt, 1024U},
        {speed::full, transfer_type::isochronous, 1023U},
        {speed::full, transfer_type::interrupt, 64U},
        {speed::low, transfer_type::interrupt, 8U},
    }};
    for (const sweep& s : sweeps)
    {
        for (uint16_t bytes = 1U; bytes <= s.max_bytes; ++bytes)
        {
            bandwidth_claim claim{};
            claim.bus_speed = s.bus_speed;
            claim.type = s.type;
            claim.max_packet_size = bytes;
            const uint32_t estimate = bandwidth_scheduler::estimate_ns(claim);
            const double floor_ns = spec_bus_time_ns(s.bus_speed, s.type, bytes,
                                                     static_cast<double>(claim.hub_ls_setup_ns));
            ASSERT_GE(static_cast<double>(estimate), floor_ns)
                << "speed " << static_cast<int>(s.bus_speed) << " type " << static_cast<int>(s.type)
                << " bytes " << bytes;
        }
    }
}

// ═════════════════════════════════════════════════════════════
// ── USB-HUB-001 / USB-HUB-002: hub class ─────────────────────
// ═════════════════════════════════════════════════════════════

// USB-HUB-001 — USB-2.0 §11.23.2.1 Table 11-13 (Hub Descriptor, type 29h),
// §11.24.2 Table 11-15 (hub class requests), Table 11-16 (bRequest codes),
// Table 11-17 (feature selectors), §11.24.2.7 Tables 11-21/11-22 (wPortStatus/wPortChange).
TEST(ConformanceHub, USB_HUB_001_DescriptorCodecAndClassRequestBuilders)
{
    using namespace iris::host;

    // Table 11-16 bRequest codes and Table 11-17 port feature selectors.
    EXPECT_EQ(k_hub_descriptor_type, 0x29U);
    EXPECT_EQ(k_hub_request_get_status, 0U);
    EXPECT_EQ(k_hub_request_clear_feature, 1U);
    EXPECT_EQ(k_hub_request_set_feature, 3U);
    EXPECT_EQ(k_hub_request_get_descriptor, 6U);
    EXPECT_EQ(k_hub_request_clear_tt_buffer, 8U);
    EXPECT_EQ(k_hub_request_reset_tt, 9U);
    EXPECT_EQ(k_hub_request_get_tt_state, 10U);
    EXPECT_EQ(k_hub_request_stop_tt, 11U);
    EXPECT_EQ(k_port_connection, 0U);
    EXPECT_EQ(k_port_enable, 1U);
    EXPECT_EQ(k_port_suspend, 2U);
    EXPECT_EQ(k_port_over_current, 3U);
    EXPECT_EQ(k_port_reset, 4U);
    EXPECT_EQ(k_port_power, 8U);
    EXPECT_EQ(k_port_low_speed, 9U);
    EXPECT_EQ(k_c_port_connection, 16U);
    EXPECT_EQ(k_c_port_enable, 17U);
    EXPECT_EQ(k_c_port_suspend, 18U);
    EXPECT_EQ(k_c_port_over_current, 19U);
    EXPECT_EQ(k_c_port_reset, 20U);

    // Table 11-13: 7-port hub, per-port power switching, 100 ms PwrOn2PwrGood, 100 mA.
    const std::array<uint8_t, 9U> wire{0x09U, 0x29U, 0x07U, 0x09U, 0x00U,
                                       0x32U, 0x64U, 0x00U, 0xFFU};
    const result<hub_descriptor> decoded = hub_descriptor::decode(wire);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded.value().b_nbr_ports, 7U);
    EXPECT_EQ(decoded.value().w_hub_characteristics, 0x0009U);
    EXPECT_EQ(decoded.value().b_pwr_on_2_good, 0x32U);
    EXPECT_EQ(decoded.value().b_hub_contr_current, 0x64U);

    const std::array<uint8_t, 6U> truncated{0x09U, 0x29U, 0x07U, 0x09U, 0x00U, 0x32U};
    EXPECT_EQ(hub_descriptor::decode(truncated).err(), error::invalid_length);
    std::array<uint8_t, 9U> wrong_type = wire;
    wrong_type[1] = 0x02U;
    EXPECT_EQ(hub_descriptor::decode(wrong_type).err(), error::malformed);

    // Table 11-15 request encodings.
    const iris::usb::setup_packet get_desc = make_get_hub_descriptor(0x47U);
    EXPECT_EQ(get_desc, (iris::usb::setup_packet{0xA0U, 6U, 0x2900U, 0U, 0x47U}));
    EXPECT_EQ(make_get_hub_status(), (iris::usb::setup_packet{0xA0U, 0U, 0U, 0U, 4U}));
    EXPECT_EQ(make_get_port_status(5U), (iris::usb::setup_packet{0xA3U, 0U, 0U, 5U, 4U}));
    EXPECT_EQ(make_set_port_feature(3U, k_port_reset),
              (iris::usb::setup_packet{0x23U, 3U, 4U, 3U, 0U}));
    EXPECT_EQ(make_set_port_feature(1U, k_port_power),
              (iris::usb::setup_packet{0x23U, 3U, 8U, 1U, 0U}));
    EXPECT_EQ(make_clear_port_feature(3U, k_c_port_connection),
              (iris::usb::setup_packet{0x23U, 1U, 16U, 3U, 0U}));
    EXPECT_EQ(make_clear_port_feature(3U, k_c_port_reset),
              (iris::usb::setup_packet{0x23U, 1U, 20U, 3U, 0U}));

    // Tables 11-21 / 11-22: GetPortStatus returns wPortStatus then wPortChange (LE).
    const std::array<uint8_t, 4U> ls_status{0x03U, 0x03U, 0x11U, 0x00U};
    const result<port_status> ls = port_status::decode(ls_status);
    ASSERT_TRUE(ls.has_value());
    EXPECT_TRUE(ls.value().connected());
    EXPECT_TRUE(ls.value().enabled());
    EXPECT_TRUE(ls.value().power());
    EXPECT_TRUE(ls.value().low_speed());
    EXPECT_FALSE(ls.value().high_speed());
    EXPECT_FALSE(ls.value().reset());
    EXPECT_EQ(ls.value().change, 0x0011U); // C_PORT_CONNECTION | C_PORT_RESET.
    const std::array<uint8_t, 3U> short_status{0x01U, 0x01U, 0x01U};
    EXPECT_EQ(port_status::decode(short_status).err(), error::invalid_length);
}

// USB-HUB-002 — USB-2.0 §11.12.4 (Hub and Port Status Change Bitmap: bit 0 = hub,
// bit N = port N, one bit per port plus the hub, rounded up to whole bytes),
// §11.11 / §11.24.2.7 port lifecycle, Table 11-13 bPwrOn2PwrGood in 2 ms units.
TEST(ConformanceHub, USB_HUB_002_StatusChangeBitmapAndPortLifecycle)
{
    using namespace iris::host;

    // Bitmap sizing: (ports + 1) bits, rounded up to bytes.
    const std::array<uint8_t, 1U> one_byte{0xFFU};
    const result<uint32_t> seven = decode_status_change_bitmap(one_byte, 7U);
    ASSERT_TRUE(seven.has_value());
    EXPECT_EQ(seven.value(), 0xFFU);
    EXPECT_EQ(decode_status_change_bitmap(one_byte, 8U).err(), error::invalid_length);
    const std::array<uint8_t, 2U> two_bytes{0x05U, 0xFFU};
    const result<uint32_t> eight = decode_status_change_bitmap(two_bytes, 8U);
    ASSERT_TRUE(eight.has_value());
    EXPECT_EQ(eight.value(), 0x105U); // Hub, port 2, port 8; bits above port 8 are ignored.
    const std::array<uint8_t, 1U> four_port{0xE5U};
    const result<uint32_t> four = decode_status_change_bitmap(four_port, 4U);
    ASSERT_TRUE(four.has_value());
    EXPECT_EQ(four.value(), 0x05U); // Bits 5..7 are beyond bNbrPorts.
    const std::array<uint8_t, 4U> max_bitmap{0xFFU, 0xFFU, 0xFFU, 0xFFU};
    const result<uint32_t> thirty_one = decode_status_change_bitmap(max_bitmap, 31U);
    ASSERT_TRUE(thirty_one.has_value());
    EXPECT_EQ(thirty_one.value(), 0xFFFFFFFFU);
    EXPECT_EQ(decode_status_change_bitmap(one_byte, 0U).err(), error::invalid_argument);

    // Port lifecycle on a 4-port hub.
    hub_port_tracker tracker;
    hub_descriptor desc{};
    desc.b_nbr_ports = 4U;
    desc.b_pwr_on_2_good = 50U; // 100 ms.
    ASSERT_EQ(tracker.configure(desc, 1'000U), error::ok);
    EXPECT_FALSE(tracker.power_ready(100'999U));
    EXPECT_TRUE(tracker.power_ready(101'000U));

    // Interrupt IN reports a change on port 2.
    const std::array<uint8_t, 1U> change_port2{0x04U};
    ASSERT_EQ(tracker.observe_changes(change_port2), error::ok);
    EXPECT_EQ(tracker.pending_changes(), 0x04U);

    // Connect: CONNECTION | POWER with C_PORT_CONNECTION.
    ASSERT_EQ(tracker.update(2U, port_status{0x0101U, 0x0001U}), error::ok);
    result<port_status> current = tracker.status(2U);
    ASSERT_TRUE(current.has_value());
    EXPECT_TRUE(current.value().connected());
    EXPECT_FALSE(current.value().enabled());
    tracker.acknowledge(1U << 2U); // ClearPortFeature(C_PORT_CONNECTION).
    EXPECT_EQ(tracker.pending_changes(), 0U);

    // Reset in progress, then reset complete: ENABLE | HIGH_SPEED with C_PORT_RESET.
    ASSERT_EQ(tracker.update(2U, port_status{0x0111U, 0x0000U}), error::ok);
    current = tracker.status(2U);
    ASSERT_TRUE(current.has_value());
    EXPECT_TRUE(current.value().reset());
    EXPECT_EQ(tracker.pending_changes(), 0U); // No change bit, no pending report.
    ASSERT_EQ(tracker.update(2U, port_status{0x0503U, 0x0010U}), error::ok);
    current = tracker.status(2U);
    ASSERT_TRUE(current.has_value());
    EXPECT_TRUE(current.value().enabled());
    EXPECT_TRUE(current.value().high_speed());
    EXPECT_FALSE(current.value().reset());
    EXPECT_EQ(tracker.pending_changes(), 1U << 2U);
    tracker.acknowledge(1U << 2U); // ClearPortFeature(C_PORT_RESET).

    // Independent ports do not alias.
    current = tracker.status(3U);
    ASSERT_TRUE(current.has_value());
    EXPECT_FALSE(current.value().connected());

    // Disconnect: status cleared, C_PORT_CONNECTION raised.
    ASSERT_EQ(tracker.update(2U, port_status{0x0100U, 0x0001U}), error::ok);
    current = tracker.status(2U);
    ASSERT_TRUE(current.has_value());
    EXPECT_FALSE(current.value().connected());
    EXPECT_FALSE(current.value().enabled());
    EXPECT_EQ(tracker.pending_changes(), 1U << 2U);

    // Port 0 is the hub itself; ports beyond bNbrPorts do not exist.
    EXPECT_EQ(tracker.update(0U, port_status{}), error::invalid_argument);
    EXPECT_EQ(tracker.update(5U, port_status{}), error::invalid_argument);
    EXPECT_EQ(tracker.status(5U).err(), error::invalid_argument);

    // Reconfiguration clears all port state.
    ASSERT_EQ(tracker.configure(desc, 0U), error::ok);
    EXPECT_EQ(tracker.pending_changes(), 0U);
    current = tracker.status(2U);
    ASSERT_TRUE(current.has_value());
    EXPECT_EQ(current.value().status, 0U);
}

// ═════════════════════════════════════════════════════════════
// ── USB-OTG-001: OTG descriptor, SRP, HNP ────────────────────
// ═════════════════════════════════════════════════════════════

// USB-OTG-001 — OTG and EH 2.0 v1.1a §6.1 Table 6-1 (OTG descriptor: bLength 5, type 9,
// D7..3 reserved; HNP or ADP support requires SRP support), Table 6-2 feature selectors.
TEST(ConformanceOtg, USB_OTG_001_DescriptorAttributeValidation)
{
    using iris::otg::otg_descriptor;

    EXPECT_EQ(iris::otg::k_otg_descriptor_length, 5U);
    EXPECT_EQ(iris::otg::k_otg_descriptor_type, 0x09U);
    EXPECT_EQ(iris::otg::k_otg_attr_srp, 0x01U);
    EXPECT_EQ(iris::otg::k_otg_attr_hnp, 0x02U);
    EXPECT_EQ(iris::otg::k_otg_attr_adp, 0x04U);
    EXPECT_EQ(iris::otg::k_feature_b_hnp_enable, 3U);
    EXPECT_EQ(iris::otg::k_feature_a_hnp_support, 4U);
    EXPECT_EQ(iris::otg::k_feature_a_alt_hnp_support, 5U);

    for (unsigned attributes = 0U; attributes <= 0xFFU; ++attributes)
    {
        const bool reserved_clear = (attributes & 0xF8U) == 0U;
        const bool srp = (attributes & 0x01U) != 0U;
        const bool needs_srp = (attributes & 0x06U) != 0U;
        const bool valid = reserved_clear && (!needs_srp || srp);

        otg_descriptor desc{};
        desc.bm_attributes = static_cast<uint8_t>(attributes);
        desc.bcd_otg = 0x0200U;
        std::array<uint8_t, 5U> out{};
        const error encoded = desc.encode(out);
        EXPECT_EQ(encoded == error::ok, valid) << "attributes " << attributes;

        const std::array<uint8_t, 5U> wire{0x05U, 0x09U, static_cast<uint8_t>(attributes), 0x00U,
                                           0x02U};
        const result<otg_descriptor> decoded = otg_descriptor::decode(wire);
        ASSERT_EQ(decoded.has_value(), valid) << "attributes " << attributes;
        if (valid)
        {
            EXPECT_EQ(out, wire);
            EXPECT_EQ(decoded.value().bcd_otg, 0x0200U);
            EXPECT_EQ(decoded.value().srp_supported(), srp);
            EXPECT_EQ(decoded.value().hnp_supported(), (attributes & 0x02U) != 0U);
            EXPECT_EQ(decoded.value().adp_supported(), (attributes & 0x04U) != 0U);
        }
    }

    const std::array<uint8_t, 5U> bad_length{0x03U, 0x09U, 0x03U, 0x00U, 0x02U};
    EXPECT_EQ(otg_descriptor::decode(bad_length).err(), error::malformed);
    const std::array<uint8_t, 5U> bad_type{0x05U, 0x04U, 0x03U, 0x00U, 0x02U};
    EXPECT_EQ(otg_descriptor::decode(bad_type).err(), error::malformed);
    const std::array<uint8_t, 3U> truncated{0x05U, 0x09U, 0x03U};
    EXPECT_EQ(otg_descriptor::decode(truncated).err(), error::invalid_length);
    otg_descriptor small{};
    small.bm_attributes = 0x03U;
    std::array<uint8_t, 4U> too_small{};
    EXPECT_EQ(small.encode(too_small), error::invalid_length);
}

// USB-OTG-001 — OTG and EH 2.0 v1.1a §5.1.2 / Table 5-1 (TB_SSEND_SRP 1.5 s, TB_SE0_SRP 1 s),
// §5.3.1 / Table 5-1 (TB_ASE0_BRST 155 ms), §5.2.1 / Table 5-1 (TA_BIDL_ADIS 155 ms min),
// §4.2.2 / Table 4-1 (TA_VBUS_RISE 100 ms) and §7.1 Table 7-2 (a_wait_vrise_tmr ->
// a_wait_vfall), §6.2.2.1 (b_hnp_enable cannot be cleared with ClearFeature).
TEST(ConformanceOtg, USB_OTG_001_SrpHnpTimerBoundaries)
{
    using iris::otg::a_state;
    using iris::otg::b_state;
    using iris::otg::otg_fsm;
    using iris::otg::otg_inputs;

    EXPECT_EQ(otg_fsm::k_tb_ssend_srp_us, 1'500'000U);
    EXPECT_EQ(otg_fsm::k_tb_se0_srp_us, 1'000'000U);
    EXPECT_EQ(otg_fsm::k_tb_ase0_brst_us, 155'000U);
    EXPECT_EQ(otg_fsm::k_ta_bidl_adis_us, 155'000U);
    EXPECT_EQ(otg_fsm::k_ta_vbus_rise_us, 100'000U);
    EXPECT_EQ(otg_fsm::k_ta_aidl_bdis_us, 200'000U);

    // ── B-device SRP: session end for TB_SSEND_SRP, then SE0 for TB_SE0_SRP ──
    {
        otg_fsm fsm{false};
        otg_inputs in{};
        in.id_pin_is_a = false;
        in.b_bus_req = true;
        in.b_sess_end = true;
        fsm.step(in, 0U); // Session end observed at t = 0.
        in.b_se0_srp = true;
        fsm.step(in, 600'000U); // SE0 starts at t = 600 ms.
        fsm.step(in, 1'500'000U);
        // TB_SSEND_SRP satisfied but SE0 only 900 ms old.
        EXPECT_EQ(fsm.b_current(), b_state::b_idle);
        fsm.step(in, 1'599'999U);
        EXPECT_EQ(fsm.b_current(), b_state::b_idle);
        EXPECT_FALSE(fsm.outputs().loc_conn);
        fsm.step(in, 1'600'000U);
        EXPECT_EQ(fsm.b_current(), b_state::b_srp_init);
        EXPECT_TRUE(fsm.outputs().loc_conn); // Data-line pulse.
    }
    {
        otg_fsm fsm{false};
        otg_inputs in{};
        in.id_pin_is_a = false;
        in.b_bus_req = true;
        in.b_sess_end = true;
        in.b_se0_srp = true;
        fsm.step(in, 0U);
        fsm.step(in, 1'499'999U); // SE0 long enough, session end 1 µs short.
        EXPECT_EQ(fsm.b_current(), b_state::b_idle);
        fsm.step(in, 1'500'000U);
        EXPECT_EQ(fsm.b_current(), b_state::b_srp_init);
    }

    // ── B-device HNP: b_wait_acon expires after TB_ASE0_BRST ──
    {
        otg_fsm fsm{false};
        otg_inputs in{};
        in.id_pin_is_a = false;
        in.b_sess_vld = true;
        in.b_sess_end = false;
        fsm.step(in, 0U);
        ASSERT_EQ(fsm.b_current(), b_state::b_peripheral);
        // b_hnp_enable is only accepted in the peripheral role, never on an A-device.
        ASSERT_EQ(fsm.set_b_hnp_enable(true), error::ok);
        EXPECT_TRUE(fsm.b_hnp_enable());
        // §6.2.2.1: ClearFeature(b_hnp_enable) is prohibited; the flag survives.
        EXPECT_EQ(fsm.set_b_hnp_enable(false), error::unsupported);
        EXPECT_TRUE(fsm.b_hnp_enable());

        in.b_bus_req = true;
        in.a_bus_suspend = true;
        fsm.step(in, 1'000U);
        ASSERT_EQ(fsm.b_current(), b_state::b_wait_acon);
        EXPECT_FALSE(fsm.outputs().loc_conn); // B drops its pull-up for HNP.
        fsm.step(in, 1'000U + 154'999U);
        EXPECT_EQ(fsm.b_current(), b_state::b_wait_acon);
        fsm.step(in, 1'000U + 155'000U);
        EXPECT_EQ(fsm.b_current(), b_state::b_peripheral);

        // The feature is cleared only by a bus reset or the end of the session.
        EXPECT_TRUE(fsm.b_hnp_enable());
        fsm.on_bus_reset();
        EXPECT_FALSE(fsm.b_hnp_enable());
        ASSERT_EQ(fsm.enable_b_hnp(), error::ok);
        in.b_sess_vld = false;
        fsm.step(in, 500'000U);
        EXPECT_EQ(fsm.b_current(), b_state::b_idle);
        EXPECT_FALSE(fsm.b_hnp_enable());
        // Not in a peripheral state any more.
        EXPECT_EQ(fsm.enable_b_hnp(), error::invalid_state);
    }
    {
        otg_fsm a_device{true};
        EXPECT_EQ(a_device.enable_b_hnp(), error::invalid_state);
        EXPECT_FALSE(a_device.b_hnp_enable());
    }

    // ── B-device HNP success: A connects within TB_ASE0_BRST -> b_host ──
    {
        otg_fsm fsm{false};
        otg_inputs in{};
        in.id_pin_is_a = false;
        in.b_sess_vld = true;
        in.b_sess_end = false;
        fsm.step(in, 0U);
        ASSERT_EQ(fsm.enable_b_hnp(), error::ok);
        in.b_bus_req = true;
        in.a_bus_suspend = true;
        fsm.step(in, 10U);
        ASSERT_EQ(fsm.b_current(), b_state::b_wait_acon);
        in.b_conn = true;
        fsm.step(in, 10U + 154'999U);
        EXPECT_EQ(fsm.b_current(), b_state::b_host);
        EXPECT_TRUE(fsm.outputs().loc_sof);
    }

    // ── A-device: TA_VBUS_RISE expiry -> a_wait_vfall with VBUS off ──
    {
        otg_fsm fsm{true};
        otg_inputs in{};
        in.id_pin_is_a = true;
        in.a_bus_req = true;
        in.a_vbus_vld = false;
        fsm.step(in, 0U);
        ASSERT_EQ(fsm.a_current(), a_state::a_wait_vrise);
        EXPECT_TRUE(fsm.outputs().drv_vbus);
        fsm.step(in, 99'999U);
        EXPECT_EQ(fsm.a_current(), a_state::a_wait_vrise);
        fsm.step(in, 100'000U);
        EXPECT_EQ(fsm.a_current(), a_state::a_wait_vfall);
        EXPECT_FALSE(fsm.outputs().drv_vbus); // §4.2.2: turn off VBUS.
    }

    // ── A-device HNP: a_peripheral returns to a_wait_bcon after TA_BIDL_ADIS idle ──
    {
        otg_fsm fsm{true};
        otg_inputs in{};
        in.id_pin_is_a = true;
        in.a_bus_req = true;
        in.a_vbus_vld = true;
        in.a_conn = true;
        fsm.step(in, 0U);
        fsm.step(in, 1U);
        fsm.step(in, 2U);
        ASSERT_EQ(fsm.a_current(), a_state::a_host);
        in.a_suspend_req = true;
        in.a_set_b_hnp_en = true;
        fsm.step(in, 3U);
        ASSERT_EQ(fsm.a_current(), a_state::a_suspend);
        in.a_conn = false; // B disconnects to start HNP.
        fsm.step(in, 4U);
        ASSERT_EQ(fsm.a_current(), a_state::a_peripheral);
        EXPECT_TRUE(fsm.outputs().loc_conn);
        EXPECT_TRUE(fsm.outputs().drv_vbus);

        in.a_suspend_req = false;
        in.a_bus_idle = true;
        fsm.step(in, 1'000U); // Idle observed from t = 1 ms.
        fsm.step(in, 1'000U + 154'999U);
        EXPECT_EQ(fsm.a_current(), a_state::a_peripheral);
        fsm.step(in, 1'000U + 155'000U);
        EXPECT_EQ(fsm.a_current(), a_state::a_wait_bcon);
        EXPECT_FALSE(fsm.outputs().loc_conn);
    }
}

// ═════════════════════════════════════════════════════════════
// ── USB-HC-001 (alias USB_DRV_EHCI): EHCI data structures ────
// ═════════════════════════════════════════════════════════════

// USB-HC-001 (USB_DRV_EHCI) — EHCI 1.0 §3.5 Table 3-16 (qTD token: dt 31, Total Bytes 30:16,
// max 5000h, IOC 15, C_Page 14:12, Cerr 11:10, PID Code 9:8 = OUT/IN/SETUP, Status 7:0),
// §3.6 Figure 3-7 / Table 3-19 (QH DWord 1: address 6:0, Endpt 11:8, EPS 13:12, DTC 14,
// Max Packet 26:16), Appendix B (64-bit extended buffer pointers), 32-byte alignment.
TEST(ConformanceEhci, USB_HC_001_EhciQhQtdLayout)
{
    using namespace iris::drivers::chipidea;

    EXPECT_EQ(sizeof(ehci_qtd), 32U);
    EXPECT_EQ(alignof(ehci_qtd), 32U);
    EXPECT_EQ(alignof(ehci_qh), 32U);
    EXPECT_EQ(sizeof(ehci_qh) % 32U, 0U);
    EXPECT_EQ(alignof(ehci_itd), 32U);
    EXPECT_EQ(alignof(ehci_sitd), 32U);

    // qTD dword offsets (Figure 3-6).
    EXPECT_EQ(offsetof(ehci_qtd, next_qtd), 0x00U);
    EXPECT_EQ(offsetof(ehci_qtd, alt_next_qtd), 0x04U);
    EXPECT_EQ(offsetof(ehci_qtd, token), 0x08U);
    EXPECT_EQ(offsetof(ehci_qtd, buffer_pointer), 0x0CU);

    // QH dword offsets (Figure 3-7); overlay mirrors a qTD starting at 10h.
    EXPECT_EQ(offsetof(ehci_qh, horizontal_link), 0x00U);
    EXPECT_EQ(offsetof(ehci_qh, endpoint_chars), 0x04U);
    EXPECT_EQ(offsetof(ehci_qh, endpoint_caps), 0x08U);
    EXPECT_EQ(offsetof(ehci_qh, current_qtd), 0x0CU);
    EXPECT_EQ(offsetof(ehci_qh, next_qtd), 0x10U);
    EXPECT_EQ(offsetof(ehci_qh, alt_next_qtd), 0x14U);
    EXPECT_EQ(offsetof(ehci_qh, token), 0x18U);
    EXPECT_EQ(offsetof(ehci_qh, buffer_pointer), 0x1CU);
    EXPECT_EQ(offsetof(ehci_qh, ext_buffer_pointer), 0x30U);

    // Link pointers: Typ field bits 2:1 (iTD 0, QH 1, siTD 2, FSTN 3), T bit 0.
    EXPECT_EQ(k_link_type_itd, 0U);
    EXPECT_EQ(k_link_type_qh, 2U);
    EXPECT_EQ(k_link_type_sitd, 4U);
    EXPECT_EQ(k_link_type_fstn, 6U);
    EXPECT_EQ(make_link(0x1000'0040U, k_link_type_qh), 0x1000'0042U);
    EXPECT_EQ(make_link(0x1000'005FU, k_link_type_qh), 0x1000'0042U); // 32-byte aligned.
    EXPECT_EQ(terminate_link(), k_link_terminate);
    const ehci_qtd fresh{};
    EXPECT_EQ(fresh.next_qtd & k_link_terminate, k_link_terminate);

    // PID codes.
    EXPECT_EQ(k_qtd_pid_out, 0x000U);
    EXPECT_EQ(k_qtd_pid_in, 0x100U);
    EXPECT_EQ(k_qtd_pid_setup, 0x200U);

    // SETUP stage token: 8 bytes, DATA0, Cerr = 3, Active.
    const uint32_t setup = pack_qtd_token(8U, false, 0U, 3U, k_qtd_pid_setup, k_qtd_active);
    EXPECT_EQ(setup, (8U << 16U) | (3U << 10U) | 0x200U | 0x80U);
    // Status stage IN, DATA1, IOC.
    const uint32_t status = pack_qtd_token(0U, true, 0U, 3U, k_qtd_pid_in, k_qtd_active, true);
    EXPECT_EQ(status, (1U << 31U) | (1U << 15U) | (3U << 10U) | 0x100U | 0x80U);
    const qtd_token_fields fields = unpack_qtd_token(status);
    EXPECT_TRUE(fields.dt);
    EXPECT_TRUE(fields.ioc);
    EXPECT_EQ(fields.total_bytes, 0U);
    EXPECT_EQ(fields.pid, k_qtd_pid_in);
    EXPECT_EQ(fields.cerr, 3U);
    EXPECT_EQ(fields.status, k_qtd_active);

    // Total Bytes may not exceed 5 * 4K (5000h); C_Page indexes 0..4.
    EXPECT_EQ(
        unpack_qtd_token(pack_qtd_token(0x5000U, false, 4U, 3U, 0U, k_qtd_active)).total_bytes,
        0x5000U);
    EXPECT_EQ(pack_qtd_token(0x5001U, false, 0U, 3U, 0U, k_qtd_active), k_qtd_halted);
    EXPECT_EQ(pack_qtd_token(8U, false, 5U, 3U, 0U, k_qtd_active), k_qtd_halted);
    EXPECT_EQ(pack_qtd_token(8U, false, 5U, 3U, 0U, k_qtd_active) & k_qtd_active, 0U);

    // QH endpoint characteristics: device 0x55, EP 3, HS (EPS 10b), 512 bytes, DTC.
    const uint32_t chars = qh_endpoint_chars(0x55U, 3U, 2U, 512U, true);
    EXPECT_EQ(chars, 0x55U | (3U << 8U) | (2U << 12U) | (1U << 14U) | (512U << 16U));
    EXPECT_EQ(qh_endpoint_chars(0x55U, 3U, 2U, 512U, false) & (1U << 14U), 0U);
}

// USB-HC-001 (USB_DRV_EHCI) — EHCI 1.0 §2.3.1 Table 2-9 USBCMD bit 6: "Software should not
// write a one to this bit when the asynchronous schedule is disabled"; §4.8.2 doorbell use.
TEST(ConformanceEhci, USB_HC_001_AsyncAdvanceDoorbellPrecondition)
{
    using namespace iris::drivers::chipidea;

    EXPECT_EQ(k_usbcmd_run_stop, 1U << 0U);
    EXPECT_EQ(k_usbcmd_async_enable, 1U << 5U);
    EXPECT_EQ(k_usbcmd_doorbell, 1U << 6U);
    EXPECT_EQ(k_usbsts_iaa, 1U << 5U);
    EXPECT_EQ(k_asynclistaddr, 0x18U);
    EXPECT_EQ(k_portsc, 0x44U);

    std::array<uint32_t, 32U> regs{};
    ehci_mmio mmio{regs.data(), static_cast<uint32_t>(regs.size())};

    // Async schedule disabled: refuse and leave USBCMD untouched.
    ASSERT_EQ(mmio.write32(k_usbcmd, k_usbcmd_run_stop), error::ok);
    EXPECT_EQ(mmio.ring_async_doorbell(), error::invalid_state);
    uint32_t cmd = 0U;
    ASSERT_EQ(mmio.read32(k_usbcmd, cmd), error::ok);
    EXPECT_EQ(cmd, k_usbcmd_run_stop);

    // Enabled: doorbell set while preserving the other USBCMD bits.
    ASSERT_EQ(mmio.write32(k_usbcmd, k_usbcmd_run_stop | k_usbcmd_async_enable), error::ok);
    ASSERT_EQ(mmio.ring_async_doorbell(), error::ok);
    ASSERT_EQ(mmio.read32(k_usbcmd, cmd), error::ok);
    EXPECT_EQ(cmd, k_usbcmd_run_stop | k_usbcmd_async_enable | k_usbcmd_doorbell);

    // Register access is bounds- and alignment-checked.
    EXPECT_EQ(mmio.write32(0x02U, 1U), error::invalid_argument);
    EXPECT_EQ(mmio.read32(32U * 4U, cmd), error::invalid_argument);
    ehci_mmio unmapped{nullptr, 0U};
    EXPECT_EQ(unmapped.ring_async_doorbell(), error::invalid_argument);
}

// ═════════════════════════════════════════════════════════════
// ── USB_DRV_DWC2: DWC2 host-channel programming ──────────────
// ═════════════════════════════════════════════════════════════

// USB_DRV_DWC2 (no matrix row; driver seam for USB-2.0 §8.4.4 / §8.5 transfers).
// Register layout follows the Synopsys DWC_otg host-channel map documented in
// src/drivers/dwc2/README.md (no vendor TRM is bundled in references/). USB-2.0 §8.4.4
// zero-length data packets still occupy one packet; §8.4.4 / Table 8-1 DATA0/DATA1/DATA2
// and SETUP (MDATA) PIDs are encoded in HCTSIZ.PID (00 DATA0, 01 DATA2, 10 DATA1, 11 SETUP).
TEST(ConformanceDwc2, USB_DRV_DWC2_ChannelProgrammingOrder)
{
    namespace dwc2 = iris::drivers::dwc2;
    using iris::usb::endpoint_address;

    EXPECT_EQ(static_cast<uint8_t>(dwc2::pid::data0), 0U);
    EXPECT_EQ(static_cast<uint8_t>(dwc2::pid::data2), 1U);
    EXPECT_EQ(static_cast<uint8_t>(dwc2::pid::data1), 2U);
    EXPECT_EQ(static_cast<uint8_t>(dwc2::pid::setup_mdata), 3U);
    EXPECT_EQ(dwc2::hcchar(0U), 0x500U);
    EXPECT_EQ(dwc2::hctsiz(2U), 0x550U);
    EXPECT_EQ(dwc2::hcdma(15U), 0x514U + (15U * 0x20U));

    struct write_log
    {
        std::array<uint32_t, 8U> offsets{};
        std::array<uint32_t, 8U> values{};
        size_t count{0U};
    };
    const auto record = [](void* context, const uint32_t offset, const uint32_t value) noexcept
    {
        write_log& log = *static_cast<write_log*>(context);
        if (log.count < log.offsets.size())
        {
            log.offsets[log.count] = offset;
            log.values[log.count] = value;
            ++log.count;
        }
    };

    struct row
    {
        dwc2::pid data_pid;
        transfer_type type;
        uint8_t endpoint;
        uint32_t length;
        uint16_t mps;
        speed bus_speed;
        uint32_t packets;
    };
    const std::array<row, 6U> rows{{
        {dwc2::pid::setup_mdata, transfer_type::control, 0x00U, 8U, 64U, speed::full, 1U},
        {dwc2::pid::data1, transfer_type::control, 0x80U, 0U, 64U, speed::full, 1U}, // ZLP.
        {dwc2::pid::data0, transfer_type::bulk, 0x02U, 1024U, 512U, speed::high, 2U},
        {dwc2::pid::data1, transfer_type::bulk, 0x81U, 1025U, 512U, speed::high, 3U},
        {dwc2::pid::data2, transfer_type::isochronous, 0x83U, 3072U, 1024U, speed::high, 3U},
        {dwc2::pid::data0, transfer_type::interrupt, 0x81U, 8U, 8U, speed::low, 1U},
    }};
    for (size_t i = 0U; i < rows.size(); ++i)
    {
        const row& r = rows[i];
        std::array<uint32_t, 0x600U / 4U> regs{};
        write_log log{};
        const dwc2::register_window window{regs, &log, record};
        dwc2::host_channel_config cfg{};
        cfg.channel = 2U;
        cfg.device_address = 0x2AU;
        cfg.endpoint = endpoint_address{r.endpoint};
        cfg.type = r.type;
        cfg.speed = r.bus_speed;
        cfg.max_packet_size = r.mps;
        cfg.transfer_length = r.length;
        cfg.data_pid = r.data_pid;
        cfg.dma_address = 0x2000'0000U + static_cast<uint32_t>(i * 0x100U);
        ASSERT_EQ(dwc2::program_host_channel(window, cfg), error::ok) << "row " << i;

        // HCTSIZ and HCDMA are written before HCCHAR.CHENA publishes the channel.
        ASSERT_EQ(log.count, 3U) << "row " << i;
        EXPECT_EQ(log.offsets[0], dwc2::hctsiz(2U));
        EXPECT_EQ(log.offsets[1], dwc2::hcdma(2U));
        EXPECT_EQ(log.offsets[2], dwc2::hcchar(2U));
        EXPECT_NE(log.values[2] & dwc2::k_hcchar_chena, 0U);

        const uint32_t tsiz = regs[dwc2::hctsiz(2U) / 4U];
        EXPECT_EQ(tsiz & 0x7FFFFU, r.length) << "row " << i;
        EXPECT_EQ((tsiz >> 19U) & 0x3FFU, r.packets) << "row " << i;
        EXPECT_EQ((tsiz >> 29U) & 0x3U, static_cast<uint32_t>(r.data_pid)) << "row " << i;
        EXPECT_EQ(regs[dwc2::hcdma(2U) / 4U], cfg.dma_address);

        const uint32_t chr = regs[dwc2::hcchar(2U) / 4U];
        EXPECT_EQ(chr & 0x7FFU, r.mps);
        EXPECT_EQ((chr >> 11U) & 0xFU, static_cast<uint32_t>(r.endpoint & 0x0FU));
        EXPECT_EQ((chr & dwc2::k_hcchar_epdir_in) != 0U, (r.endpoint & 0x80U) != 0U);
        EXPECT_EQ((chr >> 17U) & 1U, r.bus_speed == speed::low ? 1U : 0U);
        EXPECT_EQ((chr >> 18U) & 0x3U, static_cast<uint32_t>(r.type));
        EXPECT_EQ((chr >> 22U) & 0x7FU, 0x2AU);
    }

    // Invalid configurations never enable a channel or touch registers.
    std::array<uint32_t, 0x600U / 4U> regs{};
    write_log log{};
    const dwc2::register_window window{regs, &log, record};
    dwc2::host_channel_config bad{};
    bad.max_packet_size = 64U;
    bad.device_address = 128U;
    EXPECT_EQ(dwc2::program_host_channel(window, bad), error::invalid_argument);
    bad.device_address = 1U;
    bad.endpoint = endpoint_address{0x70U}; // Reserved bits 6..4.
    EXPECT_EQ(dwc2::program_host_channel(window, bad), error::invalid_argument);
    bad.endpoint = endpoint_address{0x01U};
    bad.max_packet_size = 1U;
    bad.transfer_length = 1024U; // 1024 packets exceeds PKTCNT (10 bits).
    EXPECT_EQ(dwc2::program_host_channel(window, bad), error::invalid_argument);
    bad.max_packet_size = 64U;
    bad.transfer_length = 64U;
    bad.channel = 16U;
    EXPECT_EQ(dwc2::program_host_channel(window, bad), error::invalid_argument);
    bad.channel = 15U; // Valid channel outside the provided register window.
    EXPECT_EQ(dwc2::program_host_channel(window, bad), error::invalid_length);
    EXPECT_EQ(log.count, 0U);
    EXPECT_TRUE(std::all_of(regs.begin(), regs.end(), [](const uint32_t w) { return w == 0U; }));
}

// ═════════════════════════════════════════════════════════════
// ── USB-BOT-001..003 / USB-SCSI-001: Mass Storage BOT ────────
// ═════════════════════════════════════════════════════════════

namespace
{

namespace msc = iris::msc;
using bot_state = msc::bot_device::bot_state;

constexpr uint32_t k_blocks = 16U;
constexpr uint32_t k_block_bytes = 512U;
constexpr size_t k_store_bytes = static_cast<size_t>(k_blocks) * k_block_bytes;
constexpr uint8_t k_flags_in = 0x80U;
constexpr uint8_t k_flags_out = 0x00U;
constexpr uint8_t k_bulk_in = 0x81U;
constexpr uint8_t k_bulk_out = 0x02U;
constexpr size_t k_host_packet = 64U; // Full-speed bulk wMaxPacketSize.

[[nodiscard]] constexpr uint8_t store_seed(const size_t i) noexcept
{
    return static_cast<uint8_t>((i * 7U) ^ 0xA5U);
}

[[nodiscard]] constexpr uint8_t host_seed(const size_t i) noexcept
{
    return static_cast<uint8_t>((i * 13U) + 0x3CU);
}

/// RAM block store pre-filled with a sentinel so any stray write is detectable.
class sentinel_store final : public msc::block_store
{
public:
    sentinel_store() noexcept
    {
        for (size_t i = 0U; i < bytes.size(); ++i)
        {
            bytes[i] = store_seed(i);
        }
    }

    [[nodiscard]] uint32_t block_count() const noexcept override
    {
        return k_blocks;
    }
    [[nodiscard]] uint32_t block_size() const noexcept override
    {
        return k_block_bytes;
    }
    [[nodiscard]] error read_blocks(const uint32_t lba, const uint32_t count,
                                    const std::span<uint8_t> out) noexcept override
    {
        const size_t offset = static_cast<size_t>(lba) * k_block_bytes;
        const size_t length = static_cast<size_t>(count) * k_block_bytes;
        if (offset + length > bytes.size() || out.size() != length)
        {
            return error::invalid_argument;
        }
        std::copy_n(bytes.begin() + static_cast<std::ptrdiff_t>(offset), length, out.begin());
        return error::ok;
    }
    [[nodiscard]] error write_blocks(const uint32_t lba, const uint32_t count,
                                     const std::span<const uint8_t> in) noexcept override
    {
        ++write_calls;
        if (write_error != error::ok)
        {
            return write_error;
        }
        const size_t offset = static_cast<size_t>(lba) * k_block_bytes;
        const size_t length = static_cast<size_t>(count) * k_block_bytes;
        if (offset + length > bytes.size() || in.size() != length)
        {
            return error::invalid_argument;
        }
        std::copy_n(in.begin(), length, bytes.begin() + static_cast<std::ptrdiff_t>(offset));
        return error::ok;
    }

    [[nodiscard]] bool untouched() const noexcept
    {
        for (size_t i = 0U; i < bytes.size(); ++i)
        {
            if (bytes[i] != store_seed(i))
            {
                return false;
            }
        }
        return true;
    }

    std::array<uint8_t, k_store_bytes> bytes{};
    error write_error{error::ok};
    int write_calls{0};
};

/// Records STALL requests issued by the BOT transport on the bulk pipes.
class halt_recorder final : public msc::bot_endpoint_control
{
public:
    [[nodiscard]] error halt_bulk_in() noexcept override
    {
        ++halt_in;
        return error::ok;
    }
    [[nodiscard]] error halt_bulk_out() noexcept override
    {
        ++halt_out;
        return error::ok;
    }
    [[nodiscard]] error clear_bulk_in() noexcept override
    {
        return error::ok;
    }
    [[nodiscard]] error clear_bulk_out() noexcept override
    {
        return error::ok;
    }

    int halt_in{0};
    int halt_out{0};
};

/// One device-under-test instance: storage, SCSI engine, endpoint recorder, BOT transport.
struct bot_rig
{
    sentinel_store store{};
    msc::scsi_block_device scsi{store};
    halt_recorder endpoints{};
    msc::bot_device bot{scsi, endpoints, 0U};
};

[[nodiscard]] std::array<uint8_t, 31U> make_cbw(const uint32_t tag, const uint32_t length,
                                                const uint8_t flags,
                                                const std::span<const uint8_t> cdb)
{
    msc::cbw command{};
    command.d_cbw_signature = msc::k_cbw_signature;
    command.d_cbw_tag = tag;
    command.d_cbw_data_transfer_length = length;
    command.bm_cbw_flags = flags;
    command.b_cbw_lun = 0U;
    command.b_cbw_cb_length = static_cast<uint8_t>(cdb.size());
    std::copy(cdb.begin(), cdb.end(), command.cbwcb.begin());
    std::array<uint8_t, 31U> wire{};
    EXPECT_EQ(command.encode(wire), error::ok);
    return wire;
}

[[nodiscard]] constexpr std::array<uint8_t, 6U>
cdb6(const uint8_t opcode, const uint8_t allocation = 0U, const uint8_t byte2 = 0U) noexcept
{
    return {opcode, 0U, byte2, 0U, allocation, 0U};
}

[[nodiscard]] constexpr std::array<uint8_t, 10U> cdb10(const uint8_t opcode, const uint32_t lba,
                                                       const uint16_t length) noexcept
{
    return {opcode,
            0U,
            static_cast<uint8_t>(lba >> 24U),
            static_cast<uint8_t>(lba >> 16U),
            static_cast<uint8_t>(lba >> 8U),
            static_cast<uint8_t>(lba),
            0U,
            static_cast<uint8_t>(length >> 8U),
            static_cast<uint8_t>(length),
            0U};
}

[[nodiscard]] constexpr std::array<uint8_t, 10U> mode_sense10(const uint8_t page,
                                                              const uint16_t allocation) noexcept
{
    return {msc::k_scsi_mode_sense_10,
            0U,
            page,
            0U,
            0U,
            0U,
            0U,
            static_cast<uint8_t>(allocation >> 8U),
            static_cast<uint8_t>(allocation),
            0U};
}

/// Outcome of one host-side command, observed exactly as a USB-MSC-BOT host would.
struct bot_outcome
{
    msc::csw status{};
    bool csw_valid{false};
    size_t data_in_bytes{0U};
    size_t data_out_accepted{0U};
    bool data_stalled{false};
    std::array<uint8_t, 4096U> data_in{};
};

/// Host model of USB-MSC-BOT-1.0 §5.3 / §6.7: send CBW, run the data stage until done or
/// STALL, clear any halted pipe, then fetch (retrying after STALL) and check the CSW.
bot_outcome run_host_command(bot_rig& rig, const std::span<const uint8_t> cbw_wire,
                             const std::span<const uint8_t> host_out)
{
    bot_outcome outcome{};
    const result<msc::cbw> parsed = msc::cbw::decode(cbw_wire);
    EXPECT_TRUE(parsed.has_value());
    if (!parsed.has_value())
    {
        return outcome;
    }
    const msc::cbw& command = parsed.value();
    EXPECT_EQ(rig.bot.feed_bulk_out(cbw_wire), error::ok);

    const uint32_t host_length = command.d_cbw_data_transfer_length;
    if (host_length != 0U && command.data_in())
    {
        std::array<uint8_t, 512U> packet{};
        // Only a device in its Di data phase sources data; otherwise the pipe is halted or
        // the CSW is next, both of which the status-stage logic below handles.
        for (size_t guard = 0U; guard < 64U && rig.bot.state() == bot_state::data_in; ++guard)
        {
            const result<size_t> got = rig.bot.pull_bulk_in(packet);
            if (!got.has_value())
            {
                EXPECT_EQ(got.err(), error::stall);
                outcome.data_stalled = true;
                break;
            }
            const size_t n = got.value();
            EXPECT_LE(outcome.data_in_bytes + n, static_cast<size_t>(host_length));
            EXPECT_LE(outcome.data_in_bytes + n, outcome.data_in.size());
            if (outcome.data_in_bytes + n > outcome.data_in.size())
            {
                break;
            }
            std::copy_n(packet.begin(), n,
                        outcome.data_in.begin() +
                            static_cast<std::ptrdiff_t>(outcome.data_in_bytes));
            outcome.data_in_bytes += n;
            EXPECT_EQ(rig.bot.on_data_in_sent(n), error::ok);
        }
    }
    else if (host_length != 0U)
    {
        for (size_t pos = 0U; pos < host_length; pos += k_host_packet)
        {
            const size_t n = std::min(k_host_packet, static_cast<size_t>(host_length) - pos);
            const error fed = rig.bot.feed_bulk_out(host_out.subspan(pos, n));
            if (fed == error::stall)
            {
                outcome.data_stalled = true;
                break;
            }
            EXPECT_EQ(fed, error::ok);
            outcome.data_out_accepted += n;
        }
    }

    // §6.7: on STALL the host clears the halted pipe(s) before reading the CSW.
    if (rig.bot.bulk_out_halted())
    {
        rig.bot.on_endpoint_halt_cleared(iris::usb::endpoint_address{k_bulk_out});
    }
    std::array<uint8_t, 13U> wire{};
    result<size_t> csw_read = rig.bot.pull_bulk_in(wire);
    if (!csw_read.has_value() && csw_read.err() == error::stall)
    {
        rig.bot.on_endpoint_halt_cleared(iris::usb::endpoint_address{k_bulk_in});
        csw_read = rig.bot.pull_bulk_in(wire);
    }
    EXPECT_TRUE(csw_read.has_value());
    if (!csw_read.has_value())
    {
        return outcome;
    }
    EXPECT_EQ(csw_read.value(), msc::k_csw_size);
    EXPECT_EQ(rig.bot.on_csw_sent(), error::ok);

    // §6.3: a CSW is valid when 13 bytes, "USBS", and dCSWTag echoes dCBWTag.
    const result<msc::csw> decoded = msc::csw::decode(wire);
    EXPECT_TRUE(decoded.has_value());
    if (decoded.has_value())
    {
        outcome.status = decoded.value();
        outcome.csw_valid = decoded.value().d_csw_signature == msc::k_csw_signature &&
                            decoded.value().d_csw_tag == command.d_cbw_tag;
    }
    return outcome;
}

/// §5.3.4 Reset Recovery: Bulk-Only Mass Storage Reset, then ClearFeature(HALT) on both pipes.
void reset_recovery(bot_rig& rig)
{
    const iris::usb::setup_packet reset{msc::k_bot_bm_request_type_out, msc::k_bot_request_reset,
                                        0U, 0U, 0U};
    const result<size_t> done = rig.bot.handle_request(reset, {});
    ASSERT_TRUE(done.has_value());
    EXPECT_EQ(done.value(), 0U);
    rig.bot.on_endpoint_halt_cleared(iris::usb::endpoint_address{k_bulk_in});
    rig.bot.on_endpoint_halt_cleared(iris::usb::endpoint_address{k_bulk_out});
    EXPECT_EQ(rig.bot.state(), bot_state::idle);
    EXPECT_FALSE(rig.bot.needs_reset());
}

} // namespace

// USB-BOT-001 — USB-MSC-BOT-1.0 §3.1 (Bulk-Only Mass Storage Reset: bmRequestType 21h,
// bRequest FFh, wValue 0, wLength 0), §3.2 (Get Max LUN: A1h, FEh, wLength 1, 0..15).
TEST(ConformanceBot, USB_BOT_001_ClassRequests)
{
    bot_rig rig;
    EXPECT_EQ(msc::k_bot_bm_request_type_out, 0x21U);
    EXPECT_EQ(msc::k_bot_bm_request_type_in, 0xA1U);
    EXPECT_EQ(msc::k_bot_request_reset, 0xFFU);
    EXPECT_EQ(msc::k_bot_request_get_max_lun, 0xFEU);

    std::array<uint8_t, 1U> lun{0xEEU};
    const iris::usb::setup_packet get_max_lun{0xA1U, 0xFEU, 0U, 0U, 1U};
    const result<size_t> got = rig.bot.handle_request(get_max_lun, lun);
    ASSERT_TRUE(got.has_value());
    EXPECT_EQ(got.value(), 1U);
    EXPECT_EQ(lun[0], 0U); // Single LUN -> max LUN 0.

    const iris::usb::setup_packet reset{0x21U, 0xFFU, 0U, 0U, 0U};
    const result<size_t> reset_done = rig.bot.handle_request(reset, {});
    ASSERT_TRUE(reset_done.has_value());
    EXPECT_EQ(reset_done.value(), 0U);

    // Malformed class requests are refused (control-pipe STALL).
    const iris::usb::setup_packet reset_value{0x21U, 0xFFU, 1U, 0U, 0U};
    EXPECT_FALSE(rig.bot.handle_request(reset_value, {}).has_value());
    const iris::usb::setup_packet reset_length{0x21U, 0xFFU, 0U, 0U, 1U};
    EXPECT_FALSE(rig.bot.handle_request(reset_length, lun).has_value());
    const iris::usb::setup_packet lun_length{0xA1U, 0xFEU, 0U, 0U, 2U};
    std::array<uint8_t, 2U> two{};
    EXPECT_FALSE(rig.bot.handle_request(lun_length, two).has_value());
    const iris::usb::setup_packet other_interface{0xA1U, 0xFEU, 0U, 1U, 1U};
    EXPECT_FALSE(rig.bot.handle_request(other_interface, lun).has_value());
}

// USB-BOT-002 — USB-MSC-BOT-1.0 §6.2.1 (valid CBW: 31 bytes, dCBWSignature 43425355h),
// §6.2.2 (meaningful CBW: reserved bits zero, bCBWLUN supported, bCBWCBLength 1..16),
// §6.6.1 (invalid CBW: STALL both bulk pipes until Reset Recovery), §5.3.4 (Reset Recovery).
TEST(ConformanceBot, USB_BOT_002_InvalidCbwResetRecovery)
{
    EXPECT_EQ(msc::k_cbw_signature, 0x43425355U);
    EXPECT_EQ(msc::k_csw_signature, 0x53425355U);
    EXPECT_EQ(msc::k_cbw_size, 31U);
    EXPECT_EQ(msc::k_csw_size, 13U);

    const std::array<uint8_t, 6U> tur = cdb6(msc::k_scsi_test_unit_ready);
    const std::array<uint8_t, 31U> good = make_cbw(0x1234U, 0U, k_flags_out, tur);

    // Wire signature bytes are "USBC".
    EXPECT_EQ(good[0], static_cast<uint8_t>('U'));
    EXPECT_EQ(good[1], static_cast<uint8_t>('S'));
    EXPECT_EQ(good[2], static_cast<uint8_t>('B'));
    EXPECT_EQ(good[3], static_cast<uint8_t>('C'));

    struct corruption
    {
        size_t offset;
        uint8_t value;
    };
    const std::array<corruption, 6U> corruptions{{
        {0U, 0x00U},  // Signature.
        {12U, 0x01U}, // Reserved bmCBWFlags bit.
        {13U, 0x10U}, // Reserved bCBWLUN bits.
        {13U, 0x01U}, // Unsupported LUN 1.
        {14U, 0x00U}, // bCBWCBLength 0.
        {14U, 0x11U}, // bCBWCBLength 17.
    }};
    for (size_t variant = 0U; variant <= corruptions.size(); ++variant)
    {
        bot_rig rig;
        std::array<uint8_t, 32U> bad{};
        std::copy(good.begin(), good.end(), bad.begin());
        std::span<const uint8_t> wire{bad.data(), 31U};
        if (variant < corruptions.size())
        {
            bad[corruptions[variant].offset] = corruptions[variant].value;
        }
        else
        {
            wire = std::span<const uint8_t>{bad.data(), 30U}; // Short CBW.
        }
        EXPECT_EQ(rig.bot.feed_bulk_out(wire), error::malformed) << "variant " << variant;
        EXPECT_EQ(rig.bot.state(), bot_state::recovery_wait_reset);
        EXPECT_EQ(rig.endpoints.halt_in, 1) << "variant " << variant;
        EXPECT_EQ(rig.endpoints.halt_out, 1) << "variant " << variant;
        EXPECT_TRUE(rig.bot.bulk_in_halted());
        EXPECT_TRUE(rig.bot.bulk_out_halted());

        // Before the reset: CBWs and CSW reads STALL; an early ClearFeature is re-halted.
        EXPECT_EQ(rig.bot.feed_bulk_out(good), error::stall);
        std::array<uint8_t, 13U> csw_wire{};
        EXPECT_EQ(rig.bot.pull_bulk_in(csw_wire).err(), error::stall);
        rig.bot.on_endpoint_halt_cleared(iris::usb::endpoint_address{k_bulk_in});
        EXPECT_EQ(rig.endpoints.halt_in, 2);
        EXPECT_TRUE(rig.bot.needs_reset());

        // Mass Storage Reset alone is not enough; both halts must be cleared.
        const iris::usb::setup_packet reset{0x21U, 0xFFU, 0U, 0U, 0U};
        const result<size_t> done = rig.bot.handle_request(reset, {});
        ASSERT_TRUE(done.has_value());
        EXPECT_EQ(rig.bot.state(), bot_state::recovery_wait_halt_clear);
        EXPECT_EQ(rig.bot.feed_bulk_out(good), error::stall);
        rig.bot.on_endpoint_halt_cleared(iris::usb::endpoint_address{k_bulk_out});
        EXPECT_TRUE(rig.bot.needs_reset());
        rig.bot.on_endpoint_halt_cleared(iris::usb::endpoint_address{k_bulk_in});
        EXPECT_FALSE(rig.bot.needs_reset());
        EXPECT_EQ(rig.bot.state(), bot_state::idle);

        // Transport is fully usable again.
        const bot_outcome after = run_host_command(rig, good, {});
        EXPECT_TRUE(after.csw_valid);
        EXPECT_EQ(after.status.b_csw_status, msc::csw_status::passed);
        EXPECT_EQ(after.status.d_csw_data_residue, 0U);
        EXPECT_TRUE(rig.store.untouched());
    }
}

// USB-BOT-003 (requested as USB_BOT_001 13-case matrix) — USB-MSC-BOT-1.0 §6.7 Table 6.1:
// Hn/Hi/Ho vs Dn/Di/Do cases (1)–(13); §6.7.1–§6.7.3 device requirements; §6.3 CSW.
// Phase-error cases (2,3,7,8,10,13): host ignores dCSWDataResidue and performs Reset
// Recovery. Cases (3), (8), (13) must not modify storage.
TEST(ConformanceBot, USB_BOT_003_All13CasesMatrix)
{
    constexpr uint32_t k_any_residue = 0xFFFFFFFFU;
    enum class host_dir : uint8_t
    {
        hn,
        hi,
        ho,
    };
    enum class device_cmd : uint8_t
    {
        tur,       // Dn.
        inquiry36, // Di = 36.
        write1,    // Do = 512 at LBA 3.
        write2,    // Do = 1024 at LBA 3.
    };
    struct row
    {
        int number;
        host_dir host;
        uint32_t host_length;
        device_cmd cmd;
        msc::csw_status status;
        uint32_t residue;
        bool require_in_stall;
        bool require_out_stall;
        bool storage_must_be_untouched;
        uint32_t expect_data_in;
        uint32_t expect_written;
    };
    using st = msc::csw_status;
    const std::array<row, 13U> rows{{
        {1, host_dir::hn, 0U, device_cmd::tur, st::passed, 0U, false, false, true, 0U, 0U},
        {2, host_dir::hn, 0U, device_cmd::inquiry36, st::phase_error, k_any_residue, false, false,
         true, 0U, 0U},
        {3, host_dir::hn, 0U, device_cmd::write1, st::phase_error, k_any_residue, false, false,
         true, 0U, 0U},
        {4, host_dir::hi, 16U, device_cmd::tur, st::passed, 16U, true, false, true, 0U, 0U},
        {5, host_dir::hi, 64U, device_cmd::inquiry36, st::passed, 28U, true, false, true, 36U, 0U},
        {6, host_dir::hi, 36U, device_cmd::inquiry36, st::passed, 0U, false, false, true, 36U, 0U},
        {7, host_dir::hi, 18U, device_cmd::inquiry36, st::phase_error, k_any_residue, false, false,
         true, 0U, 0U},
        {8, host_dir::hi, 512U, device_cmd::write1, st::phase_error, k_any_residue, false, false,
         true, 0U, 0U},
        {9, host_dir::ho, 16U, device_cmd::tur, st::passed, 16U, false, true, true, 0U, 0U},
        {10, host_dir::ho, 36U, device_cmd::inquiry36, st::phase_error, k_any_residue, false, false,
         true, 0U, 0U},
        {11, host_dir::ho, 1024U, device_cmd::write1, st::passed, 512U, false, true, false, 0U,
         512U},
        {12, host_dir::ho, 512U, device_cmd::write1, st::passed, 0U, false, false, false, 0U, 512U},
        {13, host_dir::ho, 512U, device_cmd::write2, st::phase_error, k_any_residue, false, false,
         true, 0U, 0U},
    }};

    std::array<uint8_t, 1024U> host_payload{};
    for (size_t i = 0U; i < host_payload.size(); ++i)
    {
        host_payload[i] = host_seed(i);
    }

    for (const row& r : rows)
    {
        SCOPED_TRACE(::testing::Message() << "BOT case (" << r.number << ")");
        bot_rig rig;

        std::array<uint8_t, 10U> cdb{};
        size_t cdb_length = 6U;
        switch (r.cmd)
        {
            case device_cmd::tur:
            {
                const std::array<uint8_t, 6U> c = cdb6(msc::k_scsi_test_unit_ready);
                std::copy(c.begin(), c.end(), cdb.begin());
                break;
            }
            case device_cmd::inquiry36:
            {
                const std::array<uint8_t, 6U> c = cdb6(msc::k_scsi_inquiry, 36U);
                std::copy(c.begin(), c.end(), cdb.begin());
                break;
            }
            case device_cmd::write1:
                cdb = cdb10(msc::k_scsi_write_10, 3U, 1U);
                cdb_length = 10U;
                break;
            case device_cmd::write2:
                cdb = cdb10(msc::k_scsi_write_10, 3U, 2U);
                cdb_length = 10U;
                break;
        }
        const uint8_t flags = r.host == host_dir::hi ? k_flags_in : k_flags_out;
        const uint32_t tag = 0xC0DE0000U + static_cast<uint32_t>(r.number);
        const std::array<uint8_t, 31U> wire =
            make_cbw(tag, r.host_length, flags, std::span<const uint8_t>{cdb.data(), cdb_length});

        const bot_outcome out = run_host_command(rig, wire, host_payload);
        EXPECT_TRUE(out.csw_valid);
        EXPECT_EQ(out.status.d_csw_tag, tag);
        EXPECT_EQ(out.status.b_csw_status, r.status);
        if (r.residue != k_any_residue)
        {
            EXPECT_EQ(out.status.d_csw_data_residue, r.residue);
        }
        EXPECT_EQ(out.data_in_bytes, r.expect_data_in);

        // §6.7.2: a device that sends less than Hi must STALL Bulk-In; for phase-error
        // cases (7)/(8) the same applies whenever fewer than Hi bytes were sent.
        if (r.require_in_stall || (r.host == host_dir::hi && r.status == st::phase_error &&
                                   out.data_in_bytes < r.host_length))
        {
            EXPECT_GE(rig.endpoints.halt_in, 1);
        }
        if (r.host == host_dir::hi && r.status != st::phase_error &&
            out.data_in_bytes == r.host_length)
        {
            EXPECT_EQ(rig.endpoints.halt_in, 0);
        }
        // §6.7.3: the device either accepts all Ho bytes or ends early by STALLing Bulk-Out.
        if (r.host == host_dir::ho)
        {
            const bool accepted_all = out.data_out_accepted == r.host_length;
            EXPECT_TRUE(accepted_all || rig.endpoints.halt_out >= 1);
            if (r.require_out_stall)
            {
                EXPECT_GE(rig.endpoints.halt_out, 1);
            }
        }
        else
        {
            EXPECT_EQ(rig.endpoints.halt_out, 0); // Never STALL Bulk-Out without Ho.
        }

        // Storage integrity.
        if (r.storage_must_be_untouched)
        {
            EXPECT_TRUE(rig.store.untouched());
            EXPECT_EQ(rig.store.write_calls, 0);
        }
        if (r.expect_written != 0U)
        {
            const size_t base = 3U * k_block_bytes;
            for (size_t i = 0U; i < r.expect_written; ++i)
            {
                ASSERT_EQ(rig.store.bytes[base + i], host_payload[i]) << "byte " << i;
            }
            for (size_t i = 0U; i < base; ++i)
            {
                ASSERT_EQ(rig.store.bytes[i], store_seed(i)) << "byte " << i;
            }
            for (size_t i = base + r.expect_written; i < k_store_bytes; ++i)
            {
                ASSERT_EQ(rig.store.bytes[i], store_seed(i)) << "byte " << i;
            }
        }
        if (r.cmd == device_cmd::inquiry36 && out.data_in_bytes >= 8U)
        {
            EXPECT_EQ(out.data_in[0] & 0x1FU, 0x00U); // Direct-access block device.
            EXPECT_EQ(out.data_in[4], 31U);           // Additional length (36 - 5).
        }

        // Host performs Reset Recovery after a phase error; device must return to idle.
        if (r.status == st::phase_error)
        {
            reset_recovery(rig);
        }
        else
        {
            EXPECT_EQ(rig.bot.state(), bot_state::idle);
        }
        const std::array<uint8_t, 6U> tur = cdb6(msc::k_scsi_test_unit_ready);
        const bot_outcome next =
            run_host_command(rig, make_cbw(tag + 0x100U, 0U, k_flags_out, tur), {});
        EXPECT_TRUE(next.csw_valid);
        EXPECT_EQ(next.status.b_csw_status, st::passed);
    }

    // Failed writes (case 12 with a medium error) report the full residue.
    {
        bot_rig rig;
        rig.store.write_error = error::io_error;
        const std::array<uint8_t, 10U> wr = cdb10(msc::k_scsi_write_10, 0U, 1U);
        const bot_outcome out =
            run_host_command(rig, make_cbw(0xF00DU, 512U, k_flags_out, wr), host_payload);
        EXPECT_TRUE(out.csw_valid);
        EXPECT_EQ(out.status.b_csw_status, msc::csw_status::failed);
        EXPECT_EQ(out.status.d_csw_data_residue, 512U);
        EXPECT_EQ(rig.scsi.sense_key(), msc::k_sense_key_medium_error);
        EXPECT_EQ(rig.scsi.asc(), msc::k_asc_write_error);
    }
}

// USB-SCSI-001 — USB-MSC-BOOT-1.0 §§3–6 and T10 opcode / ASC listings carried over BOT
// (USB-MSC-BOT-1.0 §5): READ(10)/WRITE(10) multi-block, MODE SENSE(10) (Boot §4.1.1 header),
// REQUEST SENSE truncation preserving sense (Boot §3.3), READ CAPACITY(10), INQUIRY.
TEST(ConformanceScsi, USB_SCSI_001_BlockCommandsOverBot)
{
    bot_rig rig;
    std::array<uint8_t, 4096U> payload{};
    for (size_t i = 0U; i < payload.size(); ++i)
    {
        payload[i] = host_seed(i * 3U);
    }

    // Multi-block WRITE(10): 4 blocks at LBA 2 in 64-byte packets.
    const std::array<uint8_t, 10U> wr = cdb10(msc::k_scsi_write_10, 2U, 4U);
    const bot_outcome written =
        run_host_command(rig, make_cbw(0x100U, 2048U, k_flags_out, wr), payload);
    EXPECT_TRUE(written.csw_valid);
    EXPECT_EQ(written.status.b_csw_status, msc::csw_status::passed);
    EXPECT_EQ(written.status.d_csw_data_residue, 0U);
    EXPECT_EQ(written.data_out_accepted, 2048U);
    EXPECT_EQ(rig.endpoints.halt_out, 0);
    EXPECT_TRUE(std::equal(payload.begin(), payload.begin() + 2048,
                           rig.store.bytes.begin() + (2 * k_block_bytes)));

    // Multi-block READ(10) spanning written and unwritten blocks: LBA 1..8.
    const std::array<uint8_t, 10U> rd = cdb10(msc::k_scsi_read_10, 1U, 8U);
    const bot_outcome read_back =
        run_host_command(rig, make_cbw(0x101U, 4096U, k_flags_in, rd), {});
    EXPECT_TRUE(read_back.csw_valid);
    EXPECT_EQ(read_back.status.b_csw_status, msc::csw_status::passed);
    EXPECT_EQ(read_back.status.d_csw_data_residue, 0U);
    ASSERT_EQ(read_back.data_in_bytes, 4096U);
    EXPECT_TRUE(std::equal(read_back.data_in.begin(), read_back.data_in.end(),
                           rig.store.bytes.begin() + k_block_bytes));
    EXPECT_TRUE(std::equal(payload.begin(), payload.begin() + 2048,
                           read_back.data_in.begin() + k_block_bytes));

    // READ CAPACITY(10): last LBA 15, 512-byte blocks (big-endian).
    const std::array<uint8_t, 10U> rc = cdb10(msc::k_scsi_read_capacity_10, 0U, 0U);
    const bot_outcome capacity = run_host_command(rig, make_cbw(0x102U, 8U, k_flags_in, rc), {});
    EXPECT_EQ(capacity.status.b_csw_status, msc::csw_status::passed);
    ASSERT_EQ(capacity.data_in_bytes, 8U);
    const std::array<uint8_t, 8U> expected_capacity{0U, 0U, 0U, 15U, 0U, 0U, 0x02U, 0x00U};
    EXPECT_TRUE(
        std::equal(expected_capacity.begin(), expected_capacity.end(), capacity.data_in.begin()));

    // MODE SENSE(10), all pages: Boot §4.1.1 header (Mode Data Length 0026h).
    const std::array<uint8_t, 10U> ms10 = mode_sense10(msc::k_mode_page_all, 0x28U);
    const bot_outcome mode = run_host_command(rig, make_cbw(0x103U, 0x28U, k_flags_in, ms10), {});
    EXPECT_EQ(mode.status.b_csw_status, msc::csw_status::passed);
    EXPECT_EQ(mode.status.d_csw_data_residue, 0U);
    ASSERT_EQ(mode.data_in_bytes, 40U);
    EXPECT_EQ(mode.data_in[0], 0x00U);
    EXPECT_EQ(mode.data_in[1], 0x26U);
    EXPECT_EQ(mode.data_in[3] & 0x80U, 0U); // Not write-protected.
    EXPECT_EQ(mode.data_in[6], 0U);         // No block descriptors.
    EXPECT_EQ(mode.data_in[7], 0U);
    EXPECT_EQ(mode.data_in[8] & 0x3FU, msc::k_mode_page_flexible_disk);

    // Unsupported opcode -> CHECK CONDITION (Command Failed), sense INVALID COMMAND.
    const std::array<uint8_t, 6U> bogus{0xC7U, 0U, 0U, 0U, 0U, 0U};
    const bot_outcome failed = run_host_command(rig, make_cbw(0x104U, 0U, k_flags_out, bogus), {});
    EXPECT_TRUE(failed.csw_valid);
    EXPECT_EQ(failed.status.b_csw_status, msc::csw_status::failed);
    EXPECT_EQ(rig.scsi.sense_key(), msc::k_sense_key_illegal_request);
    EXPECT_EQ(rig.scsi.asc(), msc::k_asc_invalid_command);

    // Short REQUEST SENSE (3 bytes) returns the prefix and preserves the pending sense.
    const std::array<uint8_t, 6U> rs3 = cdb6(msc::k_scsi_request_sense, 3U);
    const bot_outcome short_sense =
        run_host_command(rig, make_cbw(0x105U, 3U, k_flags_in, rs3), {});
    EXPECT_EQ(short_sense.status.b_csw_status, msc::csw_status::passed);
    EXPECT_EQ(short_sense.status.d_csw_data_residue, 0U);
    ASSERT_EQ(short_sense.data_in_bytes, 3U);
    EXPECT_EQ(short_sense.data_in[0] & 0x7FU, 0x70U); // Current errors, fixed format.
    EXPECT_EQ(short_sense.data_in[2] & 0x0FU, msc::k_sense_key_illegal_request);
    EXPECT_EQ(rig.scsi.sense_key(), msc::k_sense_key_illegal_request);
    EXPECT_EQ(rig.scsi.asc(), msc::k_asc_invalid_command);

    // Full REQUEST SENSE returns the ASC and then clears the sense data.
    const std::array<uint8_t, 6U> rs18 = cdb6(msc::k_scsi_request_sense, 18U);
    const bot_outcome full_sense =
        run_host_command(rig, make_cbw(0x106U, 18U, k_flags_in, rs18), {});
    EXPECT_EQ(full_sense.status.b_csw_status, msc::csw_status::passed);
    ASSERT_EQ(full_sense.data_in_bytes, 18U);
    EXPECT_EQ(full_sense.data_in[2] & 0x0FU, msc::k_sense_key_illegal_request);
    EXPECT_EQ(full_sense.data_in[7], 10U);
    EXPECT_EQ(full_sense.data_in[12], msc::k_asc_invalid_command);
    EXPECT_EQ(full_sense.data_in[13], 0U);
    EXPECT_EQ(rig.scsi.sense_key(), msc::k_sense_key_no_sense);

    // READ(10) beyond the last LBA: CHECK CONDITION, LBA OUT OF RANGE, no data moved.
    const std::array<uint8_t, 10U> oob = cdb10(msc::k_scsi_read_10, 15U, 2U);
    const bot_outcome out_of_range =
        run_host_command(rig, make_cbw(0x107U, 1024U, k_flags_in, oob), {});
    EXPECT_TRUE(out_of_range.csw_valid);
    EXPECT_EQ(out_of_range.status.b_csw_status, msc::csw_status::failed);
    EXPECT_EQ(out_of_range.status.d_csw_data_residue, 1024U);
    EXPECT_EQ(out_of_range.data_in_bytes, 0U);
    EXPECT_EQ(rig.scsi.sense_key(), msc::k_sense_key_illegal_request);
    EXPECT_EQ(rig.scsi.asc(), msc::k_asc_lba_out_of_range);
    EXPECT_EQ(rig.bot.state(), bot_state::idle);
}
