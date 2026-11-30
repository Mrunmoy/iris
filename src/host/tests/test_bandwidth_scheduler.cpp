// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_bandwidth_scheduler.cpp
/// @brief USB-HOST-002 bandwidth budget tests.
/// @note Spec: USB-2.0 §5.10 (printed p.86) 90%/80% caps; §5.11.3 (printed pp.63–64).

#include "iris/core/error.hpp"
#include "iris/host/bandwidth_scheduler.hpp"
#include "iris/usb/types.hpp"

#include <gtest/gtest.h>

using iris::core::error;
using iris::host::bandwidth_claim;
using iris::host::bandwidth_scheduler;
using iris::usb::speed;
using iris::usb::transfer_type;

TEST(bandwidth_scheduler, rejects_non_periodic)
{
    bandwidth_scheduler sched;
    bandwidth_claim claim{};
    claim.bus_speed = speed::full;
    claim.type = transfer_type::bulk;
    claim.max_packet_size = 64U;
    EXPECT_EQ(sched.reserve(claim), error::invalid_argument);
}

TEST(bandwidth_scheduler, admits_single_fs_interrupt)
{
    // USB-HOST-002: one FS interrupt endpoint must fit in the 90% frame budget.
    bandwidth_scheduler sched;
    bandwidth_claim claim{};
    claim.bus_speed = speed::full;
    claim.type = transfer_type::interrupt;
    claim.max_packet_size = 64U;
    claim.interval = 1U;
    ASSERT_EQ(sched.reserve(claim), error::ok);
    EXPECT_GT(sched.fs_reserved_ns(), 0U);
    EXPECT_LE(sched.fs_reserved_ns(), bandwidth_scheduler::k_fs_periodic_limit_ns);
}

TEST(bandwidth_scheduler, rejects_over_budget_fs)
{
    bandwidth_scheduler sched;
    bandwidth_claim claim{};
    claim.bus_speed = speed::full;
    claim.type = transfer_type::isochronous;
    claim.max_packet_size = 1023U;
    // Fill until the next claim cannot fit.
    std::size_t admitted = 0U;
    while (sched.reserve(claim) == error::ok)
    {
        ++admitted;
        ASSERT_LT(admitted, 64U);
    }
    EXPECT_GT(admitted, 0U);
    EXPECT_EQ(sched.reserve(claim), error::bandwidth_exceeded);
}

TEST(bandwidth_scheduler, rejects_over_budget_hs)
{
    bandwidth_scheduler sched;
    bandwidth_claim claim{};
    claim.bus_speed = speed::high;
    claim.type = transfer_type::isochronous;
    claim.max_packet_size = 1024U;
    claim.transactions_per_microframe = 3U;
    std::size_t admitted = 0U;
    while (sched.reserve(claim) == error::ok)
    {
        ++admitted;
        ASSERT_LT(admitted, 64U);
    }
    EXPECT_GT(admitted, 0U);
    EXPECT_EQ(sched.reserve(claim), error::bandwidth_exceeded);
    EXPECT_LE(sched.hs_reserved_ns(), bandwidth_scheduler::k_hs_periodic_limit_ns);
}

TEST(bandwidth_scheduler, release_restores_budget)
{
    bandwidth_scheduler sched;
    bandwidth_claim claim{};
    claim.bus_speed = speed::full;
    claim.type = transfer_type::interrupt;
    claim.max_packet_size = 64U;
    ASSERT_EQ(sched.reserve(claim), error::ok);
    const auto reserved = sched.fs_reserved_ns();
    sched.release(claim);
    EXPECT_EQ(sched.fs_reserved_ns(), 0U);
    ASSERT_EQ(sched.reserve(claim), error::ok);
    EXPECT_EQ(sched.fs_reserved_ns(), reserved);
}
