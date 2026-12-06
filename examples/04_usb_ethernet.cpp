// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file 04_usb_ethernet.cpp
/// @brief Example 04: USB Ethernet (CDC NCM Device <-> Host via iris::bridge::network_interface).
///
/// Shows how to bind Iris's network class drivers to your TCP/IP stack (lwIP, NetX, Charon, etc.)
/// by implementing `iris::bridge::network_interface`.

#include "iris/bridge/network_interface.hpp"
#include "iris/class/cdc/ncm.hpp"
#include "iris/class/cdc/ncm_host.hpp"
#include "iris/device/control_handler.hpp"
#include "iris/device/descriptor_provider.hpp"
#include "iris/device/device_stack.hpp"
#include "iris/host/host_stack.hpp"
#include "iris/pal/mock/manual_clock.hpp"
#include "iris/pal/sim/sim_bus.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <span>

namespace
{

using iris::core::error;
using iris::core::result;

constexpr iris::usb::endpoint_address k_ep_int_in{0x82U};
constexpr iris::usb::endpoint_address k_ep_bulk_out{0x01U};
constexpr iris::usb::endpoint_address k_ep_bulk_in{0x81U};

// ── Portable Network Stack Bridge (lwIP / NetX / Charon) ─────

class simple_nic final : public iris::bridge::network_interface
{
public:
    explicit simple_nic(std::array<uint8_t, 6U> mac) noexcept
        : m_mac(mac)
    {
    }

    [[nodiscard]] error link_up() noexcept override
    {
        m_up = true;
        return error::ok;
    }
    [[nodiscard]] error link_down() noexcept override
    {
        m_up = false;
        return error::ok;
    }

    [[nodiscard]] error send_frame(std::span<const uint8_t> frame) noexcept override
    {
        if (frame.size() > m_last_rx.size())
        {
            return error::invalid_length;
        }
        std::copy(frame.begin(), frame.end(), m_last_rx.begin());
        m_last_rx_len = frame.size();
        ++m_rx_frames;
        return error::ok;
    }

    [[nodiscard]] result<size_t> poll_rx(std::span<uint8_t> buffer) noexcept override
    {
        if (m_tx_len == 0U)
        {
            return error::would_block;
        }
        if (m_tx_len > buffer.size())
        {
            return error::invalid_length;
        }
        std::copy_n(m_tx_buf.begin(), m_tx_len, buffer.begin());
        const size_t n = m_tx_len;
        m_tx_len = 0U;
        return n;
    }

    [[nodiscard]] const std::array<uint8_t, 6U>& mac_address() const noexcept override
    {
        return m_mac;
    }

    void enqueue_tx(std::span<const uint8_t> frame) noexcept
    {
        std::copy(frame.begin(), frame.end(), m_tx_buf.begin());
        m_tx_len = frame.size();
    }

    [[nodiscard]] bool is_up() const noexcept
    {
        return m_up;
    }
    [[nodiscard]] uint32_t rx_frames() const noexcept
    {
        return m_rx_frames;
    }
    [[nodiscard]] std::span<const uint8_t> last_rx() const noexcept
    {
        return std::span<const uint8_t>{m_last_rx}.first(m_last_rx_len);
    }

private:
    std::array<uint8_t, 6U> m_mac;
    bool m_up{false};
    uint32_t m_rx_frames{0U};
    std::array<uint8_t, 1514U> m_tx_buf{};
    size_t m_tx_len{0U};
    std::array<uint8_t, 1514U> m_last_rx{};
    size_t m_last_rx_len{0U};
};

class ncm_descriptors final : public iris::device::descriptor_provider
{
public:
    [[nodiscard]] result<std::span<const uint8_t>>
    descriptor(uint8_t type, uint8_t index, uint16_t, iris::usb::speed) const noexcept override
    {
        if (index == 0U && type == 1U)
        {
            return std::span<const uint8_t>{m_dev};
        }
        if (index == 0U && type == 2U)
        {
            return std::span<const uint8_t>{m_cfg};
        }
        return error::not_found;
    }

    [[nodiscard]] result<uint8_t> interface_count(uint8_t cfg) const noexcept override
    {
        return cfg == 1U ? result<uint8_t>{uint8_t{2U}} : result<uint8_t>{error::not_found};
    }

    [[nodiscard]] result<std::span<const iris::pal::dcd_endpoint_config>>
    endpoints(uint8_t cfg, uint8_t iface, uint8_t alt, iris::usb::speed) const noexcept override
    {
        if (cfg == 1U && iface == 0U && alt == 0U)
        {
            return std::span<const iris::pal::dcd_endpoint_config>{m_comm};
        }
        if (cfg == 1U && iface == 1U && alt == 0U)
        {
            return std::span<const iris::pal::dcd_endpoint_config>{};
        }
        if (cfg == 1U && iface == 1U && alt == 1U)
        {
            return std::span<const iris::pal::dcd_endpoint_config>{m_data};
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
    std::array<uint8_t, 18U> m_dev{18U,   0x01U, 0x00U, 0x02U, 0x02U, 0x00U, 0x00U, 64U, 0x09U,
                                   0x12U, 0x04U, 0x49U, 0x00U, 0x01U, 0U,    0U,    0U,  1U};
    std::array<uint8_t, 67U> m_cfg{
        9U, 2U, 67U,   0U, 2U,    1U, 0U,    0x80U, 50U, 9U, 4U, 0U,    0U, 1U,    2U, 13U,   0U,
        0U, 5U, 0x24U, 0U, 0x20U, 1U, 5U,    0x24U, 6U,  0U, 1U, 7U,    5U, 0x82U, 3U, 16U,   0U,
        8U, 9U, 4U,    1U, 0U,    0U, 0x0AU, 0U,    0U,  0U, 9U, 4U,    1U, 1U,    2U, 0x0AU, 0U,
        0U, 0U, 7U,    5U, 0x01U, 2U, 64U,   0U,    0U,  7U, 5U, 0x81U, 2U, 64U,   0U, 0U};
    std::array<iris::pal::dcd_endpoint_config, 1U> m_comm{iris::pal::dcd_endpoint_config{
        k_ep_int_in, iris::usb::transfer_type::interrupt, 16U, 1U, 8U}};
    std::array<iris::pal::dcd_endpoint_config, 2U> m_data{
        iris::pal::dcd_endpoint_config{k_ep_bulk_out, iris::usb::transfer_type::bulk, 64U, 1U, 0U},
        iris::pal::dcd_endpoint_config{k_ep_bulk_in, iris::usb::transfer_type::bulk, 64U, 1U, 0U}};
};

class ncm_device_app final : public iris::device::control_handler
{
public:
    ncm_device_app(iris::pal::device_controller& dcd, simple_nic& nic) noexcept
        : m_dcd(dcd)
        , m_ncm(nic)
    {
    }

    [[nodiscard]] result<size_t> handle_request(const iris::usb::setup_packet& setup,
                                                std::span<uint8_t> data) noexcept override
    {
        return m_ncm.handle_request(setup, data);
    }

    void on_configuration_changed(uint8_t cfg) noexcept override
    {
        m_ncm.on_configuration_changed(cfg);
    }

    [[nodiscard]] error on_interface_changed(uint8_t iface, uint8_t alt) noexcept override
    {
        const error err = m_ncm.on_interface_changed(iface, alt);
        if (err == error::ok && iface == 1U && alt == 1U)
        {
            m_active = true;
            if (m_dcd.submit_transfer(k_ep_bulk_out, m_out_buf) == error::ok)
            {
                m_out_pending = true;
            }
        }
        return err;
    }

    void on_transfer_complete(const iris::pal::dcd_event& ev) noexcept override
    {
        if (ev.endpoint == k_ep_bulk_out && ev.status == iris::pal::transfer_status::completed)
        {
            m_out_pending = false;
            const result<size_t> fed =
                m_ncm.feed_bulk_out(std::span<const uint8_t>{m_out_buf}.first(ev.actual_length));
            if (!fed.has_value())
            {
                std::fprintf(stderr, "ncm feed_bulk_out err\n");
            }
            if (m_active && m_dcd.submit_transfer(k_ep_bulk_out, m_out_buf) == error::ok)
            {
                m_out_pending = true;
            }
        }
        else if (ev.endpoint == k_ep_bulk_in)
        {
            m_in_pending = false;
        }
    }

    void pump() noexcept
    {
        if (!m_active || m_in_pending)
        {
            return;
        }
        const result<size_t> n = m_ncm.pull_bulk_in(m_in_buf);
        if (n.has_value() && n.value() > 0U &&
            m_dcd.submit_transfer(k_ep_bulk_in, std::span<uint8_t>{m_in_buf}.first(n.value())) ==
                error::ok)
        {
            m_in_pending = true;
        }
    }

private:
    iris::pal::device_controller& m_dcd;
    iris::cdc::ncm_device m_ncm;
    bool m_active{false};
    bool m_out_pending{false};
    bool m_in_pending{false};
    std::array<uint8_t, 2048U> m_out_buf{};
    std::array<uint8_t, 2048U> m_in_buf{};
};

} // namespace

int main()
{
    iris::pal::sim::sim_bus<4U, 8U, 64U> bus{};
    iris::pal::mock::manual_clock clock{};

    simple_nic dev_nic{{0x02U, 0x12U, 0x34U, 0x56U, 0x78U, 0x9AU}};
    simple_nic host_nic{{0x02U, 0x12U, 0x34U, 0x56U, 0x78U, 0x9BU}};

    ncm_descriptors descriptors{};
    iris::device::device_stack<4U, 4U, 256U> dev_stack{bus.device(), descriptors};
    ncm_device_app dev_app{bus.device(), dev_nic};

    iris::host::host_stack<4U> host_stack{bus.host(), clock};
    iris::cdc::ncm_host ncm_host{host_stack, host_nic};

    if (dev_stack.register_interface_handler(0U, dev_app) != error::ok ||
        dev_stack.register_interface_handler(1U, dev_app) != error::ok ||
        host_stack.register_class_driver(0x02U, 0x0DU, 0xFFU, ncm_host) != error::ok ||
        dev_stack.start() != error::ok || host_stack.start() != error::ok)
    {
        return 1;
    }

    auto pump = [&](size_t rounds) -> bool
    {
        for (size_t i = 0U; i < rounds; ++i)
        {
            clock.advance_us(10'000U);
            dev_app.pump();
            if (host_stack.poll() != error::ok || bus.step() != error::ok ||
                dev_stack.poll() != error::ok || host_stack.poll() != error::ok)
            {
                return false;
            }
        }
        return true;
    };

    if (!pump(80U) || !ncm_host.ready() || !dev_nic.is_up() || !host_nic.is_up())
    {
        return 1;
    }

    // Send a 64-byte Ethernet frame Host -> Device and echo Device -> Host via NTB16.
    std::array<uint8_t, 64U> frame{};
    for (size_t i = 0U; i < frame.size(); ++i)
    {
        frame[i] = static_cast<uint8_t>((i + 0x20U) & 0xFFU);
    }

    host_nic.enqueue_tx(frame);
    if (ncm_host.poll_tx() != error::ok || !pump(24U) || dev_nic.rx_frames() != 1U ||
        !std::equal(frame.begin(), frame.end(), dev_nic.last_rx().begin()))
    {
        return 1;
    }

    dev_nic.enqueue_tx(dev_nic.last_rx());
    if (!pump(24U) || host_nic.rx_frames() != 1U ||
        !std::equal(frame.begin(), frame.end(), host_nic.last_rx().begin()))
    {
        return 1;
    }

    std::printf("[04_usb_ethernet] NCM link UP, 64 B Ethernet frame round-trip verified!\n");
    return 0;
}
