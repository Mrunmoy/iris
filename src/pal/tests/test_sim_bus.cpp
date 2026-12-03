// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/pal/sim/sim_bus.hpp"

#include <gtest/gtest.h>

#include <array>

namespace
{
using namespace iris;
using namespace iris::pal;
using bus_type = sim::sim_bus<4U, 4U, 16U>;

// ── file-local ───────────────────────────────────────────────
class sim_bus_test : public ::testing::Test
{
protected:
    void SetUp() override
    {
        ASSERT_EQ(bus.device().init(), core::error::ok);
        ASSERT_EQ(bus.host().init(), core::error::ok);
        ASSERT_EQ(bus.device().connect(), core::error::ok);
        ASSERT_EQ(bus.host().set_port_power(1U, true), core::error::ok);
        ASSERT_EQ(bus.step(), core::error::ok);
        ASSERT_TRUE(bus.device().poll_event(de));
        ASSERT_EQ(de.type, dcd_event_type::vbus_changed);
        ASSERT_TRUE(de.vbus_present);
        ASSERT_TRUE(bus.host().poll_event(he));
        ASSERT_EQ(he.type, hcd_event_type::port_connected);
        ASSERT_EQ(bus.host().reset_port(1U), core::error::ok);
        ASSERT_EQ(bus.step(), core::error::ok);
        ASSERT_TRUE(bus.device().poll_event(de));
        ASSERT_EQ(de.type, dcd_event_type::bus_reset);
        ASSERT_TRUE(bus.host().poll_event(he));
        ASSERT_EQ(he.type, hcd_event_type::port_reset_complete);
    }
    hcd_transfer_request request(usb::endpoint_address ep, std::span<uint8_t> bytes,
                                 usb::transfer_type type = usb::transfer_type::bulk)
    {
        hcd_transfer_request r{};
        r.endpoint = ep;
        r.type = type;
        r.root_port = 1U;
        r.max_packet_size = 8U;
        r.buffer = bytes;
        return r;
    }
    void open(usb::endpoint_address ep, usb::transfer_type type = usb::transfer_type::bulk)
    {
        ASSERT_EQ(bus.device().open_endpoint({ep, type, 8U, 1U, 1U}), core::error::ok);
    }
    bus_type bus{};
    hcd_event he{};
    dcd_event de{};
};

// USB-HOST-001, USB-CH9-002, USB-XFER-002.
TEST_F(sim_bus_test, enumeration_defers_address_until_status)
{
    // USB-HOST-001; USB-2.0 §5.5.3 p.39, §9.4.6 p.256; Table 9-4 p.251.
    usb::setup_packet setup{0x80U, 6U, 0x0100U, 0U, 18U};
    std::array<uint8_t, 18U> descriptor{};
    descriptor[0] = 18U;
    std::array<uint8_t, 18U> received{};
    hcd_transfer_request r =
        request(usb::endpoint_address{}, received, usb::transfer_type::control);
    r.setup = &setup;
    ASSERT_TRUE(bus.host().submit_transfer(r).has_value());
    ASSERT_EQ(bus.step(), core::error::ok);
    ASSERT_TRUE(bus.device().poll_event(de));
    EXPECT_EQ(de.setup, setup);
    ASSERT_EQ(bus.device().submit_transfer(usb::endpoint_address{0x80U}, descriptor),
              core::error::ok);
    for (size_t i = 0; i < 3U; ++i)
    {
        ASSERT_EQ(bus.step(), core::error::ok);
    }
    ASSERT_TRUE(bus.device().poll_event(de));
    EXPECT_EQ(de.actual_length, 18U);
    EXPECT_FALSE(bus.host().poll_event(he));
    ASSERT_EQ(bus.device().submit_transfer(usb::endpoint_address{}, {}), core::error::ok);
    ASSERT_EQ(bus.run_until_idle(4U), core::error::ok);
    ASSERT_TRUE(bus.host().poll_event(he));
    EXPECT_EQ(he.status, hcd_transfer_status::completed);
    EXPECT_EQ(received, descriptor);
    ASSERT_TRUE(bus.device().poll_event(de));
    setup = {0U, 5U, 7U, 0U, 0U};
    r.buffer = {};
    ASSERT_TRUE(bus.host().submit_transfer(r).has_value());
    ASSERT_EQ(bus.step(), core::error::ok);
    ASSERT_TRUE(bus.device().poll_event(de));
    ASSERT_EQ(bus.device().set_address(7U), core::error::ok);
    EXPECT_EQ(bus.device().address(), 0U);
    ASSERT_EQ(bus.device().submit_transfer(usb::endpoint_address{0x80U}, {}), core::error::ok);
    ASSERT_EQ(bus.step(), core::error::ok);
    EXPECT_EQ(bus.device().address(), 7U);
    ASSERT_TRUE(bus.host().poll_event(he));
    ASSERT_TRUE(bus.device().poll_event(de));
    setup = {0x80U, 6U, 0x0100U, 0U, 18U};
    r.device_address = 7U;
    r.buffer = received;
    received.fill(0U);
    ASSERT_TRUE(bus.host().submit_transfer(r).has_value());
    ASSERT_EQ(bus.step(), core::error::ok);
    ASSERT_TRUE(bus.device().poll_event(de));
    EXPECT_EQ(de.type, dcd_event_type::setup_received);
    ASSERT_EQ(bus.device().submit_transfer(usb::endpoint_address{0x80U}, descriptor),
              core::error::ok);
    ASSERT_EQ(bus.device().submit_transfer(usb::endpoint_address{}, {}), core::error::ok);
    ASSERT_EQ(bus.run_until_idle(4U), core::error::ok);
    ASSERT_TRUE(bus.host().poll_event(he));
    EXPECT_EQ(he.status, hcd_transfer_status::completed);
    EXPECT_EQ(received, descriptor);
}

// USB-PKT-004 (toggle portion); USB-2.0 §5.8.3 packet termination.
TEST_F(sim_bus_test, packetized_in_out_and_short_packets)
{
    // USB-2.0 §5.8.3 pp.53–54; §8.6 pp.232–233.
    for (usb::direction dir : {usb::direction::in, usb::direction::out})
    {
        const usb::endpoint_address ep{1U, dir};
        open(ep);
        std::array<uint8_t, 19U> source{};
        source.fill(42U);
        std::array<uint8_t, 32U> target{};
        const bool in = dir == usb::direction::in;
        ASSERT_EQ(bus.device().submit_transfer(ep, in ? std::span<uint8_t>{source} : target),
                  core::error::ok);
        ASSERT_TRUE(bus.host()
                        .submit_transfer(request(ep, in ? std::span<uint8_t>{target} : source))
                        .has_value());
        ASSERT_EQ(bus.step(), core::error::ok);
        EXPECT_FALSE(bus.host().poll_event(he));
        EXPECT_TRUE(bus.host().data_toggle(ep));
        EXPECT_TRUE(bus.device().data_toggle(ep));
        ASSERT_EQ(bus.run_until_idle(3U), core::error::ok);
        ASSERT_TRUE(bus.host().poll_event(he));
        EXPECT_EQ(he.actual_length, 19U);
        ASSERT_TRUE(bus.device().poll_event(de));
        EXPECT_EQ(de.actual_length, 19U);
        for (size_t i = 0; i < source.size(); ++i)
        {
            EXPECT_EQ(target[i], source[i]);
        }
        EXPECT_EQ(target[19], 0U);
        ASSERT_EQ(bus.device().clear_stall(ep), core::error::ok);
        EXPECT_FALSE(bus.device().data_toggle(ep));
        EXPECT_FALSE(bus.host().data_toggle(ep));
    }
}

TEST_F(sim_bus_test, nak_then_interrupt_success)
{
    const usb::endpoint_address ep{0x81U};
    open(ep, usb::transfer_type::interrupt);
    std::array<uint8_t, 1U> bytes{9U};
    ASSERT_TRUE(
        bus.host().submit_transfer(request(ep, bytes, usb::transfer_type::interrupt)).has_value());
    ASSERT_EQ(bus.step(), core::error::ok);
    ASSERT_EQ(bus.device().submit_transfer(ep, bytes), core::error::ok);
    bus.nak_next(2U);
    ASSERT_EQ(bus.run_until_idle(2U), core::error::timeout);
    ASSERT_EQ(bus.run_until_idle(1U), core::error::ok);
    ASSERT_TRUE(bus.host().poll_event(he));
    EXPECT_EQ(he.status, hcd_transfer_status::completed);
}

TEST_F(sim_bus_test, faults_complete_once_without_copying)
{
    // USB-2.0 §8.6.3 p.233: corrupted/not accepted data never advances toggles.
    const usb::endpoint_address ep{0x81U};
    open(ep);
    for (unsigned fault = 0U; fault < 5U; ++fault)
    {
        std::array<uint8_t, 8U> source{};
        std::array<uint8_t, 8U> target{};
        source.fill(77U);
        ASSERT_EQ(bus.device().submit_transfer(ep, source), core::error::ok);
        ASSERT_TRUE(bus.host().submit_transfer(request(ep, target)).has_value());
        hcd_transfer_status expected = hcd_transfer_status::timeout;
        if (fault == 0U)
        {
            bus.nak_next(20U);
        }
        if (fault == 1U)
        {
            bus.corrupt_next_packet();
            expected = hcd_transfer_status::crc_error;
        }
        if (fault == 2U)
        {
            bus.drop_responses(true);
        }
        if (fault == 3U)
        {
            bus.babble_next_packet();
            expected = hcd_transfer_status::babble;
        }
        if (fault == 4U)
        {
            ASSERT_EQ(bus.device().stall_endpoint(ep), core::error::ok);
            expected = hcd_transfer_status::stalled;
        }
        ASSERT_EQ(bus.run_until_idle(20U), core::error::ok);
        ASSERT_TRUE(bus.host().poll_event(he));
        EXPECT_EQ(he.status, expected);
        EXPECT_FALSE(bus.host().poll_event(he));
        EXPECT_EQ(target[0], 0U);
        EXPECT_FALSE(bus.host().data_toggle(ep));
        bus.nak_next(0U);
        bus.drop_responses(false);
        ASSERT_EQ(bus.device().close_endpoint(ep), core::error::ok);
        ASSERT_TRUE(bus.device().poll_event(de));
        EXPECT_FALSE(bus.device().poll_event(de));
        open(ep);
    }
}

TEST_F(sim_bus_test, disconnect_cancels_both_sides_once)
{
    const usb::endpoint_address ep{0x81U};
    open(ep);
    std::array<uint8_t, 24U> bytes{};
    ASSERT_EQ(bus.device().submit_transfer(ep, bytes), core::error::ok);
    ASSERT_TRUE(bus.host().submit_transfer(request(ep, bytes)).has_value());
    ASSERT_EQ(bus.step(), core::error::ok);
    bus.disconnect_next_step();
    ASSERT_EQ(bus.step(), core::error::ok);
    ASSERT_TRUE(bus.host().poll_event(he));
    EXPECT_EQ(he.status, hcd_transfer_status::cancelled);
    EXPECT_EQ(he.actual_length, 8U);
    ASSERT_TRUE(bus.host().poll_event(he));
    EXPECT_EQ(he.type, hcd_event_type::port_disconnected);
    EXPECT_FALSE(bus.host().poll_event(he));
    ASSERT_TRUE(bus.device().poll_event(de));
    EXPECT_EQ(de.status, transfer_status::cancelled);
    EXPECT_FALSE(bus.device().poll_event(de));
}

// USB-CH9-002; DD-004, DD-009.
TEST_F(sim_bus_test, reset_aborts_control_and_discards_address)
{
    // DD-004, DD-009; USB-2.0 §9.4.6 p.256.
    usb::setup_packet setup{0U, 5U, 7U, 0U, 0U};
    hcd_transfer_request r = request(usb::endpoint_address{}, {}, usb::transfer_type::control);
    r.setup = &setup;
    ASSERT_TRUE(bus.host().submit_transfer(r).has_value());
    ASSERT_EQ(bus.step(), core::error::ok);
    ASSERT_TRUE(bus.device().poll_event(de));
    ASSERT_EQ(bus.device().set_address(7U), core::error::ok);
    ASSERT_EQ(bus.device().submit_transfer(usb::endpoint_address{0x80U}, {}), core::error::ok);
    bus.reset_next_step();
    ASSERT_EQ(bus.step(), core::error::ok);
    ASSERT_TRUE(bus.device().poll_event(de));
    EXPECT_EQ(de.status, transfer_status::cancelled);
    ASSERT_TRUE(bus.device().poll_event(de));
    EXPECT_EQ(de.type, dcd_event_type::bus_reset);
    EXPECT_EQ(bus.device().address(), 0U);
    ASSERT_TRUE(bus.host().poll_event(he));
    EXPECT_EQ(he.status, hcd_transfer_status::cancelled);
    ASSERT_TRUE(bus.host().poll_event(he));
    EXPECT_EQ(he.type, hcd_event_type::port_reset_complete);
}
} // namespace

namespace
{
TEST(sim_bus_contract, preinitialisation_and_capabilities)
{
    bus_type bus{};
    const usb::endpoint_address ep{0x81U};
    EXPECT_EQ(bus.device().capabilities().endpoint_count, 4U);
    EXPECT_EQ(bus.host().capabilities().root_port_count, 1U);
    EXPECT_EQ(bus.host().capabilities().max_pending_transfers, 4U);
    EXPECT_EQ(bus.device().init(), core::error::ok);
    EXPECT_EQ(bus.device().remote_wakeup(), core::error::unsupported);
    bus_type uninit{};
    EXPECT_EQ(uninit.device().connect(), core::error::invalid_state);
    EXPECT_EQ(uninit.device().disconnect(), core::error::invalid_state);
    EXPECT_EQ(uninit.device().set_address(2U), core::error::invalid_state);
    EXPECT_EQ(uninit.device().open_endpoint({ep, usb::transfer_type::bulk, 8U}),
              core::error::invalid_state);
    EXPECT_EQ(uninit.device().close_endpoint(ep), core::error::invalid_state);
    EXPECT_EQ(uninit.device().submit_transfer(ep, {}), core::error::invalid_state);
    EXPECT_EQ(uninit.device().stall_endpoint(ep), core::error::invalid_state);
    EXPECT_EQ(uninit.device().clear_stall(ep), core::error::invalid_state);
    EXPECT_EQ(uninit.device().remote_wakeup(), core::error::invalid_state);
    EXPECT_EQ(uninit.host().set_port_power(1U, true), core::error::invalid_state);
    EXPECT_EQ(uninit.host().reset_port(1U), core::error::invalid_state);
    EXPECT_EQ(uninit.host().submit_transfer({}).err(), core::error::invalid_state);
    EXPECT_EQ(uninit.host().cancel_transfer({}), core::error::invalid_state);
    dcd_event de{};
    hcd_event he{};
    EXPECT_FALSE(uninit.device().poll_event(de));
    EXPECT_FALSE(uninit.host().poll_event(he));
    EXPECT_EQ(uninit.run_until_idle(0U), core::error::ok);
    EXPECT_EQ(uninit.host().frame_number(), 0U);
    EXPECT_EQ(uninit.step(), core::error::ok);
    EXPECT_EQ(uninit.host().frame_number(), 1U);
}

TEST_F(sim_bus_test, validation_and_endpoint_lifecycle)
{
    const usb::endpoint_address ep{0x81U};
    EXPECT_EQ(bus.device().connect(), core::error::invalid_state);
    EXPECT_EQ(bus.device().set_address(128U), core::error::invalid_argument);
    EXPECT_EQ(bus.host().set_port_power(0U, true), core::error::not_found);
    EXPECT_EQ(bus.host().reset_port(2U), core::error::not_found);
    EXPECT_EQ(bus.device().open_endpoint({ep, usb::transfer_type::bulk, 0U}),
              core::error::invalid_argument);
    EXPECT_EQ(bus.device().open_endpoint({ep, usb::transfer_type::bulk, 1025U}),
              core::error::invalid_argument);
    EXPECT_EQ(
        bus.device().open_endpoint({usb::endpoint_address{0x94U}, usb::transfer_type::bulk, 8U}),
        core::error::invalid_argument);
    EXPECT_EQ(bus.device().open_endpoint({ep, usb::transfer_type::control, 8U}),
              core::error::invalid_argument);
    EXPECT_EQ(bus.device().open_endpoint({ep, usb::transfer_type::isochronous, 1024U}),
              core::error::invalid_argument);
    EXPECT_EQ(bus.device().open_endpoint({ep, usb::transfer_type::interrupt, 8U, 2U}),
              core::error::unsupported);
    EXPECT_EQ(bus.device().close_endpoint(ep), core::error::not_found);
    EXPECT_EQ(bus.device().close_endpoint(usb::endpoint_address{}), core::error::invalid_argument);
    EXPECT_EQ(bus.device().clear_stall(ep), core::error::not_found);
    EXPECT_EQ(bus.device().stall_endpoint(ep), core::error::not_found);
    EXPECT_EQ(bus.device().submit_transfer(ep, {}), core::error::not_found);
    open(ep);
    EXPECT_EQ(bus.device().open_endpoint({ep, usb::transfer_type::bulk, 8U}),
              core::error::already_exists);
    ASSERT_EQ(bus.device().stall_endpoint(ep), core::error::ok);
    EXPECT_EQ(bus.device().submit_transfer(ep, {}), core::error::stall);
    ASSERT_EQ(bus.device().clear_stall(ep), core::error::ok);
    ASSERT_EQ(bus.device().submit_transfer(ep, {}), core::error::ok);
    EXPECT_EQ(bus.device().submit_transfer(ep, {}), core::error::busy);
    ASSERT_EQ(bus.device().close_endpoint(ep), core::error::ok);
    ASSERT_TRUE(bus.device().poll_event(de));
    EXPECT_EQ(de.status, transfer_status::cancelled);
    EXPECT_FALSE(bus.device().poll_event(de));
    EXPECT_FALSE(bus.device().data_toggle(usb::endpoint_address{0xFFU}));
    EXPECT_FALSE(bus.host().data_toggle(usb::endpoint_address{0xFFU}));
}

TEST_F(sim_bus_test, malformed_host_requests)
{
    const hcd_transfer_request good = request(usb::endpoint_address{0x81U}, {});
    for (unsigned fault = 0U; fault < 10U; ++fault)
    {
        hcd_transfer_request r = good;
        usb::setup_packet setup{};
        if (fault == 0U)
        {
            r.root_port = 0U;
        }
        if (fault == 1U)
        {
            r.device_address = 128U;
        }
        if (fault == 2U)
        {
            r.endpoint = usb::endpoint_address{0x91U};
        }
        if (fault == 3U)
        {
            r.max_packet_size = 0U;
        }
        if (fault == 4U)
        {
            r.max_packet_size = 1025U;
        }
        if (fault == 5U)
        {
            r.setup = &setup;
        }
        if (fault == 6U)
        {
            r.type = usb::transfer_type::control;
        }
        if (fault == 7U)
        {
            r.type = usb::transfer_type::control;
            r.setup = &setup;
        }
        if (fault == 8U)
        {
            r.type = usb::transfer_type::control;
            r.endpoint = {};
            r.setup = &setup;
            setup.w_length = 1U;
        }
        if (fault == 9U)
        {
            r.device_speed = static_cast<usb::speed>(9U);
        }
        EXPECT_EQ(bus.host().submit_transfer(r).err(), core::error::invalid_argument);
    }
    hcd_transfer_request r = good;
    r.type = usb::transfer_type::isochronous;
    r.device_speed = usb::speed::low;
    EXPECT_EQ(bus.host().submit_transfer(r).err(), core::error::invalid_argument);
    r = good;
    r.split.hub_address = 1U;
    EXPECT_EQ(bus.host().submit_transfer(r).err(), core::error::unsupported);
    r = good;
    r.transactions_per_microframe = 2U;
    EXPECT_EQ(bus.host().submit_transfer(r).err(), core::error::unsupported);
}

TEST_F(sim_bus_test, cancel_and_stale_handle)
{
    const hcd_transfer_request r = request(usb::endpoint_address{0x81U}, {});
    const core::result<hcd_transfer_handle> first = bus.host().submit_transfer(r);
    ASSERT_TRUE(first.has_value());
    EXPECT_EQ(bus.host().submit_transfer(r).err(), core::error::busy);
    EXPECT_EQ(bus.host().cancel_transfer(first.value()), core::error::ok);
    ASSERT_TRUE(bus.host().poll_event(he));
    EXPECT_EQ(he.handle, first.value());
    EXPECT_EQ(he.status, hcd_transfer_status::cancelled);
    const core::result<hcd_transfer_handle> second = bus.host().submit_transfer(r);
    ASSERT_TRUE(second.has_value());
    EXPECT_NE(second.value(), first.value());
    EXPECT_EQ(bus.host().cancel_transfer(first.value()), core::error::not_found);
    EXPECT_EQ(bus.host().cancel_transfer(second.value()), core::error::ok);
    ASSERT_TRUE(bus.host().poll_event(he));
    EXPECT_FALSE(bus.host().poll_event(he));
}

TEST_F(sim_bus_test, wrong_address_times_out_without_setup)
{
    usb::setup_packet setup{};
    hcd_transfer_request r = request(usb::endpoint_address{}, {}, usb::transfer_type::control);
    r.setup = &setup;
    r.device_address = 7U;
    bus.set_retry_limit(1U);
    ASSERT_TRUE(bus.host().submit_transfer(r).has_value());
    EXPECT_EQ(bus.run_until_idle(1U), core::error::timeout);
    EXPECT_EQ(bus.run_until_idle(1U), core::error::ok);
    EXPECT_FALSE(bus.device().poll_event(de));
    ASSERT_TRUE(bus.host().poll_event(he));
    EXPECT_EQ(he.status, hcd_transfer_status::timeout);
}

TEST_F(sim_bus_test, zero_length_and_exact_packet_transfers)
{
    // USB-2.0 §5.8.3 pp.53–54: exact packets need an explicit ZLP if receiver expects more.
    const usb::endpoint_address ep{0x81U};
    open(ep);
    std::array<uint8_t, 8U> source{};
    std::array<uint8_t, 16U> target{};
    ASSERT_EQ(bus.device().submit_transfer(ep, source), core::error::ok);
    ASSERT_TRUE(bus.host().submit_transfer(request(ep, target)).has_value());
    ASSERT_EQ(bus.step(), core::error::ok);
    ASSERT_TRUE(bus.device().poll_event(de));
    EXPECT_FALSE(bus.host().poll_event(he));
    ASSERT_EQ(bus.device().submit_transfer(ep, {}), core::error::ok);
    ASSERT_EQ(bus.step(), core::error::ok);
    ASSERT_TRUE(bus.host().poll_event(he));
    EXPECT_EQ(he.actual_length, 8U);
    EXPECT_EQ(he.status, hcd_transfer_status::completed);
    ASSERT_TRUE(bus.device().poll_event(de));
    EXPECT_EQ(de.actual_length, 0U);
    ASSERT_EQ(bus.device().submit_transfer(ep, {}), core::error::ok);
    ASSERT_TRUE(bus.host().submit_transfer(request(ep, {})).has_value());
    EXPECT_EQ(bus.run_until_idle(1U), core::error::ok);
    ASSERT_TRUE(bus.host().poll_event(he));
    EXPECT_EQ(he.actual_length, 0U);
}

// USB-XFER-002.
TEST_F(sim_bus_test, control_out_and_early_status_buffer)
{
    // USB-2.0 §5.5.3 p.39 and §9.4.6 p.256: OUT data has an IN status stage.
    usb::setup_packet setup{0x40U, 1U, 0U, 0U, 19U};
    std::array<uint8_t, 19U> source{};
    source.fill(55U);
    std::array<uint8_t, 32U> target{};
    hcd_transfer_request r = request(usb::endpoint_address{}, source, usb::transfer_type::control);
    r.setup = &setup;
    ASSERT_TRUE(bus.host().submit_transfer(r).has_value());
    ASSERT_EQ(bus.step(), core::error::ok);
    ASSERT_TRUE(bus.device().poll_event(de));
    ASSERT_EQ(bus.device().submit_transfer(usb::endpoint_address{}, target), core::error::ok);
    ASSERT_EQ(bus.device().submit_transfer(usb::endpoint_address{0x80U}, {}), core::error::ok);
    ASSERT_EQ(bus.run_until_idle(4U), core::error::ok);
    ASSERT_TRUE(bus.device().poll_event(de));
    EXPECT_EQ(de.actual_length, 19U);
    ASSERT_TRUE(bus.device().poll_event(de));
    EXPECT_EQ(de.endpoint, usb::endpoint_address{0x80U});
    ASSERT_TRUE(bus.host().poll_event(he));
    EXPECT_EQ(he.actual_length, 19U);
    for (size_t i = 0U; i < source.size(); ++i)
    {
        EXPECT_EQ(target[i], source[i]);
    }
}

// USB-XFER-003, USB-PKT-003.
TEST_F(sim_bus_test, new_setup_cancels_old_ep0_and_clears_stall)
{
    // USB-2.0 §5.5.5 p.43; §8.5.3.4 p.228. DD-009 completion order.
    ASSERT_EQ(bus.device().submit_transfer(usb::endpoint_address{}, {}), core::error::ok);
    ASSERT_EQ(bus.device().submit_transfer(usb::endpoint_address{0x80U}, {}), core::error::ok);
    ASSERT_EQ(bus.device().stall_endpoint(usb::endpoint_address{0x80U}), core::error::ok);
    ASSERT_EQ(bus.device().set_address(7U), core::error::ok);
    usb::setup_packet setup{};
    hcd_transfer_request r = request(usb::endpoint_address{}, {}, usb::transfer_type::control);
    r.setup = &setup;
    ASSERT_TRUE(bus.host().submit_transfer(r).has_value());
    ASSERT_EQ(bus.step(), core::error::ok);
    for (size_t i = 0U; i < 2U; ++i)
    {
        ASSERT_TRUE(bus.device().poll_event(de));
        EXPECT_EQ(de.type, dcd_event_type::transfer_complete);
        EXPECT_EQ(de.status, transfer_status::cancelled);
    }
    ASSERT_TRUE(bus.device().poll_event(de));
    EXPECT_EQ(de.type, dcd_event_type::setup_received);
    ASSERT_EQ(bus.device().submit_transfer(usb::endpoint_address{0x80U}, {}), core::error::ok);
    ASSERT_EQ(bus.run_until_idle(1U), core::error::ok);
    EXPECT_EQ(bus.device().address(), 0U);
}

// USB-PKT-004; DD-004.
TEST_F(sim_bus_test, reset_retains_endpoints_and_clears_halts_and_toggles)
{
    const usb::endpoint_address ep{0x81U};
    open(ep);
    ASSERT_EQ(bus.device().submit_transfer(ep, {}), core::error::ok);
    ASSERT_TRUE(bus.host().submit_transfer(request(ep, {})).has_value());
    ASSERT_EQ(bus.step(), core::error::ok);
    ASSERT_TRUE(bus.host().data_toggle(ep));
    ASSERT_TRUE(bus.device().poll_event(de));
    ASSERT_TRUE(bus.host().poll_event(he));
    ASSERT_EQ(bus.device().stall_endpoint(ep), core::error::ok);
    bus.reset_next_step();
    ASSERT_EQ(bus.step(), core::error::ok);
    EXPECT_FALSE(bus.device().data_toggle(ep));
    EXPECT_FALSE(bus.host().data_toggle(ep));
    EXPECT_EQ(bus.device().submit_transfer(ep, {}), core::error::ok);
}

// USB-PKT-004.
TEST_F(sim_bus_test, endpoint_configuration_resets_toggles)
{
    // USB-2.0 §8.5.2 p.225: configuration initialises DATA0.
    const usb::endpoint_address ep{0x81U};
    open(ep);
    ASSERT_EQ(bus.device().submit_transfer(ep, {}), core::error::ok);
    ASSERT_TRUE(bus.host().submit_transfer(request(ep, {})).has_value());
    ASSERT_EQ(bus.step(), core::error::ok);
    EXPECT_TRUE(bus.device().data_toggle(ep));
    ASSERT_EQ(bus.device().close_endpoint(ep), core::error::ok);
    open(ep);
    EXPECT_FALSE(bus.device().data_toggle(ep));
    EXPECT_FALSE(bus.host().data_toggle(ep));
}

TEST_F(sim_bus_test, power_off_and_explicit_disconnect_cancel)
{
    for (bool power_off : {false, true})
    {
        const usb::endpoint_address ep{0x81U};
        if (!power_off)
        {
            open(ep);
        }
        ASSERT_EQ(bus.device().submit_transfer(ep, {}), core::error::ok);
        ASSERT_TRUE(bus.host().submit_transfer(request(ep, {})).has_value());
        if (power_off)
        {
            ASSERT_EQ(bus.host().set_port_power(1U, false), core::error::ok);
        }
        else
        {
            ASSERT_EQ(bus.device().disconnect(), core::error::ok);
        }
        ASSERT_EQ(bus.step(), core::error::ok);
        ASSERT_TRUE(bus.host().poll_event(he));
        EXPECT_EQ(he.status, hcd_transfer_status::cancelled);
        ASSERT_TRUE(bus.host().poll_event(he));
        EXPECT_EQ(he.type, hcd_event_type::port_disconnected);
        ASSERT_TRUE(bus.device().poll_event(de));
        EXPECT_EQ(de.status, transfer_status::cancelled);
        if (power_off)
        {
            ASSERT_TRUE(bus.device().poll_event(de));
            EXPECT_EQ(de.type, dcd_event_type::vbus_changed);
            EXPECT_FALSE(de.vbus_present);
        }
        EXPECT_EQ(bus.host().reset_port(1U), core::error::disconnected);
        if (!power_off)
        {
            EXPECT_EQ(bus.device().disconnect(), core::error::invalid_state);
            ASSERT_EQ(bus.device().connect(), core::error::ok);
            ASSERT_EQ(bus.step(), core::error::ok);
            ASSERT_TRUE(bus.host().poll_event(he));
            ASSERT_EQ(bus.host().reset_port(1U), core::error::ok);
            ASSERT_EQ(bus.step(), core::error::ok);
            ASSERT_TRUE(bus.host().poll_event(he));
            ASSERT_TRUE(bus.device().poll_event(de));
        }
    }
}

TEST(sim_bus_contract, attach_needs_power_and_speed_is_minimum)
{
    for (usb::speed host_speed : {usb::speed::low, usb::speed::full, usb::speed::high})
    {
        for (usb::speed device_speed : {usb::speed::low, usb::speed::full, usb::speed::high})
        {
            bus_type bus{host_speed, device_speed};
            hcd_event he{};
            dcd_event de{};
            ASSERT_EQ(bus.host().init(), core::error::ok);
            ASSERT_EQ(bus.device().init(), core::error::ok);
            ASSERT_EQ(bus.device().connect(), core::error::ok);
            ASSERT_EQ(bus.step(), core::error::ok);
            EXPECT_FALSE(bus.host().poll_event(he));
            ASSERT_EQ(bus.host().set_port_power(1U, true), core::error::ok);
            ASSERT_EQ(bus.step(), core::error::ok);
            ASSERT_TRUE(bus.device().poll_event(de));
            ASSERT_EQ(de.type, dcd_event_type::vbus_changed);
            ASSERT_TRUE(bus.host().poll_event(he));
            ASSERT_EQ(bus.host().reset_port(1U), core::error::ok);
            ASSERT_EQ(bus.step(), core::error::ok);
            ASSERT_TRUE(bus.host().poll_event(he));
            ASSERT_TRUE(bus.device().poll_event(de));
            EXPECT_EQ(he.device_speed, std::min(host_speed, device_speed));
            EXPECT_EQ(de.bus_speed, he.device_speed);
            EXPECT_EQ(bus.host().capabilities().max_speed, host_speed);
            EXPECT_EQ(bus.device().capabilities().max_speed, device_speed);
        }
    }
}

TEST(sim_bus_contract, saturated_queues_keep_every_completion)
{
    // DD-009/010: reserved slots cannot be consumed by topology events.
    sim::sim_bus<2U, 2U, 2U> bus{};
    hcd_event he{};
    dcd_event de{};
    ASSERT_EQ(bus.device().init(), core::error::ok);
    ASSERT_EQ(bus.host().init(), core::error::ok);
    ASSERT_EQ(bus.device().connect(), core::error::ok);
    ASSERT_EQ(bus.host().set_port_power(1U, true), core::error::ok);
    ASSERT_EQ(bus.step(), core::error::ok); // Queues host attach + device VBUS.
    ASSERT_TRUE(bus.device().poll_event(de));
    ASSERT_EQ(de.type, dcd_event_type::vbus_changed);
    hcd_transfer_request r{};
    r.type = usb::transfer_type::bulk;
    r.endpoint = usb::endpoint_address{0x81U};
    r.root_port = 1U;
    r.max_packet_size = 8U;
    const core::result<hcd_transfer_handle> handle = bus.host().submit_transfer(r);
    ASSERT_TRUE(handle.has_value());
    r.endpoint = usb::endpoint_address{1U};
    EXPECT_EQ(bus.host().submit_transfer(r).err(), core::error::no_buffer);
    ASSERT_EQ(bus.device().submit_transfer(usb::endpoint_address{}, {}), core::error::ok);
    ASSERT_EQ(bus.device().submit_transfer(usb::endpoint_address{0x80U}, {}), core::error::ok);
    ASSERT_EQ(
        bus.device().open_endpoint({usb::endpoint_address{0x81U}, usb::transfer_type::bulk, 8U}),
        core::error::ok);
    EXPECT_EQ(bus.device().submit_transfer(usb::endpoint_address{0x81U}, {}), core::error::busy);
    ASSERT_EQ(bus.device().disconnect(), core::error::ok);
    EXPECT_EQ(bus.step(), core::error::queue_full);
    ASSERT_TRUE(bus.host().poll_event(he));
    EXPECT_EQ(he.type, hcd_event_type::port_connected);
    ASSERT_EQ(bus.step(), core::error::ok);
    ASSERT_TRUE(bus.host().poll_event(he));
    EXPECT_EQ(he.handle, handle.value());
    EXPECT_EQ(he.status, hcd_transfer_status::cancelled);
    ASSERT_TRUE(bus.host().poll_event(he));
    EXPECT_EQ(he.type, hcd_event_type::port_disconnected);
    for (size_t i = 0U; i < 2U; ++i)
    {
        ASSERT_TRUE(bus.device().poll_event(de));
        EXPECT_EQ(de.status, transfer_status::cancelled);
    }
    EXPECT_FALSE(bus.device().poll_event(de));
    EXPECT_FALSE(bus.host().poll_event(he));
}
} // namespace

namespace
{
// USB-CH9-002.
TEST_F(sim_bus_test, unrelated_cancel_does_not_discard_pending_address)
{
    // USB-2.0 §9.4.6 p.256: only this request's successful status commits its address.
    usb::setup_packet setup{0U, 5U, 9U, 0U, 0U};
    hcd_transfer_request r = request(usb::endpoint_address{}, {}, usb::transfer_type::control);
    r.setup = &setup;
    ASSERT_TRUE(bus.host().submit_transfer(r).has_value());
    ASSERT_EQ(bus.step(), core::error::ok);
    ASSERT_TRUE(bus.device().poll_event(de));
    ASSERT_EQ(bus.device().set_address(9U), core::error::ok);
    r.device_address = 8U;
    const core::result<hcd_transfer_handle> unrelated = bus.host().submit_transfer(r);
    ASSERT_TRUE(unrelated.has_value());
    ASSERT_EQ(bus.host().cancel_transfer(unrelated.value()), core::error::ok);
    ASSERT_EQ(bus.device().submit_transfer(usb::endpoint_address{0x80U}, {}), core::error::ok);
    ASSERT_EQ(bus.step(), core::error::ok);
    EXPECT_EQ(bus.device().address(), 9U);
}

TEST_F(sim_bus_test, host_slot_capacity_and_init_cancellation)
{
    for (uint8_t i = 1U; i <= 4U; ++i)
    {
        ASSERT_TRUE(bus.host().submit_transfer(request(usb::endpoint_address{i}, {})).has_value());
    }
    EXPECT_EQ(bus.host().submit_transfer(request(usb::endpoint_address{5U}, {})).err(),
              core::error::no_buffer);
    ASSERT_EQ(bus.device().submit_transfer(usb::endpoint_address{}, {}), core::error::ok);
    ASSERT_EQ(bus.device().init(), core::error::ok);
    ASSERT_TRUE(bus.device().poll_event(de));
    EXPECT_EQ(de.status, transfer_status::cancelled);
    ASSERT_EQ(bus.host().init(), core::error::ok);
    for (size_t i = 0U; i < 4U; ++i)
    {
        ASSERT_TRUE(bus.host().poll_event(he));
        EXPECT_EQ(he.status, hcd_transfer_status::cancelled);
    }
    EXPECT_FALSE(bus.host().poll_event(he));
    EXPECT_FALSE(bus.device().poll_event(de));
}

TEST_F(sim_bus_test, oversize_in_and_out_do_not_overwrite_buffers)
{
    for (usb::direction dir : {usb::direction::in, usb::direction::out})
    {
        const usb::endpoint_address ep{1U, dir};
        open(ep);
        std::array<uint8_t, 8U> source{};
        std::array<uint8_t, 2U> target{11U, 22U};
        const bool in = dir == usb::direction::in;
        ASSERT_EQ(bus.device().submit_transfer(ep, in ? std::span<uint8_t>{source} : target),
                  core::error::ok);
        ASSERT_TRUE(bus.host()
                        .submit_transfer(request(ep, in ? std::span<uint8_t>{target} : source))
                        .has_value());
        ASSERT_EQ(bus.run_until_idle(1U), core::error::ok);
        ASSERT_TRUE(bus.host().poll_event(he));
        EXPECT_EQ(he.status, hcd_transfer_status::babble);
        ASSERT_TRUE(bus.device().poll_event(de));
        EXPECT_EQ(de.status, transfer_status::failed);
        EXPECT_EQ(target[0], 11U);
        EXPECT_EQ(target[1], 22U);
    }
}

TEST_F(sim_bus_test, unopened_and_mismatched_endpoints)
{
    const usb::endpoint_address ep{0x81U};
    bus.set_retry_limit(0U);
    ASSERT_TRUE(bus.host().submit_transfer(request(ep, {})).has_value());
    ASSERT_EQ(bus.run_until_idle(1U), core::error::ok);
    ASSERT_TRUE(bus.host().poll_event(he));
    EXPECT_EQ(he.status, hcd_transfer_status::timeout);
    open(ep);
    ASSERT_EQ(bus.device().submit_transfer(ep, {}), core::error::ok);
    ASSERT_TRUE(
        bus.host().submit_transfer(request(ep, {}, usb::transfer_type::interrupt)).has_value());
    ASSERT_EQ(bus.run_until_idle(1U), core::error::ok);
    ASSERT_TRUE(bus.host().poll_event(he));
    EXPECT_EQ(he.status, hcd_transfer_status::failed);
}

// USB-XFER-002.
TEST_F(sim_bus_test, control_short_in_preserves_data_length_through_status)
{
    usb::setup_packet setup{0x80U, 6U, 0x0100U, 0U, 32U};
    std::array<uint8_t, 3U> source{1U, 2U, 3U};
    std::array<uint8_t, 32U> target{};
    hcd_transfer_request r = request(usb::endpoint_address{}, target, usb::transfer_type::control);
    r.setup = &setup;
    ASSERT_TRUE(bus.host().submit_transfer(r).has_value());
    ASSERT_EQ(bus.step(), core::error::ok);
    ASSERT_TRUE(bus.device().poll_event(de));
    ASSERT_EQ(bus.device().submit_transfer(usb::endpoint_address{0x80U}, source), core::error::ok);
    ASSERT_EQ(bus.device().submit_transfer(usb::endpoint_address{}, {}), core::error::ok);
    ASSERT_EQ(bus.run_until_idle(2U), core::error::ok);
    ASSERT_TRUE(bus.host().poll_event(he));
    EXPECT_EQ(he.actual_length, 3U);
    EXPECT_EQ(target[2], 3U);
    EXPECT_EQ(target[3], 0U);
}
} // namespace

namespace
{
TEST(sim_bus_contract, setup_and_reset_backpressure_can_be_drained)
{
    sim::sim_bus<2U, 2U, 2U> bus{};
    hcd_event he{};
    dcd_event de{};
    ASSERT_EQ(bus.host().init(), core::error::ok);
    ASSERT_EQ(bus.device().init(), core::error::ok);
    ASSERT_EQ(bus.device().connect(), core::error::ok);
    ASSERT_EQ(bus.host().set_port_power(1U, true), core::error::ok);
    ASSERT_EQ(bus.step(), core::error::ok);
    ASSERT_TRUE(bus.device().poll_event(de));
    ASSERT_EQ(de.type, dcd_event_type::vbus_changed);
    ASSERT_TRUE(bus.host().poll_event(he));
    ASSERT_EQ(bus.host().reset_port(1U), core::error::ok);
    ASSERT_EQ(bus.step(), core::error::ok);
    ASSERT_TRUE(bus.host().poll_event(he));
    ASSERT_TRUE(bus.device().poll_event(de));
    usb::setup_packet setup{};
    hcd_transfer_request r{};
    r.root_port = 1U;
    r.max_packet_size = 8U;
    r.setup = &setup;
    ASSERT_EQ(bus.device().submit_transfer(usb::endpoint_address{}, {}), core::error::ok);
    ASSERT_EQ(bus.device().submit_transfer(usb::endpoint_address{0x80U}, {}), core::error::ok);
    ASSERT_TRUE(bus.host().submit_transfer(r).has_value());
    EXPECT_EQ(bus.step(), core::error::queue_full);
    for (size_t i = 0U; i < 2U; ++i)
    {
        ASSERT_TRUE(bus.device().poll_event(de));
        EXPECT_EQ(de.status, transfer_status::cancelled);
    }
    ASSERT_EQ(bus.step(), core::error::ok);
    ASSERT_TRUE(bus.device().poll_event(de));
    EXPECT_EQ(de.type, dcd_event_type::setup_received);
    ASSERT_EQ(bus.device().submit_transfer(usb::endpoint_address{}, {}), core::error::ok);
    ASSERT_EQ(bus.device().submit_transfer(usb::endpoint_address{0x80U}, {}), core::error::ok);
    bus.reset_next_step();
    EXPECT_EQ(bus.step(), core::error::queue_full);
    for (size_t i = 0U; i < 2U; ++i)
    {
        ASSERT_TRUE(bus.device().poll_event(de));
        EXPECT_EQ(de.status, transfer_status::cancelled);
    }
    ASSERT_TRUE(bus.host().poll_event(he));
    EXPECT_EQ(he.status, hcd_transfer_status::cancelled);
    ASSERT_EQ(bus.step(), core::error::ok);
    ASSERT_TRUE(bus.device().poll_event(de));
    EXPECT_EQ(de.type, dcd_event_type::bus_reset);
    ASSERT_TRUE(bus.host().poll_event(he));
    EXPECT_EQ(he.type, hcd_event_type::port_reset_complete);
    EXPECT_FALSE(bus.device().poll_event(de));
}
} // namespace

// ── isochronous frames ───────────────────────────────────────

// DD-015 / USB-2.0 §5.6.3–5.6.5: one frame, no handshake or retry.
TEST(sim_bus_isochronous, full_and_high_speed_both_directions_and_bandwidth)
{
    for (usb::speed speed : {usb::speed::full, usb::speed::high})
    {
        for (uint8_t address : {uint8_t{0x01U}, uint8_t{0x81U}})
        {
            for (uint8_t transactions = 1U; transactions <= (speed == usb::speed::high ? 3U : 1U);
                 ++transactions)
            {
                bus_type bus{speed, speed};
                ASSERT_EQ(bus.device().init(), core::error::ok);
                ASSERT_EQ(bus.host().init(), core::error::ok);
                ASSERT_EQ(bus.device().connect(), core::error::ok);
                ASSERT_EQ(bus.host().set_port_power(1U, true), core::error::ok);
                ASSERT_EQ(bus.step(), core::error::ok);
                ASSERT_EQ(bus.host().reset_port(1U), core::error::ok);
                ASSERT_EQ(bus.step(), core::error::ok);
                dcd_event de{};
                hcd_event he{};
                while (bus.device().poll_event(de))
                {
                }
                while (bus.host().poll_event(he))
                {
                }
                const uint16_t mps = speed == usb::speed::high ? 1024U : 1023U;
                const usb::endpoint_address ep{address};
                ASSERT_EQ(bus.device().open_endpoint(
                              {ep, usb::transfer_type::isochronous, mps, transactions, 1U}),
                          core::error::ok);
                std::array<uint8_t, 4096U> device{};
                std::array<uint8_t, 4096U> host{};
                const size_t length = size_t{mps} * transactions;
                for (size_t i = 0U; i < device.size(); ++i)
                {
                    if (ep.dir() == usb::direction::in)
                    {
                        device[i] = static_cast<uint8_t>(i);
                    }
                    else
                    {
                        host[i] = static_cast<uint8_t>(i);
                    }
                }
                ASSERT_EQ(bus.device().submit_transfer(ep, device), core::error::ok);
                // An idle frame must not consume a device-only buffer.
                ASSERT_EQ(bus.step(), core::error::ok);
                EXPECT_FALSE(bus.device().poll_event(de));
                hcd_transfer_request request{};
                request.endpoint = ep;
                request.type = usb::transfer_type::isochronous;
                request.device_speed = speed;
                request.root_port = 1U;
                request.max_packet_size = mps;
                request.transactions_per_microframe = transactions;
                request.buffer = host;
                ASSERT_TRUE(bus.host().submit_transfer(request).has_value());
                const uint16_t before = bus.host().frame_number();
                ASSERT_EQ(bus.step(), core::error::ok);
                EXPECT_EQ(bus.host().frame_number(), (before + 1U) & 0x7FFU);
                ASSERT_TRUE(bus.host().poll_event(he));
                ASSERT_TRUE(bus.device().poll_event(de));
                EXPECT_EQ(he.status, hcd_transfer_status::completed);
                EXPECT_EQ(de.status, transfer_status::completed);
                EXPECT_EQ(he.actual_length, length);
                EXPECT_EQ(de.actual_length, length);
                for (size_t i = 0U; i < length; ++i)
                {
                    EXPECT_EQ(device[i], host[i]);
                }
                // No primed buffer: consume the next frame immediately, once only.
                ASSERT_TRUE(bus.host().submit_transfer(request).has_value());
                ASSERT_EQ(bus.step(), core::error::ok);
                ASSERT_TRUE(bus.host().poll_event(he));
                EXPECT_EQ(he.actual_length, 0U);
                EXPECT_EQ(he.status, hcd_transfer_status::completed);
                ASSERT_EQ(bus.step(), core::error::ok);
                EXPECT_FALSE(bus.host().poll_event(he));
                EXPECT_FALSE(bus.device().poll_event(de));
            }
        }
    }
}

TEST(sim_bus_isochronous, rejects_invalid_speed_packet_and_transaction_count)
{
    for (usb::speed speed : {usb::speed::low, usb::speed::full, usb::speed::high})
    {
        for (uint8_t transactions :
             {uint8_t{0U}, uint8_t{1U}, uint8_t{2U}, uint8_t{3U}, uint8_t{4U}})
        {
            for (uint16_t mps : {uint16_t{0U}, uint16_t{1023U}, uint16_t{1024U}, uint16_t{1025U}})
            {
                bus_type bus{speed, speed};
                ASSERT_EQ(bus.device().init(), core::error::ok);
                ASSERT_EQ(bus.host().init(), core::error::ok);
                const bool valid =
                    mps != 0U &&
                    ((speed == usb::speed::full && mps <= 1023U && transactions == 1U) ||
                     (speed == usb::speed::high && mps <= 1024U && transactions >= 1U &&
                      transactions <= 3U));
                const usb::endpoint_address ep{0x81U};
                EXPECT_EQ(bus.device().open_endpoint(
                              {ep, usb::transfer_type::isochronous, mps, transactions}),
                          valid ? core::error::ok : core::error::invalid_argument);
                hcd_transfer_request request{};
                request.endpoint = ep;
                request.type = usb::transfer_type::isochronous;
                request.device_speed = speed;
                request.root_port = 1U;
                request.max_packet_size = mps;
                request.transactions_per_microframe = transactions;
                EXPECT_EQ(bus.host().submit_transfer(request).has_value(), valid);
            }
        }
    }
}

TEST_F(sim_bus_test, iso_short_empty_closed_and_halted_never_retry_or_stall)
{
    const usb::endpoint_address ep{0x81U};
    std::array<uint8_t, 3U> data{1U, 2U, 3U};
    std::array<uint8_t, 8U> received{};
    hcd_transfer_request r = request(ep, received, usb::transfer_type::isochronous);
    ASSERT_TRUE(bus.host().submit_transfer(r).has_value());
    ASSERT_EQ(bus.step(), core::error::ok);
    ASSERT_TRUE(bus.host().poll_event(he));
    EXPECT_EQ(he.actual_length, 0U);
    open(ep, usb::transfer_type::isochronous);
    ASSERT_EQ(bus.device().stall_endpoint(ep), core::error::ok);
    ASSERT_EQ(bus.device().submit_transfer(ep, data), core::error::ok);
    ASSERT_TRUE(bus.host().submit_transfer(r).has_value());
    ASSERT_EQ(bus.step(), core::error::ok);
    ASSERT_TRUE(bus.host().poll_event(he));
    EXPECT_EQ(he.status, hcd_transfer_status::completed);
    EXPECT_EQ(he.actual_length, 3U);
    ASSERT_TRUE(bus.device().poll_event(de));
    EXPECT_EQ(de.status, transfer_status::completed);
    ASSERT_EQ(bus.device().submit_transfer(ep, {}), core::error::ok);
    ASSERT_TRUE(bus.host().submit_transfer(r).has_value());
    ASSERT_EQ(bus.step(), core::error::ok);
    ASSERT_TRUE(bus.host().poll_event(he));
    ASSERT_TRUE(bus.device().poll_event(de));
    EXPECT_EQ(he.actual_length, 0U);
    EXPECT_EQ(de.actual_length, 0U);
}
