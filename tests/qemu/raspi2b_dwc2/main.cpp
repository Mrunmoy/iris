// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file main.cpp
/// @brief Bare-metal ARMv7-A harness for QEMU raspi2b / Raspberry Pi 2B (Synopsys DWC2 @
///        0x3F980000). Links Iris's real dwc2_hcd, host_stack, hub_host, msc_host, hid_host, and
///        ecm_host with zero dynamic allocation and exercises real third-party USB devices.

#include "iris/bridge/network_interface.hpp"
#include "iris/class/cdc/ecm_host.hpp"
#include "iris/class/hid/hid_host.hpp"
#include "iris/class/msc/msc_host.hpp"
#include "iris/class/rndis/rndis_host.hpp"
#include "iris/drivers/dwc2/dwc2_hcd.hpp"
#include "iris/host/host_stack.hpp"
#include "iris/host/hub_host.hpp"
#include "iris/pal/monotonic_clock.hpp"

#include <array>
#include <cstdint>
#include <cstring>
#include <span>
#include <string_view>

namespace
{

// ── BCM2836 PL011 UART (0x3F201000) ──────────────────────────
constexpr uint32_t k_uart_base = 0x3F20'1000U;
constexpr uint32_t k_uart_dr = k_uart_base + 0x00U;
constexpr uint32_t k_uart_fr = k_uart_base + 0x18U;
constexpr uint32_t k_uart_fr_txff = 1U << 5U;

void uart_putc(char ch) noexcept
{
    volatile auto* fr = reinterpret_cast<volatile uint32_t*>(k_uart_fr);
    volatile auto* dr = reinterpret_cast<volatile uint32_t*>(k_uart_dr);
    while ((*fr & k_uart_fr_txff) != 0U)
    {
    }
    *dr = static_cast<uint32_t>(static_cast<uint8_t>(ch));
}

void uart_puts(const char* text) noexcept
{
    while (*text != '\0')
    {
        if (*text == '\n')
        {
            uart_putc('\r');
        }
        uart_putc(*text++);
    }
}

void uart_put_sv(std::string_view sv) noexcept
{
    for (char ch : sv)
    {
        uart_putc(ch);
    }
}

void uart_put_u32(uint32_t value) noexcept
{
    char buf[12]{};
    size_t idx = 0U;
    if (value == 0U)
    {
        uart_putc('0');
        return;
    }
    while (value != 0U)
    {
        buf[idx++] = static_cast<char>('0' + (value % 10U));
        value /= 10U;
    }
    while (idx > 0U)
    {
        uart_putc(buf[--idx]);
    }
}

void uart_put_hex(uint32_t value) noexcept
{
    static constexpr char k_hex[] = "0123456789abcdef";
    uart_puts("0x");
    for (int shift = 28; shift >= 0; shift -= 4)
    {
        uart_putc(k_hex[(value >> shift) & 0xFU]);
    }
}

// ── BCM2836 System Timer (0x3F003000, 1 MHz) ─────────────────
constexpr uint32_t k_systimer_clo = 0x3F00'3004U;

uint32_t timer_us() noexcept
{
    return *reinterpret_cast<volatile uint32_t*>(k_systimer_clo);
}

class bcm2836_clock final : public iris::pal::monotonic_clock
{
public:
    [[nodiscard]] iris::core::timestamp_us now_us() const noexcept override
    {
        return static_cast<iris::core::timestamp_us>(timer_us());
    }
};

// ── BCM2836 Synopsys DWC2 MMIO (0x3F980000) ──────────────────
constexpr uint32_t k_dwc2_base = 0x3F98'0000U;

class bcm2836_dwc2_mmio final : public iris::drivers::dwc2::dwc2_mmio
{
public:
    [[nodiscard]] uint32_t read32(uint32_t offset) noexcept override
    {
        const uint32_t val = *reinterpret_cast<volatile uint32_t*>(k_dwc2_base + offset);
        asm volatile("dmb sy" ::: "memory");
        return val;
    }

    void write32(uint32_t offset, uint32_t value) noexcept override
    {
        asm volatile("dmb sy" ::: "memory");
        *reinterpret_cast<volatile uint32_t*>(k_dwc2_base + offset) = value;
        asm volatile("dsb sy" ::: "memory");
    }

    [[nodiscard]] uint32_t to_dma(const void* pointer) noexcept override
    {
        return (static_cast<uint32_t>(reinterpret_cast<uintptr_t>(pointer)) & 0x3FFF'FFFFU) |
               0xC000'0000U;
    }

    void delay_us(uint32_t us) noexcept override
    {
        const uint32_t start = timer_us();
        while ((timer_us() - start) < us)
        {
        }
    }
};

// ── Listeners & Bridges ──────────────────────────────────────
class msc_probe_listener final : public iris::msc::msc_host_listener
{
public:
    bool ready{false};
    bool op_done{false};
    iris::msc::msc_operation last_op{iris::msc::msc_operation::none};
    iris::core::error last_result{iris::core::error::ok};

    void on_ready() noexcept override
    {
        ready = true;
    }

    void on_operation_complete(iris::msc::msc_operation op, iris::core::error res) noexcept override
    {
        last_op = op;
        last_result = res;
        op_done = true;
    }
};

class loopback_net final : public iris::bridge::network_interface
{
public:
    bool is_up{false};
    uint32_t rx_frames{0U};

    [[nodiscard]] iris::core::error link_up() noexcept override
    {
        is_up = true;
        return iris::core::error::ok;
    }

    [[nodiscard]] iris::core::error link_down() noexcept override
    {
        is_up = false;
        return iris::core::error::ok;
    }

    [[nodiscard]] iris::core::error send_frame(std::span<const uint8_t>) noexcept override
    {
        ++rx_frames;
        return iris::core::error::ok;
    }

    [[nodiscard]] iris::core::result<size_t> poll_rx(std::span<uint8_t>) noexcept override
    {
        return iris::core::error::would_block;
    }

    [[nodiscard]] const std::array<uint8_t, 6U>& mac_address() const noexcept override
    {
        return m_mac;
    }

private:
    std::array<uint8_t, 6U> m_mac{0x02U, 0x12U, 0x34U, 0x56U, 0x78U, 0x9AU};
};

class host_observer final : public iris::host::host_listener
{
public:
    uint32_t configured_count{0U};

    void on_device_state(uint8_t root_port, uint8_t address, iris::host::device_attach_state state,
                         iris::usb::speed speed) noexcept override
    {
        if (state == iris::host::device_attach_state::configured)
        {
            ++configured_count;
        }
        uart_puts("[HOST] port=");
        uart_put_u32(root_port);
        uart_puts(" addr=");
        uart_put_u32(address);
        uart_puts(" state=");
        uart_put_u32(static_cast<uint32_t>(state));
        uart_puts(" speed=");
        uart_put_u32(static_cast<uint32_t>(speed));
        uart_puts("\n");
    }

    void on_enumeration_failed(uint8_t port, iris::core::error err) noexcept override
    {
        uart_puts("[HOST] Enumeration FAILED port=");
        uart_put_u32(port);
        uart_puts(" err=");
        uart_put_u32(static_cast<uint32_t>(err));
        uart_puts("\n");
    }
};

// Static caller-owned storage (zero dynamic allocation).
alignas(64) std::array<iris::drivers::dwc2::dwc2_channel,
                       iris::drivers::dwc2::dwc2_hcd::k_max_channels> g_channels{};
alignas(64) std::array<uint8_t, 512U> g_sector_read{};
alignas(64) std::array<uint8_t, 512U> g_sector_write{};

} // namespace

extern "C" int main()
{
    uart_puts("\n=== Iris Bare-Metal ARMv7-A QEMU raspi2b (Synopsys DWC2) ===\n");

    bcm2836_clock clock;
    bcm2836_dwc2_mmio mmio;
    iris::drivers::dwc2::dwc2_hcd hcd(mmio, g_channels, iris::usb::speed::high);
    iris::host::host_stack<> host(hcd, clock);

    host_observer observer;
    host.set_listener(&observer);

    iris::host::hub_host hub(host);
    iris::msc::msc_host msc(host);
    msc_probe_listener msc_listener;
    msc.set_listener(&msc_listener);

    iris::hid::hid_host hid(host);
    loopback_net net;
    iris::cdc::ecm_host ecm(host, net);
    iris::rndis::rndis_host rndis(host, net);

    if (host.register_class_driver(0x09U, 0xFFU, 0xFFU, hub) != iris::core::error::ok ||
        host.register_class_driver(0x08U, 0x06U, 0x50U, msc) != iris::core::error::ok ||
        host.register_class_driver(0x03U, 0xFFU, 0xFFU, hid) != iris::core::error::ok ||
        host.register_class_driver(0x02U, 0x06U, 0xFFU, ecm) != iris::core::error::ok ||
        host.register_class_driver(0x02U, 0x02U, 0xFFU, rndis) != iris::core::error::ok ||
        host.register_class_driver(0xE0U, 0x01U, 0x03U, rndis) != iris::core::error::ok)
    {
        uart_puts("[FAIL] register_class_driver failed\n");
        return 1;
    }

    const iris::core::error start_err = host.start();
    if (start_err != iris::core::error::ok)
    {
        uart_puts("[FAIL] host.start() err=");
        uart_put_u32(static_cast<uint32_t>(start_err));
        uart_puts("\n");
        return 1;
    }

    uart_puts("[DWC2] init OK, GSNPSID=");
    uart_put_hex(mmio.read32(0x040U));
    uart_puts(" HPRT=");
    uart_put_hex(mmio.read32(0x440U));
    uart_puts("\n");

    const iris::core::timestamp_us deadline_us = clock.now_us() + 4'000'000ULL;
    bool msc_tested = false;
    bool hid_tested = false;
    bool ecm_tested = false;
    bool rndis_tested = false;

    auto pump = [&](uint32_t max_ms) noexcept
    {
        const iris::core::timestamp_us end = clock.now_us() + static_cast<uint64_t>(max_ms) * 1000U;
        while (clock.now_us() < end)
        {
            hcd.handle_irq();
            const iris::core::error pe = host.poll();
            if (pe != iris::core::error::ok)
            {
                uart_puts("[WARN] host.poll err=");
                uart_put_u32(static_cast<uint32_t>(pe));
                uart_puts("\n");
            }
        }
    };

    while (clock.now_us() < deadline_us)
    {
        hcd.handle_irq();
        const iris::core::error pe = host.poll();
        if (pe != iris::core::error::ok)
        {
            uart_puts("[FAIL] host.poll err=");
            uart_put_u32(static_cast<uint32_t>(pe));
            uart_puts("\n");
            return 1;
        }

        // 1) MSC Flash Drive read + write + read-back verification.
        if (!msc_tested && msc.is_ready())
        {
            uart_puts("[MSC] READY vendor='");
            uart_put_sv(msc.vendor_id());
            uart_puts("' product='");
            uart_put_sv(msc.product_id());
            uart_puts("' blocks=");
            uart_put_u32(msc.block_count());
            uart_puts(" block_size=");
            uart_put_u32(msc.block_size());
            uart_puts("\n");

            if (msc.block_size() != 512U || msc.block_count() < 4U)
            {
                uart_puts("[FAIL] unexpected MSC geometry\n");
                return 1;
            }

            msc_listener.op_done = false;
            g_sector_read.fill(0U);
            if (msc.read_blocks(0U, 1U, g_sector_read) != iris::core::error::ok)
            {
                uart_puts("[FAIL] msc.read_blocks(0) submit failed\n");
                return 1;
            }
            const iris::core::timestamp_us r0_end = clock.now_us() + 1'000'000ULL;
            while (!msc_listener.op_done && clock.now_us() < r0_end)
            {
                hcd.handle_irq();
                if (host.poll() != iris::core::error::ok)
                {
                    return 1;
                }
            }
            if (!msc_listener.op_done || msc_listener.last_result != iris::core::error::ok)
            {
                uart_puts("[FAIL] LBA 0 read failed err=");
                uart_put_u32(static_cast<uint32_t>(msc_listener.last_result));
                uart_puts("\n");
                return 1;
            }
            constexpr std::string_view k_magic = "IRIS_QEMU_DISK0";
            if (std::memcmp(g_sector_read.data(), k_magic.data(), k_magic.size()) != 0)
            {
                uart_puts("[FAIL] LBA 0 magic mismatch\n");
                return 1;
            }
            uart_puts("[MSC] PASS LBA 0 magic verified: IRIS_QEMU_DISK0\n");

            for (size_t i = 0U; i < g_sector_write.size(); ++i)
            {
                g_sector_write[i] = static_cast<uint8_t>((i * 7U + 0x3DU) & 0xFFU);
            }
            msc_listener.op_done = false;
            if (msc.write_blocks(1U, 1U, g_sector_write) != iris::core::error::ok)
            {
                uart_puts("[FAIL] msc.write_blocks(1) submit failed\n");
                return 1;
            }
            const iris::core::timestamp_us w1_end = clock.now_us() + 1'000'000ULL;
            while (!msc_listener.op_done && clock.now_us() < w1_end)
            {
                hcd.handle_irq();
                if (host.poll() != iris::core::error::ok)
                {
                    return 1;
                }
            }
            if (!msc_listener.op_done || msc_listener.last_result != iris::core::error::ok)
            {
                uart_puts("[FAIL] LBA 1 write failed err=");
                uart_put_u32(static_cast<uint32_t>(msc_listener.last_result));
                uart_puts("\n");
                return 1;
            }

            msc_listener.op_done = false;
            g_sector_read.fill(0U);
            if (msc.read_blocks(1U, 1U, g_sector_read) != iris::core::error::ok)
            {
                uart_puts("[FAIL] msc.read_blocks(1) submit failed\n");
                return 1;
            }
            const iris::core::timestamp_us r1_end = clock.now_us() + 1'000'000ULL;
            while (!msc_listener.op_done && clock.now_us() < r1_end)
            {
                hcd.handle_irq();
                if (host.poll() != iris::core::error::ok)
                {
                    return 1;
                }
            }
            if (!msc_listener.op_done || msc_listener.last_result != iris::core::error::ok ||
                g_sector_read != g_sector_write)
            {
                uart_puts("[FAIL] LBA 1 read-back mismatch\n");
                return 1;
            }
            uart_puts("[MSC] PASS LBA 1 write + read-back 512B verified byte-for-byte!\n");
            msc_tested = true;
            break;
        }

        // 2) HID Keyboard/Mouse bring-up + report descriptor parse + LED output.
        if (!hid_tested && hid.is_running())
        {
            uart_puts("[HID] RUNNING kind=");
            uart_put_u32(static_cast<uint32_t>(hid.kind()));
            uart_puts(" rdesc_len=");
            uart_put_u32(static_cast<uint32_t>(hid.report_descriptor().size()));
            uart_puts(" layout_valid=");
            uart_put_u32(hid.has_report_layout() ? 1U : 0U);
            uart_puts("\n");
            if (!hid.has_report_layout())
            {
                uart_puts("[FAIL] HID report descriptor not parsed\n");
                return 1;
            }
            if (hid.kind() == iris::hid::hid_device_kind::boot_keyboard)
            {
                const iris::core::error led_err = hid.set_keyboard_leds(iris::hid::k_led_caps_lock);
                if (led_err != iris::core::error::ok)
                {
                    uart_puts("[FAIL] set_keyboard_leds err=");
                    uart_put_u32(static_cast<uint32_t>(led_err));
                    uart_puts("\n");
                    return 1;
                }
                pump(50U);
                uart_puts("[HID] PASS Boot Keyboard SET_REPORT LEDs sent!\n");
            }
            hid_tested = true;
            break;
        }

        // 3) CDC ECM Ethernet bring-up.
        if (!ecm_tested && ecm.ready())
        {
            uart_puts("[ECM] PASS CDC ECM host READY, link_up=");
            uart_put_u32(net.is_up ? 1U : 0U);
            uart_puts("\n");
            ecm_tested = true;
            break;
        }

        // 4) RNDIS Ethernet bring-up (QEMU usb-net default config 1).
        if (!rndis_tested && rndis.ready())
        {
            const auto& mac = rndis.mac_address();
            uart_puts("[RNDIS] PASS RNDIS host READY max_xfer=");
            uart_put_u32(rndis.max_transfer_size());
            uart_puts(" mac0=");
            uart_put_hex(mac[0]);
            uart_puts(" mac5=");
            uart_put_hex(mac[5]);
            uart_puts(" link_up=");
            uart_put_u32(net.is_up ? 1U : 0U);
            uart_puts("\n");
            rndis_tested = true;
            break;
        }
    }

    if (msc_tested || hid_tested || ecm_tested || rndis_tested)
    {
        uart_puts("=== QEMU RASPI2B DWC2 TEST PASSED ===\n");
        return 0;
    }

    uart_puts("[FAIL] Timeout waiting for USB class driver ready. configured=");
    uart_put_u32(observer.configured_count);
    uart_puts(" HPRT=");
    uart_put_hex(mmio.read32(0x440U));
    uart_puts(" GINTSTS=");
    uart_put_hex(mmio.read32(0x014U));
    uart_puts(" msc_state=");
    uart_put_u32(static_cast<uint32_t>(msc.state()));
    uart_puts(" hid_state=");
    uart_put_u32(static_cast<uint32_t>(hid.state()));
    uart_puts(" rndis_err=");
    uart_put_u32(static_cast<uint32_t>(rndis.last_error()));
    uart_puts(" hub_err=");
    uart_put_u32(static_cast<uint32_t>(hub.last_error()));
    uart_puts("\n");
    return 1;
}
