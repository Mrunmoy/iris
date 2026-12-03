// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_conformance_ch9_sim.cpp
/// @brief End-to-end USB 2.0 packet, framework, and enumeration conformance over sim_bus.
/// @note Requirements (docs/SPEC_TRACEABILITY.md): USB-PKT-001, USB-PKT-002, USB-PKT-005,
///       USB-XFER-006, USB-CH9-001, USB-CH9-002, USB-CH9-003, USB-HOST-001.
///       Spec: USB-2.0 (`usb_20.pdf`) §5.9.2, §7.1.7.3, §7.1.7.5, §8.3.1–§8.3.5, §8.5.1,
///       §9.1.1, §9.2.6.3, §9.2.7, §9.4.

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/core/time.hpp"
#include "iris/device/descriptor_provider.hpp"
#include "iris/device/device_stack.hpp"
#include "iris/device/device_state.hpp"
#include "iris/host/class_driver.hpp"
#include "iris/host/host_listener.hpp"
#include "iris/host/host_stack.hpp"
#include "iris/pal/device_controller.hpp"
#include "iris/pal/host_controller.hpp"
#include "iris/pal/mock/manual_clock.hpp"
#include "iris/pal/monotonic_clock.hpp"
#include "iris/pal/sim/sim_bus.hpp"
#include "iris/usb/ch9.hpp"
#include "iris/usb/crc.hpp"
#include "iris/usb/descriptors.hpp"
#include "iris/usb/isoc.hpp"
#include "iris/usb/packet.hpp"
#include "iris/usb/types.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace
{

using iris::core::error;
using iris::core::result;
using iris::core::timestamp_us;
using iris::device::descriptor_provider;
using iris::device::device_stack;
using iris::device::device_state;
using iris::host::class_driver;
using iris::host::device_attach_state;
using iris::host::host_listener;
using iris::host::host_stack;
using iris::host::host_stack_core;
using iris::host::interface_binding;
using iris::pal::dcd_capabilities;
using iris::pal::dcd_endpoint_config;
using iris::pal::dcd_event;
using iris::pal::device_controller;
using iris::pal::hcd_capabilities;
using iris::pal::hcd_event;
using iris::pal::hcd_event_type;
using iris::pal::hcd_transfer_handle;
using iris::pal::hcd_transfer_request;
using iris::pal::hcd_transfer_status;
using iris::pal::host_controller;
using iris::pal::monotonic_clock;
using iris::pal::mock::manual_clock;
using iris::pal::sim::sim_bus;
using iris::usb::configuration_descriptor;
using iris::usb::device_descriptor;
using iris::usb::endpoint_address;
using iris::usb::endpoint_descriptor;
using iris::usb::interface_descriptor;
using iris::usb::isoc_data_pid;
using iris::usb::pid;
using iris::usb::setup_packet;
using iris::usb::speed;
using iris::usb::token_packet;
using iris::usb::transfer_type;

namespace ch9 = iris::usb::ch9;

using bus_type = sim_bus<8U, 8U, 32U>;
using device_stack_type = device_stack<4U, 4U, 256U>;
using host_stack_type = host_stack<4U>;

constexpr endpoint_address k_ep0_out{0x00U};
constexpr endpoint_address k_ep1_out{0x01U};
constexpr endpoint_address k_ep1_in{0x81U};
constexpr uint8_t k_configuration_value = 1U;
constexpr uint16_t k_ep0_mps = 64U;
constexpr uint16_t k_bulk_mps = 64U;
constexpr uint16_t k_vendor_id = 0x1209U;
constexpr uint16_t k_product_id = 0x0C09U;
constexpr uint8_t k_interface_class = 0xFFU;
constexpr uint8_t k_interface_sub_class = 0x01U;
constexpr uint8_t k_interface_protocol = 0x02U;
constexpr size_t k_configuration_bytes = 32U;
constexpr uint8_t k_manual_address = 9U;

// USB-2.0 §9.4 Table 9-2: bmRequestType values for standard requests.
constexpr uint8_t k_out_device = 0x00U;
constexpr uint8_t k_out_endpoint = 0x02U;
constexpr uint8_t k_in_device = 0x80U;
constexpr uint8_t k_in_interface = 0x81U;
constexpr uint8_t k_in_endpoint = 0x82U;

/// Simulated time advanced per pump iteration: one high-speed microframe, so every
/// timing assertion below is resolved to 125 µs.
constexpr timestamp_us k_tick_us = 125U;

// ── descriptors ──────────────────────────────────────────────

[[nodiscard]] std::array<uint8_t, device_descriptor::k_size> make_device_bytes()
{
    // USB-2.0 §9.6.1 Table 9-8.
    device_descriptor desc{};
    desc.bcd_usb = 0x0200U;
    desc.b_max_packet_size0 = static_cast<uint8_t>(k_ep0_mps);
    desc.id_vendor = k_vendor_id;
    desc.id_product = k_product_id;
    desc.bcd_device = 0x0100U;
    desc.b_num_configurations = 1U;
    std::array<uint8_t, device_descriptor::k_size> bytes{};
    EXPECT_EQ(desc.encode(bytes), error::ok);
    return bytes;
}

[[nodiscard]] std::array<uint8_t, k_configuration_bytes> make_configuration_bytes()
{
    // USB-2.0 §9.6.3 Table 9-10: self-powered, remote-wakeup-capable configuration with one
    // vendor interface (Table 9-12) and a bulk OUT/IN pair (Table 9-13).
    std::array<uint8_t, k_configuration_bytes> bytes{};
    configuration_descriptor config{};
    config.w_total_length = static_cast<uint16_t>(k_configuration_bytes);
    config.b_num_interfaces = 1U;
    config.b_configuration_value = k_configuration_value;
    config.bm_attributes =
        static_cast<uint8_t>(ch9::k_configuration_required | ch9::k_configuration_self_powered |
                             ch9::k_configuration_remote_wakeup);
    config.b_max_power = 0U;
    EXPECT_EQ(config.encode(bytes), error::ok);

    interface_descriptor iface{};
    iface.b_interface_number = 0U;
    iface.b_num_endpoints = 2U;
    iface.b_interface_class = k_interface_class;
    iface.b_interface_sub_class = k_interface_sub_class;
    iface.b_interface_protocol = k_interface_protocol;
    EXPECT_EQ(iface.encode(std::span<uint8_t>{bytes}.subspan(9U)), error::ok);

    endpoint_descriptor ep_out{};
    ep_out.b_endpoint_address = k_ep1_out.raw();
    ep_out.bm_attributes = static_cast<uint8_t>(transfer_type::bulk);
    ep_out.w_max_packet_size = k_bulk_mps;
    EXPECT_EQ(ep_out.encode(std::span<uint8_t>{bytes}.subspan(18U)), error::ok);

    endpoint_descriptor ep_in{};
    ep_in.b_endpoint_address = k_ep1_in.raw();
    ep_in.bm_attributes = static_cast<uint8_t>(transfer_type::bulk);
    ep_in.w_max_packet_size = k_bulk_mps;
    EXPECT_EQ(ep_in.encode(std::span<uint8_t>{bytes}.subspan(25U)), error::ok);
    return bytes;
}

constexpr std::array<dcd_endpoint_config, 2U> k_endpoints{
    dcd_endpoint_config{k_ep1_out, transfer_type::bulk, k_bulk_mps, 1U, 0U},
    dcd_endpoint_config{k_ep1_in, transfer_type::bulk, k_bulk_mps, 1U, 0U}};

class encoded_descriptors final : public descriptor_provider
{
public:
    [[nodiscard]] result<std::span<const uint8_t>>
    descriptor(const uint8_t type, const uint8_t index, const uint16_t /*language_id*/,
               const speed /*bus_speed*/) const noexcept override
    {
        if (type == ch9::k_descriptor_device && index == 0U)
        {
            return std::span<const uint8_t>{m_device};
        }
        if (type == ch9::k_descriptor_configuration && index == 0U)
        {
            return std::span<const uint8_t>{m_configuration};
        }
        return error::not_found;
    }

    [[nodiscard]] result<uint8_t>
    interface_count(const uint8_t configuration_value) const noexcept override
    {
        return configuration_value == k_configuration_value ? result<uint8_t>{uint8_t{1U}}
                                                            : result<uint8_t>{error::not_found};
    }

    [[nodiscard]] result<std::span<const dcd_endpoint_config>>
    endpoints(const uint8_t configuration_value, const uint8_t interface_number,
              const uint8_t alternate_setting, const speed /*bus_speed*/) const noexcept override
    {
        if (configuration_value == k_configuration_value && interface_number == 0U &&
            alternate_setting == 0U)
        {
            return std::span<const dcd_endpoint_config>{k_endpoints};
        }
        return error::not_found;
    }

    [[nodiscard]] bool self_powered(const uint8_t /*configuration_value*/) const noexcept override
    {
        return true;
    }

    [[nodiscard]] bool
    remote_wakeup_supported(const uint8_t /*configuration_value*/) const noexcept override
    {
        return true;
    }

private:
    std::array<uint8_t, device_descriptor::k_size> m_device{make_device_bytes()};
    std::array<uint8_t, k_configuration_bytes> m_configuration{make_configuration_bytes()};
};

// ── controller taps ──────────────────────────────────────────

/// Forwards to the simulated DCD but advertises remote-wakeup signalling, so the stack
/// exposes DEVICE_REMOTE_WAKEUP (USB-2.0 §9.2.5.2) to the host.
class wakeup_capable_device final : public device_controller
{
public:
    explicit wakeup_capable_device(device_controller& inner) noexcept
        : m_inner(inner)
    {
    }

    [[nodiscard]] error init() noexcept override
    {
        return m_inner.init();
    }
    [[nodiscard]] error connect() noexcept override
    {
        return m_inner.connect();
    }
    [[nodiscard]] error disconnect() noexcept override
    {
        return m_inner.disconnect();
    }
    [[nodiscard]] dcd_capabilities capabilities() const noexcept override
    {
        dcd_capabilities caps = m_inner.capabilities();
        caps.remote_wakeup = true;
        return caps;
    }
    [[nodiscard]] error set_address(const uint8_t address) noexcept override
    {
        return m_inner.set_address(address);
    }
    [[nodiscard]] error open_endpoint(const dcd_endpoint_config& config) noexcept override
    {
        return m_inner.open_endpoint(config);
    }
    [[nodiscard]] error close_endpoint(const endpoint_address address) noexcept override
    {
        return m_inner.close_endpoint(address);
    }
    [[nodiscard]] error submit_transfer(const endpoint_address address,
                                        const std::span<uint8_t> buffer) noexcept override
    {
        return m_inner.submit_transfer(address, buffer);
    }
    [[nodiscard]] error stall_endpoint(const endpoint_address address) noexcept override
    {
        return m_inner.stall_endpoint(address);
    }
    [[nodiscard]] error clear_stall(const endpoint_address address) noexcept override
    {
        return m_inner.clear_stall(address);
    }
    [[nodiscard]] error remote_wakeup() noexcept override
    {
        return m_inner.remote_wakeup();
    }
    [[nodiscard]] bool poll_event(dcd_event& event) noexcept override
    {
        return m_inner.poll_event(event);
    }

private:
    device_controller& m_inner;
};

/// One host transfer as observed on the HCD boundary.
struct observed_submission
{
    hcd_transfer_handle handle{};
    uint8_t device_address{0U};
    endpoint_address endpoint{};
    std::optional<setup_packet> setup{};
    timestamp_us submitted_at_us{0U};
    std::optional<timestamp_us> completed_at_us{};
    hcd_transfer_status status{hcd_transfer_status::completed};
};

/// Forwards to the simulated HCD and timestamps every request, reset and event so the
/// enumeration timing (§7.1.7.3, §7.1.7.5, §9.2.6.3) can be checked from outside the host.
class recording_host final : public host_controller
{
public:
    recording_host(host_controller& inner, const monotonic_clock& clock) noexcept
        : m_inner(inner)
        , m_clock(clock)
    {
    }

    [[nodiscard]] error init() noexcept override
    {
        return m_inner.init();
    }
    [[nodiscard]] hcd_capabilities capabilities() const noexcept override
    {
        return m_inner.capabilities();
    }
    [[nodiscard]] error set_port_power(const uint8_t port, const bool on) noexcept override
    {
        return m_inner.set_port_power(port, on);
    }
    [[nodiscard]] error reset_port(const uint8_t port) noexcept override
    {
        reset_requested_at_us.push_back(m_clock.now_us());
        return m_inner.reset_port(port);
    }
    [[nodiscard]] result<hcd_transfer_handle>
    submit_transfer(const hcd_transfer_request& request) noexcept override
    {
        const result<hcd_transfer_handle> handle = m_inner.submit_transfer(request);
        if (handle.has_value())
        {
            observed_submission entry{};
            entry.handle = handle.value();
            entry.device_address = request.device_address;
            entry.endpoint = request.endpoint;
            if (request.setup != nullptr)
            {
                entry.setup = *request.setup;
            }
            entry.submitted_at_us = m_clock.now_us();
            submissions.push_back(entry);
        }
        return handle;
    }
    [[nodiscard]] error cancel_transfer(const hcd_transfer_handle handle) noexcept override
    {
        return m_inner.cancel_transfer(handle);
    }
    [[nodiscard]] uint16_t frame_number() const noexcept override
    {
        return m_inner.frame_number();
    }
    [[nodiscard]] bool poll_event(hcd_event& event) noexcept override
    {
        if (!m_inner.poll_event(event))
        {
            return false;
        }
        const timestamp_us now = m_clock.now_us();
        switch (event.type)
        {
            case hcd_event_type::port_connected: connected_at_us.push_back(now); break;
            case hcd_event_type::port_reset_complete: reset_completed_at_us.push_back(now); break;
            case hcd_event_type::transfer_complete:
                // Handles are slot identifiers and get reused, so match the newest open entry.
                for (auto it = submissions.rbegin(); it != submissions.rend(); ++it)
                {
                    if (it->handle == event.handle && !it->completed_at_us.has_value())
                    {
                        it->completed_at_us = now;
                        it->status = event.status;
                        break;
                    }
                }
                break;
            default: break;
        }
        return true;
    }

    std::vector<observed_submission> submissions{};
    std::vector<timestamp_us> connected_at_us{};
    std::vector<timestamp_us> reset_requested_at_us{};
    std::vector<timestamp_us> reset_completed_at_us{};

private:
    host_controller& m_inner;
    const monotonic_clock& m_clock;
};

// ── host-side observers ──────────────────────────────────────

class recording_listener final : public host_listener
{
public:
    void on_device_state(const uint8_t /*root_port*/, const uint8_t /*address*/,
                         const device_attach_state state, const speed /*speed*/) noexcept override
    {
        states.push_back(state);
    }

    void on_enumeration_failed(const uint8_t /*root_port*/, const error reason) noexcept override
    {
        failure = reason;
    }

    std::vector<device_attach_state> states{};
    error failure{error::ok};
};

class recording_class_driver final : public class_driver
{
public:
    [[nodiscard]] error on_bound(const interface_binding& binding) noexcept override
    {
        bound.push_back(binding);
        return error::ok;
    }

    void on_unbound(const interface_binding& binding) noexcept override
    {
        unbound.push_back(binding);
    }

    std::vector<interface_binding> bound{};
    std::vector<interface_binding> unbound{};
};

[[nodiscard]] bool is_standard(const observed_submission& entry, const uint8_t request) noexcept
{
    return entry.setup.has_value() && (entry.setup->bm_request_type & 0x60U) == 0U &&
           entry.setup->b_request == request;
}

// ── fixture ──────────────────────────────────────────────────

/// A real host_stack and a real device_stack wired back to back through sim_bus.
class ConformanceCh9 : public ::testing::Test
{
protected:
    void SetUp() override
    {
        host.set_listener(&listener);
        ASSERT_EQ(host.register_class_driver(k_interface_class, k_interface_sub_class,
                                             k_interface_protocol, driver),
                  error::ok);
    }

    /// One cooperative scheduling round: host, bus, device, host, then one microframe.
    [[nodiscard]] error round(const bool run_host) noexcept
    {
        if (run_host)
        {
            const error err = host.poll();
            if (err != error::ok)
            {
                return err;
            }
        }
        const error step_err = bus.step();
        if (step_err != error::ok && step_err != error::queue_full)
        {
            return step_err;
        }
        const error device_err = device.poll();
        if (device_err != error::ok)
        {
            return device_err;
        }
        if (run_host)
        {
            const error err = host.poll();
            if (err != error::ok)
            {
                return err;
            }
        }
        clock.advance_us(k_tick_us);
        return error::ok;
    }

    template <typename Predicate>
    [[nodiscard]] error pump_until(Predicate done, const size_t max_rounds = 4000U) noexcept
    {
        for (size_t i = 0U; i < max_rounds; ++i)
        {
            if (done())
            {
                return error::ok;
            }
            const error err = round(true);
            if (err != error::ok)
            {
                return err;
            }
        }
        return done() ? error::ok : error::timeout;
    }

    [[nodiscard]] bool both_configured() const noexcept
    {
        return host.state_on_port(1U) == device_attach_state::configured &&
               device.state() == device_state::configured;
    }

    /// Start both stacks and let the host enumerate the device.
    [[nodiscard]] error enumerate() noexcept
    {
        error err = device.start();
        if (err != error::ok)
        {
            return err;
        }
        err = host.start();
        if (err != error::ok)
        {
            return err;
        }
        return pump_until([this]() noexcept { return both_configured(); });
    }

    /// Issue one control transfer directly on the HCD (bypassing host_stack, which owns no
    /// public control API) and drive the bus until its completion event arrives.
    [[nodiscard]] result<hcd_transfer_status> control(const setup_packet& request,
                                                      const std::span<uint8_t> data,
                                                      const uint8_t address) noexcept
    {
        m_setup = request;
        hcd_transfer_request req{};
        req.device_address = address;
        req.endpoint = k_ep0_out;
        req.type = transfer_type::control;
        req.device_speed = speed::full;
        req.max_packet_size = k_ep0_mps;
        req.root_port = 1U;
        req.setup = &m_setup;
        req.buffer = data;
        return transfer(req);
    }

    [[nodiscard]] result<hcd_transfer_status> bulk(const endpoint_address endpoint,
                                                   const std::span<uint8_t> data) noexcept
    {
        hcd_transfer_request req{};
        req.device_address = device.address();
        req.endpoint = endpoint;
        req.type = transfer_type::bulk;
        req.device_speed = speed::full;
        req.max_packet_size = k_bulk_mps;
        req.root_port = 1U;
        req.buffer = data;
        return transfer(req);
    }

    [[nodiscard]] result<hcd_transfer_status> transfer(const hcd_transfer_request& req) noexcept
    {
        const result<hcd_transfer_handle> handle = tap.submit_transfer(req);
        if (!handle.has_value())
        {
            return handle.err();
        }
        for (size_t i = 0U; i < 256U; ++i)
        {
            const error err = round(false);
            if (err != error::ok)
            {
                return err;
            }
            hcd_event event{};
            while (tap.poll_event(event))
            {
                if (event.type == hcd_event_type::transfer_complete &&
                    event.handle == handle.value())
                {
                    last_actual = event.actual_length;
                    return event.status;
                }
            }
        }
        return error::timeout;
    }

    /// GET_STATUS (§9.4.5) returning the two-byte little-endian status word.
    [[nodiscard]] result<uint16_t> get_status(const uint8_t bm_request_type,
                                              const uint16_t w_index) noexcept
    {
        std::array<uint8_t, 2U> status{0xEEU, 0xEEU};
        const result<hcd_transfer_status> outcome =
            control({bm_request_type, ch9::k_request_get_status, 0U, w_index, 2U}, status,
                    device.address());
        if (!outcome.has_value())
        {
            return outcome.err();
        }
        if (outcome.value() != hcd_transfer_status::completed)
        {
            return error::stall;
        }
        if (last_actual != 2U)
        {
            return error::invalid_length;
        }
        return static_cast<uint16_t>(status[0] | (status[1] << 8U));
    }

    bus_type bus{speed::full, speed::full};
    encoded_descriptors descriptors{};
    wakeup_capable_device device_controller_tap{bus.device()};
    device_stack_type device{device_controller_tap, descriptors};
    manual_clock clock{};
    recording_host tap{bus.host(), clock};
    host_stack_type host{tap, clock};
    recording_listener listener{};
    recording_class_driver driver{};
    uint32_t last_actual{0U};

private:
    setup_packet m_setup{};
};

} // namespace

// ── USB-PKT-001: PID encoding ────────────────────────────────

// USB-2.0 §8.3.1, Table 8-1: every assigned PID round-trips with PID[7:4] = ~PID[3:0], and a
// packet whose check field does not complement the type field is discarded.
TEST(ConformancePacket, USB_PKT_001_AllFifteenPidsEncodeDecodeAndRejectBadCheck)
{
    struct table_row
    {
        pid type;
        uint8_t nibble;
    };
    // Values transcribed from USB-2.0 Table 8-1 (usb_20.pdf printed p.196).
    constexpr std::array<table_row, 15U> k_table_8_1{{
        {pid::out, 0b0001U},
        {pid::in, 0b1001U},
        {pid::sof, 0b0101U},
        {pid::setup, 0b1101U},
        {pid::data0, 0b0011U},
        {pid::data1, 0b1011U},
        {pid::data2, 0b0111U},
        {pid::mdata, 0b1111U},
        {pid::ack, 0b0010U},
        {pid::nak, 0b1010U},
        {pid::stall, 0b1110U},
        {pid::nyet, 0b0110U},
        {pid::pre_err, 0b1100U},
        {pid::split, 0b1000U},
        {pid::ping, 0b0100U},
    }};

    std::array<bool, 16U> seen{};
    for (const table_row& row : k_table_8_1)
    {
        const uint8_t wire = iris::usb::encode_pid_byte(row.type);
        EXPECT_EQ(wire & 0x0FU, row.nibble);
        EXPECT_EQ((wire >> 4U) & 0x0FU, (~row.nibble) & 0x0FU);
        EXPECT_FALSE(seen[row.nibble]) << "duplicate PID nibble " << int{row.nibble};
        seen[row.nibble] = true;

        const result<pid> decoded = iris::usb::decode_pid_byte(wire);
        ASSERT_TRUE(decoded.has_value());
        EXPECT_EQ(decoded.value(), row.type);

        // Any single-bit error breaks the complement relation and must be discarded.
        for (uint8_t bit = 0U; bit < 8U; ++bit)
        {
            const auto corrupted = static_cast<uint8_t>(wire ^ (1U << bit));
            EXPECT_EQ(iris::usb::decode_pid_byte(corrupted).err(), error::malformed)
                << "pid=" << int{row.nibble} << " bit=" << int{bit};
        }
    }
    // Reserved 0000B (and its complement-valid encoding 0xF0) is never accepted.
    EXPECT_FALSE(seen[0U]);
    EXPECT_EQ(iris::usb::decode_pid_byte(0xF0U).err(), error::malformed);
    EXPECT_EQ(iris::usb::decode_pid_byte(0x00U).err(), error::malformed);
    EXPECT_EQ(iris::usb::decode_pid_byte(0xFFU).err(), error::malformed);
}

// ── USB-PKT-002: token and SOF CRC5 ──────────────────────────

// USB-2.0 §8.3.2.1–§8.3.2.2, §8.3.3, §8.3.5.1: OUT/IN/SETUP/PING carry ADDR (7 bit) and ENDP
// (4 bit) protected by CRC5; SOF carries an 11-bit frame number. Single-bit corruption of any
// transmitted bit must be detected.
TEST(ConformancePacket, USB_PKT_002_TokenAndSofCrc5RoundTripAndSingleBitRejection)
{
    constexpr std::array<pid, 4U> k_tokens{pid::out, pid::in, pid::setup, pid::ping};
    constexpr std::array<uint8_t, 5U> k_addresses{0U, 1U, 0x2AU, 0x55U, 127U};
    constexpr std::array<uint8_t, 4U> k_endpoints{0U, 1U, 0x0AU, 15U};

    for (const pid type : k_tokens)
    {
        for (const uint8_t address : k_addresses)
        {
            for (const uint8_t endpoint : k_endpoints)
            {
                std::array<uint8_t, 3U> wire{};
                ASSERT_EQ(iris::usb::encode_token({type, address, endpoint}, wire), error::ok);
                EXPECT_EQ(wire[0], iris::usb::encode_pid_byte(type));

                // §8.3.5.1: the 16 bits after the PID hold the 11-bit field plus its CRC5.
                const auto field_with_crc = static_cast<uint16_t>(wire[1] | (wire[2] << 8U));
                EXPECT_EQ(field_with_crc & 0x7FFU, iris::usb::token_field(address, endpoint));
                EXPECT_TRUE(iris::usb::check_crc5(field_with_crc));

                const result<token_packet> decoded = iris::usb::decode_token(wire);
                ASSERT_TRUE(decoded.has_value());
                EXPECT_EQ(decoded.value().type, type);
                EXPECT_EQ(decoded.value().address, address);
                EXPECT_EQ(decoded.value().endpoint, endpoint);

                for (size_t bit = 0U; bit < 24U; ++bit)
                {
                    std::array<uint8_t, 3U> bad = wire;
                    bad[bit / 8U] = static_cast<uint8_t>(bad[bit / 8U] ^ (1U << (bit % 8U)));
                    EXPECT_FALSE(iris::usb::decode_token(bad).has_value())
                        << "address=" << int{address} << " endpoint=" << int{endpoint}
                        << " bit=" << bit;
                }
            }
        }
    }

    // §8.3.2.1: ADDR is 7 bits, ENDP is 4 bits; non-token PIDs cannot form a token.
    std::array<uint8_t, 3U> wire{};
    EXPECT_EQ(iris::usb::encode_token({pid::out, 128U, 0U}, wire), error::invalid_argument);
    EXPECT_EQ(iris::usb::encode_token({pid::in, 0U, 16U}, wire), error::invalid_argument);
    EXPECT_EQ(iris::usb::encode_token({pid::data0, 1U, 1U}, wire), error::invalid_argument);
    EXPECT_EQ(iris::usb::encode_token({pid::sof, 1U, 1U}, wire), error::invalid_argument);
    std::array<uint8_t, 2U> short_wire{};
    EXPECT_EQ(iris::usb::encode_token({pid::out, 1U, 1U}, short_wire), error::invalid_length);

    // §8.4.3: SOF frame numbers are 11 bits.
    constexpr std::array<uint16_t, 5U> k_frames{0U, 1U, 0x2AAU, 0x555U, 2047U};
    for (const uint16_t frame : k_frames)
    {
        ASSERT_EQ(iris::usb::encode_sof(frame, wire), error::ok);
        EXPECT_EQ(wire[0], iris::usb::encode_pid_byte(pid::sof));
        const result<uint16_t> decoded = iris::usb::decode_sof(wire);
        ASSERT_TRUE(decoded.has_value());
        EXPECT_EQ(decoded.value(), frame);
        // A SOF is not an addressed token and vice versa.
        EXPECT_FALSE(iris::usb::decode_token(wire).has_value());
        for (size_t bit = 0U; bit < 24U; ++bit)
        {
            std::array<uint8_t, 3U> bad = wire;
            bad[bit / 8U] = static_cast<uint8_t>(bad[bit / 8U] ^ (1U << (bit % 8U)));
            EXPECT_FALSE(iris::usb::decode_sof(bad).has_value())
                << "frame=" << frame << " bit=" << bit;
        }
    }
    EXPECT_EQ(iris::usb::encode_sof(2048U, wire), error::invalid_argument);
}

// ── USB-PKT-005: high-speed PING / NYET ──────────────────────

// USB-2.0 §8.5.1, Figure 8-27: after NYET the host must return to PING until the endpoint
// ACKs a PING; PING NAK keeps the host in the PING state; an ACKed OUT/DATA lets the host keep
// sending OUT/DATA.
TEST(ConformancePacket, USB_PKT_005_HighSpeedPingNyetStateTransitions)
{
    iris::usb::hs_ping_state state{};
    EXPECT_FALSE(state.do_ping) << "a fresh pipe starts with OUT/DATA";

    state.on_data_ack();
    EXPECT_FALSE(state.do_ping) << "ACK: endpoint has room for another wMaxPacketSize";

    state.on_nyet();
    EXPECT_TRUE(state.do_ping) << "NYET: data accepted but no room, host must PING";

    for (int i = 0; i < 4; ++i)
    {
        state.on_ping_nak();
        EXPECT_TRUE(state.do_ping) << "PING NAK is not a reason to leave the PING state";
    }

    state.on_ping_ack();
    EXPECT_FALSE(state.do_ping) << "PING ACK: next transaction must be OUT/DATA";

    state.on_data_ack();
    EXPECT_FALSE(state.do_ping);

    state.on_nyet();
    state.on_stall();
    EXPECT_FALSE(state.do_ping) << "STALL retires the pipe; the ping state is reset";

    // §8.5.1: PING is a token carrying ADDR/ENDP and its own PID.
    std::array<uint8_t, 3U> wire{};
    ASSERT_EQ(iris::usb::encode_token({pid::ping, 5U, 2U}, wire), error::ok);
    const result<token_packet> decoded = iris::usb::decode_token(wire);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded.value().type, pid::ping);
    EXPECT_EQ(iris::usb::encode_pid_byte(pid::nyet) & 0x0FU, 0b0110U);
}

// USB-2.0 §8.5.1.1: a NAK to OUT/DATA, or a timeout after the data phase, must also return the
// host to the PING state.
TEST(ConformancePacket, USB_PKT_005_OutDataNakAndTimeoutReturnToPing)
{
    iris::usb::hs_ping_state state{};
    EXPECT_FALSE(state.do_ping);

    state.on_data_nak();
    EXPECT_TRUE(state.do_ping);

    state.on_ping_ack();
    EXPECT_FALSE(state.do_ping);

    state.on_data_timeout();
    EXPECT_TRUE(state.do_ping);

    state.on_ping_ack();
    EXPECT_FALSE(state.do_ping);
}

// ── USB-XFER-006: high-bandwidth isochronous PIDs ────────────

// USB-2.0 §5.9.2, Figures 5-11 / 5-12: high-bandwidth isochronous IN uses DATA2/DATA1/DATA0
// counting down to DATA0; OUT uses MDATA for all but the last transaction, which carries
// DATA0/DATA1/DATA2 for 1/2/3 transactions. Isochronous has no handshake and no retry
// (§5.6.4) and is prohibited on low-speed devices (§5.6.4 / §5.9).
TEST(ConformanceTransfers, USB_XFER_006_HighBandwidthIsochronousPidSequences)
{
    struct sequence
    {
        uint8_t transactions;
        std::array<isoc_data_pid, 3U> in;
        std::array<isoc_data_pid, 3U> out;
    };
    constexpr std::array<sequence, 3U> k_sequences{{
        {1U,
         {isoc_data_pid::data0, isoc_data_pid::data0, isoc_data_pid::data0},
         {isoc_data_pid::data0, isoc_data_pid::data0, isoc_data_pid::data0}},
        {2U,
         {isoc_data_pid::data1, isoc_data_pid::data0, isoc_data_pid::data0},
         {isoc_data_pid::mdata, isoc_data_pid::data1, isoc_data_pid::data0}},
        {3U,
         {isoc_data_pid::data2, isoc_data_pid::data1, isoc_data_pid::data0},
         {isoc_data_pid::mdata, isoc_data_pid::mdata, isoc_data_pid::data2}},
    }};

    for (const sequence& seq : k_sequences)
    {
        for (uint8_t index = 0U; index < seq.transactions; ++index)
        {
            const result<isoc_data_pid> in_pid =
                iris::usb::isoc_hs_in_data_pid(seq.transactions, index);
            ASSERT_TRUE(in_pid.has_value());
            EXPECT_EQ(in_pid.value(), seq.in[index])
                << "IN n=" << int{seq.transactions} << " i=" << int{index};

            const result<isoc_data_pid> out_pid =
                iris::usb::isoc_hs_out_data_pid(seq.transactions, index);
            ASSERT_TRUE(out_pid.has_value());
            EXPECT_EQ(out_pid.value(), seq.out[index])
                << "OUT n=" << int{seq.transactions} << " i=" << int{index};
        }
        // The IN sequence always ends on DATA0, which tells the host the microframe is done.
        EXPECT_EQ(seq.in[seq.transactions - 1U], isoc_data_pid::data0);
        // Transaction indices past the advertised count are rejected.
        EXPECT_EQ(iris::usb::isoc_hs_in_data_pid(seq.transactions, seq.transactions).err(),
                  error::invalid_argument);
        EXPECT_EQ(iris::usb::isoc_hs_out_data_pid(seq.transactions, seq.transactions).err(),
                  error::invalid_argument);
    }
    // Table 9-14: 1..3 transactions per microframe only.
    EXPECT_EQ(iris::usb::isoc_hs_in_data_pid(0U, 0U).err(), error::invalid_argument);
    EXPECT_EQ(iris::usb::isoc_hs_in_data_pid(4U, 0U).err(), error::invalid_argument);
    EXPECT_EQ(iris::usb::isoc_hs_out_data_pid(0U, 0U).err(), error::invalid_argument);
    EXPECT_EQ(iris::usb::isoc_hs_out_data_pid(4U, 0U).err(), error::invalid_argument);

    // Wire conversion matches the Table 8-1 data PIDs and passes PID decoding.
    struct wire_row
    {
        isoc_data_pid logical;
        pid on_wire;
    };
    constexpr std::array<wire_row, 4U> k_wire{{{isoc_data_pid::data0, pid::data0},
                                               {isoc_data_pid::data1, pid::data1},
                                               {isoc_data_pid::data2, pid::data2},
                                               {isoc_data_pid::mdata, pid::mdata}}};
    for (const wire_row& row : k_wire)
    {
        const uint8_t nibble = iris::usb::to_wire_pid(row.logical);
        EXPECT_EQ(nibble, static_cast<uint8_t>(row.on_wire));
        const result<pid> decoded =
            iris::usb::decode_pid_byte(iris::usb::encode_pid_byte(static_cast<pid>(nibble)));
        ASSERT_TRUE(decoded.has_value());
        EXPECT_EQ(decoded.value(), row.on_wire);
    }

    // §5.6.4 / §8.5.5: full-speed isochronous is always DATA0, with no handshake or retry.
    EXPECT_EQ(iris::usb::isoc_fs_data_pid(), isoc_data_pid::data0);
    EXPECT_FALSE(iris::usb::isoc_uses_handshake());
    EXPECT_FALSE(iris::usb::isoc_allows_retry());
    const iris::usb::isoc_completion failed =
        iris::usb::make_isoc_completion(isoc_data_pid::data1, 100U, false);
    EXPECT_EQ(failed.type, transfer_type::isochronous);
    EXPECT_FALSE(failed.success);
    EXPECT_TRUE(iris::usb::isoc_allowed_on_speed(speed::full));
    EXPECT_TRUE(iris::usb::isoc_allowed_on_speed(speed::high));
    EXPECT_FALSE(iris::usb::isoc_allowed_on_speed(speed::low));
}

// ── USB-HOST-001 / USB-CH9-002: end-to-end enumeration ───────

// USB-2.0 §7.1.7.3 (100 ms attach debounce), §7.1.7.5 (≥10 ms reset recovery), §9.1.2 and
// §5.5.3 (first 8 bytes of the Device Descriptor learn bMaxPacketSize0), §9.4.6 and §9.2.6.3
// (SET_ADDRESS completes at Status; 2 ms recovery before the new address is used), §9.4.7
// (SET_CONFIGURATION), and host class-driver binding.
TEST_F(ConformanceCh9, USB_HOST_001_EnumeratesRealDeviceStackAndBindsDriver)
{
    ASSERT_EQ(enumerate(), error::ok);
    EXPECT_EQ(listener.failure, error::ok);

    // §7.1.7.3: no reset before the 100 ms debounce interval has elapsed since attach.
    ASSERT_EQ(tap.connected_at_us.size(), 1U);
    ASSERT_EQ(tap.reset_requested_at_us.size(), 1U);
    ASSERT_EQ(tap.reset_completed_at_us.size(), 1U);
    EXPECT_GE(tap.reset_requested_at_us[0] - tap.connected_at_us[0],
              host_stack_core::k_attach_debounce_us);
    EXPECT_GE(host_stack_core::k_attach_debounce_us, timestamp_us{100'000U});

    // §7.1.7.5: ≥10 ms reset recovery before the first SETUP.
    ASSERT_FALSE(tap.submissions.empty());
    EXPECT_GE(tap.submissions[0].submitted_at_us - tap.reset_completed_at_us[0],
              timestamp_us{10'000U});

    // §9.1.2 / §5.5.3: first request is an 8-byte GET_DESCRIPTOR(DEVICE) at the default address.
    const observed_submission& first = tap.submissions[0];
    ASSERT_TRUE(is_standard(first, ch9::k_request_get_descriptor));
    EXPECT_EQ(first.device_address, 0U);
    EXPECT_EQ(first.setup->bm_request_type, k_in_device);
    EXPECT_EQ(first.setup->w_value >> 8U, ch9::k_descriptor_device);
    EXPECT_EQ(first.setup->w_length, 8U);

    // §9.4.6: a unique non-zero address 1..127, sent to the default address.
    size_t set_address_index = tap.submissions.size();
    for (size_t i = 0U; i < tap.submissions.size(); ++i)
    {
        if (is_standard(tap.submissions[i], ch9::k_request_set_address))
        {
            set_address_index = i;
            break;
        }
    }
    ASSERT_LT(set_address_index, tap.submissions.size());
    const observed_submission& set_address = tap.submissions[set_address_index];
    const uint16_t assigned = set_address.setup->w_value;
    EXPECT_EQ(set_address.device_address, 0U);
    EXPECT_EQ(set_address.setup->bm_request_type, k_out_device);
    EXPECT_EQ(set_address.setup->w_length, 0U);
    EXPECT_GE(assigned, 1U);
    EXPECT_LE(assigned, 127U);
    ASSERT_TRUE(set_address.completed_at_us.has_value());
    EXPECT_EQ(set_address.status, hcd_transfer_status::completed);

    // §9.2.6.3: the host allows ≥2 ms recovery and then never talks to address 0 again.
    ASSERT_LT(set_address_index + 1U, tap.submissions.size());
    const observed_submission& after = tap.submissions[set_address_index + 1U];
    EXPECT_EQ(after.device_address, assigned);
    EXPECT_GE(after.submitted_at_us - *set_address.completed_at_us,
              host_stack_core::k_set_address_recovery_us);
    EXPECT_GE(host_stack_core::k_set_address_recovery_us, timestamp_us{2'000U});
    for (size_t i = set_address_index + 1U; i < tap.submissions.size(); ++i)
    {
        EXPECT_EQ(tap.submissions[i].device_address, assigned) << "submission " << i;
    }

    // The full Device and Configuration descriptors are read at the new address, then
    // SET_CONFIGURATION selects the advertised configuration value.
    bool read_full_device = false;
    bool read_config_header = false;
    bool read_config_total = false;
    bool set_config = false;
    for (size_t i = set_address_index + 1U; i < tap.submissions.size(); ++i)
    {
        const observed_submission& entry = tap.submissions[i];
        EXPECT_EQ(entry.status, hcd_transfer_status::completed) << "submission " << i;
        if (is_standard(entry, ch9::k_request_get_descriptor))
        {
            const uint8_t type = static_cast<uint8_t>(entry.setup->w_value >> 8U);
            if (type == ch9::k_descriptor_device && entry.setup->w_length == 18U)
            {
                read_full_device = true;
            }
            if (type == ch9::k_descriptor_configuration && entry.setup->w_length == 9U)
            {
                read_config_header = true;
            }
            if (type == ch9::k_descriptor_configuration &&
                entry.setup->w_length == k_configuration_bytes)
            {
                read_config_total = true;
            }
        }
        if (is_standard(entry, ch9::k_request_set_configuration))
        {
            EXPECT_EQ(entry.setup->w_value, k_configuration_value);
            set_config = true;
        }
    }
    EXPECT_TRUE(read_full_device);
    EXPECT_TRUE(read_config_header);
    EXPECT_TRUE(read_config_total);
    EXPECT_TRUE(set_config);

    // Both ends agree on the outcome (§9.1.1.5).
    EXPECT_EQ(device.state(), device_state::configured);
    EXPECT_EQ(device.configuration(), k_configuration_value);
    EXPECT_EQ(device.address(), assigned);
    EXPECT_EQ(bus.device().address(), assigned);
    EXPECT_EQ(host.address_on_port(1U), assigned);
    EXPECT_EQ(host.state_on_port(1U), device_attach_state::configured);
    const std::vector<device_attach_state> expected_states{
        device_attach_state::attached, device_attach_state::defaulted,
        device_attach_state::addressed, device_attach_state::configured};
    EXPECT_EQ(listener.states, expected_states);

    // Class driver bound exactly once to the matching alternate setting 0 interface.
    ASSERT_EQ(driver.bound.size(), 1U);
    const interface_binding& binding = driver.bound[0];
    EXPECT_EQ(binding.device_address, assigned);
    EXPECT_EQ(binding.configuration_value, k_configuration_value);
    EXPECT_EQ(binding.interface_number, 0U);
    EXPECT_EQ(binding.alternate_setting, 0U);
    EXPECT_EQ(binding.interface_class, k_interface_class);
    EXPECT_EQ(binding.interface_sub_class, k_interface_sub_class);
    EXPECT_EQ(binding.interface_protocol, k_interface_protocol);
    EXPECT_EQ(binding.bus_speed, speed::full);
    EXPECT_TRUE(driver.unbound.empty());
}

// ── USB-CH9-001 / USB-CH9-002: device state machine ──────────

// USB-2.0 §9.1.1 Figure 9-1 and §9.4: Attached → Powered → Default → Address → Configured, with
// the state-dependent request behaviour of §9.4.5 (endpoints other than EP0 are a Request
// Error in Address state), §9.4.2 (GET_CONFIGURATION returns 0 when not configured), §9.4.6
// (address applies after Status), and §9.4.7 (SET_CONFIGURATION(0) returns to Address).
TEST_F(ConformanceCh9, USB_CH9_001_VisibleStatesAndStateDependentRequests)
{
    ASSERT_EQ(device.start(), error::ok);
    EXPECT_EQ(device.state(), device_state::attached);

    // Drive the bus by hand so each state is observable.
    ASSERT_EQ(tap.init(), error::ok);
    ASSERT_EQ(tap.set_port_power(1U, true), error::ok);
    ASSERT_EQ(round(false), error::ok);
    EXPECT_EQ(device.state(), device_state::powered);
    hcd_event event{};
    ASSERT_TRUE(tap.poll_event(event));
    EXPECT_EQ(event.type, hcd_event_type::port_connected);

    ASSERT_EQ(tap.reset_port(1U), error::ok);
    ASSERT_EQ(round(false), error::ok);
    EXPECT_EQ(device.state(), device_state::default_);
    EXPECT_EQ(device.address(), 0U);
    ASSERT_TRUE(tap.poll_event(event));
    EXPECT_EQ(event.type, hcd_event_type::port_reset_complete);

    // Default state: GET_DESCRIPTOR(DEVICE) works at address 0.
    std::array<uint8_t, 18U> device_rx{};
    result<hcd_transfer_status> outcome =
        control({k_in_device, ch9::k_request_get_descriptor,
                 static_cast<uint16_t>(ch9::k_descriptor_device << 8U), 0U, 18U},
                device_rx, 0U);
    ASSERT_TRUE(outcome.has_value());
    EXPECT_EQ(outcome.value(), hcd_transfer_status::completed);
    const result<device_descriptor> decoded = device_descriptor::decode(device_rx);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded.value().id_vendor, k_vendor_id);
    EXPECT_EQ(decoded.value().id_product, k_product_id);

    // §9.4.6: SET_ADDRESS completes its Status stage at address 0, then the new address holds.
    outcome = control({k_out_device, ch9::k_request_set_address, k_manual_address, 0U, 0U}, {}, 0U);
    ASSERT_TRUE(outcome.has_value());
    EXPECT_EQ(outcome.value(), hcd_transfer_status::completed);
    EXPECT_EQ(device.state(), device_state::address);
    EXPECT_EQ(device.address(), k_manual_address);
    EXPECT_EQ(bus.device().address(), k_manual_address);

    // The old default address no longer answers.
    std::array<uint8_t, 2U> status{};
    bus.set_retry_limit(0U);
    outcome = control({k_in_device, ch9::k_request_get_status, 0U, 0U, 2U}, status, 0U);
    ASSERT_TRUE(outcome.has_value());
    EXPECT_EQ(outcome.value(), hcd_transfer_status::timeout);
    bus.set_retry_limit(8U);

    // Address state: GET_CONFIGURATION returns zero (§9.4.2).
    std::array<uint8_t, 1U> config_rx{0xEEU};
    outcome = control({k_in_device, ch9::k_request_get_configuration, 0U, 0U, 1U}, config_rx,
                      k_manual_address);
    ASSERT_TRUE(outcome.has_value());
    EXPECT_EQ(outcome.value(), hcd_transfer_status::completed);
    EXPECT_EQ(config_rx[0], 0U);

    // Address state: GET_STATUS on EP0 is fine, on a non-zero endpoint or any interface it is a
    // Request Error (§9.4.5).
    result<uint16_t> word = get_status(k_in_endpoint, 0x0000U);
    ASSERT_TRUE(word.has_value());
    EXPECT_EQ(word.value(), 0U);
    EXPECT_EQ(get_status(k_in_endpoint, k_ep1_in.raw()).err(), error::stall);
    EXPECT_EQ(get_status(k_in_interface, 0U).err(), error::stall);
    word = get_status(k_in_device, 0U);
    ASSERT_TRUE(word.has_value());
    EXPECT_EQ(word.value() & ch9::k_status_device_self_powered, ch9::k_status_device_self_powered);

    // §9.4.7: SET_CONFIGURATION(1) enters Configured; SET_CONFIGURATION(0) returns to Address.
    outcome =
        control({k_out_device, ch9::k_request_set_configuration, k_configuration_value, 0U, 0U}, {},
                k_manual_address);
    ASSERT_TRUE(outcome.has_value());
    EXPECT_EQ(outcome.value(), hcd_transfer_status::completed);
    EXPECT_EQ(device.state(), device_state::configured);
    outcome = control({k_in_device, ch9::k_request_get_configuration, 0U, 0U, 1U}, config_rx,
                      k_manual_address);
    ASSERT_TRUE(outcome.has_value());
    EXPECT_EQ(config_rx[0], k_configuration_value);

    // A configuration value that does not exist is a Request Error and changes nothing.
    outcome =
        control({k_out_device, ch9::k_request_set_configuration, 7U, 0U, 0U}, {}, k_manual_address);
    ASSERT_TRUE(outcome.has_value());
    EXPECT_EQ(outcome.value(), hcd_transfer_status::stalled);
    EXPECT_EQ(device.state(), device_state::configured);

    outcome =
        control({k_out_device, ch9::k_request_set_configuration, 0U, 0U, 0U}, {}, k_manual_address);
    ASSERT_TRUE(outcome.has_value());
    EXPECT_EQ(outcome.value(), hcd_transfer_status::completed);
    EXPECT_EQ(device.state(), device_state::address);
    EXPECT_EQ(device.configuration(), 0U);
    EXPECT_EQ(get_status(k_in_endpoint, k_ep1_in.raw()).err(), error::stall);

    // §9.1.1.3: a bus reset from any state returns the device to Default at address 0.
    ASSERT_EQ(tap.reset_port(1U), error::ok);
    ASSERT_EQ(round(false), error::ok);
    EXPECT_EQ(device.state(), device_state::default_);
    EXPECT_EQ(device.address(), 0U);
    EXPECT_EQ(bus.device().address(), 0U);
}

// ── USB-CH9-003: standard requests after enumeration ─────────

// USB-2.0 §9.4.1 (CLEAR_FEATURE), §9.4.5 (GET_STATUS, Figures 9-4..9-6), §9.4.9 (SET_FEATURE),
// §9.4.2 / §9.4.4 (GET_CONFIGURATION / GET_INTERFACE), §9.2.7 and §8.5.3.4 (Request Error →
// EP0 STALL that clears on the next SETUP), and §9.4.5 (ClearFeature(ENDPOINT_HALT) resets the
// data toggle to DATA0).
TEST_F(ConformanceCh9, USB_CH9_003_StandardRequestsFeaturesAndEp0Stall)
{
    ASSERT_EQ(enumerate(), error::ok);
    const uint8_t address = device.address();
    ASSERT_NE(address, 0U);

    // Figure 9-4: D0 Self Powered reflects the configuration; remote wakeup is off by default.
    result<uint16_t> word = get_status(k_in_device, 0U);
    ASSERT_TRUE(word.has_value());
    EXPECT_EQ(word.value(), ch9::k_status_device_self_powered);
    EXPECT_FALSE(device.remote_wakeup_enabled());

    // SET_FEATURE / CLEAR_FEATURE(DEVICE_REMOTE_WAKEUP) toggle D1.
    result<hcd_transfer_status> outcome = control(
        {k_out_device, ch9::k_request_set_feature, ch9::k_feature_device_remote_wakeup, 0U, 0U}, {},
        address);
    ASSERT_TRUE(outcome.has_value());
    EXPECT_EQ(outcome.value(), hcd_transfer_status::completed);
    EXPECT_TRUE(device.remote_wakeup_enabled());
    word = get_status(k_in_device, 0U);
    ASSERT_TRUE(word.has_value());
    EXPECT_EQ(word.value(), static_cast<uint16_t>(ch9::k_status_device_self_powered |
                                                  ch9::k_status_device_remote_wakeup));
    outcome = control(
        {k_out_device, ch9::k_request_clear_feature, ch9::k_feature_device_remote_wakeup, 0U, 0U},
        {}, address);
    ASSERT_TRUE(outcome.has_value());
    EXPECT_EQ(outcome.value(), hcd_transfer_status::completed);
    EXPECT_FALSE(device.remote_wakeup_enabled());
    word = get_status(k_in_device, 0U);
    ASSERT_TRUE(word.has_value());
    EXPECT_EQ(word.value(), ch9::k_status_device_self_powered);

    // Figure 9-5: interface status is all reserved zero.
    word = get_status(k_in_interface, 0U);
    ASSERT_TRUE(word.has_value());
    EXPECT_EQ(word.value(), 0U);

    // GET_CONFIGURATION / GET_INTERFACE in Configured state.
    std::array<uint8_t, 1U> one{0xEEU};
    outcome = control({k_in_device, ch9::k_request_get_configuration, 0U, 0U, 1U}, one, address);
    ASSERT_TRUE(outcome.has_value());
    EXPECT_EQ(outcome.value(), hcd_transfer_status::completed);
    EXPECT_EQ(one[0], k_configuration_value);
    one[0] = 0xEEU;
    outcome = control({k_in_interface, ch9::k_request_get_interface, 0U, 0U, 1U}, one, address);
    ASSERT_TRUE(outcome.has_value());
    EXPECT_EQ(outcome.value(), hcd_transfer_status::completed);
    EXPECT_EQ(one[0], 0U);

    // Move one bulk IN packet so the IN pipe toggle is DATA1 before halting.
    std::array<uint8_t, 8U> payload{1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U};
    std::array<uint8_t, 8U> received{};
    ASSERT_EQ(bus.device().submit_transfer(k_ep1_in, payload), error::ok);
    outcome = bulk(k_ep1_in, received);
    ASSERT_TRUE(outcome.has_value());
    EXPECT_EQ(outcome.value(), hcd_transfer_status::completed);
    EXPECT_EQ(received, payload);
    EXPECT_TRUE(bus.host().data_toggle(k_ep1_in));

    // Figure 9-6: SET_FEATURE(ENDPOINT_HALT) sets D0 and the pipe returns STALL.
    word = get_status(k_in_endpoint, k_ep1_in.raw());
    ASSERT_TRUE(word.has_value());
    EXPECT_EQ(word.value(), 0U);
    outcome = control({k_out_endpoint, ch9::k_request_set_feature, ch9::k_feature_endpoint_halt,
                       k_ep1_in.raw(), 0U},
                      {}, address);
    ASSERT_TRUE(outcome.has_value());
    EXPECT_EQ(outcome.value(), hcd_transfer_status::completed);
    word = get_status(k_in_endpoint, k_ep1_in.raw());
    ASSERT_TRUE(word.has_value());
    EXPECT_EQ(word.value(), ch9::k_status_endpoint_halt);
    const result<bool> halted = device.endpoint_halted(k_ep1_in);
    ASSERT_TRUE(halted.has_value());
    EXPECT_TRUE(halted.value());
    outcome = bulk(k_ep1_in, received);
    ASSERT_TRUE(outcome.has_value());
    EXPECT_EQ(outcome.value(), hcd_transfer_status::stalled);

    // §9.4.5: CLEAR_FEATURE(ENDPOINT_HALT) clears D0 and resets the toggle to DATA0.
    outcome = control({k_out_endpoint, ch9::k_request_clear_feature, ch9::k_feature_endpoint_halt,
                       k_ep1_in.raw(), 0U},
                      {}, address);
    ASSERT_TRUE(outcome.has_value());
    EXPECT_EQ(outcome.value(), hcd_transfer_status::completed);
    word = get_status(k_in_endpoint, k_ep1_in.raw());
    ASSERT_TRUE(word.has_value());
    EXPECT_EQ(word.value(), 0U);
    EXPECT_FALSE(bus.host().data_toggle(k_ep1_in));
    EXPECT_FALSE(bus.device().data_toggle(k_ep1_in));
    received = {};
    ASSERT_EQ(bus.device().submit_transfer(k_ep1_in, payload), error::ok);
    outcome = bulk(k_ep1_in, received);
    ASSERT_TRUE(outcome.has_value());
    EXPECT_EQ(outcome.value(), hcd_transfer_status::completed);
    EXPECT_EQ(received, payload);

    // §9.2.7 Request Errors: each one STALLs EP0 and the very next SETUP is serviced normally.
    struct invalid_request
    {
        setup_packet setup;
        const char* why;
    };
    const std::array<invalid_request, 7U> k_invalid{{
        {{k_out_device, ch9::k_request_set_descriptor,
          static_cast<uint16_t>(ch9::k_descriptor_device << 8U), 0U, 0U},
         "SET_DESCRIPTOR is optional and unsupported (§9.4.8)"},
        {{k_in_device, 0xFFU, 0U, 0U, 2U}, "undefined standard bRequest (Table 9-4)"},
        {{k_in_endpoint, ch9::k_request_get_status, 0U, 0x85U, 2U},
         "GET_STATUS for an endpoint that does not exist (§9.4.5)"},
        {{k_in_interface, ch9::k_request_get_status, 0U, 5U, 2U},
         "GET_STATUS for an interface that does not exist (§9.4.5)"},
        {{k_out_device, ch9::k_request_set_feature, ch9::k_feature_test_mode,
          static_cast<uint16_t>(ch9::k_test_j << 8U), 0U},
         "TEST_MODE at full speed (§9.4.9)"},
        {{k_out_device, ch9::k_request_set_feature, 0x00FFU, 0U, 0U},
         "undefined device feature selector (Table 9-6)"},
        {{k_in_device, ch9::k_request_get_descriptor, static_cast<uint16_t>(0x00FFU << 8U), 0U,
          64U},
         "undefined descriptor type"},
    }};
    for (const invalid_request& bad : k_invalid)
    {
        std::array<uint8_t, 64U> data{};
        outcome = control(bad.setup, std::span<uint8_t>{data}.first(bad.setup.w_length), address);
        ASSERT_TRUE(outcome.has_value()) << bad.why;
        EXPECT_EQ(outcome.value(), hcd_transfer_status::stalled) << bad.why;

        word = get_status(k_in_device, 0U);
        ASSERT_TRUE(word.has_value()) << "EP0 did not recover after: " << bad.why;
        EXPECT_EQ(word.value(), ch9::k_status_device_self_powered);
    }
    EXPECT_EQ(device.state(), device_state::configured);
}

// ── USB-CH9-001: detach and driver unbind ────────────────────

// USB-2.0 §9.1.1.1 / §9.1.2: on detach the host must release the device (unbind its drivers,
// free the address) and the device leaves every bus-visible state. Re-attachment enumerates
// from scratch. Also covers the task's USB_DEV_001 alias (device lifecycle).
TEST_F(ConformanceCh9, USB_CH9_001_CleanDisconnectUnbindsDriverAndReenumerates)
{
    ASSERT_EQ(enumerate(), error::ok);
    ASSERT_EQ(driver.bound.size(), 1U);
    const interface_binding first = driver.bound[0];

    ASSERT_EQ(device.stop(), error::ok);
    EXPECT_EQ(device.state(), device_state::detached);
    ASSERT_EQ(pump_until([this]() noexcept
                         { return host.state_on_port(1U) == device_attach_state::detached; }),
              error::ok);

    ASSERT_EQ(driver.unbound.size(), 1U);
    EXPECT_EQ(driver.unbound[0].device_address, first.device_address);
    EXPECT_EQ(driver.unbound[0].interface_number, first.interface_number);
    EXPECT_EQ(driver.unbound[0].alternate_setting, first.alternate_setting);
    EXPECT_EQ(driver.unbound[0].configuration_value, first.configuration_value);
    ASSERT_FALSE(listener.states.empty());
    EXPECT_EQ(listener.states.back(), device_attach_state::detached);
    EXPECT_EQ(host.address_on_port(1U), 0U);
    EXPECT_EQ(device.address(), 0U);
    EXPECT_EQ(device.configuration(), 0U);

    // Re-attach: the full sequence runs again and the driver is bound afresh.
    ASSERT_EQ(device.start(), error::ok);
    ASSERT_EQ(pump_until([this]() noexcept { return both_configured(); }), error::ok);
    ASSERT_EQ(driver.bound.size(), 2U);
    EXPECT_EQ(driver.unbound.size(), 1U);
    EXPECT_EQ(driver.bound[1].interface_class, k_interface_class);
    EXPECT_EQ(driver.bound[1].device_address, device.address());
    EXPECT_EQ(tap.connected_at_us.size(), 2U);
    EXPECT_EQ(tap.reset_requested_at_us.size(), 2U);
    EXPECT_GE(tap.reset_requested_at_us[1] - tap.connected_at_us[1],
              host_stack_core::k_attach_debounce_us);
}

// USB-2.0 §9.1.1.2 / §7.1.7.3: VBUS removal by the host takes the device out of Configured;
// the host reports the port detached and unbinds the driver.
TEST_F(ConformanceCh9, USB_CH9_001_HostPowerOffDetachesBothSides)
{
    ASSERT_EQ(enumerate(), error::ok);
    ASSERT_EQ(driver.bound.size(), 1U);

    ASSERT_EQ(host.stop(), error::ok);
    for (size_t i = 0U; i < 8U; ++i)
    {
        ASSERT_EQ(round(false), error::ok);
    }
    EXPECT_EQ(device.state(), device_state::attached);
    EXPECT_EQ(device.configuration(), 0U);
    EXPECT_EQ(device.address(), 0U);
    EXPECT_EQ(driver.unbound.size(), 1U);
}

// ── USB-CH9-002: SET_ADDRESS recovery boundary ───────────────

// USB-2.0 §9.2.6.3: after the SET_ADDRESS Status stage the device gets 2 ms of recovery; the
// host must not issue a request to the new address any earlier. Checked at microframe
// granularity on the real host/device pair.
TEST_F(ConformanceCh9, USB_CH9_002_SetAddressTwoMillisecondRecoveryEnforced)
{
    ASSERT_EQ(device.start(), error::ok);
    ASSERT_EQ(host.start(), error::ok);

    // Stop the moment SET_ADDRESS completes on the host side.
    const auto set_address_done = [this]() noexcept
    {
        for (const observed_submission& entry : tap.submissions)
        {
            if (is_standard(entry, ch9::k_request_set_address) && entry.completed_at_us.has_value())
            {
                return true;
            }
        }
        return false;
    };
    ASSERT_EQ(pump_until(set_address_done), error::ok);
    const size_t before = tap.submissions.size();
    const observed_submission set_address = tap.submissions.back();
    ASSERT_TRUE(is_standard(set_address, ch9::k_request_set_address));
    const timestamp_us completed = *set_address.completed_at_us;

    // Run until just before the 2 ms window closes: nothing new may be submitted.
    while (clock.now_us() + k_tick_us < completed + host_stack_core::k_set_address_recovery_us)
    {
        ASSERT_EQ(round(true), error::ok);
        EXPECT_EQ(tap.submissions.size(), before) << "request issued inside recovery window";
    }
    // Once the window has elapsed the host continues at the new address.
    ASSERT_EQ(pump_until([this, before]() noexcept { return tap.submissions.size() > before; }),
              error::ok);
    const observed_submission& next = tap.submissions[before];
    EXPECT_EQ(next.device_address, set_address.setup->w_value);
    EXPECT_GE(next.submitted_at_us - completed, timestamp_us{2'000U});
    ASSERT_EQ(pump_until([this]() noexcept { return both_configured(); }), error::ok);
}
