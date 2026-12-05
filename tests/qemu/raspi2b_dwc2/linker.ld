/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>
 *
 * Linker script for Raspberry Pi 2B (BCM2836) / QEMU raspi2b (load address 0x00008000).
 */

ENTRY(_start)

SECTIONS
{
    . = 0x00008000;

    .text : {
        KEEP(*(.text.boot))
        *(.text .text.*)
    }

    .rodata : ALIGN(8) {
        *(.rodata .rodata.*)
    }

    .init_array : ALIGN(4) {
        __init_array_start = .;
        KEEP(*(SORT(.init_array.*)))
        KEEP(*(.init_array))
        __init_array_end = .;
    }

    .data : ALIGN(8) {
        *(.data .data.*)
    }

    .bss : ALIGN(8) {
        __bss_start = .;
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(8);
        __bss_end = .;
    }

    /DISCARD/ : {
        *(.ARM.exidx* .ARM.extab* .eh_frame*)
    }
}
