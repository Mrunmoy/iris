// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file main.cpp
/// @brief STM32F407 bare-metal USB qualification entry point and UART command shell.

#include "bsp.hpp"
#include "profiles.hpp"

#include <cstring>

extern "C" void OTG_FS_IRQHandler()
{
    qual::handle_usb_irq();
}

int main()
{
    bsp::init_board();
    bsp::uart_puts("\r\n=== IRIS STM32F407 OTG_FS QUALIFICATION ===\r\n");

    qual::init_usb_hardware();
    if (!qual::start_profile(qual::profile_id::raw))
    {
        bsp::uart_puts("ERR start raw\r\n");
    }
    else
    {
        bsp::uart_puts("READY raw\r\n");
    }

    char line[64]{};
    size_t line_len = 0U;

    while (true)
    {
        qual::poll_active();

        if (bsp::uart_poll_line(line, sizeof(line), line_len))
        {
            if (std::strcmp(line, "PING") == 0)
            {
                bsp::uart_puts("PONG\r\n");
            }
            else if (std::strcmp(line, "STATS") == 0)
            {
                bsp::otg_irq_lock lock{};
                bsp::g_metrics.print_report();
            }
            else if (std::strcmp(line, "RESET_STATS") == 0)
            {
                bsp::otg_irq_lock lock{};
                bsp::g_metrics.reset();
                bsp::uart_puts("OK RESET_STATS\r\n");
            }
            else if (std::strcmp(line, "STATUS") == 0)
            {
                qual::print_status();
            }
            else if (std::strcmp(line, "RECONNECT") == 0)
            {
                qual::test_soft_reconnect();
                bsp::uart_puts("OK RECONNECT\r\n");
            }
            else if (std::strcmp(line, "REGS") == 0)
            {
                auto r = [](uint32_t off) -> uint32_t
                { return *reinterpret_cast<volatile uint32_t*>(bsp::k_otg_fs_base + off); };
                bsp::uart_puts("GUSBCFG=");
                bsp::uart_put_hex32(r(0x0CU));
                bsp::uart_puts(" GCCFG=");
                bsp::uart_put_hex32(r(0x38U));
                bsp::uart_puts(" DCFG=");
                bsp::uart_put_hex32(r(0x800U));
                bsp::uart_puts(" DCTL=");
                bsp::uart_put_hex32(r(0x804U));
                bsp::uart_puts(" DSTS=");
                bsp::uart_put_hex32(r(0x808U));
                bsp::uart_puts(" GINTSTS=");
                bsp::uart_put_hex32(r(0x14U));
                bsp::uart_puts(" DIEPCTL0=");
                bsp::uart_put_hex32(r(0x900U));
                bsp::uart_puts(" DOEPCTL0=");
                bsp::uart_put_hex32(r(0xB00U));
                bsp::uart_puts(" DTXFSTS0=");
                bsp::uart_put_hex32(r(0x918U));
                bsp::uart_puts("\r\n");
            }
            else if (std::strncmp(line, "P ", 2U) == 0)
            {
                qual::profile_id pid = qual::profile_id::raw;
                if (qual::parse_profile(line + 2U, pid))
                {
                    if (qual::start_profile(pid))
                    {
                        bsp::uart_puts("READY ");
                        bsp::uart_puts(qual::profile_name(pid));
                        bsp::uart_puts("\r\n");
                    }
                    else
                    {
                        bsp::uart_puts("ERR start\r\n");
                    }
                }
                else
                {
                    bsp::uart_puts("ERR unknown profile\r\n");
                }
            }
            else
            {
                bsp::uart_puts("ERR cmd\r\n");
            }
            line_len = 0U;
        }
    }
}
