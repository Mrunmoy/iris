// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file main.cpp
/// @brief Bare-metal ARMv7-A harness for QEMU xilinx-zynq-a9 (ChipIdea EHCI @ 0xE0002000).
///        Links Iris's real chipidea_hcd, host_stack, hub_host, msc_host, hid_host, and
///        rndis_host with zero dynamic allocation and exercises real QEMU USB peripherals.

#include "iris/bridge/network_interface.hpp"
#include "iris/class/cdc/ecm_host.hpp"
#include "iris/class/hid/hid_host.hpp"
#include "iris/class/msc/msc_host.hpp"
#include "iris/class/rndis/rndis_host.hpp"
#include "iris/drivers/chipidea/chipidea_hcd.hpp"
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

// ── Cadence UART0 (0xE0000000) ───────────────────────────────
constexpr uint32_t k_uart_base = 0xE000'0000U;
constexpr uint32_t k_uart_cr = k_uart_base + 0x00U;
constexpr uint32_t k_uart_sr = k_uart_base + 0x2CU;
constexpr uint32_t k_uart_fifo = k_uart_base + 0x30U;
constexpr uint32_t k_uart_sr_txfull = 1U << 4U;

void uart_init() noexcept
{
    // Enable TX/RX in Cadence UART control register.
    *reinterpret_cast<volatile uint32_t*>(k_uart_cr) = (1U << 4U) | (1U << 2U);
}

void uart_putc(char ch) noexcept
{
    volatile auto* sr = reinterpret_cast<volatile uint32_t*>(k_uart_sr);
    volatile auto* fifo = reinterpret_cast<volatile uint32_t*>(k_uart_fifo);
    while ((*sr & k_uart_sr_txfull) != 0U)
    {
    }
    *fifo = static_cast<uint32_t>(static_cast<uint8_t>(ch));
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

// ── ARMv7-A Global Timer (0xF8F00200, Zynq A9 PERIPHBASE=0xF8F00000) ──
constexpr uint32_t k_gt_base = 0xF8F0'0200U;
constexpr uint32_t k_gt_lo = k_gt_base + 0x00U;
constexpr uint32_t k_gt_hi = k_gt_base + 0x04U;
constexpr uint32_t k_gt_ctrl = k_gt_base + 0x08U;

void timer_init() noexcept
{
    *reinterpret_cast<volatile uint32_t*>(k_gt_ctrl) = 1U;
}

uint64_t timer_ticks() noexcept
{
    volatile auto* lo = reinterpret_cast<volatile uint32_t*>(k_gt_lo);
    volatile auto* hi = reinterpret_cast<volatile uint32_t*>(k_gt_hi);
    uint32_t h1 = *hi;
    uint32_t l = *lo;
    uint32_t h2 = *hi;
    if (h1 != h2)
    {
        l = *lo;
        h1 = h2;
    }
    return (static_cast<uint64_t>(h1) << 32U) | l;
}

class zynq_clock final : public iris::pal::monotonic_clock
{
public:
    // QEMU Cortex-A9 global timer ticks at ~50–333 MHz; divide by 50 gives monotonic >=1 us ticks.
    // We also track EHCI FRINDEX (125 us per tick) if needed, or advance via global timer.
    [[nodiscard]] iris::core::timestamp_us now_us() const noexcept override
    {
        return static_cast<iris::core::timestamp_us>(timer_ticks() / 50ULL);
    }
};

// ── Xilinx Zynq-7000 ChipIdea EHCI0 (0xE0002000) ─────────────
constexpr uint32_t k_usb0_base = 0xE000'2000U;

class zynq_chipidea_bus final : public iris::drivers::chipidea::mmio_bus
{
public:
    [[nodiscard]] uint32_t read32(uint32_t offset) noexcept override
    {
        const uint32_t val = *reinterpret_cast<volatile uint32_t*>(k_usb0_base + offset);
        asm volatile("dmb sy" ::: "memory");
        return val;
    }

    void write32(uint32_t offset, uint32_t value) noexcept override
    {
        asm volatile("dmb sy" ::: "memory");
        *reinterpret_cast<volatile uint32_t*>(k_usb0_base + offset) = value;
        asm volatile("dsb sy" ::: "memory");
    }

    [[nodiscard]] uint32_t to_dma(const void* pointer) noexcept override
    {
        return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(pointer));
    }

    void cache_clean(const void*, size_t) noexcept override
    {
        asm volatile("dsb sy" ::: "memory");
    }

    void cache_invalidate(const void*, size_t) noexcept override
    {
        asm volatile("dsb sy" ::: "memory");
    }
};

// ── Listeners & Bridges ──────────────────────────────────────
class msc_probe_listener final : public iris::msc::msc_host_listener
{
public:
    bool ready{false};
    bool op_done{false};
    iris::core::error last_result{iris::core::error::ok};

    void on_ready() noexcept override
    {
        ready = true;
    }

    void on_operation_complete(iris::msc::msc_operation, iris::core::error res) noexcept override
    {
        last_result = res;
        op_done = true;
    }
};

class loopback_net final : public iris::bridge::network_interface
{
public:
    bool is_up{false};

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
    std::array<uint8_t, 6U> m_mac{0x02U, 0x12U, 0x34U, 0x56U, 0x78U, 0x9BU};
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

alignas(64) std::array<uint8_t, 512U> g_sector_read{};
alignas(64) std::array<uint8_t, 512U> g_sector_write{};

} // namespace

extern "C" int main()
{
    uart_init();
    timer_init();
    uart_puts("\n=== Iris Bare-Metal ARMv7-A QEMU xilinx-zynq-a9 (ChipIdea EHCI) ===\n");

    zynq_clock clock;
    zynq_chipidea_bus bus;
    iris::drivers::chipidea::chipidea_hcd hcd(bus);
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

    uart_puts("[CHIPIDEA] init OK, PORTSC1=");
    uart_put_hex(bus.read32(iris::drivers::chipidea::regs::PORTSC1));
    uart_puts(" USBSTS=");
    uart_put_hex(bus.read32(iris::drivers::chipidea::regs::USBSTS));
    uart_puts(" USBCMD=");
    uart_put_hex(bus.read32(iris::drivers::chipidea::regs::USBCMD));
    uart_puts("\n");

    const iris::core::timestamp_us deadline_us = clock.now_us() + 6'000'000ULL;
    bool msc_tested = false;
    bool hid_tested = false;
    bool rndis_tested = false;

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

        if (!msc_tested && msc.is_ready())
        {
            uart_puts("[MSC] READY vendor='");
            uart_put_sv(msc.vendor_id());
            uart_puts("' product='");
            uart_put_sv(msc.product_id());
            uart_puts("' blocks=");
            uart_put_u32(msc.block_count());
            uart_puts("\n");

            msc_listener.op_done = false;
            g_sector_read.fill(0U);
            if (msc.read_blocks(0U, 1U, g_sector_read) != iris::core::error::ok)
            {
                uart_puts("[FAIL] msc.read_blocks(0) submit failed\n");
                return 1;
            }
            const iris::core::timestamp_us r0_end = clock.now_us() + 2'000'000ULL;
            while (!msc_listener.op_done && clock.now_us() < r0_end)
            {
                hcd.handle_irq();
                if (host.poll() != iris::core::error::ok)
                {
                    return 1;
                }
            }
            constexpr std::string_view k_magic = "IRIS_QEMU_DISK0";
            if (!msc_listener.op_done || msc_listener.last_result != iris::core::error::ok ||
                std::memcmp(g_sector_read.data(), k_magic.data(), k_magic.size()) != 0)
            {
                uart_puts("[FAIL] LBA 0 read/magic failed\n");
                return 1;
            }
            uart_puts("[MSC] PASS LBA 0 magic verified: IRIS_QEMU_DISK0\n");

            for (size_t i = 0U; i < g_sector_write.size(); ++i)
            {
                g_sector_write[i] = static_cast<uint8_t>((i * 11U + 0x5AU) & 0xFFU);
            }
            msc_listener.op_done = false;
            if (msc.write_blocks(1U, 1U, g_sector_write) != iris::core::error::ok)
            {
                return 1;
            }
            const iris::core::timestamp_us w1_end = clock.now_us() + 2'000'000ULL;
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
                uart_puts("[FAIL] LBA 1 write failed\n");
                return 1;
            }

            msc_listener.op_done = false;
            g_sector_read.fill(0U);
            if (msc.read_blocks(1U, 1U, g_sector_read) != iris::core::error::ok)
            {
                return 1;
            }
            const iris::core::timestamp_us r1_end = clock.now_us() + 2'000'000ULL;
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

        if (!hid_tested && hid.is_running())
        {
            uart_puts("[HID] PASS RUNNING kind=");
            uart_put_u32(static_cast<uint32_t>(hid.kind()));
            uart_puts(" rdesc_len=");
            uart_put_u32(static_cast<uint32_t>(hid.report_descriptor().size()));
            uart_puts(" layout_valid=");
            uart_put_u32(hid.has_report_layout() ? 1U : 0U);
            uart_puts("\n");
            hid_tested = true;
            break;
        }

        if (!rndis_tested && rndis.ready())
        {
            const auto& mac = rndis.mac_address();
            uart_puts("[RNDIS] PASS READY max_xfer=");
            uart_put_u32(rndis.max_transfer_size());
            uart_puts(" mac0=");
            uart_put_hex(mac[0]);
            uart_puts(" mac5=");
            uart_put_hex(mac[5]);
            uart_puts("\n");
            rndis_tested = true;
            break;
        }
    }

    if (msc_tested || hid_tested || rndis_tested)
    {
        uart_puts("=== QEMU ZYNQ CHIPIDEA TEST PASSED ===\n");
        return 0;
    }

    uart_puts("[FAIL] Timeout. configured=");
    uart_put_u32(observer.configured_count);
    uart_puts(" PORTSC1=");
    uart_put_hex(bus.read32(iris::drivers::chipidea::regs::PORTSC1));
    uart_puts(" USBSTS=");
    uart_put_hex(bus.read32(iris::drivers::chipidea::regs::USBSTS));
    uart_puts(" FRINDEX=");
    uart_put_hex(bus.read32(iris::drivers::chipidea::regs::FRINDEX));
    uart_puts(" msc_state=");
    uart_put_u32(static_cast<uint32_t>(msc.state()));
    uart_puts(" hid_state=");
    uart_put_u32(static_cast<uint32_t>(hid.state()));
    uart_puts(" rndis_err=");
    uart_put_u32(static_cast<uint32_t>(rndis.last_error()));
    uart_puts("\n");
    return 1;
}
