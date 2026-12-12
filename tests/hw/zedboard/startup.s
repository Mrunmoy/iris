// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

// Startup -- Cortex-A9 bare-metal boot sequence for Digilent ZedBoard (XC7Z020).
// Enables MMU, L1 I/D-cache, SCU, PL310 L2 cache, VFPv3, and paints SYS stack canary.

    .syntax unified
    .arm

    .section .vectors, "ax"
    .global _vector_table
    .type _vector_table, %function
_vector_table:
    ldr     pc, _vec_reset          // 0x00 Reset
    ldr     pc, _vec_undef          // 0x04 Undefined
    ldr     pc, _vec_svc            // 0x08 SVC
    ldr     pc, _vec_pabt           // 0x0C Prefetch abort
    ldr     pc, _vec_dabt           // 0x10 Data abort
    nop                             // 0x14 Reserved
    ldr     pc, _vec_irq            // 0x18 IRQ
    ldr     pc, _vec_fiq            // 0x1C FIQ

_vec_reset: .word _boot
_vec_undef: .word undefined_handler
_vec_svc:   .word svc_handler
_vec_pabt:  .word prefetch_abort_handler
_vec_dabt:  .word data_abort_handler
_vec_irq:   .word irq_handler
_vec_fiq:   .word fiq_handler

    .section .text.boot, "ax"
    .global _boot
    .type _boot, %function
_boot:
    cpsid   if

    // Only CPU0 executes bring-up; CPU1 stays parked in WFE.
    mrc     p15, 0, r0, c0, c0, 5
    and     r0, r0, #0x3
    cmp     r0, #0
    bne     _cpu1_wait

    // Set VBAR to our vector table.
    ldr     r0, =_vector_table
    mcr     p15, 0, r0, c12, c0, 0
    isb

    // Disable MMU, alignment check, I/D-cache, branch prediction.
    mrc     p15, 0, r0, c1, c0, 0
    bic     r0, r0, #(1 << 0)
    bic     r0, r0, #(1 << 1)
    bic     r0, r0, #(1 << 2)
    bic     r0, r0, #(1 << 11)
    bic     r0, r0, #(1 << 12)
    mcr     p15, 0, r0, c1, c0, 0
    isb

    // Invalidate unified TLB, I-cache, and branch predictor.
    mov     r0, #0
    mcr     p15, 0, r0, c8, c7, 0
    dsb
    isb
    mcr     p15, 0, r0, c7, c5, 0
    dsb
    isb
    mcr     p15, 0, r0, c7, c5, 6
    dsb
    isb

    // Invalidate L1 D-cache (4-way, 256 sets, 32-byte line).
    mov     r0, #0
_inv_dcache_way:
    mov     r1, #0
_inv_dcache_set:
    orr     r2, r1, r0
    mcr     p15, 0, r2, c7, c6, 2
    add     r1, r1, #(1 << 5)
    cmp     r1, #(256 << 5)
    blt     _inv_dcache_set
    add     r0, r0, #(1 << 30)
    cmp     r0, #0
    bne     _inv_dcache_way
    dsb
    isb

    // Disable and invalidate PL310 L2 cache (required across JTAG DDR reload).
    ldr     r0, =0xF8F02100          // L2_CTRL
    mov     r1, #0
    str     r1, [r0]
    dsb

    ldr     r0, =0xF8F0277C          // L2_INV_WAY
    mov     r1, #0xFF
    str     r1, [r0]
    mov     r3, #0x10000
3:  ldr     r2, [r0]
    tst     r2, #0xFF
    beq     4f
    subs    r3, r3, #1
    bne     3b
4:  dsb

    // Invalidate SCU duplicate tag RAMs, enable SCU + ACTLR.SMP + ACTLR.FW.
    ldr     r0, =0xF8F0000C
    ldr     r1, =0x0000FFFF
    str     r1, [r0]
    dsb

    ldr     r0, =0xF8F00000
    ldr     r1, [r0]
    orr     r1, r1, #1
    str     r1, [r0]
    dsb
    mrc     p15, 0, r0, c1, c0, 1
    orr     r0, r0, #(1 << 6)        // SMP
    orr     r0, r0, #(1 << 0)        // FW (cache/TLB maintenance broadcast)
    mcr     p15, 0, r0, c1, c0, 1
    isb

    // Set up temporary stack, build MMU table, enable MMU + L1 I/D-cache.
    ldr     sp, =__sys_stack_end
    bl      _setup_mmu

    // Configure and enable PL310 L2 cache (8-way, 512 KiB).
    bl      _enable_l2_cache

    // Set up mode stacks.
    cps     #0x12
    ldr     sp, =__irq_stack_end

    cps     #0x17
    ldr     sp, =__abt_stack_end

    cps     #0x1B
    ldr     sp, =__und_stack_end

    cps     #0x11
    ldr     sp, =__fiq_stack_end

    cps     #0x13
    ldr     sp, =__svc_stack_end

    cps     #0x1F
    ldr     sp, =__sys_stack_end

    // Paint SYS stack with 0xA55A5AA5 canary for high-water mark measurement.
    ldr     r0, =__sys_stack_start
    ldr     r1, =__sys_stack_end
    ldr     r2, =0xA55A5AA5
_canary_loop:
    cmp     r0, r1
    bge     _canary_done
    str     r2, [r0], #4
    b       _canary_loop
_canary_done:

    // Zero .bss
    ldr     r0, =_sbss
    ldr     r1, =_ebss
    mov     r2, #0
_bss_loop:
    cmp     r0, r1
    bge     _bss_done
    str     r2, [r0], #4
    b       _bss_loop
_bss_done:

    // Zero .dma_nc (NOLOAD)
    ldr     r0, =__dma_nc_start
    ldr     r1, =__dma_nc_end
    mov     r2, #0
_dma_nc_loop:
    cmp     r0, r1
    bge     _dma_nc_done
    str     r2, [r0], #4
    b       _dma_nc_loop
_dma_nc_done:

    // Enable VFP/NEON (CP10 & CP11 full access in CPACR + FPEXC.EN).
    mrc     p15, 0, r0, c1, c0, 2
    orr     r0, r0, #(0xF << 20)
    mcr     p15, 0, r0, c1, c0, 2
    isb
    mov     r0, #0x40000000
    vmsr    fpexc, r0
    isb

    bl      __libc_init_array
    bl      system_init

    // Unmask IRQ/FIQ.
    cpsie   if

    bl      main

_hang:
    wfe
    b       _hang

    .global _cpu1_wait
    .type   _cpu1_wait, %function
_cpu1_wait:
    wfe
    b       _cpu1_wait

    .weak   undefined_handler
    .type   undefined_handler, %function
undefined_handler:
    b       undefined_handler

    .weak   svc_handler
    .type   svc_handler, %function
svc_handler:
    b       svc_handler

    .weak   prefetch_abort_handler
    .type   prefetch_abort_handler, %function
prefetch_abort_handler:
    b       prefetch_abort_handler

    .weak   data_abort_handler
    .type   data_abort_handler, %function
data_abort_handler:
    b       data_abort_handler

    .weak   irq_handler
    .type   irq_handler, %function
irq_handler:
    sub     lr, lr, #4
    srsdb   sp!, #0x12
    push    {r0-r3, r12, lr}
    bl      zedboard_irq_dispatch
    pop     {r0-r3, r12, lr}
    rfeia   sp!

    .weak   fiq_handler
    .type   fiq_handler, %function
fiq_handler:
    b       fiq_handler

    .equ    SECT_NORMAL, 0x00011C0E   // Normal Inner/Outer WB/WA, Shareable, Full RW
    .equ    SECT_DMA_SO, 0x00000C12   // Strongly-Ordered, Non-Cacheable, XN, Full RW
    .equ    SECT_DEVICE, 0x00000C06   // Device, Non-Cacheable, Full RW
    .equ    DDR_SECTIONS, 512

_setup_mmu:
    push    {r4, r5, lr}

    ldr     r0, =_mmu_table
    mov     r1, #0

    // 0x00000000..0x1FFFFFFF (512 MiB DDR): Normal WB/WA
    ldr     r2, =SECT_NORMAL
    mov     r3, #DDR_SECTIONS
1:
    orr     r4, r2, r1
    str     r4, [r0], #4
    add     r1, r1, #0x00100000
    subs    r3, r3, #1
    bne     1b

    // 0x20000000..0xFFFFFFFF: Device
    ldr     r2, =SECT_DEVICE
    ldr     r3, =(4096 - DDR_SECTIONS)
2:
    orr     r4, r2, r1
    str     r4, [r0], #4
    add     r1, r1, #0x00100000
    subs    r3, r3, #1
    bne     2b

    // Remap .dma_nc 1 MiB section(s) as Strongly-Ordered non-cacheable.
    ldr     r0, =_mmu_table
    ldr     r1, =__dma_nc_start
    ldr     r2, =__dma_nc_end
    ldr     r3, =SECT_DMA_SO
4:
    cmp     r1, r2
    bhs     5f
    lsr     r4, r1, #20
    orr     r5, r1, r3
    str     r5, [r0, r4, lsl #2]
    add     r1, r1, #0x00100000
    b       4b
5:

    // Map VA 0x20000000 -> PA __dma_cache_test_start as Strongly-Ordered non-cacheable
    // so firmware can directly observe physical DDR bypassing L1 & PL310 L2 cache.
    ldr     r0, =_mmu_table
    ldr     r1, =__dma_cache_test_start
    ldr     r3, =SECT_DMA_SO
    orr     r5, r1, r3
    mov     r4, #0x200
    str     r5, [r0, r4, lsl #2]

    // Set TTBR0 (with inner/outer WB/WA page walk attributes: IRGN=01, RGN=01, S=1 -> 0x4A)
    ldr     r0, =_mmu_table
    orr     r0, r0, #0x4A
    mcr     p15, 0, r0, c2, c0, 0
    isb

    // Domain 0..15 = Manager (full access)
    mvn     r0, #0
    mcr     p15, 0, r0, c3, c0, 0
    isb

    // Enable MMU, L1 D-cache, Branch Prediction, L1 I-cache.
    mrc     p15, 0, r0, c1, c0, 0
    orr     r0, r0, #(1 << 0)
    orr     r0, r0, #(1 << 2)
    orr     r0, r0, #(1 << 11)
    orr     r0, r0, #(1 << 12)
    mcr     p15, 0, r0, c1, c0, 0
    dsb
    isb

    pop     {r4, r5, pc}

_enable_l2_cache:
    // Configure PL310 L2C-310 (0xF8F02000) per Xilinx UG585 / Xil_L2CacheEnable.
    ldr     r0, =0xF8F02000

    // Tag RAM latency = 0x111, Data RAM latency = 0x121 (Zynq-7000 @ 667 MHz)
    ldr     r1, =0x00000111
    str     r1, [r0, #0x108]
    ldr     r1, =0x00000121
    str     r1, [r0, #0x10C]

    // Aux control: keep way-size/associativity, enable early BRESP + I/D prefetch + full line zero
    ldr     r1, [r0, #0x104]
    ldr     r2, =0x72360000
    orr     r1, r1, r2
    str     r1, [r0, #0x104]

    // Clear pending interrupts
    ldr     r1, =0x000001FF
    str     r1, [r0, #0x220]

    // Invalidate all 8 ways
    mov     r1, #0xFF
    str     r1, [r0, #0x77C]
1:  ldr     r2, [r0, #0x77C]
    tst     r2, #0xFF
    bne     1b

    // Cache sync
    mov     r1, #0
    str     r1, [r0, #0x730]
2:  ldr     r2, [r0, #0x730]
    tst     r2, #1
    bne     2b
    dsb

    // Enable PL310 L2 cache
    mov     r1, #1
    str     r1, [r0, #0x100]
    dsb
    isb
    bx      lr

    .global _init
    .type   _init, %function
_init:
    bx      lr

    .global _fini
    .type   _fini, %function
_fini:
    bx      lr
