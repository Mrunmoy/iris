// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

// Digilent ZedBoard (XC7Z020, PS_CLK = 33.333333 MHz) PS clock, GIC, and PMU setup.

#include <cstdint>

namespace
{

constexpr std::uintptr_t k_slcr_base = 0xF800'0000U;
constexpr std::uint32_t k_arm_pll_ctrl = 0x100U;
constexpr std::uint32_t k_ddr_pll_ctrl = 0x104U;
constexpr std::uint32_t k_io_pll_ctrl = 0x108U;
constexpr std::uint32_t k_arm_clk_ctrl = 0x120U;
constexpr std::uint32_t k_uart_clk_ctrl = 0x154U;

// ZedBoard oscillator is 33.333333 MHz (NOT PYNQ-Z2's 50 MHz!).
constexpr std::uint32_t k_zedboard_ps_clk_hz = 33'333'333U;
constexpr std::uint32_t k_default_cpu_hz = 666'666'667U;
constexpr std::uint32_t k_default_uart_ref_hz = 50'000'000U;

// ARM GICv1 (Zynq-7000 PERIPHBASE = 0xF8F00000)
constexpr std::uintptr_t k_gic_icc_base = 0xF8F0'0100U;
constexpr std::uintptr_t k_gic_icd_base = 0xF8F0'1000U;

volatile std::uint32_t& reg(std::uintptr_t base, std::uint32_t offset) noexcept
{
    return *reinterpret_cast<volatile std::uint32_t*>(base + offset);
}

std::uint32_t pll_hz(std::uint32_t ctrl, std::uint32_t ps_clk_hz) noexcept
{
    if ((ctrl & (1U << 4U)) != 0U)
    {
        return ps_clk_hz;
    }
    const std::uint32_t fdiv = (ctrl >> 12U) & 0x7FU;
    if (fdiv == 0U)
    {
        return 0U;
    }
    return static_cast<std::uint32_t>((static_cast<std::uint64_t>(ps_clk_hz) * fdiv));
}

void pmu_init() noexcept
{
    // Enable user-mode access (not strictly needed in SYS mode, harmless)
    std::uint32_t pmuserenr = 1U;
    asm volatile("mcr p15, 0, %0, c9, c14, 0" ::"r"(pmuserenr));
    // Reset & enable cycle counter: E=1 (bit 0), C=1 (bit 2), D=0 (1:1 CPU clock)
    std::uint32_t pmcr = (1U << 0U) | (1U << 2U);
    asm volatile("mcr p15, 0, %0, c9, c12, 0" ::"r"(pmcr));
    // Enable CCNT (bit 31)
    std::uint32_t pmcntenset = 1U << 31U;
    asm volatile("mcr p15, 0, %0, c9, c12, 1" ::"r"(pmcntenset));
    asm volatile("isb" ::: "memory");
}

void gic_init() noexcept
{
    // Disable distributor & CPU interface
    reg(k_gic_icd_base, 0x000U) = 0U;
    reg(k_gic_icc_base, 0x000U) = 0U;

    // Set lowest priority mask (allow all priorities) and binary point = 0
    reg(k_gic_icc_base, 0x004U) = 0xFFU;
    reg(k_gic_icc_base, 0x008U) = 0U;

    // Enable distributor and CPU interface
    reg(k_gic_icd_base, 0x000U) = 1U;
    reg(k_gic_icc_base, 0x000U) = 1U;
    asm volatile("dsb sy; isb" ::: "memory");
}

} // namespace

extern "C"
{
    std::uint32_t g_cpu_clk_hz = k_default_cpu_hz;
    std::uint32_t g_global_timer_hz = k_default_cpu_hz / 2U;
    std::uint32_t g_uart_ref_hz = k_default_uart_ref_hz;
    volatile std::uint32_t g_usb0_irq_count = 0U;

    void zedboard_irq_dispatch() noexcept
    {
        const std::uint32_t iar = reg(k_gic_icc_base, 0x00CU);
        const std::uint32_t id = iar & 0x3FFU;
        if (id == 53U)
        {
            g_usb0_irq_count = g_usb0_irq_count + 1U;
        }
        if (id < 1020U)
        {
            reg(k_gic_icc_base, 0x010U) = iar;
        }
    }

    void system_init() noexcept
    {
        // Read-only SLCR clock derivation (no SLCR unlock needed for reads).
        const std::uint32_t arm_pll_out =
            pll_hz(reg(k_slcr_base, k_arm_pll_ctrl), k_zedboard_ps_clk_hz);
        const std::uint32_t arm_clk = reg(k_slcr_base, k_arm_clk_ctrl);
        const std::uint32_t arm_div = (arm_clk >> 8U) & 0x3FU;
        if (arm_pll_out > 0U && arm_div > 0U)
        {
            g_cpu_clk_hz = arm_pll_out / arm_div;
            g_global_timer_hz = g_cpu_clk_hz / 2U;
        }

        const std::uint32_t uart_clk = reg(k_slcr_base, k_uart_clk_ctrl);
        const std::uint32_t src_sel = (uart_clk >> 4U) & 0x3U;
        std::uint32_t divisor = (uart_clk >> 8U) & 0x3FU;
        if (divisor == 0U)
        {
            divisor = 1U;
        }

        std::uint32_t pll_off = k_io_pll_ctrl;
        if (src_sel == 2U)
        {
            pll_off = k_arm_pll_ctrl;
        }
        else if (src_sel == 3U)
        {
            pll_off = k_ddr_pll_ctrl;
        }

        const std::uint32_t pll_out = pll_hz(reg(k_slcr_base, pll_off), k_zedboard_ps_clk_hz);
        const std::uint32_t ref = (pll_out == 0U) ? k_default_uart_ref_hz : (pll_out / divisor);
        g_uart_ref_hz = (ref == 0U) ? k_default_uart_ref_hz : ref;

        pmu_init();
        gic_init();
    }

    void __cxa_pure_virtual() noexcept
    {
        for (;;)
        {
            asm volatile("wfe");
        }
    }

    void abort() noexcept
    {
        for (;;)
        {
            asm volatile("wfe");
        }
    }

    int atexit(void (*)()) noexcept
    {
        return 0;
    }

    void __assert_func(const char*, int, const char*, const char*) noexcept
    {
        for (;;)
        {
            asm volatile("wfe");
        }
    }
}
