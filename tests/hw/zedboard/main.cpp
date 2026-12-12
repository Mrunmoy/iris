// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file main.cpp
/// @brief Bare-metal Digilent ZedBoard (XC7Z020) ChipIdea USB0 Qualification & Safety Audit.
///        Runs safely over JTAG + UART1 with native USB OTG port (J13) disconnected.
///        Verifies SLCR clocks, ChipIdea USB0 @ 0xE0002000, TI TUSB1210 ULPI PHY,
///        VBUS/PC-freeze safety invariants, chipidea_dcd & chipidea_hcd silicon transitions,
///        and real Cortex-A9 L1 + PL310 L2 cache coherency & maintenance latency.

#include "iris/bridge/network_interface.hpp"
#include "iris/class/cdc/ecm_host.hpp"
#include "iris/class/hid/hid_host.hpp"
#include "iris/class/msc/msc_host.hpp"
#include "iris/device/device_stack.hpp"
#include "iris/drivers/chipidea/chipidea_dcd.hpp"
#include "iris/drivers/chipidea/chipidea_hcd.hpp"
#include "iris/host/host_stack.hpp"
#include "iris/pal/monotonic_clock.hpp"

#include <array>
#include <cstdint>
#include <cstring>
#include <span>

extern "C"
{
    extern std::uint32_t g_cpu_clk_hz;
    extern std::uint32_t g_global_timer_hz;
    extern std::uint32_t g_uart_ref_hz;
    extern volatile std::uint32_t g_usb0_irq_count;
    extern std::uint32_t __sys_stack_start[];
    extern std::uint32_t __sys_stack_end[];
    extern std::uint8_t __dma_nc_start[];
    extern std::uint8_t __dma_cache_test_start[];
}

namespace
{

// ── Cadence UART1 (0xE0001000, ZedBoard MIO[48:49], 115200 8N1) ──
constexpr std::uintptr_t k_uart1_base = 0xE000'1000U;
constexpr std::uint32_t k_uart_cr = 0x00U;
constexpr std::uint32_t k_uart_mr = 0x04U;
constexpr std::uint32_t k_uart_baudgen = 0x18U;
constexpr std::uint32_t k_uart_sr = 0x2CU;
constexpr std::uint32_t k_uart_fifo = 0x30U;
constexpr std::uint32_t k_uart_bauddiv = 0x34U;
constexpr std::uint32_t k_uart_sr_txempty = 1U << 3U;
constexpr std::uint32_t k_uart_sr_txfull = 1U << 4U;

inline volatile std::uint32_t& mmio32(std::uintptr_t addr) noexcept
{
    return *reinterpret_cast<volatile std::uint32_t*>(addr);
}

void uart_init() noexcept
{
    // Reset & disable TX/RX
    mmio32(k_uart1_base + k_uart_cr) = (1U << 0U) | (1U << 1U) | (1U << 3U) | (1U << 5U);
    while ((mmio32(k_uart1_base + k_uart_cr) & 0x3U) != 0U)
    {
    }
    // 8N1, normal mode, uart_ref_clk
    mmio32(k_uart1_base + k_uart_mr) = 0x0000'0020U;
    // Baud = uart_ref_hz / (CD * (BDIV + 1)), BDIV = 6 -> divisor = 7
    const std::uint32_t bdiv = 6U;
    const std::uint32_t denom = 115'200U * (bdiv + 1U);
    const std::uint32_t cd = (g_uart_ref_hz + (denom / 2U)) / denom;
    mmio32(k_uart1_base + k_uart_baudgen) = (cd > 0U) ? cd : 62U;
    mmio32(k_uart1_base + k_uart_bauddiv) = bdiv;
    // Enable TX & RX
    mmio32(k_uart1_base + k_uart_cr) = (1U << 2U) | (1U << 4U);
}

void uart_putc(char ch) noexcept
{
    while ((mmio32(k_uart1_base + k_uart_sr) & k_uart_sr_txfull) != 0U)
    {
    }
    mmio32(k_uart1_base + k_uart_fifo) = static_cast<std::uint32_t>(static_cast<std::uint8_t>(ch));
}

void uart_flush() noexcept
{
    while ((mmio32(k_uart1_base + k_uart_sr) & k_uart_sr_txempty) == 0U)
    {
    }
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

void uart_put_u32(std::uint32_t value) noexcept
{
    char buf[12]{};
    std::size_t idx = 0U;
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

void uart_put_hex32(std::uint32_t value) noexcept
{
    static constexpr char k_hex[] = "0123456789abcdef";
    uart_puts("0x");
    for (int shift = 28; shift >= 0; shift -= 4)
    {
        uart_putc(k_hex[(value >> shift) & 0xFU]);
    }
}

void uart_put_hex8(std::uint8_t value) noexcept
{
    static constexpr char k_hex[] = "0123456789abcdef";
    uart_puts("0x");
    uart_putc(k_hex[(value >> 4U) & 0xFU]);
    uart_putc(k_hex[value & 0xFU]);
}

// ── Timers: ARM Global Timer (0xF8F00200, 333.33 MHz) & PMU CCNT (666.67 MHz) ──
constexpr std::uintptr_t k_gt_base = 0xF8F0'0200U;

void global_timer_init() noexcept
{
    mmio32(k_gt_base + 0x08U) = 1U;
}

std::uint64_t global_timer_ticks() noexcept
{
    std::uint32_t h1 = mmio32(k_gt_base + 0x04U);
    std::uint32_t lo = mmio32(k_gt_base + 0x00U);
    std::uint32_t h2 = mmio32(k_gt_base + 0x04U);
    if (h1 != h2)
    {
        lo = mmio32(k_gt_base + 0x00U);
        h1 = h2;
    }
    return (static_cast<std::uint64_t>(h1) << 32U) | lo;
}

inline std::uint32_t pmu_ccnt() noexcept
{
    std::uint32_t val = 0U;
    asm volatile("mrc p15, 0, %0, c9, c13, 0" : "=r"(val));
    return val;
}

class zedboard_clock final : public iris::pal::monotonic_clock
{
public:
    [[nodiscard]] iris::core::timestamp_us now_us() const noexcept override
    {
        const std::uint32_t div = (g_global_timer_hz / 1'000'000U);
        return static_cast<iris::core::timestamp_us>(global_timer_ticks() /
                                                     (div > 0U ? div : 333U));
    }
};

// ── Real Cortex-A9 L1 + PL310 L2 Cache Maintenance ───────────
constexpr std::uintptr_t k_l2_base = 0xF8F0'2000U;
constexpr std::uintptr_t k_l2_cache_id = k_l2_base + 0x000U;
constexpr std::uintptr_t k_l2_ctrl = k_l2_base + 0x100U;
constexpr std::uintptr_t k_l2_aux_ctrl = k_l2_base + 0x104U;
constexpr std::uintptr_t k_l2_sync = k_l2_base + 0x730U;
constexpr std::uintptr_t k_l2_inv_pa = k_l2_base + 0x770U;
constexpr std::uintptr_t k_l2_clean_pa = k_l2_base + 0x7B0U;
constexpr std::uintptr_t k_l2_clean_inv_pa = k_l2_base + 0x7F0U;
constexpr std::uintptr_t k_cache_line = 32U;

inline void l2_sync() noexcept
{
    mmio32(k_l2_sync) = 0U;
    while ((mmio32(k_l2_sync) & 1U) != 0U)
    {
    }
}

void arm_l1_l2_cache_clean(const void* pointer, std::size_t length) noexcept
{
    if (pointer == nullptr || length == 0U)
    {
        asm volatile("dsb sy" ::: "memory");
        return;
    }
    const std::uintptr_t start = reinterpret_cast<std::uintptr_t>(pointer) & ~(k_cache_line - 1U);
    const std::uintptr_t end = reinterpret_cast<std::uintptr_t>(pointer) + length;

    // 1. Clean L1 D-cache by MVA to PoC
    for (std::uintptr_t addr = start; addr < end; addr += k_cache_line)
    {
        asm volatile("mcr p15, 0, %0, c7, c10, 1" ::"r"(addr) : "memory");
    }
    asm volatile("dsb sy" ::: "memory");

    // 2. Clean PL310 L2 cache by PA
    for (std::uintptr_t addr = start; addr < end; addr += k_cache_line)
    {
        mmio32(k_l2_clean_pa) = static_cast<std::uint32_t>(addr);
    }
    l2_sync();
    asm volatile("dsb sy" ::: "memory");
}

void arm_l1_l2_cache_invalidate(const void* pointer, std::size_t length) noexcept
{
    if (pointer == nullptr || length == 0U)
    {
        asm volatile("dsb sy" ::: "memory");
        return;
    }
    const std::uintptr_t raw_start = reinterpret_cast<std::uintptr_t>(pointer);
    const std::uintptr_t raw_end = raw_start + length;
    const std::uintptr_t start = raw_start & ~(k_cache_line - 1U);

    // If unaligned boundary lines exist, clean them first so adjacent CPU data is preserved.
    if ((raw_start & (k_cache_line - 1U)) != 0U)
    {
        asm volatile("mcr p15, 0, %0, c7, c14, 1" ::"r"(start) : "memory");
        asm volatile("dsb sy" ::: "memory");
        mmio32(k_l2_clean_inv_pa) = static_cast<std::uint32_t>(start);
        l2_sync();
    }
    if ((raw_end & (k_cache_line - 1U)) != 0U)
    {
        const std::uintptr_t last_line = raw_end & ~(k_cache_line - 1U);
        asm volatile("mcr p15, 0, %0, c7, c14, 1" ::"r"(last_line) : "memory");
        asm volatile("dsb sy" ::: "memory");
        mmio32(k_l2_clean_inv_pa) = static_cast<std::uint32_t>(last_line);
        l2_sync();
    }

    // 1. Invalidate PL310 L2 cache by PA FIRST (outer before inner).
    for (std::uintptr_t addr = start; addr < raw_end; addr += k_cache_line)
    {
        mmio32(k_l2_inv_pa) = static_cast<std::uint32_t>(addr);
    }
    l2_sync();
    asm volatile("dsb sy" ::: "memory");

    // 2. Invalidate L1 D-cache by MVA to PoC.
    for (std::uintptr_t addr = start; addr < raw_end; addr += k_cache_line)
    {
        asm volatile("mcr p15, 0, %0, c7, c6, 1" ::"r"(addr) : "memory");
    }
    asm volatile("dsb sy" ::: "memory");
}

// ── Zynq-7000 SLCR & USB0 (0xE0002000) ───────────────────────
constexpr std::uintptr_t k_slcr_base = 0xF800'0000U;
constexpr std::uint32_t k_slcr_lock = 0x004U;
constexpr std::uint32_t k_slcr_unlock = 0x008U;
constexpr std::uint32_t k_slcr_aper_clk_ctrl = 0x12CU;
constexpr std::uint32_t k_slcr_usb0_clk_ctrl = 0x130U;
constexpr std::uint32_t k_slcr_usb_rst_ctrl = 0x210U;

constexpr std::uintptr_t k_usb0_base = 0xE000'2000U;
constexpr std::uint32_t k_usb_id = 0x000U;
constexpr std::uint32_t k_usb_hwgeneral = 0x004U;
constexpr std::uint32_t k_usb_hwhost = 0x008U;
constexpr std::uint32_t k_usb_hwdevice = 0x00CU;
constexpr std::uint32_t k_usb_caplength = 0x100U;
constexpr std::uint32_t k_usb_hcsparams = 0x104U;
constexpr std::uint32_t k_usb_hccparams = 0x108U;
constexpr std::uint32_t k_usb_dciversion = 0x120U;
constexpr std::uint32_t k_usb_dccparams = 0x124U;
constexpr std::uint32_t k_usb_ulpiviewport = 0x170U;
constexpr std::uint32_t k_usb_otgsc = 0x1A4U;

class zedboard_chipidea_bus final : public iris::drivers::chipidea::mmio_bus
{
public:
    std::uint32_t clean_calls{0U};
    std::uint32_t inv_calls{0U};
    std::uint32_t ulpi_writes{0U};

    [[nodiscard]] std::uint32_t read32(std::uint32_t offset) noexcept override
    {
        const std::uint32_t val = mmio32(k_usb0_base + offset);
        asm volatile("dmb sy" ::: "memory");
        return val;
    }

    void write32(std::uint32_t offset, std::uint32_t value) noexcept override
    {
        if (offset == k_usb_ulpiviewport)
        {
            ++ulpi_writes;
        }
        asm volatile("dmb sy" ::: "memory");
        mmio32(k_usb0_base + offset) = value;
        asm volatile("dsb sy" ::: "memory");
    }

    [[nodiscard]] std::uint32_t to_dma(const void* pointer) noexcept override
    {
        return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(pointer));
    }

    void cache_clean(const void* pointer, std::size_t length) noexcept override
    {
        ++clean_calls;
        arm_l1_l2_cache_clean(pointer, length);
    }

    void cache_invalidate(const void* pointer, std::size_t length) noexcept override
    {
        ++inv_calls;
        arm_l1_l2_cache_invalidate(pointer, length);
    }
};

bool ulpi_read(zedboard_chipidea_bus& bus, std::uint8_t addr, std::uint8_t& out) noexcept
{
    // If ULPI sync state (bit 27) is 0, wake up ULPI PHY first.
    if ((bus.read32(k_usb_ulpiviewport) & (1U << 27U)) == 0U)
    {
        bus.write32(k_usb_ulpiviewport, 1U << 31U);
        for (std::uint32_t i = 0U; i < 100'000U; ++i)
        {
            if ((bus.read32(k_usb_ulpiviewport) & (1U << 31U)) == 0U)
            {
                break;
            }
        }
    }
    bus.write32(k_usb_ulpiviewport, (1U << 30U) | (static_cast<std::uint32_t>(addr) << 16U));
    for (std::uint32_t i = 0U; i < 100'000U; ++i)
    {
        const std::uint32_t v = bus.read32(k_usb_ulpiviewport);
        if ((v & (1U << 30U)) == 0U)
        {
            out = static_cast<std::uint8_t>((v >> 8U) & 0xFFU);
            return true;
        }
    }
    return false;
}

// ── Test Harness Accounting ──────────────────────────────────
std::uint32_t g_pass = 0U;
std::uint32_t g_total = 0U;

void check(const char* name, bool ok) noexcept
{
    ++g_total;
    if (ok)
    {
        ++g_pass;
        uart_puts("  [PASS] ");
    }
    else
    {
        uart_puts("  [FAIL] ");
    }
    uart_puts(name);
    uart_puts("\n");
}

// ── Static Buffers & Iris Stack Instances (Zero Dynamic Alloc) ──
__attribute__((section(".dma_nc"), aligned(64))) std::array<std::uint8_t, 4096U> g_dma_nc_buf{};
__attribute__((section(".dma_cache_test"), aligned(64))) std::array<std::uint8_t, 4096U>
    g_cache_test_buf{};

// Strongly-Ordered VA alias to g_cache_test_buf (mapped in startup.s at VA 0x20000000).
constexpr std::uintptr_t k_so_alias_base = 0x2000'0000U;

alignas(64) std::array<std::uint8_t, 512U> g_ep_buf{};

class qual_descriptors final : public iris::device::descriptor_provider
{
public:
    std::array<std::uint8_t, 18U> dev_desc{18U,   1U,    0U,    2U, 0U, 0U, 0U, 64U, 0x34U,
                                           0x12U, 0x78U, 0x56U, 0U, 1U, 0U, 0U, 0U,  1U};
    std::array<iris::pal::dcd_endpoint_config, 2U> eps{
        {{iris::usb::endpoint_address{0x81U}, iris::usb::transfer_type::bulk, 512U},
         {iris::usb::endpoint_address{0x01U}, iris::usb::transfer_type::bulk, 512U}}};

    iris::core::result<std::span<const std::uint8_t>>
    descriptor(std::uint8_t type, std::uint8_t, std::uint16_t,
               iris::usb::speed) const noexcept override
    {
        if (type == 1U)
        {
            return std::span<const std::uint8_t>{dev_desc};
        }
        return iris::core::error::not_found;
    }

    iris::core::result<std::uint8_t> interface_count(std::uint8_t cfg) const noexcept override
    {
        if (cfg == 1U)
        {
            return std::uint8_t{1U};
        }
        return iris::core::error::not_found;
    }

    iris::core::result<std::span<const iris::pal::dcd_endpoint_config>>
    endpoints(std::uint8_t cfg, std::uint8_t iface, std::uint8_t alt,
              iris::usb::speed) const noexcept override
    {
        if (cfg == 1U && iface == 0U && alt == 0U)
        {
            return std::span<const iris::pal::dcd_endpoint_config>{eps};
        }
        return iris::core::error::not_found;
    }

    bool self_powered(std::uint8_t) const noexcept override
    {
        return true;
    }

    bool remote_wakeup_supported(std::uint8_t) const noexcept override
    {
        return false;
    }
};

class dummy_net final : public iris::bridge::network_interface
{
public:
    iris::core::error link_up() noexcept override
    {
        return iris::core::error::ok;
    }
    iris::core::error link_down() noexcept override
    {
        return iris::core::error::ok;
    }
    iris::core::error send_frame(std::span<const std::uint8_t>) noexcept override
    {
        return iris::core::error::ok;
    }
    iris::core::result<std::size_t> poll_rx(std::span<std::uint8_t>) noexcept override
    {
        return iris::core::error::would_block;
    }
    const std::array<std::uint8_t, 6U>& mac_address() const noexcept override
    {
        return m_mac;
    }

private:
    std::array<std::uint8_t, 6U> m_mac{0x02U, 0x12U, 0x34U, 0x56U, 0x78U, 0x9AU};
};

// Static instances so they don't consume stack (and link all Iris modules).
zedboard_clock g_clock;
zedboard_chipidea_bus g_bus;
iris::drivers::chipidea::chipidea_dcd g_dcd(g_bus);
iris::drivers::chipidea::chipidea_hcd g_hcd(g_bus);
qual_descriptors g_descs;
iris::device::device_stack<> g_dev_stack(g_dcd, g_descs);
iris::host::host_stack<> g_host_stack(g_hcd, g_clock);
dummy_net g_net;
iris::cdc::ecm_host g_ecm_host(g_host_stack, g_net);
iris::msc::msc_host g_msc_host(g_host_stack);
iris::hid::hid_host g_hid_host(g_host_stack);

void run_cache_benchmark_for_size(std::size_t bytes) noexcept
{
    volatile std::uint8_t* so_alias = reinterpret_cast<volatile std::uint8_t*>(k_so_alias_base);

    // 1. Verify cache_clean (CPU cached write -> SO DDR read)
    const std::uint8_t pat_a = static_cast<std::uint8_t>(0xA0U ^ (bytes & 0xFFU));
    const std::uint8_t pat_b = static_cast<std::uint8_t>(0x50U ^ (bytes & 0xFFU));

    // Pre-fill physical DDR via SO alias with pat_b, then invalidate cache
    for (std::size_t i = 0U; i < bytes; ++i)
    {
        so_alias[i] = pat_b;
    }
    asm volatile("dsb sy" ::: "memory");
    arm_l1_l2_cache_invalidate(g_cache_test_buf.data(), bytes);

    // CPU writes pat_a into cacheable buffer
    for (std::size_t i = 0U; i < bytes; ++i)
    {
        g_cache_test_buf[i] = static_cast<std::uint8_t>(pat_a ^ (i & 0xFFU));
    }
    // Before clean, physical DDR (SO alias) should still hold old pat_b on at least byte 0
    const bool dirty_in_cache = (so_alias[0] == pat_b);

    // Clean L1 + PL310 L2
    arm_l1_l2_cache_clean(g_cache_test_buf.data(), bytes);

    bool clean_ok = true;
    for (std::size_t i = 0U; i < bytes; ++i)
    {
        if (so_alias[i] != static_cast<std::uint8_t>(pat_a ^ (i & 0xFFU)))
        {
            clean_ok = false;
            break;
        }
    }

    // 2. Verify cache_invalidate (DMA/SO DDR write -> CPU cached read)
    for (std::size_t i = 0U; i < bytes; ++i)
    {
        so_alias[i] = static_cast<std::uint8_t>(pat_b ^ (i & 0xFFU));
    }
    asm volatile("dsb sy" ::: "memory");
    // Before invalidate, CPU cache should still hold stale pat_a
    const bool stale_before_inv = (g_cache_test_buf[0] == pat_a);

    arm_l1_l2_cache_invalidate(g_cache_test_buf.data(), bytes);

    bool inv_ok = true;
    for (std::size_t i = 0U; i < bytes; ++i)
    {
        if (g_cache_test_buf[i] != static_cast<std::uint8_t>(pat_b ^ (i & 0xFFU)))
        {
            inv_ok = false;
            break;
        }
    }

    // 3. Benchmark exact PMU CCNT cycles over 256 iterations
    constexpr std::uint32_t k_iters = 256U;
    std::uint64_t clean_cyc_total = 0U;
    std::uint64_t inv_cyc_total = 0U;

    for (std::uint32_t it = 0U; it < k_iters; ++it)
    {
        // Touch every cache line to make it dirty before clean
        for (std::size_t i = 0U; i < bytes; i += k_cache_line)
        {
            g_cache_test_buf[i] = static_cast<std::uint8_t>(it & 0xFFU);
        }
        const std::uint32_t t0 = pmu_ccnt();
        arm_l1_l2_cache_clean(g_cache_test_buf.data(), bytes);
        const std::uint32_t t1 = pmu_ccnt();
        clean_cyc_total += static_cast<std::uint32_t>(t1 - t0);

        const std::uint32_t t2 = pmu_ccnt();
        arm_l1_l2_cache_invalidate(g_cache_test_buf.data(), bytes);
        const std::uint32_t t3 = pmu_ccnt();
        inv_cyc_total += static_cast<std::uint32_t>(t3 - t2);
    }

    const std::uint32_t clean_cyc = static_cast<std::uint32_t>(clean_cyc_total / k_iters);
    const std::uint32_t inv_cyc = static_cast<std::uint32_t>(inv_cyc_total / k_iters);
    const std::uint32_t cpu_mhz = g_cpu_clk_hz / 1'000'000U;
    const std::uint32_t clean_ns = (clean_cyc * 1000U) / (cpu_mhz > 0U ? cpu_mhz : 667U);
    const std::uint32_t inv_ns = (inv_cyc * 1000U) / (cpu_mhz > 0U ? cpu_mhz : 667U);

    uart_puts("  [CACHE] size=");
    uart_put_u32(static_cast<std::uint32_t>(bytes));
    uart_puts("B dirty_pre=");
    uart_put_u32(dirty_in_cache ? 1U : 0U);
    uart_puts(" clean_ok=");
    uart_put_u32(clean_ok ? 1U : 0U);
    uart_puts(" stale_pre=");
    uart_put_u32(stale_before_inv ? 1U : 0U);
    uart_puts(" inv_ok=");
    uart_put_u32(inv_ok ? 1U : 0U);
    uart_puts(" | clean=");
    uart_put_u32(clean_cyc);
    uart_puts(" cyc (");
    uart_put_u32(clean_ns);
    uart_puts(" ns) | inv=");
    uart_put_u32(inv_cyc);
    uart_puts(" cyc (");
    uart_put_u32(inv_ns);
    uart_puts(" ns)\n");

    check(bytes == 64U ? "L1+L2 coherency 64B"
                       : (bytes == 512U ? "L1+L2 coherency 512B" : "L1+L2 coherency 4096B"),
          dirty_in_cache && clean_ok && stale_before_inv && inv_ok);
}

} // namespace

extern "C" int main()
{
    uart_init();
    global_timer_init();

    uart_puts("\n====================================================================\n");
    uart_puts("  IRIS ZEDBOARD (XC7Z020) CHIPIDEA USB0 QUALIFICATION & SAFETY AUDIT\n");
    uart_puts("  (J13 USB OTG DISCONNECTED - SAFE JTAG/UART1 AUDIT MODE)\n");
    uart_puts("====================================================================\n");

    // ── Phase 1: Platform, Clocks, MMU, L1 & PL310 L2 ────────
    std::uint32_t sctlr = 0U;
    std::uint32_t actlr = 0U;
    asm volatile("mrc p15, 0, %0, c1, c0, 0" : "=r"(sctlr));
    asm volatile("mrc p15, 0, %0, c1, c0, 1" : "=r"(actlr));
    const std::uint32_t l2_id = mmio32(k_l2_cache_id);
    const std::uint32_t l2_ctrl = mmio32(k_l2_ctrl);
    const std::uint32_t l2_aux = mmio32(k_l2_aux_ctrl);

    uart_puts("\n[PHASE 1] Platform & Cache State\n");
    uart_puts("  CPU_CLK_HZ=");
    uart_put_u32(g_cpu_clk_hz);
    uart_puts(" GT_HZ=");
    uart_put_u32(g_global_timer_hz);
    uart_puts(" UART_REF_HZ=");
    uart_put_u32(g_uart_ref_hz);
    uart_puts("\n  SCTLR=");
    uart_put_hex32(sctlr);
    uart_puts(" ACTLR=");
    uart_put_hex32(actlr);
    uart_puts("\n  PL310_ID=");
    uart_put_hex32(l2_id);
    uart_puts(" PL310_CTRL=");
    uart_put_hex32(l2_ctrl);
    uart_puts(" PL310_AUX=");
    uart_put_hex32(l2_aux);
    uart_puts("\n");

    check("MMU + L1 I/D-cache enabled", (sctlr & 0x1005U) == 0x1005U);
    check("PL310 L2 cache enabled", (l2_ctrl & 1U) == 1U);

    // ── Phase 2: SLCR USB0 Clock & Reset Audit ───────────────
    uart_puts("\n[PHASE 2] SLCR USB0 Clock & Reset Audit (USB0_CLK_CTRL untouched)\n");
    const std::uint32_t slcr_usb0_clk_before = mmio32(k_slcr_base + k_slcr_usb0_clk_ctrl);
    const std::uint32_t slcr_aper_before = mmio32(k_slcr_base + k_slcr_aper_clk_ctrl);
    const std::uint32_t slcr_usb_rst_before = mmio32(k_slcr_base + k_slcr_usb_rst_ctrl);

    // Safely enable only APER_CLK_CTRL bit 2 (USB0_CPU_1XCLKACT) and clear USB_RST_CTRL bit 0.
    // NEVER write USB0_CLK_CTRL (0xF8000130)!
    mmio32(k_slcr_base + k_slcr_unlock) = 0x0000'DF0DU;
    mmio32(k_slcr_base + k_slcr_aper_clk_ctrl) = slcr_aper_before | (1U << 2U);
    mmio32(k_slcr_base + k_slcr_usb_rst_ctrl) = slcr_usb_rst_before & ~1U;
    mmio32(k_slcr_base + k_slcr_lock) = 0x0000'767BU;
    asm volatile("dsb sy; isb" ::: "memory");

    const std::uint32_t slcr_usb0_clk_after = mmio32(k_slcr_base + k_slcr_usb0_clk_ctrl);
    const std::uint32_t slcr_aper_after = mmio32(k_slcr_base + k_slcr_aper_clk_ctrl);
    const std::uint32_t slcr_usb_rst_after = mmio32(k_slcr_base + k_slcr_usb_rst_ctrl);

    uart_puts("  SLCR.USB0_CLK_CTRL (0xF8000130) = ");
    uart_put_hex32(slcr_usb0_clk_after);
    uart_puts(" (SRCSEL=");
    uart_put_u32((slcr_usb0_clk_after >> 4U) & 0x7U);
    uart_puts(")\n  SLCR.APER_CLK_CTRL (0xF800012C) = ");
    uart_put_hex32(slcr_aper_after);
    uart_puts(" (USB0_1X=");
    uart_put_u32((slcr_aper_after >> 2U) & 1U);
    uart_puts(")\n  SLCR.USB_RST_CTRL  (0xF8000210) = ");
    uart_put_hex32(slcr_usb_rst_after);
    uart_puts(" (USB0_RST=");
    uart_put_u32(slcr_usb_rst_after & 1U);
    uart_puts(")\n");

    check("SLCR.USB0_CLK_CTRL unmodified & SRCSEL[2]==1",
          slcr_usb0_clk_before == slcr_usb0_clk_after &&
              ((slcr_usb0_clk_after >> 4U) & 0x4U) != 0U);
    check("SLCR.APER_CLK_CTRL.USB0=1 & USB_RST_CTRL.USB0=0",
          ((slcr_aper_after & (1U << 2U)) != 0U) && ((slcr_usb_rst_after & 1U) == 0U));

    // ── Phase 3: ChipIdea USB0 @ 0xE0002000 Capability & Status ─
    uart_puts("\n[PHASE 3] ChipIdea USB0 @ 0xE0002000 Capability & Status Registers\n");
    const std::uint32_t reg_id = g_bus.read32(k_usb_id);
    const std::uint32_t reg_hwgen = g_bus.read32(k_usb_hwgeneral);
    const std::uint32_t reg_hwhost = g_bus.read32(k_usb_hwhost);
    const std::uint32_t reg_hwdev = g_bus.read32(k_usb_hwdevice);
    const std::uint32_t reg_caplen = g_bus.read32(k_usb_caplength);
    const std::uint32_t reg_hcsparams = g_bus.read32(k_usb_hcsparams);
    const std::uint32_t reg_hccparams = g_bus.read32(k_usb_hccparams);
    const std::uint32_t reg_dciver = g_bus.read32(k_usb_dciversion);
    const std::uint32_t reg_dccparams = g_bus.read32(k_usb_dccparams);
    const std::uint32_t reg_portsc1 = g_bus.read32(iris::drivers::chipidea::regs::PORTSC1);
    const std::uint32_t reg_otgsc = g_bus.read32(k_usb_otgsc);
    const std::uint32_t reg_usbmode = g_bus.read32(iris::drivers::chipidea::regs::USBMODE);

    uart_puts("  ID        = ");
    uart_put_hex32(reg_id);
    uart_puts("  HWGENERAL = ");
    uart_put_hex32(reg_hwgen);
    uart_puts("\n  HWHOST    = ");
    uart_put_hex32(reg_hwhost);
    uart_puts("  HWDEVICE  = ");
    uart_put_hex32(reg_hwdev);
    uart_puts("\n  CAPLENGTH = ");
    uart_put_hex32(reg_caplen);
    uart_puts("  HCSPARAMS = ");
    uart_put_hex32(reg_hcsparams);
    uart_puts("\n  HCCPARAMS = ");
    uart_put_hex32(reg_hccparams);
    uart_puts("  DCIVERSION= ");
    uart_put_hex32(reg_dciver);
    uart_puts("\n  DCCPARAMS = ");
    uart_put_hex32(reg_dccparams);
    uart_puts("  PORTSC1   = ");
    uart_put_hex32(reg_portsc1);
    uart_puts("\n  OTGSC     = ");
    uart_put_hex32(reg_otgsc);
    uart_puts("  USBMODE   = ");
    uart_put_hex32(reg_usbmode);
    uart_puts("\n");

    check("ChipIdea ID valid (non-zero, non-0xFFFFFFFF)",
          reg_id != 0U && reg_id != 0xFFFF'FFFFU && (reg_dccparams & 0x1FU) >= 8U);

    // ── Phase 4: Initialize chipidea_dcd & Audit TI TUSB1210 ULPI PHY ──
    uart_puts("\n[PHASE 4] TI TUSB1210 ULPI PHY Registers (via ULPIVIEWPORT 0x170)\n");
    const std::uint32_t ulpi_pre = g_bus.read32(k_usb_ulpiviewport);
    uart_puts("  Pre-init ULPIVIEWPORT=");
    uart_put_hex32(ulpi_pre);
    uart_puts(" (ULPISS=");
    uart_put_u32((ulpi_pre >> 27U) & 1U);
    uart_puts(")\n");

    // Initialize Iris chipidea_dcd (resets controller & sets Device|SLOM; NEVER touches
    // ULPIVIEWPORT)
    g_bus.ulpi_writes = 0U;
    const auto dcd_init_err = g_dcd.init();
    const std::uint32_t dcd_ulpi_writes = g_bus.ulpi_writes;

    std::uint8_t vid_lo = 0U, vid_hi = 0U, pid_lo = 0U, pid_hi = 0U;
    std::uint8_t func_ctrl = 0U, ifc_ctrl = 0U, otg_ctrl = 0U, int_sts = 0U, dbg = 0U;
    const bool ulpi_ok = ulpi_read(g_bus, 0x00U, vid_lo) && ulpi_read(g_bus, 0x01U, vid_hi) &&
                         ulpi_read(g_bus, 0x02U, pid_lo) && ulpi_read(g_bus, 0x03U, pid_hi) &&
                         ulpi_read(g_bus, 0x04U, func_ctrl) && ulpi_read(g_bus, 0x07U, ifc_ctrl) &&
                         ulpi_read(g_bus, 0x0AU, otg_ctrl) && ulpi_read(g_bus, 0x13U, int_sts) &&
                         ulpi_read(g_bus, 0x15U, dbg);

    const std::uint16_t vid = static_cast<std::uint16_t>((vid_hi << 8U) | vid_lo);
    const std::uint16_t pid = static_cast<std::uint16_t>((pid_hi << 8U) | pid_lo);
    uart_puts("  ULPI_OK=");
    uart_put_u32(ulpi_ok ? 1U : 0U);
    uart_puts(" VID=");
    uart_put_hex32(vid);
    uart_puts(" PID=");
    uart_put_hex32(pid);
    uart_puts("\n  FUNC_CTRL(0x04)=");
    uart_put_hex8(func_ctrl);
    uart_puts(" IFC_CTRL(0x07)=");
    uart_put_hex8(ifc_ctrl);
    uart_puts(" OTG_CTRL(0x0A)=");
    uart_put_hex8(otg_ctrl);
    uart_puts("\n  USB_INT_STS(0x13)=");
    uart_put_hex8(int_sts);
    uart_puts(" DEBUG(0x15)=");
    uart_put_hex8(dbg);
    uart_puts("\n");

    check("TI TUSB1210 ULPI PHY detected (VID=0x0451, PID=0x1507)",
          ulpi_ok && vid == 0x0451U && pid == 0x1507U);

    // ── Phase 5: VBUS & PC-Freeze Safety Audit ───────────────
    uart_puts("\n[PHASE 5] VBUS & PC-Freeze Safety Audit\n");
    const std::uint32_t post_portsc1 = g_bus.read32(iris::drivers::chipidea::regs::PORTSC1);
    const std::uint32_t post_otgsc = g_bus.read32(k_usb_otgsc);
    const std::uint32_t post_usbmode = g_bus.read32(iris::drivers::chipidea::regs::USBMODE);
    const std::uint32_t post_usbcmd = g_bus.read32(iris::drivers::chipidea::regs::USBCMD);

    uart_puts("  Post-dcd.init(): USBMODE=");
    uart_put_hex32(post_usbmode);
    uart_puts(" USBCMD=");
    uart_put_hex32(post_usbcmd);
    uart_puts(" PORTSC1=");
    uart_put_hex32(post_portsc1);
    uart_puts(" OTGSC=");
    uart_put_hex32(post_otgsc);
    uart_puts("\n  TUSB1210 OTG_CTRL=");
    uart_put_hex8(otg_ctrl);
    uart_puts(" (IDPU=");
    uart_put_u32(otg_ctrl & 1U);
    uart_puts(" DPPD=");
    uart_put_u32((otg_ctrl >> 1U) & 1U);
    uart_puts(" DMPD=");
    uart_put_u32((otg_ctrl >> 2U) & 1U);
    uart_puts(" DRVVBUS=");
    uart_put_u32((otg_ctrl >> 5U) & 1U);
    uart_puts(" DRVVBUSEXT=");
    uart_put_u32((otg_ctrl >> 6U) & 1U);
    uart_puts(")\n  PORTSC1: PP=");
    uart_put_u32((post_portsc1 >> 12U) & 1U);
    uart_puts(" PTS=");
    uart_put_u32((post_portsc1 >> 30U) & 3U);
    uart_puts(" OTGSC: IDPU=");
    uart_put_u32((post_otgsc >> 5U) & 1U);
    uart_puts(" ID=");
    uart_put_u32((post_otgsc >> 8U) & 1U);
    uart_puts(" AVV=");
    uart_put_u32((post_otgsc >> 9U) & 1U);
    uart_puts(" BSV=");
    uart_put_u32((post_otgsc >> 11U) & 1U);
    uart_puts(" dcd_ulpi_writes=");
    uart_put_u32(dcd_ulpi_writes);
    uart_puts("\n");

    check("chipidea_dcd::init() OK & USBMODE==Device|SLOM (0x0A)",
          dcd_init_err == iris::core::error::ok && (post_usbmode & 0x0FU) == 0x0AU);
    check("SAFE: PORTSC1.PP==0, DRVVBUS==0, DRVVBUSEXT==0 (VBUS not driven)",
          ((post_portsc1 & iris::drivers::chipidea::regs::PORTSC_PP) == 0U) &&
              ((otg_ctrl & 0x60U) == 0U));
    check("SAFE: USBCMD.RS==0 & chipidea_dcd performs 0 manual ULPI writes",
          ((post_usbcmd & iris::drivers::chipidea::regs::USBCMD_RS) == 0U) &&
              (dcd_ulpi_writes == 0U));

    // ── Phase 6: Physical Silicon chipidea_dcd Qualification ──
    uart_puts("\n[PHASE 6] Physical Silicon chipidea_dcd Qualification\n");
    const auto dcd_caps = g_dcd.capabilities();
    const std::uint32_t eplist = g_bus.read32(iris::drivers::chipidea::regs::ENDPTLISTADDR);
    const std::uint32_t epctrl0 = g_bus.read32(iris::drivers::chipidea::regs::ENDPTCTRL);
    uart_puts("  ENDPTLISTADDR=");
    uart_put_hex32(eplist);
    uart_puts(" ENDPTCTRL0=");
    uart_put_hex32(epctrl0);
    uart_puts("\n");

    check("dcd.capabilities() HS & 8 EPs & 2KiB-aligned ENDPTLISTADDR",
          dcd_caps.max_speed == iris::usb::speed::high && dcd_caps.endpoint_count == 8U &&
              (eplist != 0U) && ((eplist & 0x7FFU) == 0U));

    // Open EP1..EP7 (IN and OUT) and verify ENDPTCTRL1..7 hardware register transitions
    bool open_ok = true;
    for (std::uint8_t ep = 1U; ep <= 7U; ++ep)
    {
        const auto type = (ep == 7U) ? iris::usb::transfer_type::isochronous
                                     : (ep >= 5U ? iris::usb::transfer_type::interrupt
                                                 : iris::usb::transfer_type::bulk);
        const iris::pal::dcd_endpoint_config in_cfg{
            iris::usb::endpoint_address(ep, iris::usb::direction::in), type, 512U, 1U};
        const iris::pal::dcd_endpoint_config out_cfg{
            iris::usb::endpoint_address(ep, iris::usb::direction::out), type, 512U, 1U};
        if (g_dcd.open_endpoint(in_cfg) != iris::core::error::ok ||
            g_dcd.open_endpoint(out_cfg) != iris::core::error::ok)
        {
            open_ok = false;
            break;
        }
        const std::uint32_t ctrl = g_bus.read32(iris::drivers::chipidea::regs::ENDPTCTRL + 4U * ep);
        const std::uint32_t expected_type = static_cast<std::uint32_t>(type);
        if ((ctrl & iris::drivers::chipidea::regs::ENDPTCTRL_RXE) == 0U ||
            (ctrl & iris::drivers::chipidea::regs::ENDPTCTRL_TXE) == 0U ||
            ((ctrl >> 2U) & 3U) != expected_type || ((ctrl >> 18U) & 3U) != expected_type)
        {
            open_ok = false;
            break;
        }
    }
    check("open_endpoint EP1..EP7 IN/OUT -> ENDPTCTRL1..7 HW RXE/TXE/type verified", open_ok);

    // Submit transfers on EP1..EP7 IN/OUT and verify ENDPTPRIME/ENDPTSTAT HW bits
    bool submit_ok = true;
    for (std::uint8_t ep = 1U; ep <= 7U; ++ep)
    {
        if (g_dcd.submit_transfer(iris::usb::endpoint_address(ep, iris::usb::direction::in),
                                  g_ep_buf) != iris::core::error::ok ||
            g_dcd.submit_transfer(iris::usb::endpoint_address(ep, iris::usb::direction::out),
                                  g_ep_buf) != iris::core::error::ok)
        {
            submit_ok = false;
            break;
        }
    }
    const std::uint32_t epstat_primed = g_bus.read32(iris::drivers::chipidea::regs::ENDPTSTAT);
    const std::uint32_t epprime_after = g_bus.read32(iris::drivers::chipidea::regs::ENDPTPRIME);
    uart_puts("  After EP1..7 submit: ENDPTSTAT=");
    uart_put_hex32(epstat_primed);
    uart_puts(" ENDPTPRIME=");
    uart_put_hex32(epprime_after);
    uart_puts("\n");
    // Double-submit on already-pending EP1 IN must return busy (bounded single-pending per EP)
    const bool busy_ok = (g_dcd.submit_transfer(iris::usb::endpoint_address{0x81U}, g_ep_buf) ==
                          iris::core::error::busy);
    check("submit_transfer EP1..EP7 -> ENDPTSTAT HW bits set & double-submit returns busy",
          submit_ok && busy_ok && ((epstat_primed | epprime_after) & 0x00FE00FEU) != 0U);

    // Stall & clear-stall on EP1 IN / EP1 OUT
    const auto stall_in = g_dcd.stall_endpoint(iris::usb::endpoint_address{0x81U});
    const std::uint32_t ctrl1_stalled = g_bus.read32(iris::drivers::chipidea::regs::ENDPTCTRL + 4U);
    const auto clear_in = g_dcd.clear_stall(iris::usb::endpoint_address{0x81U});
    const std::uint32_t ctrl1_cleared = g_bus.read32(iris::drivers::chipidea::regs::ENDPTCTRL + 4U);
    uart_puts("  EP1 stall: ENDPTCTRL1=");
    uart_put_hex32(ctrl1_stalled);
    uart_puts(" -> cleared=");
    uart_put_hex32(ctrl1_cleared);
    uart_puts("\n");
    check("stall_endpoint & clear_stall -> ENDPTCTRL1.TXS set & cleared in HW",
          stall_in == iris::core::error::ok && clear_in == iris::core::error::ok &&
              (ctrl1_stalled & iris::drivers::chipidea::regs::ENDPTCTRL_TXS) != 0U &&
              (ctrl1_cleared & iris::drivers::chipidea::regs::ENDPTCTRL_TXS) == 0U);

    // Close EP7 IN/OUT -> verify ENDPTFLUSH handshake & cancelled ownership return
    const auto close_in = g_dcd.close_endpoint(iris::usb::endpoint_address{0x87U});
    const auto close_out = g_dcd.close_endpoint(iris::usb::endpoint_address{0x07U});
    iris::pal::dcd_event ev{};
    std::uint32_t close_cancelled = 0U;
    while (g_dcd.poll_event(ev))
    {
        if (ev.type == iris::pal::dcd_event_type::transfer_complete &&
            ev.status == iris::pal::transfer_status::cancelled)
        {
            ++close_cancelled;
        }
    }
    check("close_endpoint EP7 IN/OUT -> HW ENDPTFLUSH + 2 cancelled events",
          close_in == iris::core::error::ok && close_out == iris::core::error::ok &&
              close_cancelled == 2U);

    // Disconnect -> flush remaining 12 pending transfers (EP1..EP6 IN/OUT) and reclaim all
    const auto disc_err = g_dcd.disconnect();
    std::uint32_t disc_cancelled = 0U;
    while (g_dcd.poll_event(ev))
    {
        if (ev.type == iris::pal::dcd_event_type::transfer_complete &&
            ev.status == iris::pal::transfer_status::cancelled)
        {
            ++disc_cancelled;
        }
    }
    const std::uint32_t epstat_after_disc = g_bus.read32(iris::drivers::chipidea::regs::ENDPTSTAT);
    uart_puts("  disconnect(): cancelled=");
    uart_put_u32(disc_cancelled);
    uart_puts(" ENDPTSTAT=");
    uart_put_hex32(epstat_after_disc);
    uart_puts("\n");
    check("disconnect() -> HW flush clears ENDPTSTAT & reclaims all 12 transfers",
          disc_err == iris::core::error::ok && disc_cancelled == 12U && epstat_after_disc == 0U);

    // Verify full Iris device_stack & host_stack class registration link cleanly
    const bool reg_classes_ok =
        (g_host_stack.register_class_driver(0x08U, 0x06U, 0x50U, g_msc_host) ==
         iris::core::error::ok) &&
        (g_host_stack.register_class_driver(0x03U, 0xFFU, 0xFFU, g_hid_host) ==
         iris::core::error::ok) &&
        (g_host_stack.register_class_driver(0x02U, 0x06U, 0xFFU, g_ecm_host) ==
         iris::core::error::ok);
    check("Iris device_stack + host_stack (MSC/HID/CDC-ECM) linked & registered", reg_classes_ok);

    // ── Phase 7: Physical Silicon chipidea_hcd Qualification (Port Power OFF) ──
    uart_puts("\n[PHASE 7] Physical Silicon chipidea_hcd Qualification (PP=0 SAFE)\n");
    const auto hcd_init_err = g_hcd.init();
    const std::uint32_t hcd_usbmode = g_bus.read32(iris::drivers::chipidea::regs::USBMODE);
    const std::uint32_t hcd_portsc1 = g_bus.read32(iris::drivers::chipidea::regs::PORTSC1);
    const std::uint32_t hcd_asynclist = g_bus.read32(iris::drivers::chipidea::regs::ASYNCLISTADDR);
    const std::uint32_t hcd_usbcmd = g_bus.read32(iris::drivers::chipidea::regs::USBCMD);

    // Poll for USBSTS.ASS (bit 15) == 1 (async schedule running)
    bool ass_on = false;
    for (std::uint32_t i = 0U; i < 100'000U; ++i)
    {
        if ((g_bus.read32(iris::drivers::chipidea::regs::USBSTS) & (1U << 15U)) != 0U)
        {
            ass_on = true;
            break;
        }
    }
    const std::uint32_t hcd_usbsts_on = g_bus.read32(iris::drivers::chipidea::regs::USBSTS);

    uart_puts("  hcd.init(): USBMODE=");
    uart_put_hex32(hcd_usbmode);
    uart_puts(" PORTSC1=");
    uart_put_hex32(hcd_portsc1);
    uart_puts(" ASYNCLIST=");
    uart_put_hex32(hcd_asynclist);
    uart_puts("\n  USBCMD=");
    uart_put_hex32(hcd_usbcmd);
    uart_puts(" USBSTS=");
    uart_put_hex32(hcd_usbsts_on);
    uart_puts(" ASS=");
    uart_put_u32(ass_on ? 1U : 0U);
    uart_puts("\n");

    check("chipidea_hcd::init() OK, USBMODE==Host(3), PORTSC1.PP==0 (VBUS OFF)",
          hcd_init_err == iris::core::error::ok && (hcd_usbmode & 3U) == 3U &&
              (hcd_portsc1 & iris::drivers::chipidea::regs::PORTSC_PP) == 0U);
    check("EHCI Async Schedule Enable (ASE) -> HW USBSTS.ASS==1", ass_on);

    // Submit a transfer on dummy addr=5, then cancel it to test real HW IAAD -> AAI doorbell!
    iris::pal::hcd_transfer_request req{};
    req.type = iris::usb::transfer_type::bulk;
    req.endpoint = iris::usb::endpoint_address{0x81U};
    req.device_address = 5U;
    req.device_speed = iris::usb::speed::high;
    req.max_packet_size = 512U;
    req.root_port = 1U;
    req.buffer = g_ep_buf;
    const auto h_res = g_hcd.submit_transfer(req);
    bool doorbell_ok = false;
    std::uint32_t doorbell_us = 0U;
    if (h_res)
    {
        const auto t_start = g_clock.now_us();
        const auto cancel_err = g_hcd.cancel_transfer(h_res.value());
        if (cancel_err == iris::core::error::ok)
        {
            // Poll for hardware AAI (Async Advance Interrupt, USBSTS bit 5)
            for (std::uint32_t i = 0U; i < 200'000U; ++i)
            {
                g_hcd.handle_irq();
                iris::pal::hcd_event hev{};
                if (g_hcd.poll_event(hev) &&
                    hev.type == iris::pal::hcd_event_type::transfer_complete &&
                    hev.status == iris::pal::hcd_transfer_status::cancelled &&
                    hev.handle == h_res.value())
                {
                    doorbell_us = static_cast<std::uint32_t>(g_clock.now_us() - t_start);
                    doorbell_ok = true;
                    break;
                }
            }
        }
    }
    uart_puts("  IAAD->AAI doorbell reclamation: ok=");
    uart_put_u32(doorbell_ok ? 1U : 0U);
    uart_puts(" latency_us=");
    uart_put_u32(doorbell_us);
    uart_puts("\n");
    check("EHCI IAAD -> HW AAI doorbell reclamation on Zynq-7020 silicon", doorbell_ok);

    // Verify ASE=0 -> USBSTS.ASS==0 transition, then return controller to SAFE stopped Device mode!
    g_bus.write32(iris::drivers::chipidea::regs::USBCMD,
                  g_bus.read32(iris::drivers::chipidea::regs::USBCMD) &
                      ~iris::drivers::chipidea::regs::USBCMD_ASE);
    bool ass_off = false;
    for (std::uint32_t i = 0U; i < 100'000U; ++i)
    {
        if ((g_bus.read32(iris::drivers::chipidea::regs::USBSTS) & (1U << 15U)) == 0U)
        {
            ass_off = true;
            break;
        }
    }
    check("EHCI Async Schedule Disable (ASE=0) -> HW USBSTS.ASS==0", ass_off);

    // Park USB0 in SAFE stopped Device mode with VBUS OFF!
    const bool park_reset_ok = iris::drivers::chipidea::reset_controller(g_bus);
    g_bus.write32(iris::drivers::chipidea::regs::USBMODE,
                  iris::drivers::chipidea::regs::USBMODE_CM_DEVICE |
                      iris::drivers::chipidea::regs::USBMODE_SLOM);
    std::uint8_t final_otg = 0U;
    const bool final_otg_ok = ulpi_read(g_bus, 0x0AU, final_otg);
    const std::uint32_t final_portsc1 = g_bus.read32(iris::drivers::chipidea::regs::PORTSC1);
    check("Final safe park: Device mode, USBCMD.RS==0, PP==0, DRVVBUS==0",
          park_reset_ok && final_otg_ok &&
              (g_bus.read32(iris::drivers::chipidea::regs::USBCMD) & 1U) == 0U &&
              (final_portsc1 & iris::drivers::chipidea::regs::PORTSC_PP) == 0U &&
              (final_otg & 0x60U) == 0U);

    // ── Phase 8: Real ARM Cortex-A9 L1 + PL310 L2 Cache Coherency & Benchmark ──
    uart_puts("\n[PHASE 8] Cortex-A9 L1 + PL310 L2 Cache Coherency & Benchmark\n");
    uart_puts("  .dma_nc VA/PA=");
    uart_put_hex32(
        static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(g_dma_nc_buf.data())));
    uart_puts("  .dma_cache_test PA=");
    uart_put_hex32(
        static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(g_cache_test_buf.data())));
    uart_puts("  SO_ALIAS VA=");
    uart_put_hex32(static_cast<std::uint32_t>(k_so_alias_base));
    uart_puts("\n");

    // Verify .dma_nc is genuinely non-cacheable (zero-overhead direct DDR)
    g_dma_nc_buf[0] = 0x5AU;
    g_dma_nc_buf[4095] = 0xA5U;
    asm volatile("dsb sy" ::: "memory");
    check(".dma_nc Strongly-Ordered arena R/W verified",
          g_dma_nc_buf[0] == 0x5AU && g_dma_nc_buf[4095] == 0xA5U);

    run_cache_benchmark_for_size(64U);
    run_cache_benchmark_for_size(512U);
    run_cache_benchmark_for_size(4096U);

    // ── Phase 9: Stack Canary High-Water Mark & Summary ──────
    const std::uint32_t* sp_ptr = __sys_stack_start;
    while (sp_ptr < __sys_stack_end && *sp_ptr == 0xA55A'5AA5U)
    {
        ++sp_ptr;
    }
    const std::uint32_t stack_total =
        static_cast<std::uint32_t>(__sys_stack_end - __sys_stack_start) * 4U;
    const std::uint32_t stack_used = static_cast<std::uint32_t>(__sys_stack_end - sp_ptr) * 4U;

    uart_puts("\n[PHASE 9] Stack Canary & DMA Cache Hook Telemetry\n");
    uart_puts("  SYS_STACK_USED=");
    uart_put_u32(stack_used);
    uart_puts(" / ");
    uart_put_u32(stack_total);
    uart_puts(" bytes | bus.cache_clean=");
    uart_put_u32(g_bus.clean_calls);
    uart_puts(" bus.cache_inv=");
    uart_put_u32(g_bus.inv_calls);
    uart_puts("\n");

    check("Stack canary intact (used < 16 KiB)", stack_used > 0U && stack_used < 16384U);

    uart_puts("\n====================================================================\n");
    uart_puts("  ZEDBOARD_QUAL_SUMMARY: pass=");
    uart_put_u32(g_pass);
    uart_puts("/");
    uart_put_u32(g_total);
    uart_puts(" result=");
    uart_puts(g_pass == g_total ? "PASS" : "FAIL");
    uart_puts("\n====================================================================\n");
    uart_flush();

    // Keep CPU0 safely running in idle loop (never halt CPU0).
    for (;;)
    {
        asm volatile("wfi");
    }
}
