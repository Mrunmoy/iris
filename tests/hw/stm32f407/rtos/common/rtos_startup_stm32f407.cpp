// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file rtos_startup_stm32f407.cpp
/// @brief Cortex-M4F startup and STM32F407 vector table for RTOS targets (weak SVC/PendSV/SysTick).

#include <cstdint>

extern "C"
{
    extern uint32_t _estack;
    extern uint32_t _stack_bottom;
    extern uint32_t _sidata;
    extern uint32_t _sdata;
    extern uint32_t _edata;
    extern uint32_t _sbss;
    extern uint32_t _ebss;
    extern uint32_t _sccm;
    extern uint32_t _eccm;

    using init_fn = void (*)();
    extern init_fn __preinit_array_start[];
    extern init_fn __preinit_array_end[];
    extern init_fn __init_array_start[];
    extern init_fn __init_array_end[];

    int main();
    void Reset_Handler();
    void Default_Handler();
    void SVC_Handler();
    void PendSV_Handler();
    void SysTick_Handler();
    void OTG_FS_IRQHandler();

    constexpr uint32_t k_stack_canary = 0xA5A5A5A5U;

    void Default_Handler()
    {
        while (true)
        {
            asm volatile("bkpt #0");
        }
    }

    __attribute__((weak, alias("Default_Handler"))) void SVC_Handler();
    __attribute__((weak, alias("Default_Handler"))) void PendSV_Handler();
    __attribute__((weak, alias("Default_Handler"))) void SysTick_Handler();
    __attribute__((weak, alias("Default_Handler"))) void OTG_FS_IRQHandler();

    void Reset_Handler()
    {
        // Enable FPU (CP10 and CP11 full access).
        *reinterpret_cast<volatile uint32_t*>(0xE000ED88U) |= (0xFU << 20U);
        asm volatile("dsb sy\n\tisb" ::: "memory");

        // Copy .data from Flash to SRAM.
        const uint32_t* src = &_sidata;
        uint32_t* dst = &_sdata;
        while (dst < &_edata)
        {
            *dst++ = *src++;
        }

        // Zero .bss and .ccmram.
        for (uint32_t* p = &_sbss; p < &_ebss; ++p)
        {
            *p = 0U;
        }
        for (uint32_t* p = &_sccm; p < &_eccm; ++p)
        {
            *p = 0U;
        }

        // Paint MSP stack with canary up to current SP minus safety margin.
        uint32_t sp_val = 0U;
        asm volatile("mov %0, sp" : "=r"(sp_val));
        uint32_t* const paint_end = reinterpret_cast<uint32_t*>(sp_val - 64U);
        for (uint32_t* p = &_stack_bottom; p < paint_end; ++p)
        {
            *p = k_stack_canary;
        }

        // Run C++ global constructors.
        for (init_fn* fn = __preinit_array_start; fn < __preinit_array_end; ++fn)
        {
            (*fn)();
        }
        for (init_fn* fn = __init_array_start; fn < __init_array_end; ++fn)
        {
            (*fn)();
        }

        main();
        while (true)
        {
        }
    }

    // STM32F407 vector table: 16 Cortex-M4 core vectors + 82 peripheral IRQs (IRQ 67 = OTG_FS).
    __attribute__((section(".isr_vector"), used)) void (*const g_vectors[16U + 82U])() = {
        reinterpret_cast<void (*)()>(&_estack), // 0: Initial MSP
        Reset_Handler,                          // 1: Reset
        Default_Handler,                        // 2: NMI
        Default_Handler,                        // 3: HardFault
        Default_Handler,                        // 4: MemManage
        Default_Handler,                        // 5: BusFault
        Default_Handler,                        // 6: UsageFault
        nullptr,                                // 7
        nullptr,                                // 8
        nullptr,                                // 9
        nullptr,                                // 10
        SVC_Handler,                            // 11: SVCall (FreeRTOS)
        Default_Handler,                        // 12: DebugMonitor
        nullptr,                                // 13
        PendSV_Handler,                         // 14: PendSV (FreeRTOS / ThreadX)
        SysTick_Handler,                        // 15: SysTick (FreeRTOS / ThreadX)
        // Peripheral IRQs 0..66
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        // IRQ 67: OTG_FS
        OTG_FS_IRQHandler,
        // Peripheral IRQs 68..81
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
        Default_Handler,
    };

    // Minimal bare-metal C++ runtime stubs (no heap, no exceptions, no exit).
    void* __dso_handle = nullptr;
    int __cxa_atexit(void (*)(void*), void*, void*)
    {
        return 0;
    }
    void __cxa_pure_virtual()
    {
        Default_Handler();
    }
} // extern "C"
