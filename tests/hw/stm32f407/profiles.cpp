// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file profiles.cpp
/// @brief All 11 physical STM32F407 USB qualification profiles using real Iris device classes.

#include "profiles.hpp"

#include "bsp.hpp"
#include "iris/bridge/network_interface.hpp"
#include "iris/class/cdc/acm.hpp"
#include "iris/class/cdc/ecm.hpp"
#include "iris/class/cdc/ncm.hpp"
#include "iris/class/dfu/dfu.hpp"
#include "iris/class/hid/boot_protocol.hpp"
#include "iris/class/hid/hid.hpp"
#include "iris/class/msc/bot.hpp"
#include "iris/class/msc/scsi_block.hpp"
#include "iris/class/rndis/rndis.hpp"
#include "iris/class/uac/uac_device.hpp"
#include "iris/class/uvc/descriptors.hpp"
#include "iris/class/uvc/uvc_device.hpp"
#include "iris/device/control_handler.hpp"
#include "iris/device/descriptor_provider.hpp"
#include "iris/device/device_stack.hpp"
#include "iris/drivers/dwc2/dwc2_dcd.hpp"
#include "iris/usb/ch9.hpp"
#include "iris/usb/composite/builder.hpp"
#include "iris/usb/composite/provider.hpp"
#include "iris/usb/descriptors.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <new>
#include <span>

namespace qual
{

namespace
{

using iris::core::error;
using iris::core::result;
namespace pal = iris::pal;
template <typename T>
inline void discard(const T&) noexcept
{
}
namespace usb = iris::usb;
namespace dwc2 = iris::drivers::dwc2;

// Dedicated qualification VID:PID = 0x1209:0x4952
constexpr uint16_t k_vid = 0x1209U;
constexpr uint16_t k_pid = 0x4952U;

constexpr uint8_t k_vid_lo = static_cast<uint8_t>(k_vid & 0xFFU);
constexpr uint8_t k_vid_hi = static_cast<uint8_t>(k_vid >> 8U);
constexpr uint8_t k_pid_lo = static_cast<uint8_t>(k_pid & 0xFFU);
constexpr uint8_t k_pid_hi = static_cast<uint8_t>(k_pid >> 8U);

// Common USB string descriptors (Index 0=LangID, 1=Mfr, 2=Product, 3=MAC/Serial).
constexpr std::array<uint8_t, 4U> k_str_lang{4U, 0x03U, 0x09U, 0x04U};
constexpr std::array<uint8_t, 18U> k_str_mfr{18U, 0x03U, 'I', 0,   'r', 0,   'i', 0,   's',
                                             0,   ' ',   0,   'U', 0,   'S', 0,   'B', 0};
constexpr std::array<uint8_t, 30U> k_str_prod{30U, 0x03U, 'S', 0, 'T', 0, 'M', 0, '3', 0,
                                              '2', 0,     'F', 0, '4', 0, '0', 0, '7', 0,
                                              ' ', 0,     'Q', 0, 'u', 0, 'a', 0, 'l', 0};
constexpr std::array<uint8_t, 26U> k_str_mac{26U, 0x03U, '0', 0,   '2', 0,   '1', 0,   '2',
                                             0,   '0',   0,   '9', 0,   '4', 0,   '9', 0,
                                             '5', 0,     '2', 0,   '0', 0,   '1', 0};

[[nodiscard]] result<std::span<const uint8_t>> common_string(uint8_t index) noexcept
{
    switch (index)
    {
        case 0U: return std::span<const uint8_t>{k_str_lang};
        case 1U: return std::span<const uint8_t>{k_str_mfr};
        case 2U: return std::span<const uint8_t>{k_str_prod};
        case 3U: return std::span<const uint8_t>{k_str_mac};
        default: return error::not_found;
    }
}

// ── Global DWC2 MMIO & Controller ────────────────────────────

dwc2::dwc2_dcd_config stm32f407_dcd_cfg() noexcept
{
    dwc2::dwc2_dcd_config cfg{};
    cfg.dma_enabled = false;
    cfg.fifo_words = 320U;
    cfg.rx_fifo_words = 128U;
    cfg.ep0_tx_fifo_words = 32U;
    cfg.endpoint_count = 4U;
    cfg.max_speed = usb::speed::full;
    return cfg;
}

dwc2::volatile_dwc2_mmio g_mmio{bsp::k_otg_fs_base, &bsp::delay_us};
dwc2::dwc2_dcd g_dcd{g_mmio, stm32f407_dcd_cfg()};

// Shared 32 KiB storage in CCMRAM (used by MSC RAM disk and DFU RAM store).
__attribute__((section(".ccmram"))) std::array<uint8_t, 32768U> g_shared_store{};

// ── Profile Base Interface ───────────────────────────────────

class profile_base
{
public:
    [[nodiscard]] virtual bool start() noexcept = 0;
    virtual void poll() noexcept = 0;
    virtual void print_info() const noexcept {}

protected:
    ~profile_base() noexcept = default;
};

// ── Helper: Loopback Network Interface (ECM / NCM / RNDIS) ───

class loopback_nic final : public iris::bridge::network_interface
{
public:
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
        if (frame.size() > m_echo.size())
        {
            return error::invalid_length;
        }
        std::copy(frame.begin(), frame.end(), m_echo.begin());
        m_echo_len = frame.size();
        // Swap dst/src MAC (bytes 0..5 <-> 6..11) if >= 14 bytes so host sees valid reply.
        if (m_echo_len >= 14U)
        {
            for (size_t i = 0U; i < 6U; ++i)
            {
                std::swap(m_echo[i], m_echo[6U + i]);
            }
        }
        ++m_rx_frames;
        return error::ok;
    }
    [[nodiscard]] result<size_t> poll_rx(std::span<uint8_t> buffer) noexcept override
    {
        if (m_echo_len == 0U)
        {
            return error::would_block;
        }
        if (m_echo_len > buffer.size())
        {
            return error::invalid_length;
        }
        std::copy_n(m_echo.begin(), m_echo_len, buffer.begin());
        const size_t n = m_echo_len;
        m_echo_len = 0U;
        ++m_tx_frames;
        return n;
    }
    [[nodiscard]] const std::array<uint8_t, 6U>& mac_address() const noexcept override
    {
        return m_mac;
    }
    [[nodiscard]] uint32_t rx_frames() const noexcept
    {
        return m_rx_frames;
    }
    [[nodiscard]] uint32_t tx_frames() const noexcept
    {
        return m_tx_frames;
    }

private:
    std::array<uint8_t, 6U> m_mac{0x02U, 0x12U, 0x09U, 0x49U, 0x52U, 0x01U};
    bool m_up{false};
    uint32_t m_rx_frames{0U};
    uint32_t m_tx_frames{0U};
    std::array<uint8_t, 1518U> m_echo{};
    size_t m_echo_len{0U};
};

// ── Profile 1: RAW (Ch.9, Bulk, Int, Iso, Stall, Cancel, FIFO) ─

class raw_profile final : public profile_base,
                          public iris::device::descriptor_provider,
                          public iris::device::control_handler,
                          public iris::device::device_listener
{
public:
    static constexpr usb::endpoint_address k_bulk_out{0x01U};
    static constexpr usb::endpoint_address k_bulk_in{0x81U};
    static constexpr usb::endpoint_address k_int_out{0x02U};
    static constexpr usb::endpoint_address k_int_in{0x82U};
    static constexpr usb::endpoint_address k_iso_out{0x03U};
    static constexpr usb::endpoint_address k_iso_in{0x83U};

    raw_profile() noexcept
        : m_stack(g_dcd, *this)
    {
    }

    [[nodiscard]] bool start() noexcept override
    {
        m_stack.set_listener(this);
        if (m_stack.register_interface_handler(0U, *this) != error::ok)
        {
            return false;
        }
        return m_stack.start() == error::ok;
    }

    void poll() noexcept override
    {
        if (m_stack.poll() != error::ok)
        {
            return;
        }
        if (m_configured && m_bulk_mode == 2U && !m_bulk_in_pending)
        {
            m_bulk_tx_start = bsp::dwt_cycles();
            if (g_dcd.submit_transfer(k_bulk_in, m_bulk_tx) == error::ok)
            {
                m_bulk_in_pending = true;
            }
        }
        if (m_configured && m_alt == 1U && !m_iso_in_pending)
        {
            for (size_t i = 0U; i < m_iso_tx.size(); ++i)
            {
                m_iso_tx[i] = static_cast<uint8_t>((m_iso_seq + i) & 0xFFU);
            }
            ++m_iso_seq;
            if (g_dcd.submit_transfer(k_iso_in, m_iso_tx) == error::ok)
            {
                m_iso_in_pending = true;
            }
        }
    }

    void print_info() const noexcept override
    {
        bsp::uart_puts("PROFILE raw cfg=");
        bsp::uart_put_u32(m_configured ? 1U : 0U);
        bsp::uart_puts(" alt=");
        bsp::uart_put_u32(m_alt);
        bsp::uart_puts(" bulk_rx=");
        bsp::uart_put_u32(m_bulk_rx_cnt);
        bsp::uart_puts(" bulk_tx=");
        bsp::uart_put_u32(m_bulk_tx_cnt);
        bsp::uart_puts(" int_rx=");
        bsp::uart_put_u32(m_int_rx_cnt);
        bsp::uart_puts(" iso_tx=");
        bsp::uart_put_u32(m_iso_tx_cnt);
        bsp::uart_puts("\r\n");
    }

    // descriptor_provider
    [[nodiscard]] result<std::span<const uint8_t>> descriptor(uint8_t type, uint8_t index, uint16_t,
                                                              usb::speed) const noexcept override
    {
        if (type == usb::ch9::k_descriptor_device && index == 0U)
        {
            return std::span<const uint8_t>{m_dev};
        }
        if (type == usb::ch9::k_descriptor_configuration && index == 0U)
        {
            return std::span<const uint8_t>{m_cfg};
        }
        if (type == usb::ch9::k_descriptor_string)
        {
            return common_string(index);
        }
        return error::not_found;
    }
    [[nodiscard]] result<uint8_t> interface_count(uint8_t cfg) const noexcept override
    {
        return cfg == 1U ? result<uint8_t>{uint8_t{1U}} : result<uint8_t>{error::not_found};
    }
    [[nodiscard]] result<std::span<const pal::dcd_endpoint_config>>
    endpoints(uint8_t cfg, uint8_t iface, uint8_t alt, usb::speed) const noexcept override
    {
        if (cfg == 1U && iface == 0U && alt == 0U)
        {
            return std::span<const pal::dcd_endpoint_config>{m_eps_alt0};
        }
        if (cfg == 1U && iface == 0U && alt == 1U)
        {
            return std::span<const pal::dcd_endpoint_config>{m_eps_alt1};
        }
        return error::not_found;
    }
    [[nodiscard]] bool self_powered(uint8_t) const noexcept override
    {
        return false;
    }
    [[nodiscard]] bool remote_wakeup_supported(uint8_t) const noexcept override
    {
        return true;
    }

    // control_handler
    [[nodiscard]] result<size_t> handle_request(const usb::setup_packet& setup,
                                                std::span<uint8_t> data) noexcept override
    {
        if ((setup.bm_request_type & 0x60U) != 0x40U) // Vendor only
        {
            return error::unsupported;
        }
        if (setup.b_request == 0x01U) // Set bulk mode (0=loopback, 1=sink, 2=source)
        {
            m_bulk_mode = static_cast<uint8_t>(setup.w_value & 0xFFU);
            m_bulk_tx.fill(0x5AU);
            return size_t{0U};
        }
        if (setup.b_request == 0x02U && (setup.bm_request_type & 0x80U) != 0U && data.size() >= 4U)
        {
            // Endpoint cancel self-test: submit on EP1 IN, close, verify cancelled, reopen.
            bool ok = true;
            if (m_bulk_in_pending)
            {
                ok = false;
            }
            else
            {
                ok = (g_dcd.submit_transfer(k_bulk_in, m_bulk_tx) == error::ok);
                ok = ok && (g_dcd.close_endpoint(k_bulk_in) == error::ok);
                ok = ok && (g_dcd.open_endpoint(m_eps_alt0[1U]) == error::ok);
            }
            data[0] = ok ? 1U : 0U;
            data[1] = 0U;
            data[2] = 0U;
            data[3] = 0U;
            return size_t{4U};
        }
        if (setup.b_request == 0x03U && (setup.bm_request_type & 0x80U) != 0U && data.size() >= 4U)
        {
            // Bounded FIFO exhaustion & reclamation self-test (on EP3 IN while alt==0).
            bool ok = false;
            if (m_alt == 0U)
            {
                // 1024B = 256 words > remaining 128 words -> must return table_full!
                const error e1 =
                    g_dcd.open_endpoint({k_iso_in, usb::transfer_type::isochronous, 1024U, 1U, 1U});
                // 64B = 16 words -> must succeed!
                const error e2 =
                    g_dcd.open_endpoint({k_iso_in, usb::transfer_type::isochronous, 64U, 1U, 1U});
                const error e3 = g_dcd.close_endpoint(k_iso_in);
                // Re-open after reclamation -> must succeed!
                const error e4 =
                    g_dcd.open_endpoint({k_iso_in, usb::transfer_type::isochronous, 64U, 1U, 1U});
                const error e5 = g_dcd.close_endpoint(k_iso_in);
                // EP4 out of bounds -> invalid_argument!
                const error e6 = g_dcd.open_endpoint(
                    {usb::endpoint_address{0x84U}, usb::transfer_type::bulk, 64U, 1U, 0U});
                ok = (e1 == error::table_full && e2 == error::ok && e3 == error::ok &&
                      e4 == error::ok && e5 == error::ok && e6 == error::invalid_argument);
            }
            data[0] = ok ? 1U : 0U;
            data[1] = 0U;
            data[2] = 0U;
            data[3] = 0U;
            return size_t{4U};
        }
        if (setup.b_request == 0x04U) // Vendor control data echo
        {
            if ((setup.bm_request_type & 0x80U) == 0U)
            {
                m_ctrl_echo_len = std::min(data.size(), m_ctrl_echo.size());
                std::copy_n(data.begin(), m_ctrl_echo_len, m_ctrl_echo.begin());
                return size_t{0U};
            }
            const size_t n = std::min(data.size(), m_ctrl_echo_len);
            std::copy_n(m_ctrl_echo.begin(), n, data.begin());
            return n;
        }
        return error::unsupported;
    }

    void on_configuration_changed(uint8_t cfg) noexcept override
    {
        m_configured = (cfg != 0U);
        m_alt = 0U;
        m_bulk_in_pending = false;
        m_int_in_pending = false;
        m_iso_in_pending = false;
        if (m_configured)
        {
            if (bsp::g_metrics.reset_start_cycles != 0U)
            {
                bsp::g_metrics.last_reset_recovery_cycles =
                    bsp::dwt_cycles() - bsp::g_metrics.reset_start_cycles;
                bsp::g_metrics.reset_start_cycles = 0U;
            }
            discard(g_dcd.submit_transfer(k_bulk_out, m_bulk_rx));
            discard(g_dcd.submit_transfer(k_int_out, m_int_rx));
        }
    }

    [[nodiscard]] error on_interface_changed(uint8_t iface, uint8_t alt) noexcept override
    {
        if (iface != 0U || alt > 1U)
        {
            return error::invalid_argument;
        }
        m_alt = alt;
        m_bulk_in_pending = false;
        m_int_in_pending = false;
        m_iso_in_pending = false;
        if (m_configured)
        {
            discard(g_dcd.submit_transfer(k_bulk_out, m_bulk_rx));
            discard(g_dcd.submit_transfer(k_int_out, m_int_rx));
            if (m_alt == 1U)
            {
                discard(g_dcd.submit_transfer(k_iso_out, m_iso_rx));
            }
        }
        return error::ok;
    }

    void on_transfer_complete(const pal::dcd_event& ev) noexcept override
    {
        if (ev.endpoint == k_bulk_out)
        {
            if (ev.status == pal::transfer_status::completed)
            {
                ++m_bulk_rx_cnt;
                if (m_bulk_mode == 0U && ev.actual_length > 0U && !m_bulk_in_pending)
                {
                    std::copy_n(m_bulk_rx.begin(), ev.actual_length, m_bulk_tx.begin());
                    m_bulk_tx_start = bsp::dwt_cycles();
                    if (g_dcd.submit_transfer(k_bulk_in, std::span<uint8_t>{m_bulk_tx}.first(
                                                             ev.actual_length)) == error::ok)
                    {
                        m_bulk_in_pending = true;
                    }
                }
            }
            if (m_configured && ev.status != pal::transfer_status::cancelled)
            {
                discard(g_dcd.submit_transfer(k_bulk_out, m_bulk_rx));
            }
        }
        else if (ev.endpoint == k_bulk_in)
        {
            m_bulk_in_pending = false;
            if (ev.status == pal::transfer_status::completed)
            {
                ++m_bulk_tx_cnt;
                bsp::g_metrics.record_xfer_latency(bsp::dwt_cycles() - m_bulk_tx_start);
            }
        }
        else if (ev.endpoint == k_int_out)
        {
            if (ev.status == pal::transfer_status::completed)
            {
                ++m_int_rx_cnt;
                if (ev.actual_length > 0U && !m_int_in_pending)
                {
                    std::copy_n(m_int_rx.begin(), ev.actual_length, m_int_tx.begin());
                    if (g_dcd.submit_transfer(k_int_in, std::span<uint8_t>{m_int_tx}.first(
                                                            ev.actual_length)) == error::ok)
                    {
                        m_int_in_pending = true;
                    }
                }
            }
            if (m_configured && ev.status != pal::transfer_status::cancelled)
            {
                discard(g_dcd.submit_transfer(k_int_out, m_int_rx));
            }
        }
        else if (ev.endpoint == k_int_in)
        {
            m_int_in_pending = false;
        }
        else if (ev.endpoint == k_iso_out)
        {
            if (m_configured && m_alt == 1U && ev.status != pal::transfer_status::cancelled)
            {
                discard(g_dcd.submit_transfer(k_iso_out, m_iso_rx));
            }
        }
        else if (ev.endpoint == k_iso_in)
        {
            m_iso_in_pending = false;
            if (ev.status == pal::transfer_status::completed)
            {
                ++m_iso_tx_cnt;
            }
        }
    }

    // device_listener
    void on_state_changed(iris::device::device_state state) noexcept override
    {
        if (state == iris::device::device_state::default_)
        {
            ++bsp::g_metrics.reset_count;
            bsp::g_metrics.reset_start_cycles = bsp::dwt_cycles();
        }
    }

private:
    iris::device::device_stack<4U, 4U, 512U> m_stack;
    bool m_configured{false};
    uint8_t m_alt{0U};
    uint8_t m_bulk_mode{0U};
    bool m_bulk_in_pending{false};
    bool m_int_in_pending{false};
    bool m_iso_in_pending{false};
    uint32_t m_bulk_tx_start{0U};
    uint32_t m_bulk_rx_cnt{0U};
    uint32_t m_bulk_tx_cnt{0U};
    uint32_t m_int_rx_cnt{0U};
    uint32_t m_iso_tx_cnt{0U};
    uint8_t m_iso_seq{0U};
    std::array<uint8_t, 64U> m_bulk_rx{};
    std::array<uint8_t, 64U> m_bulk_tx{};
    std::array<uint8_t, 64U> m_int_rx{};
    std::array<uint8_t, 64U> m_int_tx{};
    std::array<uint8_t, 128U> m_iso_rx{};
    std::array<uint8_t, 128U> m_iso_tx{};
    std::array<uint8_t, 64U> m_ctrl_echo{};
    size_t m_ctrl_echo_len{0U};

    std::array<uint8_t, 18U> m_dev{18U,   0x01U, 0x00U,    0x02U,    0xFFU,    0x00U,
                                   0x00U, 64U,   k_vid_lo, k_vid_hi, k_pid_lo, k_pid_hi,
                                   0x01U, 0x01U, 1U,       2U,       3U,       1U};
    // Config: 9 + Alt0 (9 + 4*7=37) + Alt1 (9 + 6*7=51) = 97 bytes
    std::array<uint8_t, 97U> m_cfg{
        9U, 0x02U, 97U, 0U, 1U, 1U, 0U, 0x80U, 50U,
        // IF0 Alt0: Bulk EP1 + Int EP2
        9U, 0x04U, 0U, 0U, 4U, 0xFFU, 0x00U, 0x00U, 0U, 7U, 0x05U, 0x01U, 0x02U, 64U, 0U, 0U, 7U,
        0x05U, 0x81U, 0x02U, 64U, 0U, 0U, 7U, 0x05U, 0x02U, 0x03U, 64U, 0U, 1U, 7U, 0x05U, 0x82U,
        0x03U, 64U, 0U, 1U,
        // IF0 Alt1: Bulk EP1 + Int EP2 + Iso EP3 (128B)
        9U, 0x04U, 0U, 1U, 6U, 0xFFU, 0x00U, 0x00U, 0U, 7U, 0x05U, 0x01U, 0x02U, 64U, 0U, 0U, 7U,
        0x05U, 0x81U, 0x02U, 64U, 0U, 0U, 7U, 0x05U, 0x02U, 0x03U, 64U, 0U, 1U, 7U, 0x05U, 0x82U,
        0x03U, 64U, 0U, 1U, 7U, 0x05U, 0x03U, 0x01U, 128U, 0U, 1U, 7U, 0x05U, 0x83U, 0x01U, 128U,
        0U, 1U};
    std::array<pal::dcd_endpoint_config, 4U> m_eps_alt0{
        pal::dcd_endpoint_config{k_bulk_out, usb::transfer_type::bulk, 64U, 1U, 0U},
        pal::dcd_endpoint_config{k_bulk_in, usb::transfer_type::bulk, 64U, 1U, 0U},
        pal::dcd_endpoint_config{k_int_out, usb::transfer_type::interrupt, 64U, 1U, 1U},
        pal::dcd_endpoint_config{k_int_in, usb::transfer_type::interrupt, 64U, 1U, 1U}};
    std::array<pal::dcd_endpoint_config, 6U> m_eps_alt1{
        pal::dcd_endpoint_config{k_bulk_out, usb::transfer_type::bulk, 64U, 1U, 0U},
        pal::dcd_endpoint_config{k_bulk_in, usb::transfer_type::bulk, 64U, 1U, 0U},
        pal::dcd_endpoint_config{k_int_out, usb::transfer_type::interrupt, 64U, 1U, 1U},
        pal::dcd_endpoint_config{k_int_in, usb::transfer_type::interrupt, 64U, 1U, 1U},
        pal::dcd_endpoint_config{k_iso_out, usb::transfer_type::isochronous, 128U, 1U, 1U},
        pal::dcd_endpoint_config{k_iso_in, usb::transfer_type::isochronous, 128U, 1U, 1U}};
};

// ── Profile 2: CDC ACM ───────────────────────────────────────

class cdc_acm_profile final : public profile_base,
                              public iris::device::descriptor_provider,
                              public iris::device::control_handler
{
public:
    static constexpr usb::endpoint_address k_ep_int_in{0x82U};
    static constexpr usb::endpoint_address k_ep_bulk_out{0x01U};
    static constexpr usb::endpoint_address k_ep_bulk_in{0x81U};

    cdc_acm_profile() noexcept
        : m_stack(g_dcd, *this)
    {
    }

    [[nodiscard]] bool start() noexcept override
    {
        if (m_stack.register_interface_handler(0U, *this) != error::ok ||
            m_stack.register_interface_handler(1U, *this) != error::ok)
        {
            return false;
        }
        return m_stack.start() == error::ok;
    }

    void poll() noexcept override
    {
        discard(m_stack.poll());
    }

    void print_info() const noexcept override
    {
        bsp::uart_puts("PROFILE cdc_acm baud=");
        bsp::uart_put_u32(m_acm.coding().dw_dte_rate);
        bsp::uart_puts(" dtr=");
        bsp::uart_put_u32((m_acm.control_line_state() & 1U) != 0U ? 1U : 0U);
        bsp::uart_puts(" rts=");
        bsp::uart_put_u32((m_acm.control_line_state() & 2U) != 0U ? 1U : 0U);
        bsp::uart_puts(" rx=");
        bsp::uart_put_u32(m_rx_bytes);
        bsp::uart_puts("\r\n");
    }

    [[nodiscard]] result<std::span<const uint8_t>> descriptor(uint8_t type, uint8_t index, uint16_t,
                                                              usb::speed) const noexcept override
    {
        if (type == usb::ch9::k_descriptor_device && index == 0U)
        {
            return std::span<const uint8_t>{m_dev};
        }
        if (type == usb::ch9::k_descriptor_configuration && index == 0U)
        {
            return std::span<const uint8_t>{m_cfg};
        }
        if (type == usb::ch9::k_descriptor_string)
        {
            return common_string(index);
        }
        return error::not_found;
    }
    [[nodiscard]] result<uint8_t> interface_count(uint8_t cfg) const noexcept override
    {
        return cfg == 1U ? result<uint8_t>{uint8_t{2U}} : result<uint8_t>{error::not_found};
    }
    [[nodiscard]] result<std::span<const pal::dcd_endpoint_config>>
    endpoints(uint8_t cfg, uint8_t iface, uint8_t alt, usb::speed) const noexcept override
    {
        if (cfg == 1U && iface == 0U && alt == 0U)
        {
            return std::span<const pal::dcd_endpoint_config>{m_comm_eps};
        }
        if (cfg == 1U && iface == 1U && alt == 0U)
        {
            return std::span<const pal::dcd_endpoint_config>{m_data_eps};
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

    [[nodiscard]] result<size_t> handle_request(const usb::setup_packet& setup,
                                                std::span<uint8_t> data) noexcept override
    {
        return m_acm.handle_request(setup, data);
    }
    void on_configuration_changed(uint8_t cfg) noexcept override
    {
        m_acm.on_configuration_changed(cfg);
        m_configured = (cfg != 0U);
        m_tx_pending = false;
        m_zlp_needed = false;
        if (m_configured)
        {
            discard(g_dcd.submit_transfer(k_ep_bulk_out, m_rx_buf));
        }
    }
    void on_transfer_complete(const pal::dcd_event& ev) noexcept override
    {
        if (ev.endpoint == k_ep_bulk_out && ev.status == pal::transfer_status::completed)
        {
            m_rx_bytes += ev.actual_length;
            if (ev.actual_length > 0U && !m_tx_pending)
            {
                std::copy_n(m_rx_buf.begin(), ev.actual_length, m_tx_buf.begin());
                m_zlp_needed = (ev.actual_length % 64U) == 0U;
                m_tx_start = bsp::dwt_cycles();
                if (g_dcd.submit_transfer(k_ep_bulk_in, std::span<uint8_t>{m_tx_buf}.first(
                                                            ev.actual_length)) == error::ok)
                {
                    m_tx_pending = true;
                }
            }
            else if (m_configured)
            {
                discard(g_dcd.submit_transfer(k_ep_bulk_out, m_rx_buf));
            }
        }
        else if (ev.endpoint == k_ep_bulk_in)
        {
            if (m_zlp_needed && ev.status == pal::transfer_status::completed)
            {
                m_zlp_needed = false;
                if (g_dcd.submit_transfer(k_ep_bulk_in, {}) == error::ok)
                {
                    return;
                }
            }
            m_tx_pending = false;
            if (ev.status == pal::transfer_status::completed)
            {
                bsp::g_metrics.record_xfer_latency(bsp::dwt_cycles() - m_tx_start);
            }
            if (m_configured)
            {
                discard(g_dcd.submit_transfer(k_ep_bulk_out, m_rx_buf));
            }
        }
    }

private:
    iris::device::device_stack<4U, 4U, 512U> m_stack;
    iris::cdc::acm_device m_acm{};
    bool m_configured{false};
    bool m_tx_pending{false};
    bool m_zlp_needed{false};
    uint32_t m_tx_start{0U};
    uint32_t m_rx_bytes{0U};
    std::array<uint8_t, 64U> m_rx_buf{};
    std::array<uint8_t, 64U> m_tx_buf{};

    std::array<uint8_t, 18U> m_dev{18U,   0x01U, 0x00U,    0x02U,    0x02U,    0x00U,
                                   0x00U, 64U,   k_vid_lo, k_vid_hi, k_pid_lo, k_pid_hi,
                                   0x02U, 0x01U, 1U,       2U,       3U,       1U};
    std::array<uint8_t, 67U> m_cfg{
        9U,    0x02U, 67U,   0U,    2U,    1U,    0U,    0x80U, 50U,   9U,    0x04U, 0U,
        0U,    1U,    0x02U, 0x02U, 0x00U, 0U,    5U,    0x24U, 0x00U, 0x10U, 0x01U, // Header
        5U,    0x24U, 0x01U, 0x00U, 0x01U,                                           // Call Mgmt
        4U,    0x24U, 0x02U, 0x02U,                                                  // ACM
        5U,    0x24U, 0x06U, 0x00U, 0x01U,                                           // Union
        7U,    0x05U, 0x82U, 0x03U, 16U,   0U,    8U,    9U,    0x04U, 1U,    0U,    2U,
        0x0AU, 0x00U, 0x00U, 0U,    7U,    0x05U, 0x01U, 0x02U, 64U,   0U,    0U,    7U,
        0x05U, 0x81U, 0x02U, 64U,   0U,    0U};
    std::array<pal::dcd_endpoint_config, 1U> m_comm_eps{
        pal::dcd_endpoint_config{k_ep_int_in, usb::transfer_type::interrupt, 16U, 1U, 8U}};
    std::array<pal::dcd_endpoint_config, 2U> m_data_eps{
        pal::dcd_endpoint_config{k_ep_bulk_out, usb::transfer_type::bulk, 64U, 1U, 0U},
        pal::dcd_endpoint_config{k_ep_bulk_in, usb::transfer_type::bulk, 64U, 1U, 0U}};
};

// ── Profile 3: MSC BOT (32 KiB RAM Disk in CCMRAM) ───────────

class ccm_ram_disk final : public iris::msc::block_store
{
public:
    static constexpr uint32_t k_block_size = 512U;
    static constexpr uint32_t k_block_count = 64U; // 32 KiB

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
        std::copy_n(g_shared_store.begin() + static_cast<std::ptrdiff_t>(lba * k_block_size),
                    out.size(), out.begin());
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
                  g_shared_store.begin() + static_cast<std::ptrdiff_t>(lba * k_block_size));
        return error::ok;
    }
};

class msc_profile final : public profile_base,
                          public iris::device::descriptor_provider,
                          public iris::device::control_handler,
                          public iris::msc::bot_endpoint_control
{
public:
    static constexpr usb::endpoint_address k_bulk_out{0x01U};
    static constexpr usb::endpoint_address k_bulk_in{0x82U};

    msc_profile() noexcept
        : m_stack(g_dcd, *this)
        , m_scsi(m_disk)
        , m_bot(m_scsi, *this)
    {
        g_shared_store.fill(0U);
    }

    [[nodiscard]] bool start() noexcept override
    {
        if (m_stack.register_interface_handler(0U, *this) != error::ok)
        {
            return false;
        }
        return m_stack.start() == error::ok;
    }

    void poll() noexcept override
    {
        if (m_stack.poll() != error::ok || !m_configured)
        {
            return;
        }
        if (!m_out_pending && (m_bot.state() == iris::msc::bot_device::bot_state::idle ||
                               m_bot.state() == iris::msc::bot_device::bot_state::data_out))
        {
            if (g_dcd.submit_transfer(k_bulk_out, m_out_buf) == error::ok)
            {
                m_out_pending = true;
            }
        }
        if (!m_in_pending)
        {
            const result<size_t> n = m_bot.pull_bulk_in(m_in_buf);
            if (n.has_value() && n.value() > 0U &&
                g_dcd.submit_transfer(k_bulk_in, std::span<uint8_t>{m_in_buf}.first(n.value())) ==
                    error::ok)
            {
                m_in_pending = true;
            }
        }
    }

    [[nodiscard]] result<std::span<const uint8_t>> descriptor(uint8_t type, uint8_t index, uint16_t,
                                                              usb::speed) const noexcept override
    {
        if (type == usb::ch9::k_descriptor_device && index == 0U)
        {
            return std::span<const uint8_t>{m_dev};
        }
        if (type == usb::ch9::k_descriptor_configuration && index == 0U)
        {
            return std::span<const uint8_t>{m_cfg};
        }
        if (type == usb::ch9::k_descriptor_string)
        {
            return common_string(index);
        }
        return error::not_found;
    }
    [[nodiscard]] result<uint8_t> interface_count(uint8_t cfg) const noexcept override
    {
        return cfg == 1U ? result<uint8_t>{uint8_t{1U}} : result<uint8_t>{error::not_found};
    }
    [[nodiscard]] result<std::span<const pal::dcd_endpoint_config>>
    endpoints(uint8_t cfg, uint8_t iface, uint8_t alt, usb::speed) const noexcept override
    {
        if (cfg == 1U && iface == 0U && alt == 0U)
        {
            return std::span<const pal::dcd_endpoint_config>{m_eps};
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

    [[nodiscard]] result<size_t> handle_request(const usb::setup_packet& setup,
                                                std::span<uint8_t> data) noexcept override
    {
        return m_bot.handle_request(setup, data);
    }
    void on_configuration_changed(uint8_t cfg) noexcept override
    {
        m_bot.on_configuration_changed(cfg);
        m_configured = (cfg != 0U);
        m_out_pending = false;
        m_in_pending = false;
    }
    void on_transfer_complete(const pal::dcd_event& ev) noexcept override
    {
        if (ev.endpoint == k_bulk_out)
        {
            m_out_pending = false;
            if (ev.status == pal::transfer_status::completed)
            {
                discard(m_bot.feed_bulk_out(
                    std::span<const uint8_t>{m_out_buf}.first(ev.actual_length)));
            }
        }
        else if (ev.endpoint == k_bulk_in)
        {
            m_in_pending = false;
            m_bot.on_transfer_complete(ev);
        }
    }
    void on_endpoint_halt_cleared(usb::endpoint_address ep) noexcept override
    {
        m_bot.on_endpoint_halt_cleared(ep);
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
    iris::device::device_stack<4U, 4U, 512U> m_stack;
    ccm_ram_disk m_disk{};
    iris::msc::scsi_block_device m_scsi;
    iris::msc::bot_device m_bot;
    bool m_configured{false};
    bool m_out_pending{false};
    bool m_in_pending{false};
    std::array<uint8_t, 512U> m_out_buf{};
    std::array<uint8_t, 512U> m_in_buf{};

    std::array<uint8_t, 18U> m_dev{18U,   0x01U, 0x00U,    0x02U,    0x00U,    0x00U,
                                   0x00U, 64U,   k_vid_lo, k_vid_hi, k_pid_lo, k_pid_hi,
                                   0x03U, 0x01U, 1U,       2U,       3U,       1U};
    std::array<uint8_t, 32U> m_cfg{9U,    0x02U, 32U,   0U,    1U,    1U,    0U,    0x80U,
                                   50U,   9U,    0x04U, 0U,    0U,    2U,    0x08U, 0x06U,
                                   0x50U, 0U,    7U,    0x05U, 0x01U, 0x02U, 64U,   0U,
                                   0U,    7U,    0x05U, 0x82U, 0x02U, 64U,   0U,    0U};
    std::array<pal::dcd_endpoint_config, 2U> m_eps{
        pal::dcd_endpoint_config{k_bulk_out, usb::transfer_type::bulk, 64U, 1U, 0U},
        pal::dcd_endpoint_config{k_bulk_in, usb::transfer_type::bulk, 64U, 1U, 0U}};
};

// ── Profile 4: HID Boot Keyboard ─────────────────────────────

class hid_profile final : public profile_base,
                          public iris::device::descriptor_provider,
                          public iris::device::control_handler
{
public:
    static constexpr usb::endpoint_address k_int_in{0x81U};

    hid_profile() noexcept
        : m_stack(g_dcd, *this)
        , m_hid(0U, true)
    {
        const auto rdesc = iris::hid::boot_keyboard_report_descriptor();
        discard(m_hid.set_report_descriptor(rdesc));
        const uint16_t rlen = static_cast<uint16_t>(rdesc.size());
        m_cfg[25U] = static_cast<uint8_t>(rlen & 0xFFU);
        m_cfg[26U] = static_cast<uint8_t>(rlen >> 8U);
    }

    [[nodiscard]] bool start() noexcept override
    {
        if (m_stack.register_interface_handler(0U, *this) != error::ok)
        {
            return false;
        }
        return m_stack.start() == error::ok;
    }

    void poll() noexcept override
    {
        if (m_stack.poll() != error::ok)
        {
            return;
        }
        if (m_configured && !m_in_pending)
        {
            m_report[0] = 0U;
            m_report[1] = 0U;
            m_report[2] = 0U; // Released (no spurious key presses on host desktop!)
            if (g_dcd.submit_transfer(k_int_in, m_report) == error::ok)
            {
                m_in_pending = true;
            }
        }
    }

    [[nodiscard]] result<std::span<const uint8_t>> descriptor(uint8_t type, uint8_t index, uint16_t,
                                                              usb::speed) const noexcept override
    {
        if (type == usb::ch9::k_descriptor_device && index == 0U)
        {
            return std::span<const uint8_t>{m_dev};
        }
        if (type == usb::ch9::k_descriptor_configuration && index == 0U)
        {
            return std::span<const uint8_t>{m_cfg};
        }
        if (type == usb::ch9::k_descriptor_string)
        {
            return common_string(index);
        }
        return error::not_found;
    }
    [[nodiscard]] result<uint8_t> interface_count(uint8_t cfg) const noexcept override
    {
        return cfg == 1U ? result<uint8_t>{uint8_t{1U}} : result<uint8_t>{error::not_found};
    }
    [[nodiscard]] result<std::span<const pal::dcd_endpoint_config>>
    endpoints(uint8_t cfg, uint8_t iface, uint8_t alt, usb::speed) const noexcept override
    {
        if (cfg == 1U && iface == 0U && alt == 0U)
        {
            return std::span<const pal::dcd_endpoint_config>{m_eps};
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

    [[nodiscard]] result<size_t> handle_request(const usb::setup_packet& setup,
                                                std::span<uint8_t> data) noexcept override
    {
        return m_hid.handle_request(setup, data);
    }
    void on_configuration_changed(uint8_t cfg) noexcept override
    {
        m_hid.on_configuration_changed(cfg);
        m_configured = (cfg != 0U);
        m_in_pending = false;
    }
    void on_transfer_complete(const pal::dcd_event& ev) noexcept override
    {
        if (ev.endpoint == k_int_in)
        {
            m_in_pending = false;
        }
    }

private:
    iris::device::device_stack<4U, 4U, 512U> m_stack;
    iris::hid::hid_device m_hid;
    bool m_configured{false};
    bool m_in_pending{false};
    std::array<uint8_t, 8U> m_report{};

    std::array<uint8_t, 18U> m_dev{18U,   0x01U, 0x00U,    0x02U,    0x00U,    0x00U,
                                   0x00U, 64U,   k_vid_lo, k_vid_hi, k_pid_lo, k_pid_hi,
                                   0x04U, 0x01U, 1U,       2U,       3U,       1U};
    std::array<uint8_t, 34U> m_cfg{9U, 0x02U, 34U,   0U,    1U, 1U,    0U,    0x80U, 50U,
                                   9U, 0x04U, 0U,    0U,    1U, 0x03U, 0x01U, 0x01U, 0U,
                                   9U, 0x21U, 0x11U, 0x01U, 0U, 1U,    0x22U, 0U,    0U,
                                   7U, 0x05U, 0x81U, 0x03U, 8U, 0U,    10U};
    std::array<pal::dcd_endpoint_config, 1U> m_eps{
        pal::dcd_endpoint_config{k_int_in, usb::transfer_type::interrupt, 8U, 1U, 10U}};
};

// ── Profile 5: CDC ECM ───────────────────────────────────────

class ecm_profile final : public profile_base,
                          public iris::device::descriptor_provider,
                          public iris::device::control_handler
{
public:
    static constexpr usb::endpoint_address k_ep_int_in{0x82U};
    static constexpr usb::endpoint_address k_ep_bulk_out{0x01U};
    static constexpr usb::endpoint_address k_ep_bulk_in{0x81U};

    ecm_profile() noexcept
        : m_stack(g_dcd, *this)
        , m_ecm(m_nic, 0U, 1U, 12'000'000U)
    {
    }

    [[nodiscard]] bool start() noexcept override
    {
        if (m_stack.register_interface_handler(0U, *this) != error::ok ||
            m_stack.register_interface_handler(1U, *this) != error::ok)
        {
            return false;
        }
        return m_stack.start() == error::ok;
    }

    void poll() noexcept override
    {
        if (m_stack.poll() != error::ok)
        {
            return;
        }
        if (m_configured && !m_int_pending && m_ecm.has_pending_notification())
        {
            const result<size_t> n = m_ecm.pop_notification(m_int_buf);
            if (n.has_value() && n.value() > 0U &&
                g_dcd.submit_transfer(k_ep_int_in,
                                      std::span<uint8_t>{m_int_buf}.first(n.value())) == error::ok)
            {
                m_int_pending = true;
            }
        }
        if (m_active && !m_in_pending)
        {
            const result<size_t> n = m_ecm.pull_bulk_in(m_in_buf);
            if (n.has_value() && n.value() > 0U &&
                g_dcd.submit_transfer(k_ep_bulk_in,
                                      std::span<uint8_t>{m_in_buf}.first(n.value())) == error::ok)
            {
                m_in_pending = true;
            }
        }
    }

    [[nodiscard]] result<std::span<const uint8_t>> descriptor(uint8_t type, uint8_t index, uint16_t,
                                                              usb::speed) const noexcept override
    {
        if (type == usb::ch9::k_descriptor_device && index == 0U)
        {
            return std::span<const uint8_t>{m_dev};
        }
        if (type == usb::ch9::k_descriptor_configuration && index == 0U)
        {
            return std::span<const uint8_t>{m_cfg};
        }
        if (type == usb::ch9::k_descriptor_string)
        {
            return common_string(index);
        }
        return error::not_found;
    }
    [[nodiscard]] result<uint8_t> interface_count(uint8_t cfg) const noexcept override
    {
        return cfg == 1U ? result<uint8_t>{uint8_t{2U}} : result<uint8_t>{error::not_found};
    }
    [[nodiscard]] result<std::span<const pal::dcd_endpoint_config>>
    endpoints(uint8_t cfg, uint8_t iface, uint8_t alt, usb::speed) const noexcept override
    {
        if (cfg == 1U && iface == 0U && alt == 0U)
        {
            return std::span<const pal::dcd_endpoint_config>{m_comm};
        }
        if (cfg == 1U && iface == 1U && alt == 0U)
        {
            return std::span<const pal::dcd_endpoint_config>{};
        }
        if (cfg == 1U && iface == 1U && alt == 1U)
        {
            return std::span<const pal::dcd_endpoint_config>{m_data};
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

    [[nodiscard]] result<size_t> handle_request(const usb::setup_packet& setup,
                                                std::span<uint8_t> data) noexcept override
    {
        return m_ecm.handle_request(setup, data);
    }
    void on_configuration_changed(uint8_t cfg) noexcept override
    {
        m_configured = (cfg != 0U);
        m_active = false;
        m_in_pending = false;
        m_int_pending = false;
    }
    [[nodiscard]] error on_interface_changed(uint8_t iface, uint8_t alt) noexcept override
    {
        const error err = m_ecm.on_interface_changed(iface, alt);
        if (err == error::ok && iface == 1U)
        {
            m_active = (alt == 1U);
            m_in_pending = false;
            if (m_active)
            {
                discard(g_dcd.submit_transfer(k_ep_bulk_out, m_out_buf));
            }
        }
        return err;
    }
    void on_transfer_complete(const pal::dcd_event& ev) noexcept override
    {
        if (ev.endpoint == k_ep_bulk_out)
        {
            if (ev.status == pal::transfer_status::completed && ev.actual_length > 0U)
            {
                discard(m_ecm.feed_bulk_out(
                    std::span<const uint8_t>{m_out_buf}.first(ev.actual_length)));
            }
            if (m_active && ev.status != pal::transfer_status::cancelled)
            {
                discard(g_dcd.submit_transfer(k_ep_bulk_out, m_out_buf));
            }
        }
        else if (ev.endpoint == k_ep_bulk_in)
        {
            m_in_pending = false;
        }
        else if (ev.endpoint == k_ep_int_in)
        {
            m_int_pending = false;
        }
    }

private:
    iris::device::device_stack<4U, 4U, 512U> m_stack;
    loopback_nic m_nic{};
    iris::cdc::ecm_device m_ecm;
    bool m_configured{false};
    bool m_active{false};
    bool m_in_pending{false};
    bool m_int_pending{false};
    std::array<uint8_t, 16U> m_int_buf{};
    std::array<uint8_t, 1536U> m_out_buf{};
    std::array<uint8_t, 1536U> m_in_buf{};

    std::array<uint8_t, 18U> m_dev{18U,   0x01U, 0x00U,    0x02U,    0x02U,    0x00U,
                                   0x00U, 64U,   k_vid_lo, k_vid_hi, k_pid_lo, k_pid_hi,
                                   0x05U, 0x01U, 1U,       2U,       3U,       1U};
    // 9 + 9 + 5(Hdr) + 5(Union) + 13(ECM) + 7(Int) + 9(IF1 alt0) + 9(IF1 alt1) + 7 + 7 = 80B
    std::array<uint8_t, 80U> m_cfg{
        9U,    0x02U, 80U,   0U,    2U,    1U,    0U,    0x80U, 50U,   9U,    0x04U, 0U,
        0U,    1U,    0x02U, 0x06U, 0x00U, 0U,    5U,    0x24U, 0x00U, 0x20U, 0x01U, 5U,
        0x24U, 0x06U, 0x00U, 0x01U, 13U,   0x24U, 0x0FU, 3U,    0U,    0U,    0U,    0U,
        0xEAU, 0x05U, 0U,    0U,    0U,    7U,    0x05U, 0x82U, 0x03U, 16U,   0U,    8U,
        9U,    0x04U, 1U,    0U,    0U,    0x0AU, 0x00U, 0x00U, 0U,    9U,    0x04U, 1U,
        1U,    2U,    0x0AU, 0x00U, 0x00U, 0U,    7U,    0x05U, 0x01U, 0x02U, 64U,   0U,
        0U,    7U,    0x05U, 0x81U, 0x02U, 64U,   0U,    0U};
    std::array<pal::dcd_endpoint_config, 1U> m_comm{
        pal::dcd_endpoint_config{k_ep_int_in, usb::transfer_type::interrupt, 16U, 1U, 8U}};
    std::array<pal::dcd_endpoint_config, 2U> m_data{
        pal::dcd_endpoint_config{k_ep_bulk_out, usb::transfer_type::bulk, 64U, 1U, 0U},
        pal::dcd_endpoint_config{k_ep_bulk_in, usb::transfer_type::bulk, 64U, 1U, 0U}};
};

// ── Profile 6: CDC NCM ───────────────────────────────────────

class ncm_profile final : public profile_base,
                          public iris::device::descriptor_provider,
                          public iris::device::control_handler
{
public:
    static constexpr usb::endpoint_address k_ep_int_in{0x82U};
    static constexpr usb::endpoint_address k_ep_bulk_out{0x01U};
    static constexpr usb::endpoint_address k_ep_bulk_in{0x81U};

    ncm_profile() noexcept
        : m_stack(g_dcd, *this)
        , m_ncm(m_nic)
    {
    }

    [[nodiscard]] bool start() noexcept override
    {
        if (m_stack.register_interface_handler(0U, *this) != error::ok ||
            m_stack.register_interface_handler(1U, *this) != error::ok)
        {
            return false;
        }
        return m_stack.start() == error::ok;
    }

    void poll() noexcept override
    {
        if (m_stack.poll() != error::ok)
        {
            return;
        }
        if (m_configured && !m_int_pending && m_ncm.has_pending_notification())
        {
            const result<size_t> n = m_ncm.pop_notification(m_int_buf);
            if (n.has_value() && n.value() > 0U &&
                g_dcd.submit_transfer(k_ep_int_in,
                                      std::span<uint8_t>{m_int_buf}.first(n.value())) == error::ok)
            {
                m_int_pending = true;
            }
        }
        if (m_active && !m_in_pending)
        {
            const result<size_t> n = m_ncm.pull_bulk_in(m_in_buf);
            if (n.has_value() && n.value() > 0U &&
                g_dcd.submit_transfer(k_ep_bulk_in,
                                      std::span<uint8_t>{m_in_buf}.first(n.value())) == error::ok)
            {
                m_in_pending = true;
            }
        }
    }

    [[nodiscard]] result<std::span<const uint8_t>> descriptor(uint8_t type, uint8_t index, uint16_t,
                                                              usb::speed) const noexcept override
    {
        if (type == usb::ch9::k_descriptor_device && index == 0U)
        {
            return std::span<const uint8_t>{m_dev};
        }
        if (type == usb::ch9::k_descriptor_configuration && index == 0U)
        {
            return std::span<const uint8_t>{m_cfg};
        }
        if (type == usb::ch9::k_descriptor_string)
        {
            return common_string(index);
        }
        return error::not_found;
    }
    [[nodiscard]] result<uint8_t> interface_count(uint8_t cfg) const noexcept override
    {
        return cfg == 1U ? result<uint8_t>{uint8_t{2U}} : result<uint8_t>{error::not_found};
    }
    [[nodiscard]] result<std::span<const pal::dcd_endpoint_config>>
    endpoints(uint8_t cfg, uint8_t iface, uint8_t alt, usb::speed) const noexcept override
    {
        if (cfg == 1U && iface == 0U && alt == 0U)
        {
            return std::span<const pal::dcd_endpoint_config>{m_comm};
        }
        if (cfg == 1U && iface == 1U && alt == 0U)
        {
            return std::span<const pal::dcd_endpoint_config>{};
        }
        if (cfg == 1U && iface == 1U && alt == 1U)
        {
            return std::span<const pal::dcd_endpoint_config>{m_data};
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

    [[nodiscard]] result<size_t> handle_request(const usb::setup_packet& setup,
                                                std::span<uint8_t> data) noexcept override
    {
        return m_ncm.handle_request(setup, data);
    }
    void on_configuration_changed(uint8_t cfg) noexcept override
    {
        m_ncm.on_configuration_changed(cfg);
        m_configured = (cfg != 0U);
        m_active = false;
        m_in_pending = false;
        m_int_pending = false;
    }
    [[nodiscard]] error on_interface_changed(uint8_t iface, uint8_t alt) noexcept override
    {
        const error err = m_ncm.on_interface_changed(iface, alt);
        if (err == error::ok && iface == 1U)
        {
            m_active = (alt == 1U);
            m_in_pending = false;
            if (m_active)
            {
                discard(g_dcd.submit_transfer(k_ep_bulk_out, m_out_buf));
            }
        }
        return err;
    }
    void on_transfer_complete(const pal::dcd_event& ev) noexcept override
    {
        if (ev.endpoint == k_ep_bulk_out)
        {
            if (ev.status == pal::transfer_status::completed && ev.actual_length > 0U)
            {
                discard(m_ncm.feed_bulk_out(
                    std::span<const uint8_t>{m_out_buf}.first(ev.actual_length)));
            }
            if (m_active && ev.status != pal::transfer_status::cancelled)
            {
                discard(g_dcd.submit_transfer(k_ep_bulk_out, m_out_buf));
            }
        }
        else if (ev.endpoint == k_ep_bulk_in)
        {
            m_in_pending = false;
        }
        else if (ev.endpoint == k_ep_int_in)
        {
            m_int_pending = false;
        }
    }

private:
    iris::device::device_stack<4U, 4U, 512U> m_stack;
    loopback_nic m_nic{};
    iris::cdc::ncm_device m_ncm;
    bool m_configured{false};
    bool m_active{false};
    bool m_in_pending{false};
    bool m_int_pending{false};
    std::array<uint8_t, 16U> m_int_buf{};
    std::array<uint8_t, 2048U> m_out_buf{};
    std::array<uint8_t, 2048U> m_in_buf{};

    std::array<uint8_t, 18U> m_dev{18U,   0x01U, 0x00U,    0x02U,    0x02U,    0x00U,
                                   0x00U, 64U,   k_vid_lo, k_vid_hi, k_pid_lo, k_pid_hi,
                                   0x06U, 0x01U, 1U,       2U,       3U,       1U};
    // 9 + 9 + 5(Hdr) + 5(Union) + 13(ECM) + 6(NCM) + 7(Int) + 9(IF1 alt0) + 9(IF1 alt1) + 7 + 7 =
    // 86B
    std::array<uint8_t, 86U> m_cfg{
        9U,    0x02U, 86U,   0U,    2U,    1U,    0U,    0x80U, 50U,   9U,    0x04U, 0U,    0U,
        1U,    0x02U, 0x0DU, 0x00U, 0U,    5U,    0x24U, 0x00U, 0x20U, 0x01U, 5U,    0x24U, 0x06U,
        0x00U, 0x01U, 13U,   0x24U, 0x0FU, 3U,    0U,    0U,    0U,    0U,    0xEAU, 0x05U, 0U,
        0U,    0U,    6U,    0x24U, 0x1AU, 0x00U, 0x01U, 0x00U, 7U,    0x05U, 0x82U, 0x03U, 16U,
        0U,    8U,    9U,    0x04U, 1U,    0U,    0U,    0x0AU, 0x00U, 0x01U, 0U,    9U,    0x04U,
        1U,    1U,    2U,    0x0AU, 0x00U, 0x01U, 0U,    7U,    0x05U, 0x01U, 0x02U, 64U,   0U,
        0U,    7U,    0x05U, 0x81U, 0x02U, 64U,   0U,    0U};
    std::array<pal::dcd_endpoint_config, 1U> m_comm{
        pal::dcd_endpoint_config{k_ep_int_in, usb::transfer_type::interrupt, 16U, 1U, 8U}};
    std::array<pal::dcd_endpoint_config, 2U> m_data{
        pal::dcd_endpoint_config{k_ep_bulk_out, usb::transfer_type::bulk, 64U, 1U, 0U},
        pal::dcd_endpoint_config{k_ep_bulk_in, usb::transfer_type::bulk, 64U, 1U, 0U}};
};

// ── Profile 7: RNDIS ─────────────────────────────────────────

class rndis_profile final : public profile_base,
                            public iris::device::descriptor_provider,
                            public iris::device::control_handler
{
public:
    static constexpr usb::endpoint_address k_ep_int_in{0x82U};
    static constexpr usb::endpoint_address k_ep_bulk_out{0x01U};
    static constexpr usb::endpoint_address k_ep_bulk_in{0x81U};

    rndis_profile() noexcept
        : m_stack(g_dcd, *this)
        , m_rndis(m_nic, 0U)
    {
    }

    [[nodiscard]] bool start() noexcept override
    {
        if (m_stack.register_interface_handler(0U, *this) != error::ok ||
            m_stack.register_interface_handler(1U, *this) != error::ok)
        {
            return false;
        }
        return m_stack.start() == error::ok;
    }

    void poll() noexcept override
    {
        if (m_stack.poll() != error::ok || !m_configured)
        {
            return;
        }
        if (!m_int_pending && m_rndis.has_response_available())
        {
            const result<size_t> n = m_rndis.pop_response_available(m_int_buf);
            if (n.has_value() && n.value() > 0U &&
                g_dcd.submit_transfer(k_ep_int_in,
                                      std::span<uint8_t>{m_int_buf}.first(n.value())) == error::ok)
            {
                m_int_pending = true;
            }
        }
        if (!m_in_pending && m_rndis.state() == iris::rndis::rndis_state::data_initialized)
        {
            const result<size_t> n = m_rndis.pull_bulk_in(m_in_buf);
            if (n.has_value() && n.value() > 0U &&
                g_dcd.submit_transfer(k_ep_bulk_in,
                                      std::span<uint8_t>{m_in_buf}.first(n.value())) == error::ok)
            {
                m_in_pending = true;
            }
        }
    }

    [[nodiscard]] result<std::span<const uint8_t>> descriptor(uint8_t type, uint8_t index, uint16_t,
                                                              usb::speed) const noexcept override
    {
        if (type == usb::ch9::k_descriptor_device && index == 0U)
        {
            return std::span<const uint8_t>{m_dev};
        }
        if (type == usb::ch9::k_descriptor_configuration && index == 0U)
        {
            return std::span<const uint8_t>{m_cfg};
        }
        if (type == usb::ch9::k_descriptor_string)
        {
            return common_string(index);
        }
        return error::not_found;
    }
    [[nodiscard]] result<uint8_t> interface_count(uint8_t cfg) const noexcept override
    {
        return cfg == 1U ? result<uint8_t>{uint8_t{2U}} : result<uint8_t>{error::not_found};
    }
    [[nodiscard]] result<std::span<const pal::dcd_endpoint_config>>
    endpoints(uint8_t cfg, uint8_t iface, uint8_t alt, usb::speed) const noexcept override
    {
        if (cfg == 1U && iface == 0U && alt == 0U)
        {
            return std::span<const pal::dcd_endpoint_config>{m_comm};
        }
        if (cfg == 1U && iface == 1U && alt == 0U)
        {
            return std::span<const pal::dcd_endpoint_config>{m_data};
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

    [[nodiscard]] result<size_t> handle_request(const usb::setup_packet& setup,
                                                std::span<uint8_t> data) noexcept override
    {
        return m_rndis.handle_request(setup, data);
    }
    void on_configuration_changed(uint8_t cfg) noexcept override
    {
        m_rndis.on_configuration_changed(cfg);
        m_configured = (cfg != 0U);
        m_in_pending = false;
        m_int_pending = false;
        if (m_configured)
        {
            discard(g_dcd.submit_transfer(k_ep_bulk_out, m_out_buf));
        }
    }
    void on_transfer_complete(const pal::dcd_event& ev) noexcept override
    {
        if (ev.endpoint == k_ep_bulk_out)
        {
            if (ev.status == pal::transfer_status::completed && ev.actual_length > 0U)
            {
                discard(m_rndis.feed_bulk_out(
                    std::span<const uint8_t>{m_out_buf}.first(ev.actual_length)));
            }
            if (m_configured && ev.status != pal::transfer_status::cancelled)
            {
                discard(g_dcd.submit_transfer(k_ep_bulk_out, m_out_buf));
            }
        }
        else if (ev.endpoint == k_ep_bulk_in)
        {
            m_in_pending = false;
        }
        else if (ev.endpoint == k_ep_int_in)
        {
            m_int_pending = false;
        }
    }

private:
    iris::device::device_stack<4U, 4U, 512U> m_stack;
    loopback_nic m_nic{};
    iris::rndis::rndis_device m_rndis;
    bool m_configured{false};
    bool m_in_pending{false};
    bool m_int_pending{false};
    std::array<uint8_t, 8U> m_int_buf{};
    std::array<uint8_t, 1600U> m_out_buf{};
    std::array<uint8_t, 1600U> m_in_buf{};

    std::array<uint8_t, 18U> m_dev{18U,   0x01U, 0x00U,    0x02U,    0xEFU,    0x02U,
                                   0x01U, 64U,   k_vid_lo, k_vid_hi, k_pid_lo, k_pid_hi,
                                   0x07U, 0x01U, 1U,       2U,       3U,       1U};
    // 9(Cfg) + 8(IAD) + 9(IF0 E0/01/03) + 5(Hdr)+5(Call)+4(ACM)+5(Union) + 7(Int) + 9(IF1) + 7 + 7
    // = 75B
    std::array<uint8_t, 75U> m_cfg{
        9U,    0x02U, 75U,   0U,    2U,    1U,    0U,    0x80U, 50U,   8U,    0x0BU, 0U,    2U,
        0xE0U, 0x01U, 0x03U, 0U,    9U,    0x04U, 0U,    0U,    1U,    0xE0U, 0x01U, 0x03U, 0U,
        5U,    0x24U, 0x00U, 0x10U, 0x01U, 5U,    0x24U, 0x01U, 0x00U, 0x01U, 4U,    0x24U, 0x02U,
        0x00U, 5U,    0x24U, 0x06U, 0x00U, 0x01U, 7U,    0x05U, 0x82U, 0x03U, 8U,    0U,    8U,
        9U,    0x04U, 1U,    0U,    2U,    0x0AU, 0x00U, 0x00U, 0U,    7U,    0x05U, 0x01U, 0x02U,
        64U,   0U,    0U,    7U,    0x05U, 0x81U, 0x02U, 64U,   0U,    0U};
    std::array<pal::dcd_endpoint_config, 1U> m_comm{
        pal::dcd_endpoint_config{k_ep_int_in, usb::transfer_type::interrupt, 8U, 1U, 8U}};
    std::array<pal::dcd_endpoint_config, 2U> m_data{
        pal::dcd_endpoint_config{k_ep_bulk_out, usb::transfer_type::bulk, 64U, 1U, 0U},
        pal::dcd_endpoint_config{k_ep_bulk_in, usb::transfer_type::bulk, 64U, 1U, 0U}};
};

// ── Profile 8: UAC 2.0 Audio Headset ─────────────────────────

constexpr std::array<uint8_t, 212U> k_uac_headset_desc{
    9,  4,    0,    0,   0, 1, 1,    0x20, 0,    9,    0x24, 1,    0,    2,    4,    93, 0,  0,
    8,  0x24, 10,   4,   3, 3, 0,    0,    17,   0x24, 2,    1,    1,    1,    0,    4,  2,  3,
    0,  0,    0,    0,   0, 0, 0,    18,   0x24, 6,    3,    1,    15,   0,    0,    0,  0,  0,
    0,  0,    0,    0,   0, 0, 0,    12,   0x24, 3,    2,    1,    3,    0,    3,    4,  0,  0,
    0,  17,   0x24, 2,   5, 1, 2,    0,    4,    2,    3,    0,    0,    0,    0,    0,  0,  0,
    12, 0x24, 3,    6,   1, 1, 0,    5,    4,    0,    0,    0,    9,    4,    1,    0,  0,  1,
    2,  0x20, 0,    9,   4, 1, 1,    1,    1,    2,    0x20, 0,    16,   0x24, 1,    1,  0,  1,
    1,  0,    0,    0,   2, 3, 0,    0,    0,    0,    6,    0x24, 2,    1,    2,    16, 7,  5,
    1,  0x0D, 192,  0,   1, 8, 0x25, 1,    0,    0,    0,    0,    0,    9,    4,    2,  0,  0,
    1,  2,    0x20, 0,   9, 4, 2,    1,    1,    1,    2,    0x20, 0,    16,   0x24, 1,  6,  0,
    1,  1,    0,    0,   0, 2, 3,    0,    0,    0,    0,    6,    0x24, 2,    1,    2,  16, 7,
    5,  0x82, 0x0D, 192, 0, 1, 8,    0x25, 1,    0,    0,    0,    0,    0};
constexpr pal::dcd_endpoint_config k_uac_spk_ep{usb::endpoint_address{0x01U},
                                                usb::transfer_type::isochronous, 192U, 1U, 1U};
constexpr pal::dcd_endpoint_config k_uac_mic_ep{usb::endpoint_address{0x82U},
                                                usb::transfer_type::isochronous, 192U, 1U, 1U};

class uac_profile final : public profile_base
{
public:
    uac_profile() noexcept
        : m_stack(g_dcd, m_provider)
        , m_uac(m_stack, g_dcd, iris::uac::uac_device_config{0U, 1U, 2U}, m_spk_ring, m_mic_ring)
    {
        iris::usb::composite::configuration_builder builder{};
        const usb::interface_association_descriptor iad{0U, 3U, 1U, 0U, 0x20U, 0U};
        discard(builder.add_associated_function(iad, k_uac_headset_desc));
        discard(builder.bind_endpoints({0U, 0U, {}}));
        discard(builder.bind_endpoints({1U, 0U, {}}));
        discard(builder.bind_endpoints({1U, 1U, std::span{&k_uac_spk_ep, 1U}}));
        discard(builder.bind_endpoints({2U, 0U, {}}));
        discard(builder.bind_endpoints({2U, 1U, std::span{&k_uac_mic_ep, 1U}}));
        discard(builder.finish(1U, 0U, 0x80U, 50U));

        usb::device_descriptor dev_desc{};
        dev_desc.bcd_usb = 0x0200U;
        iris::usb::composite::apply_iad_device_codes(dev_desc);
        dev_desc.b_max_packet_size0 = 64U;
        dev_desc.id_vendor = k_vid;
        dev_desc.id_product = k_pid;
        dev_desc.bcd_device = 0x0108U;
        discard(m_provider.load(dev_desc, builder));
        m_uac.controls().volume_min = -24576;
    }

    [[nodiscard]] bool start() noexcept override
    {
        for (uint8_t i = 0U; i < 3U; ++i)
        {
            if (m_stack.register_interface_handler(i, m_uac) != error::ok)
            {
                return false;
            }
        }
        return m_stack.start() == error::ok;
    }

    void poll() noexcept override
    {
        discard(m_stack.poll());
        if (m_uac.mic_active())
        {
            std::array<uint8_t, 192U> pcm{};
            for (size_t i = 0U; i < pcm.size(); ++i)
            {
                pcm[i] = static_cast<uint8_t>((m_seq + i) & 0xFFU);
            }
            if (m_uac.write_mic_pcm(pcm) > 0U)
            {
                ++m_seq;
            }
        }
        if (m_uac.speaker_active())
        {
            std::array<uint8_t, 192U> sink{};
            discard(m_uac.read_speaker_pcm(sink));
        }
    }

private:
    iris::usb::composite::composite_provider m_provider{};
    iris::device::device_stack<4U, 4U, 512U> m_stack;
    std::array<uint8_t, 1024U> m_spk_ring{};
    std::array<uint8_t, 1024U> m_mic_ring{};
    iris::uac::uac_device m_uac;
    uint8_t m_seq{0U};
};

// ── Profile 9: UVC 1.5 Camera ────────────────────────────────

constexpr usb::endpoint_address k_uvc_ep_in{0x81U};
constexpr uint16_t k_uvc_mps = 512U; // 128 words <= 160 words TX FIFO
constexpr pal::dcd_endpoint_config k_uvc_eps{k_uvc_ep_in, usb::transfer_type::isochronous,
                                             k_uvc_mps, 1U, 1U};

class uvc_profile final : public profile_base
{
public:
    uvc_profile() noexcept
        : m_stack(g_dcd, m_provider)
        , m_uvc(g_dcd, make_uvc_cfg())
    {
        build_descriptors();
        for (size_t i = 0U; i < m_frame.size(); ++i)
        {
            m_frame[i] = static_cast<uint8_t>((i * 3U + 0x10U) & 0xFFU);
        }
    }

    [[nodiscard]] bool start() noexcept override
    {
        if (m_stack.register_interface_handler(0U, m_uvc) != error::ok ||
            m_stack.register_interface_handler(1U, m_uvc) != error::ok)
        {
            return false;
        }
        return m_stack.start() == error::ok;
    }

    void poll() noexcept override
    {
        discard(m_stack.poll());
        if (m_uvc.streaming())
        {
            const uint32_t pts = bsp::millis() * 90U;
            discard(m_uvc.submit_frame(m_frame, pts, pts,
                                       static_cast<uint16_t>(bsp::millis() & 0x7FFU)));
        }
    }

private:
    static iris::uvc::uvc_device_config make_uvc_cfg() noexcept
    {
        iris::uvc::uvc_device_config cfg{};
        cfg.vc_interface = 0U;
        cfg.vs_interface = 1U;
        cfg.vs_ep_in = k_uvc_ep_in;
        cfg.max_payload_bytes = k_uvc_mps;
        cfg.version = iris::uvc::uvc_version::v1_5;
        return cfg;
    }

    void build_descriptors() noexcept
    {
        using namespace iris::uvc;
        std::array<uint8_t, 256U> body{};
        size_t len = 0U;
        auto append = [&](const auto& d, size_t n)
        {
            if (len + n <= body.size() &&
                d.encode(std::span<uint8_t>{body}.subspan(len, n)) == error::ok)
            {
                len += n;
            }
        };
        auto append_if = [&](uint8_t num, uint8_t alt, uint8_t eps, uint8_t sub, uint8_t proto)
        {
            usb::interface_descriptor d{};
            d.b_interface_number = num;
            d.b_alternate_setting = alt;
            d.b_num_endpoints = eps;
            d.b_interface_class = k_cc_video;
            d.b_interface_sub_class = sub;
            d.b_interface_protocol = proto;
            append(d, usb::interface_descriptor::k_size);
        };

        vc_header_descriptor hdr{};
        hdr.bcd_uvc = 0x0150U;
        hdr.w_total_length = static_cast<uint16_t>(
            vc_header_descriptor::k_size + camera_terminal_descriptor::k_size +
            processing_unit_descriptor::k_size + output_terminal_descriptor::k_size);
        hdr.ba_interface_nr = 1U;

        camera_terminal_descriptor ct{};
        ct.b_terminal_id = 1U;
        processing_unit_descriptor pu{};
        pu.b_unit_id = 2U;
        pu.b_source_id = 1U;
        output_terminal_descriptor ot{};
        ot.b_terminal_id = 3U;
        ot.b_source_id = 2U;

        format_uncompressed_descriptor fmt{};
        fmt.b_format_index = 1U;
        fmt.b_num_frame_descriptors = 1U;
        fmt.guid_format = {0x59U, 0x55U, 0x59U, 0x32U, 0x00U, 0x00U, 0x10U, 0x00U,
                           0x80U, 0x00U, 0x00U, 0xAAU, 0x00U, 0x38U, 0x9BU, 0x71U};
        fmt.b_bits_per_pixel = 16U;

        frame_uncompressed_descriptor frm{};
        frm.b_frame_index = 1U;
        frm.w_width = 16U;
        frm.w_height = 16U;
        frm.dw_min_bit_rate = 122880U;
        frm.dw_max_bit_rate = 122880U;
        frm.dw_max_video_frame_buffer_size = 512U;
        frm.dw_default_frame_interval = 333333U;
        frm.dw_frame_interval = 333333U;

        vs_input_header_descriptor vs_hdr{};
        vs_hdr.b_num_formats = 1U;
        vs_hdr.w_total_length =
            static_cast<uint16_t>(vs_hdr.wire_size() + format_uncompressed_descriptor::k_size +
                                  frame_uncompressed_descriptor::k_size);
        vs_hdr.b_endpoint_address = k_uvc_ep_in.raw();
        vs_hdr.b_terminal_link = 3U;

        usb::endpoint_descriptor ep{};
        ep.b_endpoint_address = k_uvc_ep_in.raw();
        ep.bm_attributes = 0x05U;
        ep.w_max_packet_size = k_uvc_mps;
        ep.b_interval = 1U;

        append_if(0U, 0U, 0U, k_sc_videocontrol, k_pc_protocol_15);
        append(hdr, vc_header_descriptor::k_size);
        append(ct, camera_terminal_descriptor::k_size);
        append(pu, processing_unit_descriptor::k_size);
        append(ot, output_terminal_descriptor::k_size);
        append_if(1U, 0U, 0U, k_sc_videostreaming, k_pc_protocol_15);
        append(vs_hdr, vs_hdr.wire_size());
        append(fmt, format_uncompressed_descriptor::k_size);
        append(frm, frame_uncompressed_descriptor::k_size);
        append_if(1U, 1U, 1U, k_sc_videostreaming, k_pc_protocol_15);
        append(ep, usb::endpoint_descriptor::k_size);

        iris::usb::composite::configuration_builder builder{};
        const usb::interface_association_descriptor iad{
            0U, 2U, k_cc_video, k_sc_video_interface_collection, 0U, 0U};
        discard(builder.add_associated_function(iad, std::span<const uint8_t>{body}.first(len)));
        discard(builder.bind_endpoints({0U, 0U, {}}));
        discard(builder.bind_endpoints({1U, 0U, {}}));
        discard(builder.bind_endpoints({1U, 1U, std::span{&k_uvc_eps, 1U}}));
        discard(builder.finish(1U, 0U, 0x80U, 50U));

        usb::device_descriptor dev_desc{};
        dev_desc.bcd_usb = 0x0200U;
        iris::usb::composite::apply_iad_device_codes(dev_desc);
        dev_desc.b_max_packet_size0 = 64U;
        dev_desc.id_vendor = k_vid;
        dev_desc.id_product = k_pid;
        dev_desc.bcd_device = 0x0109U;
        discard(m_provider.load(dev_desc, builder));
    }

    iris::usb::composite::composite_provider m_provider{};
    iris::device::device_stack<4U, 4U, 512U> m_stack;
    iris::uvc::uvc_device m_uvc;
    std::array<uint8_t, 512U> m_frame{};
};

// ── Profile 10: Composite IAD (CDC ACM + HID on 4 endpoints) ─

constexpr std::array<uint8_t, 58U> k_comp_acm_body{
    9U,    4U,    0U,  0U,  1U, 2U,    2U, 0U, 0U,    5U,    0x24U, 0U, 0x10U, 1U, 5U,
    0x24U, 1U,    0U,  1U,  4U, 0x24U, 2U, 2U, 5U,    0x24U, 6U,    0U, 1U,    7U, 5U,
    0x82U, 3U,    16U, 0U,  8U, 9U,    4U, 1U, 0U,    2U,    0x0AU, 0U, 0U,    0U, 7U,
    5U,    0x01U, 2U,  64U, 0U, 0U,    7U, 5U, 0x81U, 2U,    64U,   0U, 0U};

class composite_profile final : public profile_base, public iris::device::control_handler
{
public:
    static constexpr usb::endpoint_address k_acm_out{0x01U};
    static constexpr usb::endpoint_address k_acm_in{0x81U};
    static constexpr usb::endpoint_address k_acm_int{0x82U};
    static constexpr usb::endpoint_address k_hid_in{0x83U};

    composite_profile() noexcept
        : m_stack(g_dcd, m_provider)
        , m_hid(2U, true)
    {
        std::array<uint8_t, 25U> hid_body{9U, 4U,    2U,    0U,    1U, 3U, 1U,    1U, 0U,
                                          9U, 0x21U, 0x11U, 0x01U, 0U, 1U, 0x22U, 0U, 0U,
                                          7U, 5U,    0x83U, 3U,    8U, 0U, 10U};
        const auto rdesc = iris::hid::boot_keyboard_report_descriptor();
        discard(m_hid.set_report_descriptor(rdesc));
        const uint16_t rlen = static_cast<uint16_t>(rdesc.size());
        hid_body[16U] = static_cast<uint8_t>(rlen & 0xFFU);
        hid_body[17U] = static_cast<uint8_t>(rlen >> 8U);

        iris::usb::composite::configuration_builder builder{};
        const usb::interface_association_descriptor acm_iad{0U, 2U, 0x02U, 0x02U, 0x00U, 0U};
        discard(builder.add_associated_function(acm_iad, k_comp_acm_body));
        discard(builder.add_interface_group(hid_body, 1U));
        discard(builder.bind_endpoints({0U, 0U, m_acm_comm_eps}));
        discard(builder.bind_endpoints({1U, 0U, m_acm_data_eps}));
        discard(builder.bind_endpoints({2U, 0U, m_hid_eps}));
        discard(builder.finish(1U, 0U, 0x80U, 50U));

        usb::device_descriptor dev_desc{};
        dev_desc.bcd_usb = 0x0200U;
        iris::usb::composite::apply_iad_device_codes(dev_desc);
        dev_desc.b_max_packet_size0 = 64U;
        dev_desc.id_vendor = k_vid;
        dev_desc.id_product = k_pid;
        dev_desc.bcd_device = 0x010AU;
        discard(m_provider.load(dev_desc, builder));
    }

    [[nodiscard]] bool start() noexcept override
    {
        if (m_stack.register_interface_handler(0U, *this) != error::ok ||
            m_stack.register_interface_handler(1U, *this) != error::ok ||
            m_stack.register_interface_handler(2U, m_hid) != error::ok)
        {
            return false;
        }
        return m_stack.start() == error::ok;
    }

    void poll() noexcept override
    {
        discard(m_stack.poll());
    }

    [[nodiscard]] result<size_t> handle_request(const usb::setup_packet& setup,
                                                std::span<uint8_t> data) noexcept override
    {
        return m_acm.handle_request(setup, data);
    }
    void on_configuration_changed(uint8_t cfg) noexcept override
    {
        m_acm.on_configuration_changed(cfg);
        m_configured = (cfg != 0U);
        m_tx_pending = false;
        if (m_configured)
        {
            discard(g_dcd.submit_transfer(k_acm_out, m_rx_buf));
        }
    }
    void on_transfer_complete(const pal::dcd_event& ev) noexcept override
    {
        if (ev.endpoint == k_acm_out && ev.status == pal::transfer_status::completed)
        {
            if (ev.actual_length > 0U && !m_tx_pending)
            {
                std::copy_n(m_rx_buf.begin(), ev.actual_length, m_tx_buf.begin());
                if (g_dcd.submit_transfer(k_acm_in, std::span<uint8_t>{m_tx_buf}.first(
                                                        ev.actual_length)) == error::ok)
                {
                    m_tx_pending = true;
                }
            }
            else if (m_configured)
            {
                discard(g_dcd.submit_transfer(k_acm_out, m_rx_buf));
            }
        }
        else if (ev.endpoint == k_acm_in)
        {
            m_tx_pending = false;
            if (m_configured)
            {
                discard(g_dcd.submit_transfer(k_acm_out, m_rx_buf));
            }
        }
    }

private:
    iris::usb::composite::composite_provider m_provider{};
    iris::device::device_stack<4U, 4U, 512U> m_stack;
    iris::cdc::acm_device m_acm{};
    iris::hid::hid_device m_hid;
    bool m_configured{false};
    bool m_tx_pending{false};
    std::array<uint8_t, 64U> m_rx_buf{};
    std::array<uint8_t, 64U> m_tx_buf{};

    std::array<pal::dcd_endpoint_config, 1U> m_acm_comm_eps{
        pal::dcd_endpoint_config{k_acm_int, usb::transfer_type::interrupt, 16U, 1U, 8U}};
    std::array<pal::dcd_endpoint_config, 2U> m_acm_data_eps{
        pal::dcd_endpoint_config{k_acm_out, usb::transfer_type::bulk, 64U, 1U, 0U},
        pal::dcd_endpoint_config{k_acm_in, usb::transfer_type::bulk, 64U, 1U, 0U}};
    std::array<pal::dcd_endpoint_config, 1U> m_hid_eps{
        pal::dcd_endpoint_config{k_hid_in, usb::transfer_type::interrupt, 8U, 1U, 10U}};
};

// ── Profile 11: DFU 1.1 (16 KiB RAM Buffer in CCMRAM) ────────

class ccm_dfu_store final : public iris::dfu::firmware_store
{
public:
    static constexpr size_t k_block_size = 256U;
    static constexpr size_t k_capacity = 16384U;

    [[nodiscard]] error write_block(uint16_t block_num,
                                    std::span<const uint8_t> data) noexcept override
    {
        if (block_num == 0U)
        {
            m_size = 0U;
        }
        const size_t offset = static_cast<size_t>(block_num) * k_block_size;
        if (offset > k_capacity || data.size() > k_capacity - offset)
        {
            return error::invalid_argument;
        }
        std::copy(data.begin(), data.end(),
                  g_shared_store.begin() + static_cast<std::ptrdiff_t>(offset));
        m_size = std::max(m_size, offset + data.size());
        return error::ok;
    }

    [[nodiscard]] result<size_t> read_block(uint16_t block_num,
                                            std::span<uint8_t> out) noexcept override
    {
        const size_t offset = static_cast<size_t>(block_num) * out.size();
        if (offset >= m_size)
        {
            return size_t{0U};
        }
        const size_t n = std::min(out.size(), m_size - offset);
        std::copy_n(g_shared_store.begin() + static_cast<std::ptrdiff_t>(offset), n, out.begin());
        return n;
    }

    [[nodiscard]] size_t image_size() const noexcept override
    {
        return m_size;
    }

private:
    size_t m_size{0U};
};

class dfu_profile final : public profile_base, public iris::device::descriptor_provider
{
public:
    dfu_profile() noexcept
        : m_stack(g_dcd, *this)
        , m_dfu(0U, make_dfu_desc(), true, &m_store)
    {
        g_shared_store.fill(0U);
    }

    [[nodiscard]] bool start() noexcept override
    {
        if (m_stack.register_interface_handler(0U, m_dfu) != error::ok)
        {
            return false;
        }
        return m_stack.start() == error::ok;
    }

    void poll() noexcept override
    {
        discard(m_stack.poll());
        m_dfu.tick(bsp::millis());
    }

    void print_info() const noexcept override
    {
        bsp::uart_puts("PROFILE dfu state=");
        bsp::uart_put_u32(static_cast<uint32_t>(m_dfu.state()));
        bsp::uart_puts(" size=");
        bsp::uart_put_u32(static_cast<uint32_t>(m_store.image_size()));
        bsp::uart_puts("\r\n");
    }

    [[nodiscard]] result<std::span<const uint8_t>> descriptor(uint8_t type, uint8_t index, uint16_t,
                                                              usb::speed) const noexcept override
    {
        if (type == usb::ch9::k_descriptor_device && index == 0U)
        {
            return std::span<const uint8_t>{m_dev};
        }
        if (type == usb::ch9::k_descriptor_configuration && index == 0U)
        {
            return std::span<const uint8_t>{m_cfg};
        }
        if (type == usb::ch9::k_descriptor_string)
        {
            return common_string(index);
        }
        return error::not_found;
    }
    [[nodiscard]] result<uint8_t> interface_count(uint8_t cfg) const noexcept override
    {
        return cfg == 1U ? result<uint8_t>{uint8_t{1U}} : result<uint8_t>{error::not_found};
    }
    [[nodiscard]] result<std::span<const pal::dcd_endpoint_config>>
    endpoints(uint8_t cfg, uint8_t iface, uint8_t alt, usb::speed) const noexcept override
    {
        if (cfg == 1U && iface == 0U && alt == 0U)
        {
            return std::span<const pal::dcd_endpoint_config>{};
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
    static iris::dfu::functional_descriptor make_dfu_desc() noexcept
    {
        iris::dfu::functional_descriptor d{};
        d.bm_attributes = iris::dfu::k_attr_can_dnload | iris::dfu::k_attr_can_upload |
                          iris::dfu::k_attr_manifestation_tolerant;
        d.w_detach_timeout = 1000U;
        d.w_transfer_size = 256U;
        d.bcd_dfu_version = 0x0110U;
        return d;
    }

    iris::device::device_stack<4U, 4U, 512U> m_stack;
    ccm_dfu_store m_store{};
    iris::dfu::dfu_device m_dfu;

    std::array<uint8_t, 18U> m_dev{18U,   0x01U, 0x00U,    0x02U,    0x00U,    0x00U,
                                   0x00U, 64U,   k_vid_lo, k_vid_hi, k_pid_lo, k_pid_hi,
                                   0x0BU, 0x01U, 1U,       2U,       3U,       1U};
    // 9(Cfg) + 9(IF0 0xFE/0x01/0x02) + 9(DFU Func) = 27B
    std::array<uint8_t, 27U> m_cfg{9U, 0x02U, 27U,   0U,    1U,    1U,    0U,    0x80U, 50U,
                                   9U, 0x04U, 0U,    0U,    0U,    0xFEU, 0x01U, 0x02U, 0U,
                                   9U, 0x21U, 0x07U, 0xE8U, 0x03U, 0x00U, 0x01U, 0x10U, 0x01U};
};

// ── Static Zero-Heap Profile Storage in CCMRAM ───────────────

union profile_storage
{
    raw_profile raw;
    cdc_acm_profile cdc_acm;
    msc_profile msc;
    hid_profile hid;
    ecm_profile ecm;
    ncm_profile ncm;
    rndis_profile rndis;
    uac_profile uac;
    uvc_profile uvc;
    composite_profile composite;
    dfu_profile dfu;

    profile_storage() noexcept {}
    ~profile_storage() noexcept {}
};

__attribute__((section(".ccmram"))) alignas(8) profile_storage g_storage{};
profile_base* g_active = nullptr;
profile_id g_active_id = profile_id::raw;

} // namespace

bool parse_profile(const char* name, profile_id& out) noexcept
{
    static constexpr const char* k_names[static_cast<size_t>(profile_id::count)] = {
        "raw", "cdc_acm", "msc", "hid", "ecm", "ncm", "rndis", "uac", "uvc", "composite", "dfu"};
    for (size_t i = 0U; i < static_cast<size_t>(profile_id::count); ++i)
    {
        if (std::strcmp(name, k_names[i]) == 0)
        {
            out = static_cast<profile_id>(i);
            return true;
        }
    }
    return false;
}

const char* profile_name(profile_id id) noexcept
{
    static constexpr const char* k_names[static_cast<size_t>(profile_id::count)] = {
        "raw", "cdc_acm", "msc", "hid", "ecm", "ncm", "rndis", "uac", "uvc", "composite", "dfu"};
    const size_t idx = static_cast<size_t>(id);
    return idx < static_cast<size_t>(profile_id::count) ? k_names[idx] : "unknown";
}

void init_usb_hardware() noexcept
{
    bsp::init_otg_fs_hw();
}

bool start_profile(profile_id id) noexcept
{
    bsp::otg_irq_disable();
    if (g_active != nullptr)
    {
        discard(g_dcd.disconnect());
        switch (g_active_id)
        {
            case profile_id::raw: g_storage.raw.~raw_profile(); break;
            case profile_id::cdc_acm: g_storage.cdc_acm.~cdc_acm_profile(); break;
            case profile_id::msc: g_storage.msc.~msc_profile(); break;
            case profile_id::hid: g_storage.hid.~hid_profile(); break;
            case profile_id::ecm: g_storage.ecm.~ecm_profile(); break;
            case profile_id::ncm: g_storage.ncm.~ncm_profile(); break;
            case profile_id::rndis: g_storage.rndis.~rndis_profile(); break;
            case profile_id::uac: g_storage.uac.~uac_profile(); break;
            case profile_id::uvc: g_storage.uvc.~uvc_profile(); break;
            case profile_id::composite: g_storage.composite.~composite_profile(); break;
            case profile_id::dfu: g_storage.dfu.~dfu_profile(); break;
            default: break;
        }
        g_active = nullptr;
        // Let Linux host observe clean SE0 soft-disconnect before re-attaching.
        bsp::delay_us(250'000U);
    }

    // Re-ensure PHY & TRDT are configured before DWC2 core reset.
    bsp::init_otg_fs_hw();
    bsp::g_metrics.reset();

    switch (id)
    {
        case profile_id::raw: g_active = new (&g_storage.raw) raw_profile(); break;
        case profile_id::cdc_acm: g_active = new (&g_storage.cdc_acm) cdc_acm_profile(); break;
        case profile_id::msc: g_active = new (&g_storage.msc) msc_profile(); break;
        case profile_id::hid: g_active = new (&g_storage.hid) hid_profile(); break;
        case profile_id::ecm: g_active = new (&g_storage.ecm) ecm_profile(); break;
        case profile_id::ncm: g_active = new (&g_storage.ncm) ncm_profile(); break;
        case profile_id::rndis: g_active = new (&g_storage.rndis) rndis_profile(); break;
        case profile_id::uac: g_active = new (&g_storage.uac) uac_profile(); break;
        case profile_id::uvc: g_active = new (&g_storage.uvc) uvc_profile(); break;
        case profile_id::composite:
            g_active = new (&g_storage.composite) composite_profile();
            break;
        case profile_id::dfu: g_active = new (&g_storage.dfu) dfu_profile(); break;
        default: return false;
    }

    g_active_id = id;
    const bool ok = g_active->start();
    if (ok)
    {
        bsp::otg_irq_enable();
    }
    return ok;
}

void poll_active() noexcept
{
    bsp::otg_irq_lock lock{};
    if (g_active != nullptr)
    {
        g_active->poll();
    }
}

void handle_usb_irq() noexcept
{
    const uint32_t t0 = bsp::dwt_cycles();
    g_dcd.handle_irq();
    bsp::g_metrics.record_isr(bsp::dwt_cycles() - t0);
}

void test_soft_reconnect() noexcept
{
    bsp::otg_irq_lock lock{};
    discard(g_dcd.disconnect());
    bsp::delay_us(200'000U);
    bsp::g_metrics.reset_start_cycles = bsp::dwt_cycles();
    discard(g_dcd.connect());
}

void print_status() noexcept
{
    bsp::otg_irq_lock lock{};
    bsp::uart_puts("ACTIVE=");
    bsp::uart_puts(profile_name(g_active_id));
    bsp::uart_puts(" ");
    if (g_active != nullptr)
    {
        g_active->print_info();
    }
    else
    {
        bsp::uart_puts("\r\n");
    }
}

} // namespace qual
