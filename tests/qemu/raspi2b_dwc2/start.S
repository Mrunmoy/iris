/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>
 *
 * Bare-metal ARMv7-A startup for Raspberry Pi 2B (BCM2836) / QEMU raspi2b.
 */

.section .text.boot, "ax"
.global _start
.arm

_start:
    /* Park secondary cores (MPIDR[1:0] != 0). */
    mrc p15, 0, r0, c0, c0, 5
    ands r0, r0, #3
    bne park

    /* Disable IRQ/FIQ. */
    cpsid if

    /* Enable VFP/NEON (CP10/CP11 full access in CPACR, EN bit in FPEXC). */
    mrc p15, 0, r0, c1, c0, 2
    orr r0, r0, #(0xF << 20)
    mcr p15, 0, r0, c1, c0, 2
    isb
    mov r0, #(1 << 30)
    vmsr fpexc, r0

    /* Set stack pointer at 16 MiB. */
    ldr sp, =0x01000000

    /* Zero .bss */
    ldr r0, =__bss_start
    ldr r1, =__bss_end
    mov r2, #0
zero_bss:
    cmp r0, r1
    bhs call_init
    str r2, [r0], #4
    b zero_bss

call_init:
    /* Run static C++ constructors (.init_array). */
    ldr r4, =__init_array_start
    ldr r5, =__init_array_end
init_loop:
    cmp r4, r5
    bhs run_main
    ldr r0, [r4], #4
    blx r0
    b init_loop

run_main:
    bl main

    /* ARM semihosting SYS_EXIT_EXTENDED (0x20): exit QEMU with main()'s return code. */
    ldr r1, =semihost_exit_block
    ldr r2, =0x20026
    str r2, [r1, #0]
    str r0, [r1, #4]
    mov r0, #0x20
    svc #0x123456

park:
    wfe
    b park

.section .data
.align 4
semihost_exit_block:
    .word 0x20026
    .word 0
