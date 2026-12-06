// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file 02_msc_flash_drive.cpp
/// @brief Example 02: USB Mass Storage Flash Drive (BOT + SCSI Device <-> msc_host).
///
/// Shows how to back Iris's MSC BOT + SCSI stack with your own `block_store` (e.g. SPI NOR,
/// SDMMC, or RAM disk) and read/write sectors from `msc_host` with zero dynamic allocation.

#include "iris/class/msc/bot.hpp"
#include "iris/class/msc/msc_host.hpp"
#include "iris/class/msc/scsi_block.hpp"
#include "iris/device/control_handler.hpp"
#include "iris/device/descriptor_provider.hpp"
#include "iris/device/device_stack.hpp"
#include "iris/host/host_stack.hpp"
#include "iris/pal/mock/manual_clock.hpp"
#include "iris/pal/sim/sim_bus.hpp"
#include "iris/usb/ch9.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <span>

namespace
{

using iris::core::error;
using iris::core::result;

constexpr iris::usb::endpoint_address k_bulk_out{0x01U};
constexpr iris::usb::endpoint_address k_bulk_in{0x82U};

// ── Portable Embedded Block Storage & MSC Device (Zero Heap) ─

class static_ram_disk final : public iris::msc::block_store
{
public:
    static constexpr uint32_t k_block_size = 512U;
    static constexpr uint32_t k_block_count = 16U;

    [[nodiscard]] uint32_t block_count() const noexcept override
    {
        return k_block_count;
    }
    [[nodiscard]] uint32_t block_size() const noexcept override
    {
        return k_block_size;
    }

    [[nodiscard]] error read_blocks(uint32_t lba, uint32_t count,
                                    std::span<uint8_t> out) noexcept override
    {
        if (lba > k_block_count || count > k_block_count - lba ||
            out.size() != static_cast<size_t>(count) * k_block_size)
        {
            return error::invalid_argument;
        }
        std::copy_n(m_data.begin() + static_cast<std::ptrdiff_t>(lba * k_block_size), out.size(),
                    out.begin());
        return error::ok;
    }

    [[nodiscard]] error write_blocks(uint32_t lba, uint32_t count,
                                     std::span<const uint8_t> in) noexcept override
    {
        if (lba > k_block_count || count > k_block_count - lba ||
            in.size() != static_cast<size_t>(count) * k_block_size)
        {
            return error::invalid_argument;
        }
        std::copy(in.begin(), in.end(),
                  m_data.begin() + static_cast<std::ptrdiff_t>(lba * k_block_size));
        return error::ok;
    }

private:
    std::array<uint8_t, static_cast<size_t>(k_block_size) * k_block_count> m_data{};
};

class msc_descriptors final : public iris::device::descriptor_provider
{
public:
    [[nodiscard]] result<std::span<const uint8_t>>
    descriptor(uint8_t type, uint8_t index, uint16_t, iris::usb::speed) const noexcept override
    {
        if (index == 0U && type == iris::usb::ch9::k_descriptor_device)
        {
            return std::span<const uint8_t>{m_dev};
        }
        if (index == 0U && type == iris::usb::ch9::k_descriptor_configuration)
        {
            return std::span<const uint8_t>{m_cfg};
        }
        return error::not_found;
    }

    [[nodiscard]] result<uint8_t> interface_count(uint8_t cfg) const noexcept override
    {
        return cfg == 1U ? result<uint8_t>{uint8_t{1U}} : result<uint8_t>{error::not_found};
    }

    [[nodiscard]] result<std::span<const iris::pal::dcd_endpoint_config>>
    endpoints(uint8_t cfg, uint8_t iface, uint8_t alt, iris::usb::speed) const noexcept override
    {
        if (cfg == 1U && iface == 0U && alt == 0U)
        {
            return std::span<const iris::pal::dcd_endpoint_config>{m_eps};
        }
        return error::not_found;
    }

    [[nodiscard]] bool self_powered(uint8_t) const noexcept override
    {
        return false;
    }
    [[nodiscard]] bool remote_wakeup_supported(uint8_t) const noexcept override
    {
        return false;
    }

private:
    std::array<uint8_t, 18U> m_dev{18U,   0x01U, 0x00U, 0x02U, 0x00U, 0x00U, 0x00U, 64U, 0x09U,
                                   0x12U, 0x01U, 0x49U, 0x00U, 0x01U, 0U,    0U,    0U,  1U};
    std::array<uint8_t, 32U> m_cfg{9U,    0x02U, 32U,   0U,    1U,    1U,    0U,    0x80U,
                                   50U,   9U,    0x04U, 0U,    0U,    2U,    0x08U, 0x06U,
                                   0x50U, 0U,    7U,    0x05U, 0x01U, 0x02U, 64U,   0U,
                                   0U,    7U,    0x05U, 0x82U, 0x02U, 64U,   0U,    0U};
    std::array<iris::pal::dcd_endpoint_config, 2U> m_eps{
        iris::pal::dcd_endpoint_config{k_bulk_out, iris::usb::transfer_type::bulk, 64U, 1U, 0U},
        iris::pal::dcd_endpoint_config{k_bulk_in, iris::usb::transfer_type::bulk, 64U, 1U, 0U}};
};

class msc_device_app final : public iris::device::control_handler,
                             public iris::msc::bot_endpoint_control
{
public:
    msc_device_app(iris::device::device_stack_core& stack,
                   iris::pal::device_controller& dcd) noexcept
        : m_stack(stack)
        , m_dcd(dcd)
        , m_scsi(m_disk)
        , m_bot(m_scsi, *this)
    {
    }

    [[nodiscard]] result<size_t> handle_request(const iris::usb::setup_packet& setup,
                                                std::span<uint8_t> data) noexcept override
    {
        return m_bot.handle_request(setup, data);
    }

    void on_configuration_changed(uint8_t cfg) noexcept override
    {
        m_bot.on_configuration_changed(cfg);
        m_configured = cfg != 0U;
        m_out_pending = false;
        m_in_pending = false;
    }

    void on_transfer_complete(const iris::pal::dcd_event& ev) noexcept override
    {
        if (ev.endpoint == k_bulk_out)
        {
            m_out_pending = false;
            if (ev.status == iris::pal::transfer_status::completed)
            {
                const error err = m_bot.feed_bulk_out(
                    std::span<const uint8_t>{m_out_buf}.first(ev.actual_length));
                if (err != error::ok)
                {
                    std::fprintf(stderr, "feed_bulk_out err=%u\n", static_cast<unsigned>(err));
                }
            }
        }
        else if (ev.endpoint == k_bulk_in)
        {
            m_in_pending = false;
            m_bot.on_transfer_complete(ev);
        }
    }

    void on_endpoint_halt_cleared(iris::usb::endpoint_address ep) noexcept override
    {
        m_bot.on_endpoint_halt_cleared(ep);
    }

    void pump() noexcept
    {
        if (!m_configured)
        {
            return;
        }
        if (!m_out_pending && (m_bot.state() == iris::msc::bot_device::bot_state::idle ||
                               m_bot.state() == iris::msc::bot_device::bot_state::data_out))
        {
            if (m_dcd.submit_transfer(k_bulk_out, m_out_buf) == error::ok)
            {
                m_out_pending = true;
            }
        }
        if (!m_in_pending)
        {
            const result<size_t> n = m_bot.pull_bulk_in(m_in_buf);
            if (n.has_value() && n.value() > 0U &&
                m_dcd.submit_transfer(k_bulk_in, std::span<uint8_t>{m_in_buf}.first(n.value())) ==
                    error::ok)
            {
                m_in_pending = true;
            }
        }
    }

    [[nodiscard]] error halt_bulk_in() noexcept override
    {
        return m_stack.halt_endpoint(k_bulk_in);
    }
    [[nodiscard]] error halt_bulk_out() noexcept override
    {
        return m_stack.halt_endpoint(k_bulk_out);
    }
    [[nodiscard]] error clear_bulk_in() noexcept override
    {
        return m_stack.clear_endpoint_halt(k_bulk_in);
    }
    [[nodiscard]] error clear_bulk_out() noexcept override
    {
        return m_stack.clear_endpoint_halt(k_bulk_out);
    }

private:
    iris::device::device_stack_core& m_stack;
    iris::pal::device_controller& m_dcd;
    static_ram_disk m_disk{};
    iris::msc::scsi_block_device m_scsi;
    iris::msc::bot_device m_bot;
    bool m_configured{false};
    bool m_out_pending{false};
    bool m_in_pending{false};
    std::array<uint8_t, 512U> m_out_buf{};
    std::array<uint8_t, 512U> m_in_buf{};
};

struct msc_observer final : iris::msc::msc_host_listener
{
    bool ready{false};
    bool op_done{false};
    error last_err{error::ok};

    void on_ready() noexcept override
    {
        ready = true;
    }
    void on_operation_complete(iris::msc::msc_operation, error res) noexcept override
    {
        last_err = res;
        op_done = true;
    }
};

} // namespace

// ── Host Simulation Runner ───────────────────────────────────

int main()
{
    iris::pal::sim::sim_bus<4U, 8U, 64U> bus{};
    iris::pal::mock::manual_clock clock{};

    msc_descriptors descriptors{};
    iris::device::device_stack<2U, 2U, 256U> dev_stack{bus.device(), descriptors};
    msc_device_app device_app{dev_stack, bus.device()};

    iris::host::host_stack<2U> host_stack{bus.host(), clock};
    iris::msc::msc_host msc_host{host_stack};
    msc_observer observer{};
    msc_host.set_listener(&observer);

    if (dev_stack.register_interface_handler(0U, device_app) != error::ok ||
        host_stack.register_class_driver(0x08U, 0x06U, 0x50U, msc_host) != error::ok ||
        dev_stack.start() != error::ok || host_stack.start() != error::ok)
    {
        return 1;
    }

    auto pump_until = [&](auto pred, size_t max_rounds = 400U) -> bool
    {
        for (size_t i = 0U; i < max_rounds; ++i)
        {
            if (pred())
            {
                return true;
            }
            clock.advance_us(10'000U);
            device_app.pump();
            if (host_stack.poll() != error::ok || bus.step() != error::ok ||
                dev_stack.poll() != error::ok)
            {
                return false;
            }
            device_app.pump();
            if (host_stack.poll() != error::ok)
            {
                return false;
            }
        }
        return pred();
    };

    if (!pump_until([&] { return observer.ready; }))
    {
        return 1;
    }

    std::array<uint8_t, 512U> tx{};
    for (size_t i = 0U; i < tx.size(); ++i)
    {
        tx[i] = static_cast<uint8_t>((i * 13U + 0x5AU) & 0xFFU);
    }

    observer.op_done = false;
    if (msc_host.write_blocks(2U, 1U, tx) != error::ok ||
        !pump_until([&] { return observer.op_done; }) || observer.last_err != error::ok)
    {
        return 1;
    }

    std::array<uint8_t, 512U> rx{};
    observer.op_done = false;
    if (msc_host.read_blocks(2U, 1U, rx) != error::ok ||
        !pump_until([&] { return observer.op_done; }) || observer.last_err != error::ok || rx != tx)
    {
        return 1;
    }

    std::printf("[02_msc_flash] blocks=%llu block_size=%u LBA 2 write+read verified!\n",
                static_cast<unsigned long long>(msc_host.block_count()),
                static_cast<unsigned>(msc_host.block_size()));
    return 0;
}
