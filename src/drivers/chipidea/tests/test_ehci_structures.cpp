// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_ehci_structures.cpp
/// @brief EHCI descriptor layout helpers (USB-HC-001).
/// @note Spec: EHCI 1.0 §3.3–§3.6.

#include "iris/drivers/chipidea/ehci_structures.hpp"

#include <gtest/gtest.h>

// ── implementation ───────────────────────────────────────────

using namespace iris::drivers::chipidea;

TEST(ehci_structures, sizes_and_alignment)
{
    EXPECT_EQ(sizeof(ehci_qtd), 32U);
    EXPECT_EQ(alignof(ehci_qtd), 32U);
    EXPECT_EQ(alignof(ehci_qh), 32U);
    EXPECT_EQ(sizeof(ehci_qh), 96U);
    EXPECT_EQ(sizeof(ehci_itd), 64U);
    EXPECT_EQ(alignof(ehci_sitd), 32U);
    EXPECT_EQ(terminate_link(k_link_type_qh), (k_link_type_qh | k_link_terminate));
    const qtd_token_fields fields =
        unpack_qtd_token(pack_qtd_token(8U, true, 0U, 3U, k_qtd_pid_setup, k_qtd_active));
    EXPECT_EQ(fields.total_bytes, 8U);
    EXPECT_TRUE(fields.ioc);
    EXPECT_EQ(fields.pid, k_qtd_pid_setup);
}

TEST(ehci_structures, link_and_token_helpers)
{
    EXPECT_EQ(make_link(0U, k_link_type_qh, true), (k_link_type_qh | k_link_terminate));
    const uint32_t token = pack_qtd_token(8U, true, 0U, 3U, k_qtd_pid_setup, k_qtd_active);
    EXPECT_EQ((token >> 16U) & 0x7FFFU, 8U);
    EXPECT_NE(token & (1U << 15U), 0U);
    EXPECT_EQ(token & 0xFFU, k_qtd_active);
    EXPECT_EQ(token & 0x300U, k_qtd_pid_setup);
}

TEST(ehci_structures, qh_endpoint_chars)
{
    // Device 7, EP 1, HS (EPS=2), MPS 64, DTC=1.
    const uint32_t chars = qh_endpoint_chars(7U, 1U, 2U, 64U, true);
    EXPECT_EQ(chars & 0x7FU, 7U);
    EXPECT_EQ((chars >> 8U) & 0xFU, 1U);
    EXPECT_EQ((chars >> 12U) & 0x3U, 2U);
    EXPECT_EQ((chars >> 16U) & 0x7FFU, 64U);
}

TEST(ehci_structures, toggle_and_invalid_page_or_length)
{
    const qtd_token_fields fields =
        unpack_qtd_token(pack_qtd_token(20480U, false, 4U, 3U, 0U, k_qtd_active, true));
    EXPECT_TRUE(fields.dt);
    EXPECT_EQ(fields.total_bytes, 20480U);
    EXPECT_EQ(fields.c_page, 4U);
    EXPECT_EQ(pack_qtd_token(20481U, false, 0U, 0U, 0U, k_qtd_active), k_qtd_halted);
    EXPECT_EQ(pack_qtd_token(8U, false, 5U, 0U, 0U, k_qtd_active), k_qtd_halted);
    ehci_qh qh{};
    EXPECT_EQ(qh.ext_buffer_pointer.size(), 5U);
    EXPECT_EQ(reinterpret_cast<const char*>(&qh.ext_buffer_pointer[4]) -
                  reinterpret_cast<const char*>(&qh),
              0x40);
}
