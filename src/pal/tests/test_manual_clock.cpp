// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/core/error.hpp"
#include "iris/core/time.hpp"
#include "iris/pal/mock/manual_clock.hpp"
#include "iris/pal/monotonic_clock.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>

namespace
{

using iris::core::error;
using iris::pal::mock::manual_clock;

TEST(pal_manual_clock, starts_at_zero_by_default)
{
    const manual_clock clock{};
    EXPECT_EQ(clock.now_us(), 0U);
}

TEST(pal_manual_clock, starts_at_given_time)
{
    const manual_clock clock{1234U};
    EXPECT_EQ(clock.now_us(), 1234U);
}

TEST(pal_manual_clock, is_usable_through_the_contract)
{
    manual_clock clock{};
    const iris::pal::monotonic_clock& contract = clock;
    clock.advance_us(125U);
    EXPECT_EQ(contract.now_us(), 125U);
}

TEST(pal_manual_clock, advance_us_accumulates)
{
    manual_clock clock{};
    clock.advance_us(125U);
    clock.advance_us(0U);
    clock.advance_us(875U);
    EXPECT_EQ(clock.now_us(), 1000U);
}

TEST(pal_manual_clock, advance_ms_converts_to_microseconds)
{
    manual_clock clock{5U};
    clock.advance_ms(3U);
    EXPECT_EQ(clock.now_us(), 3005U);
}

TEST(pal_manual_clock, advance_saturates_instead_of_wrapping)
{
    constexpr iris::core::timestamp_us k_max = std::numeric_limits<iris::core::timestamp_us>::max();
    manual_clock clock{k_max - 10U};
    clock.advance_us(100U);
    EXPECT_EQ(clock.now_us(), k_max);
    clock.advance_ms(std::numeric_limits<uint64_t>::max());
    EXPECT_EQ(clock.now_us(), k_max);
}

TEST(pal_manual_clock, set_us_moves_forward_or_stays)
{
    manual_clock clock{100U};
    EXPECT_EQ(clock.set_us(100U), error::ok);
    EXPECT_EQ(clock.now_us(), 100U);
    EXPECT_EQ(clock.set_us(5000U), error::ok);
    EXPECT_EQ(clock.now_us(), 5000U);
}

TEST(pal_manual_clock, set_us_refuses_to_go_backwards)
{
    manual_clock clock{100U};
    EXPECT_EQ(clock.set_us(99U), error::invalid_argument);
    EXPECT_EQ(clock.now_us(), 100U);
}

} // namespace
