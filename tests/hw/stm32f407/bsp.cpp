// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file bsp.cpp
/// @brief STM32F407ZGT6 bare-metal BSP implementation (168 MHz / 48 MHz USB, DWT, USART1, OTG_FS).

#include "bsp.hpp"

#include <algorithm>

extern "C"
{
    extern uint32_t _stack_bottom;
    extern uint32_t _stack_top;
}

namespace
{

volatile uint32_t g_ms_ticks = 0U;

// Peripheral base addresses (STM32F407 RM0090).
constexpr uintptr_t k_rcc_base = 0x4002'3800U;
constexpr uintptr_t k_flash_base = 0x4002'3C00U;
constexpr uintptr_t k_pwr_base = 0x4000'7000U;
constexpr uintptr_t k_gpioa_base = 0x4002'0000U;
constexpr uintptr_t k_usart1_base = 0x4001'1000U;
constexpr uintptr_t k_systick_base = 0xE000'E010U;
constexpr uintptr_t k_nvic_iser_base = 0xE000'E100U;
constexpr uintptr_t k_nvic_icer_base = 0xE000'E180U;
constexpr uintptr_t k_coredebug_demcr = 0xE000'EDFCU;
constexpr uintptr_t k_dwt_ctrl = 0xE000'1000U;
constexpr uintptr_t k_dwt_cyccnt = 0xE000'1004U;

inline volatile uint32_t& reg32(uintptr_t addr) noexcept
{
    return *reinterpret_cast<volatile uint32_t*>(addr);
}

void init_clocks_168mhz() noexcept
{
    // Enable PWR clock and select Voltage Scale 1 (required for 168 MHz).
    reg32(k_rcc_base + 0x40U) |= (1U << 28U); // RCC_APB1ENR_PWREN
    reg32(k_pwr_base + 0x00U) |= (1U << 14U); // PWR_CR_VOS = 1 (Scale 1)

    // Enable HSE (8 MHz external crystal on FK407M2-ZGT6).
    reg32(k_rcc_base + 0x00U) |= (1U << 16U); // RCC_CR_HSEON
    while ((reg32(k_rcc_base + 0x00U) & (1U << 17U)) == 0U)
    {
    }

    // Configure Flash: 5 wait states + prefetch + instruction/data cache.
    reg32(k_flash_base + 0x00U) = 5U | (1U << 8U) | (1U << 9U) | (1U << 10U);

    // Configure PLL: HSE=8 MHz -> PLLM=8 (1 MHz) -> PLLN=336 (336 MHz)
    // -> PLLP=2 (168 MHz SYSCLK), PLLQ=7 (48.000 MHz USB OTG_FS).
    constexpr uint32_t k_pllm = 8U;
    constexpr uint32_t k_plln = 336U;
    constexpr uint32_t k_pllp_div2 = 0U;
    constexpr uint32_t k_pllq = 7U;
    reg32(k_rcc_base + 0x04U) =
        k_pllm | (k_plln << 6U) | (k_pllp_div2 << 16U) | (1U << 22U) | (k_pllq << 24U);

    // Enable PLL and wait for lock.
    reg32(k_rcc_base + 0x00U) |= (1U << 24U); // RCC_CR_PLLON
    while ((reg32(k_rcc_base + 0x00U) & (1U << 25U)) == 0U)
    {
    }

    // Bus prescalers: HPRE=/1 (168 MHz), PPRE1=/4 (42 MHz), PPRE2=/2 (84 MHz).
    reg32(k_rcc_base + 0x08U) = (0x5U << 10U) | (0x4U << 13U);

    // Switch SYSCLK to PLL and wait for SWS == PLL (0b10).
    reg32(k_rcc_base + 0x08U) |= 2U;
    while (((reg32(k_rcc_base + 0x08U) >> 2U) & 3U) != 2U)
    {
    }
}

void init_dwt() noexcept
{
    reg32(k_coredebug_demcr) |= (1U << 24U); // TRCENA
    reg32(k_dwt_cyccnt) = 0U;
    reg32(k_dwt_ctrl) |= 1U; // CYCCNTENA
}

void init_systick() noexcept
{
    reg32(k_systick_base + 0x04U) = (bsp::k_sysclk_hz / 1000U) - 1U; // LOAD (1 ms)
    reg32(k_systick_base + 0x08U) = 0U;                              // VAL
    reg32(k_systick_base + 0x00U) = 7U;                              // ENABLE | TICKINT | CLKSOURCE
}

void init_usart1() noexcept
{
    // Enable GPIOA (AHB1 bit 0) and USART1 (APB2 bit 4).
    reg32(k_rcc_base + 0x30U) |= (1U << 0U);
    reg32(k_rcc_base + 0x44U) |= (1U << 4U);

    // PA9 (TX) & PA10 (RX) -> Alternate Function (10), High Speed, Pull-up on RX, AF7.
    uint32_t moder = reg32(k_gpioa_base + 0x00U);
    moder = (moder & ~(0xFU << 18U)) | (0xAU << 18U);
    reg32(k_gpioa_base + 0x00U) = moder;

    uint32_t ospeedr = reg32(k_gpioa_base + 0x08U);
    ospeedr |= (0xFU << 18U);
    reg32(k_gpioa_base + 0x08U) = ospeedr;

    uint32_t pupdr = reg32(k_gpioa_base + 0x0CU);
    pupdr = (pupdr & ~(0xFU << 18U)) | (0x5U << 18U);
    reg32(k_gpioa_base + 0x0CU) = pupdr;

    uint32_t afrh = reg32(k_gpioa_base + 0x24U);
    afrh = (afrh & ~(0xFFU << 4U)) | (0x77U << 4U); // PA9=AF7, PA10=AF7
    reg32(k_gpioa_base + 0x24U) = afrh;

    // APB2 = 84 MHz -> 84,000,000 / 115,200 = 729.17 -> BRR = 729 (0x2D9).
    reg32(k_usart1_base + 0x08U) = 729U;
    reg32(k_usart1_base + 0x0CU) = (1U << 13U) | (1U << 3U) | (1U << 2U); // UE | TE | RE
}

} // namespace

extern "C" void SysTick_Handler()
{
    g_ms_ticks = g_ms_ticks + 1U;
}

namespace bsp
{

qual_metrics g_metrics{};

void init_board() noexcept
{
    init_clocks_168mhz();
    init_dwt();
    init_systick();
    init_usart1();
    g_metrics.reset();
}

void init_otg_fs_hw() noexcept
{
    // Enable GPIOA (AHB1 bit 0) and OTG_FS (AHB2 bit 7).
    reg32(k_rcc_base + 0x30U) |= (1U << 0U);
    reg32(k_rcc_base + 0x34U) |= (1U << 7U);

    // PA11 (DM) & PA12 (DP) -> AF10, Push-Pull, Very High Speed, No Pull.
    uint32_t moder = reg32(k_gpioa_base + 0x00U);
    moder = (moder & ~(0xFU << 22U)) | (0xAU << 22U);
    reg32(k_gpioa_base + 0x00U) = moder;

    uint32_t otyper = reg32(k_gpioa_base + 0x04U);
    otyper &= ~(3U << 11U);
    reg32(k_gpioa_base + 0x04U) = otyper;

    uint32_t ospeedr = reg32(k_gpioa_base + 0x08U);
    ospeedr |= (0xFU << 22U);
    reg32(k_gpioa_base + 0x08U) = ospeedr;

    uint32_t pupdr = reg32(k_gpioa_base + 0x0CU);
    pupdr &= ~(0xFU << 22U);
    reg32(k_gpioa_base + 0x0CU) = pupdr;

    uint32_t afrh = reg32(k_gpioa_base + 0x24U);
    afrh = (afrh & ~(0xFFU << 12U)) | (0xAAU << 12U); // PA11=AF10, PA12=AF10
    reg32(k_gpioa_base + 0x24U) = afrh;

    // Power up embedded FS PHY and disable VBUS sensing (PA9 is USART1_TX!).
    // GCCFG (0x38): PWRDWN = bit 16, NOVBUSSENS = bit 21.
    reg32(k_otg_fs_base + 0x38U) = (1U << 16U) | (1U << 21U);

    // Select internal FS PHY (PHYSEL = bit 6) and TRDT = 6 for 168 MHz AHB.
    reg32(k_otg_fs_base + 0x0CU) = (1U << 6U) | (6U << 10U);
    delay_us(1000U);
}

void delay_us(uint32_t us) noexcept
{
    const uint32_t start = dwt_cycles();
    const uint32_t ticks = us * k_cycles_per_us;
    while (static_cast<uint32_t>(dwt_cycles() - start) < ticks)
    {
    }
}

uint32_t millis() noexcept
{
    return g_ms_ticks;
}

void otg_irq_enable() noexcept
{
    reg32(k_nvic_iser_base + (k_otg_fs_irqn / 32U) * 4U) = 1U << (k_otg_fs_irqn % 32U);
}

void otg_irq_disable() noexcept
{
    reg32(k_nvic_icer_base + (k_otg_fs_irqn / 32U) * 4U) = 1U << (k_otg_fs_irqn % 32U);
    asm volatile("dsb sy\n\tisb" ::: "memory");
}

bool otg_irq_is_enabled() noexcept
{
    return (reg32(k_nvic_iser_base + (k_otg_fs_irqn / 32U) * 4U) & (1U << (k_otg_fs_irqn % 32U))) !=
           0U;
}

void uart_putc(char c) noexcept
{
    while ((reg32(k_usart1_base + 0x00U) & (1U << 7U)) == 0U) // TXE
    {
    }
    reg32(k_usart1_base + 0x04U) = static_cast<uint32_t>(static_cast<uint8_t>(c));
}

void uart_puts(const char* s) noexcept
{
    while (*s != '\0')
    {
        uart_putc(*s++);
    }
}

void uart_put_u32(uint32_t v) noexcept
{
    char buf[12];
    size_t n = 0U;
    if (v == 0U)
    {
        uart_putc('0');
        return;
    }
    while (v > 0U && n < sizeof(buf))
    {
        buf[n++] = static_cast<char>('0' + (v % 10U));
        v /= 10U;
    }
    while (n > 0U)
    {
        uart_putc(buf[--n]);
    }
}

void uart_put_hex32(uint32_t v) noexcept
{
    static constexpr char k_hex[] = "0123456789ABCDEF";
    for (int shift = 28; shift >= 0; shift -= 4)
    {
        uart_putc(k_hex[(v >> shift) & 0xFU]);
    }
}

bool uart_poll_line(char* buf, size_t cap, size_t& len) noexcept
{
    while ((reg32(k_usart1_base + 0x00U) & (1U << 5U)) != 0U) // RXNE
    {
        const char ch = static_cast<char>(reg32(k_usart1_base + 0x04U) & 0xFFU);
        if (ch == '\r' || ch == '\n')
        {
            if (len > 0U)
            {
                buf[len] = '\0';
                return true;
            }
            continue;
        }
        if (len + 1U < cap)
        {
            buf[len++] = ch;
        }
    }
    return false;
}

uint32_t stack_high_water_bytes() noexcept
{
    constexpr uint32_t k_canary = 0xA5A5A5A5U;
    const uint32_t* p = &_stack_bottom;
    while (p < &_stack_top && *p == k_canary)
    {
        ++p;
    }
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&_stack_top) -
                                 reinterpret_cast<uintptr_t>(p));
}

void qual_metrics::reset() noexcept
{
    isr_count = 0U;
    isr_cycles_total = 0U;
    isr_cycles_min = 0xFFFF'FFFFU;
    isr_cycles_max = 0U;
    window_start_cycles = dwt_cycles();
    window_start_ms = millis();
    reset_start_cycles = 0U;
    last_reset_recovery_cycles = 0U;
    reset_count = 0U;
    xfer_latency_count = 0U;
}

void qual_metrics::record_isr(uint32_t cycles) noexcept
{
    ++isr_count;
    isr_cycles_total += cycles;
    if (cycles < isr_cycles_min)
    {
        isr_cycles_min = cycles;
    }
    if (cycles > isr_cycles_max)
    {
        isr_cycles_max = cycles;
    }
}

void qual_metrics::record_xfer_latency(uint32_t cycles) noexcept
{
    if (xfer_latency_count < xfer_latency_cycles.size())
    {
        xfer_latency_cycles[xfer_latency_count++] = cycles;
    }
}

void qual_metrics::print_report() const noexcept
{
    const uint32_t elapsed_ms = millis() - window_start_ms;
    const uint32_t isr_avg =
        isr_count > 0U ? static_cast<uint32_t>(isr_cycles_total / isr_count) : 0U;
    const uint32_t isr_min = isr_count > 0U ? isr_cycles_min : 0U;
    // CPU utilization in hundredths of a percent: (isr_cycles_total * 10000) / (elapsed_ms *
    // 168000)
    const uint32_t cpu_x100 =
        elapsed_ms > 0U ? static_cast<uint32_t>((isr_cycles_total * 10000ULL) /
                                                (static_cast<uint64_t>(elapsed_ms) * 168'000ULL))
                        : 0U;

    uint32_t lat_min = 0U;
    uint32_t lat_p50 = 0U;
    uint32_t lat_p95 = 0U;
    uint32_t lat_p99 = 0U;
    uint32_t lat_max = 0U;
    if (xfer_latency_count > 0U)
    {
        std::array<uint32_t, 256U> sorted = xfer_latency_cycles;
        std::sort(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(xfer_latency_count));
        lat_min = sorted[0U];
        lat_p50 = sorted[(xfer_latency_count * 50U) / 100U];
        lat_p95 = sorted[(xfer_latency_count * 95U) / 100U];
        lat_p99 = sorted[(xfer_latency_count * 99U) / 100U];
        lat_max = sorted[xfer_latency_count - 1U];
    }

    uart_puts("STATS isr_cnt=");
    uart_put_u32(isr_count);
    uart_puts(" isr_min_cyc=");
    uart_put_u32(isr_min);
    uart_puts(" isr_avg_cyc=");
    uart_put_u32(isr_avg);
    uart_puts(" isr_max_cyc=");
    uart_put_u32(isr_cycles_max);
    uart_puts(" cpu_x100=");
    uart_put_u32(cpu_x100);
    uart_puts(" elapsed_ms=");
    uart_put_u32(elapsed_ms);
    uart_puts(" xfer_n=");
    uart_put_u32(xfer_latency_count);
    uart_puts(" lat_cyc=");
    uart_put_u32(lat_min);
    uart_putc('/');
    uart_put_u32(lat_p50);
    uart_putc('/');
    uart_put_u32(lat_p95);
    uart_putc('/');
    uart_put_u32(lat_p99);
    uart_putc('/');
    uart_put_u32(lat_max);
    uart_puts(" reset_cnt=");
    uart_put_u32(reset_count);
    uart_puts(" reset_rec_cyc=");
    uart_put_u32(last_reset_recovery_cycles);
    uart_puts(" stack_hwm=");
    uart_put_u32(stack_high_water_bytes());
    uart_puts("\r\n");
}

} // namespace bsp
