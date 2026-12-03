// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_msc_host_integration.cpp
/// @brief msc_host ↔ bot_device + scsi_block_device end-to-end over sim_bus.
/// @note Spec: USB-MSC-BOT-1.0 §3.1 (Mass Storage Reset), §3.2 (Get Max LUN), §5.3.4 (Reset
///       Recovery), §6.3 (CSW validity), §6.7.2 (Hi STALL handling); USB-MSC-BOOT-1.0 INQUIRY /
///       REQUEST SENSE / READ CAPACITY(10) / READ(10) / WRITE(10); READ CAPACITY(16) (DD-016).

#include "iris/class/msc/bot.hpp"
#include "iris/class/msc/msc_host.hpp"
#include "iris/class/msc/scsi_block.hpp"
#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/device/control_handler.hpp"
#include "iris/device/descriptor_provider.hpp"
#include "iris/device/device_stack.hpp"
#include "iris/host/host_stack.hpp"
#include "iris/pal/mock/manual_clock.hpp"
#include "iris/pal/sim/sim_bus.hpp"
#include "iris/usb/ch9.hpp"
#include "iris/usb/types.hpp"
#include "msc_test_support.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace
{

using iris::core::error;
using iris::core::result;
using iris::host::device_attach_state;
using iris::host::host_stack;
using iris::host::host_stack_core;
using iris::host::interface_binding;
using iris::msc::block_store;
using iris::msc::bot_device;
using iris::msc::bot_endpoint_control;
using iris::msc::csw_status;
using iris::msc::msc_host;
using iris::msc::msc_host_listener;
using iris::msc::msc_host_state;
using iris::msc::msc_operation;
using iris::msc::scsi_block_device;
using iris::msc::test::ram_store;
using iris::msc::test::sparse_store;
using iris::pal::dcd_endpoint_config;
using iris::pal::dcd_event;
using iris::pal::transfer_status;
using iris::pal::mock::manual_clock;
using iris::pal::sim::sim_bus;
using iris::usb::endpoint_address;
using iris::usb::setup_packet;
using iris::usb::speed;
using iris::usb::transfer_type;

using bus_type = sim_bus<4U, 8U, 64U>;
using device_stack_type = iris::device::device_stack<2U, 2U, 256U>;
using host_stack_type = host_stack<2U>;

constexpr uint8_t k_configuration_value = 1U;
constexpr endpoint_address k_bulk_out{0x01U};
constexpr endpoint_address k_bulk_in{0x82U};
constexpr uint16_t k_bulk_mps = 64U;
constexpr size_t k_block_size = 512U;

// ── descriptors ──────────────────────────────────────────────

class bot_descriptors final : public iris::device::descriptor_provider
{
public:
    [[nodiscard]] result<std::span<const uint8_t>>
    descriptor(const uint8_t type, const uint8_t index, const uint16_t /*language_id*/,
               const speed /*bus_speed*/) const noexcept override
    {
        if (type == iris::usb::ch9::k_descriptor_device && index == 0U)
        {
            return std::span<const uint8_t>{m_device};
        }
        if (type == iris::usb::ch9::k_descriptor_configuration && index == 0U)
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
            return std::span<const dcd_endpoint_config>{m_endpoints};
        }
        return error::not_found;
    }

    [[nodiscard]] bool self_powered(const uint8_t /*configuration_value*/) const noexcept override
    {
        return false;
    }

    [[nodiscard]] bool
    remote_wakeup_supported(const uint8_t /*configuration_value*/) const noexcept override
    {
        return false;
    }

private:
    // USB-2.0 Table 9-8; class defined at interface level.
    std::array<uint8_t, 18U> m_device{18U,   0x01U, 0x00U, 0x02U, 0x00U, 0x00U, 0x00U, 64U,   0x09U,
                                      0x12U, 0x03U, 0x00U, 0x00U, 0x01U, 0x00U, 0x00U, 0x00U, 1U};
    // Configuration (9) + BOT interface 08h/06h/50h (9) + Bulk-OUT (7) + Bulk-IN (7).
    std::array<uint8_t, 32U> m_configuration{9U,
                                             0x02U,
                                             32U,
                                             0U,
                                             1U,
                                             k_configuration_value,
                                             0U,
                                             0x80U,
                                             50U,
                                             9U,
                                             0x04U,
                                             0U,
                                             0U,
                                             2U,
                                             0x08U,
                                             0x06U,
                                             0x50U,
                                             0U,
                                             7U,
                                             0x05U,
                                             k_bulk_out.raw(),
                                             0x02U,
                                             64U,
                                             0U,
                                             0U,
                                             7U,
                                             0x05U,
                                             k_bulk_in.raw(),
                                             0x02U,
                                             64U,
                                             0U,
                                             0U};
    std::array<dcd_endpoint_config, 2U> m_endpoints{
        dcd_endpoint_config{k_bulk_out, transfer_type::bulk, k_bulk_mps, 1U, 0U},
        dcd_endpoint_config{k_bulk_in, transfer_type::bulk, k_bulk_mps, 1U, 0U}};
};

// ── device glue ──────────────────────────────────────────────

/// BOT halt hooks routed through the device stack so GET_STATUS and CLEAR_FEATURE agree.
class stack_endpoints final : public bot_endpoint_control
{
public:
    [[nodiscard]] error halt_bulk_in() noexcept override
    {
        return stack->halt_endpoint(k_bulk_in);
    }
    [[nodiscard]] error halt_bulk_out() noexcept override
    {
        return stack->halt_endpoint(k_bulk_out);
    }
    [[nodiscard]] error clear_bulk_in() noexcept override
    {
        return stack->clear_endpoint_halt(k_bulk_in);
    }
    [[nodiscard]] error clear_bulk_out() noexcept override
    {
        return stack->clear_endpoint_halt(k_bulk_out);
    }

    iris::device::device_stack_core* stack{nullptr};
};

/// Moves bytes between bot_device's pull/feed transport and the simulated bulk pipes.
class bot_function final : public iris::device::control_handler
{
public:
    bot_function(bot_device& bot, bus_type::sim_device_controller& controller) noexcept
        : m_bot(bot)
        , m_controller(controller)
    {
    }

    [[nodiscard]] result<size_t> handle_request(const setup_packet& setup,
                                                std::span<uint8_t> data) noexcept override
    {
        if (stall_get_max_lun && setup.b_request == iris::msc::k_bot_request_get_max_lun)
        {
            ++get_max_lun_stalls;
            return error::unsupported;
        }
        if (setup.b_request == iris::msc::k_bot_request_reset)
        {
            ++resets;
        }
        return m_bot.handle_request(setup, data);
    }

    void on_configuration_changed(const uint8_t configuration_value) noexcept override
    {
        m_bot.on_configuration_changed(configuration_value);
        m_configured = configuration_value != 0U;
        m_out_pending = false;
        m_in_pending = false;
    }

    void on_transfer_complete(const dcd_event& event) noexcept override
    {
        if (event.endpoint == k_bulk_out)
        {
            m_out_pending = false;
            if (event.status == transfer_status::completed)
            {
                const error fed =
                    m_bot.feed_bulk_out(std::span<const uint8_t>{m_out}.first(event.actual_length));
                if (fed != error::ok)
                {
                    feed_errors.push_back(fed);
                }
            }
            return;
        }
        m_in_pending = false;
        m_bot.on_transfer_complete(event);
    }

    void on_endpoint_halt_cleared(const endpoint_address address) noexcept override
    {
        m_bot.on_endpoint_halt_cleared(address);
    }

    void service() noexcept
    {
        if (!m_configured)
        {
            return;
        }
        if (!m_out_pending && m_controller.submit_transfer(k_bulk_out, m_out) == error::ok)
        {
            m_out_pending = true;
        }
        if (!m_in_pending)
        {
            const result<size_t> pulled = m_bot.pull_bulk_in(m_in);
            if (pulled.has_value())
            {
                const error submitted = m_controller.submit_transfer(
                    k_bulk_in, std::span<uint8_t>{m_in}.first(pulled.value()));
                EXPECT_EQ(submitted, error::ok);
                m_in_pending = submitted == error::ok;
            }
        }
    }

    bool stall_get_max_lun{false};
    int get_max_lun_stalls{0};
    int resets{0};
    std::vector<error> feed_errors{};

private:
    bot_device& m_bot;
    bus_type::sim_device_controller& m_controller;
    std::array<uint8_t, k_block_size> m_out{};
    std::array<uint8_t, k_block_size> m_in{};
    bool m_configured{false};
    bool m_out_pending{false};
    bool m_in_pending{false};
};

// ── host listener ────────────────────────────────────────────

class recording_listener final : public msc_host_listener
{
public:
    void on_ready() noexcept override
    {
        ++ready;
    }

    void on_operation_complete(const msc_operation operation, const error result) noexcept override
    {
        operations.push_back(operation);
        results.push_back(result);
    }

    int ready{0};
    std::vector<msc_operation> operations{};
    std::vector<error> results{};
};

// ── rig ──────────────────────────────────────────────────────

class msc_rig
{
public:
    explicit msc_rig(block_store& store, const bool stall_get_max_lun = false)
        : scsi(store)
    {
        endpoints.stack = &device;
        function.stall_get_max_lun = stall_get_max_lun;
        EXPECT_EQ(device.register_interface_handler(0U, function), error::ok);
        EXPECT_EQ(host.register_class_driver(msc_host::k_interface_class,
                                             msc_host::k_interface_sub_class,
                                             msc_host::k_interface_protocol, driver),
                  error::ok);
        driver.set_listener(&listener);
        EXPECT_EQ(device.start(), error::ok);
        EXPECT_EQ(host.start(), error::ok);
    }

    template <typename Predicate>
    [[nodiscard]] bool pump(Predicate done, const size_t max_iterations = 8000U)
    {
        for (size_t i = 0U; i < max_iterations; ++i)
        {
            if (done())
            {
                return true;
            }
            if (host.state_on_port(1U) == device_attach_state::attached)
            {
                clock.advance_us(host_stack_core::k_attach_debounce_us);
            }
            else if (host.state_on_port(1U) == device_attach_state::defaulted &&
                     host.address_on_port(1U) == 0U)
            {
                clock.advance_us(host_stack_core::k_reset_recovery_us);
            }
            if (!poll_both())
            {
                return false;
            }
            const error stepped = bus.step();
            if (stepped != error::ok && stepped != error::queue_full)
            {
                ADD_FAILURE() << "bus.step failed";
                return false;
            }
            if (!poll_both())
            {
                return false;
            }
            clock.advance_us(1000U);
        }
        return done();
    }

    [[nodiscard]] bool poll_both()
    {
        const error host_err = host.poll();
        const error device_err = device.poll();
        function.service();
        if (host_err != error::ok || device_err != error::ok)
        {
            ADD_FAILURE() << "poll failed";
            return false;
        }
        return true;
    }

    [[nodiscard]] bool ready()
    {
        const bool reached = pump([this]() { return driver.is_ready(); });
        if (!reached)
        {
            ADD_FAILURE() << "host state " << static_cast<int>(driver.state()) << " error "
                          << iris::core::to_string(driver.last_transfer_error()) << " port "
                          << static_cast<int>(host.state_on_port(1U)) << " bot "
                          << static_cast<int>(bot.state()) << " feed errors "
                          << function.feed_errors.size();
        }
        return reached;
    }

    [[nodiscard]] bool settle()
    {
        return pump([this]() { return !driver.is_busy(); });
    }

    bus_type bus{speed::full, speed::full};
    bot_descriptors descriptors{};
    scsi_block_device scsi;
    stack_endpoints endpoints{};
    bot_device bot{scsi, endpoints, 0U};
    bot_function function{bot, bus.device()};
    device_stack_type device{bus.device(), descriptors};
    manual_clock clock{};
    host_stack_type host{bus.host(), clock};
    msc_host driver{host};
    recording_listener listener{};
};

[[nodiscard]] std::vector<uint8_t> make_pattern(const size_t length, const uint8_t seed)
{
    std::vector<uint8_t> bytes(length);
    for (size_t i = 0U; i < length; ++i)
    {
        bytes[i] = static_cast<uint8_t>((i * 7U + seed) & 0xFFU);
    }
    return bytes;
}

} // namespace

// ── bring-up and block i/o ───────────────────────────────────

TEST(msc_host_integration, bring_up_write_and_read_back_over_sim_bus)
{
    // USB-MSC-BOT-1.0 §3.2 → INQUIRY → TEST UNIT READY → READ CAPACITY(10).
    ram_store store{16U, k_block_size};
    msc_rig rig{store};
    ASSERT_TRUE(rig.ready());
    EXPECT_EQ(rig.listener.ready, 1);
    EXPECT_EQ(rig.driver.max_lun(), 0U);
    EXPECT_EQ(rig.driver.vendor_id(), "IRIS    ");
    EXPECT_EQ(rig.driver.product_id(), "VIRTUAL DISK    ");
    EXPECT_EQ(rig.driver.revision().size(), 4U);
    EXPECT_EQ(rig.driver.block_count(), 16U);
    EXPECT_EQ(rig.driver.block_count64(), 16U);
    EXPECT_EQ(rig.driver.block_size(), k_block_size);
    EXPECT_EQ(rig.driver.last_csw_status(), csw_status::passed);
    EXPECT_EQ(rig.driver.last_transfer_error(), error::ok);
    EXPECT_EQ(rig.driver.recovery_count(), 0U);

    // WRITE(10): CBW → 1,024 bytes Bulk-OUT → CSW.
    const std::vector<uint8_t> pattern = make_pattern(2U * k_block_size, 0x5AU);
    ASSERT_EQ(rig.driver.write_blocks(2U, 2U, pattern), error::ok);
    EXPECT_TRUE(rig.driver.is_busy());
    EXPECT_EQ(rig.driver.write_blocks(2U, 2U, pattern), error::invalid_state);
    ASSERT_TRUE(rig.settle());
    EXPECT_EQ(rig.driver.last_operation_result(), error::ok);
    EXPECT_EQ(rig.driver.last_csw_status(), csw_status::passed);
    EXPECT_EQ(rig.driver.last_residue(), 0U);
    const std::vector<uint8_t> stored(
        store.data.begin() + 2 * static_cast<std::ptrdiff_t>(k_block_size),
        store.data.begin() + 4 * static_cast<std::ptrdiff_t>(k_block_size));
    EXPECT_EQ(stored, pattern);
    EXPECT_EQ(store.data[2U * k_block_size - 1U], 0U);
    EXPECT_EQ(store.data[4U * k_block_size], 0U);

    // READ(10): CBW → 1,024 bytes Bulk-IN → CSW.
    std::vector<uint8_t> readback(2U * k_block_size, 0U);
    ASSERT_EQ(rig.driver.read_blocks(2U, 2U, readback), error::ok);
    ASSERT_TRUE(rig.settle());
    EXPECT_EQ(rig.driver.last_operation_result(), error::ok);
    EXPECT_EQ(readback, pattern);

    ASSERT_EQ(rig.listener.operations.size(), 2U);
    EXPECT_EQ(rig.listener.operations[0], msc_operation::write);
    EXPECT_EQ(rig.listener.operations[1], msc_operation::read);
    EXPECT_EQ(rig.listener.results[0], error::ok);
    EXPECT_EQ(rig.listener.results[1], error::ok);
    EXPECT_TRUE(rig.function.feed_errors.empty());

    // Argument validation does not start a transfer.
    EXPECT_EQ(rig.driver.read_blocks(0U, 0U, readback), error::invalid_argument);
    EXPECT_EQ(rig.driver.read_blocks(0U, 3U, readback), error::invalid_length);
    EXPECT_EQ(rig.driver.request_sense(1U), error::invalid_argument);
}

// ── stall and reset recovery ─────────────────────────────────

TEST(msc_host_integration, data_in_stall_clears_halt_reads_csw_and_reports_sense)
{
    // USB-MSC-BOT-1.0 §6.7.2: the device STALLs Bulk-IN for a failed READ; the host clears the
    // halt, reads the failed CSW, and REQUEST SENSE reports LBA OUT OF RANGE.
    ram_store store{16U, k_block_size};
    msc_rig rig{store};
    ASSERT_TRUE(rig.ready());

    std::vector<uint8_t> buffer(k_block_size, 0xEEU);
    ASSERT_EQ(rig.driver.read_blocks(100U, 1U, buffer), error::ok);
    ASSERT_TRUE(rig.settle());
    EXPECT_EQ(rig.driver.last_operation_result(), error::io_error);
    EXPECT_EQ(rig.driver.last_csw_status(), csw_status::failed);
    EXPECT_EQ(rig.driver.last_transfer_error(), error::stall);
    EXPECT_GE(rig.driver.clear_halt_count(), 1U);
    EXPECT_EQ(rig.driver.recovery_count(), 0U);
    EXPECT_FALSE(rig.bot.bulk_in_halted());

    ASSERT_EQ(rig.driver.request_sense(0U), error::ok);
    ASSERT_TRUE(rig.settle());
    EXPECT_EQ(rig.driver.last_operation_result(), error::ok);
    EXPECT_EQ(rig.driver.sense_key(), iris::msc::k_sense_key_illegal_request);
    EXPECT_EQ(rig.driver.asc(), iris::msc::k_asc_lba_out_of_range);

    // The transport is still in sync: a valid read succeeds afterwards.
    store.data[0] = 0x42U;
    ASSERT_EQ(rig.driver.read_blocks(0U, 1U, buffer), error::ok);
    ASSERT_TRUE(rig.settle());
    EXPECT_EQ(rig.driver.last_operation_result(), error::ok);
    EXPECT_EQ(buffer[0], 0x42U);
}

TEST(msc_host_integration, invalid_cbw_halt_triggers_reset_recovery)
{
    // USB-MSC-BOT-1.0 §6.6.1: after an invalid CBW the device STALLs both pipes until Reset
    // Recovery (§5.3.4): Mass Storage Reset → ClearFeature(HALT) Bulk-In → Bulk-Out.
    ram_store store{16U, k_block_size};
    msc_rig rig{store};
    ASSERT_TRUE(rig.ready());

    const std::array<uint8_t, 5U> garbage{0xDEU, 0xADU, 0xBEU, 0xEFU, 0x00U};
    EXPECT_EQ(rig.bot.feed_bulk_out(garbage), error::malformed);
    EXPECT_TRUE(rig.bot.needs_reset());

    std::vector<uint8_t> buffer(k_block_size, 0U);
    ASSERT_EQ(rig.driver.read_blocks(1U, 1U, buffer), error::ok);
    ASSERT_TRUE(rig.settle());
    EXPECT_EQ(rig.driver.last_operation_result(), error::transaction_error);
    EXPECT_EQ(rig.driver.last_transfer_error(), error::stall);
    EXPECT_EQ(rig.driver.recovery_count(), 1U);
    EXPECT_EQ(rig.function.resets, 1);
    EXPECT_FALSE(rig.bot.needs_reset());
    EXPECT_FALSE(rig.bot.bulk_in_halted());
    EXPECT_FALSE(rig.bot.bulk_out_halted());
    EXPECT_EQ(rig.bot.state(), bot_device::bot_state::idle);

    store.data[k_block_size] = 0x99U;
    ASSERT_EQ(rig.driver.read_blocks(1U, 1U, buffer), error::ok);
    ASSERT_TRUE(rig.settle());
    EXPECT_EQ(rig.driver.last_operation_result(), error::ok);
    EXPECT_EQ(buffer[0], 0x99U);

    // Application-initiated Reset Recovery on an idle transport.
    ASSERT_EQ(rig.driver.reset_recovery(), error::ok);
    ASSERT_TRUE(rig.settle());
    EXPECT_EQ(rig.driver.last_operation_result(), error::ok);
    EXPECT_EQ(rig.driver.recovery_count(), 2U);
    EXPECT_EQ(rig.function.resets, 2);
    EXPECT_EQ(rig.bot.state(), bot_device::bot_state::idle);
    ASSERT_FALSE(rig.listener.operations.empty());
    EXPECT_EQ(rig.listener.operations.back(), msc_operation::reset_recovery);

    ASSERT_EQ(rig.driver.write_blocks(3U, 1U, buffer), error::ok);
    ASSERT_TRUE(rig.settle());
    EXPECT_EQ(rig.driver.last_operation_result(), error::ok);
    EXPECT_EQ(store.data[3U * k_block_size], 0x99U);
}

// ── bring-up variants ────────────────────────────────────────

TEST(msc_host_integration, get_max_lun_stall_defaults_to_lun_zero)
{
    // USB-MSC-BOT-1.0 §3.2: single-LUN devices may STALL Get Max LUN.
    ram_store store{8U, k_block_size};
    msc_rig rig{store, true};
    ASSERT_TRUE(rig.ready());
    EXPECT_EQ(rig.function.get_max_lun_stalls, 1);
    EXPECT_EQ(rig.driver.max_lun(), 0U);
    EXPECT_EQ(rig.driver.block_count(), 8U);
    EXPECT_EQ(rig.driver.last_transfer_error(), error::ok);
}

TEST(msc_host_integration, absent_medium_retries_tur_with_request_sense_then_fails)
{
    // TEST UNIT READY CHECK CONDITION → REQUEST SENSE (NOT READY / MEDIUM NOT PRESENT), bounded.
    ram_store store{8U, k_block_size};
    store.present = false;
    msc_rig rig{store};
    ASSERT_TRUE(rig.pump([&rig]() { return rig.driver.state() == msc_host_state::failed; }));
    EXPECT_EQ(rig.driver.last_transfer_error(), error::not_configured);
    EXPECT_EQ(rig.driver.sense_key(), iris::msc::k_sense_key_not_ready);
    EXPECT_EQ(rig.driver.asc(), iris::msc::k_asc_medium_not_present);
    EXPECT_EQ(rig.driver.last_csw_status(), csw_status::failed);
    EXPECT_EQ(rig.listener.ready, 0);
    std::vector<uint8_t> buffer(k_block_size, 0U);
    EXPECT_EQ(rig.driver.read_blocks(0U, 1U, buffer), error::invalid_state);
}

TEST(msc_host_integration, huge_medium_uses_read_capacity_16)
{
    // SBC (DD-016): READ CAPACITY(10) returning FFFFFFFFh is followed by READ CAPACITY(16).
    sparse_store store{};
    msc_rig rig{store};
    ASSERT_TRUE(rig.ready());
    EXPECT_EQ(rig.driver.block_count64(), uint64_t{1} << 33U);
    EXPECT_EQ(rig.driver.block_count(), 0xFFFFFFFFU);
    EXPECT_EQ(rig.driver.block_size(), sparse_store::k_block_size);
}

TEST(msc_host_integration, disconnect_unbinds_cleanly)
{
    ram_store store{16U, k_block_size};
    msc_rig rig{store};
    ASSERT_TRUE(rig.ready());
    std::vector<uint8_t> buffer(2U * k_block_size, 0U);
    ASSERT_EQ(rig.driver.read_blocks(0U, 2U, buffer), error::ok);
    rig.bus.disconnect_next_step();
    ASSERT_TRUE(rig.pump([&rig]() { return rig.driver.state() == msc_host_state::unbound; }));
    ASSERT_TRUE(
        rig.pump([&rig]() { return rig.host.state_on_port(1U) == device_attach_state::detached; }));
    EXPECT_EQ(rig.driver.read_blocks(0U, 1U, buffer), error::invalid_state);
}

// ── descriptor validation ────────────────────────────────────

TEST(msc_host_binding, rejects_non_bot_and_missing_bulk_pipes)
{
    bus_type bus{};
    manual_clock clock{};
    host_stack_type host{bus.host(), clock};
    msc_host driver{host};

    interface_binding binding{};
    binding.device_address = 1U;
    binding.root_port = 1U;
    binding.interface_class = msc_host::k_interface_class;
    binding.interface_sub_class = msc_host::k_interface_sub_class;
    binding.interface_protocol = 0x62U; // UAS is not BOT.
    EXPECT_EQ(driver.on_bound(binding), error::unsupported);

    // BOT interface with only a Bulk-IN endpoint.
    const std::array<uint8_t, 16U> in_only{9U, 0x04U, 0U,    0U,    1U,    0x08U, 0x06U, 0x50U,
                                           0U, 7U,    0x05U, 0x81U, 0x02U, 64U,   0U,    0U};
    binding.interface_protocol = msc_host::k_interface_protocol;
    binding.config_descriptor = in_only;
    EXPECT_EQ(driver.on_bound(binding), error::malformed);
    EXPECT_EQ(driver.state(), msc_host_state::unbound);
    EXPECT_EQ(driver.reset_recovery(), error::invalid_state);
}
