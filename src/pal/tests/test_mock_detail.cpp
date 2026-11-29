// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/pal/mock/detail/bounded.hpp"

#include <gtest/gtest.h>

#include <cstdint>

namespace
{

using iris::pal::mock::detail::call_log;
using iris::pal::mock::detail::fixed_queue;

// ── fixed_queue ──────────────────────────────────────────────

TEST(pal_mock_fixed_queue, starts_empty)
{
    const fixed_queue<int, 3> queue{};
    EXPECT_TRUE(queue.empty());
    EXPECT_FALSE(queue.full());
    EXPECT_EQ(queue.size(), 0U);
    EXPECT_EQ(queue.free_space(), 3U);
    EXPECT_EQ(decltype(queue)::capacity(), 3U);
}

TEST(pal_mock_fixed_queue, is_fifo_and_bounded)
{
    fixed_queue<int, 3> queue{};
    EXPECT_TRUE(queue.push(1));
    EXPECT_TRUE(queue.push(2));
    EXPECT_TRUE(queue.push(3));
    EXPECT_TRUE(queue.full());
    EXPECT_FALSE(queue.push(4));
    EXPECT_EQ(queue.size(), 3U);

    int value = 0;
    EXPECT_TRUE(queue.pop(value));
    EXPECT_EQ(value, 1);
    EXPECT_TRUE(queue.pop(value));
    EXPECT_EQ(value, 2);
    EXPECT_TRUE(queue.pop(value));
    EXPECT_EQ(value, 3);
    EXPECT_FALSE(queue.pop(value));
    EXPECT_EQ(value, 3);
}

TEST(pal_mock_fixed_queue, wraps_around)
{
    fixed_queue<int, 2> queue{};
    int value = 0;
    for (int i = 0; i < 10; ++i)
    {
        ASSERT_TRUE(queue.push(i));
        ASSERT_TRUE(queue.pop(value));
        EXPECT_EQ(value, i);
    }
    EXPECT_TRUE(queue.empty());
}

TEST(pal_mock_fixed_queue, peek_indexes_from_the_head)
{
    fixed_queue<int, 2> queue{};
    int value = 0;
    ASSERT_TRUE(queue.push(7));
    ASSERT_TRUE(queue.pop(value));
    ASSERT_TRUE(queue.push(8));
    ASSERT_TRUE(queue.push(9));
    EXPECT_EQ(queue.peek(0U), 8);
    EXPECT_EQ(queue.peek(1U), 9);
}

TEST(pal_mock_fixed_queue, clear_empties)
{
    fixed_queue<int, 2> queue{};
    ASSERT_TRUE(queue.push(1));
    queue.clear();
    EXPECT_TRUE(queue.empty());
    EXPECT_EQ(queue.free_space(), 2U);
}

// ── call_log ─────────────────────────────────────────────────

enum class fake_method : uint8_t
{
    a,
    b,
};

struct fake_call
{
    fake_method method{fake_method::a};
    int arg{0};
};

TEST(pal_mock_call_log, records_in_order)
{
    call_log<fake_call, 4> log{};
    EXPECT_EQ(log.size(), 0U);
    EXPECT_FALSE(log.last().has_value());
    log.record({fake_method::a, 1});
    log.record({fake_method::b, 2});
    log.record({fake_method::a, 3});
    ASSERT_EQ(log.size(), 3U);
    EXPECT_EQ(log.at(0U).value().arg, 1);
    EXPECT_EQ(log.at(2U).value().arg, 3);
    EXPECT_EQ(log.last().value().arg, 3);
    EXPECT_EQ(log.count_of(fake_method::a), 2U);
    EXPECT_EQ(log.count_of(fake_method::b), 1U);
}

TEST(pal_mock_call_log, out_of_range_is_not_found)
{
    call_log<fake_call, 2> log{};
    log.record({fake_method::a, 1});
    EXPECT_EQ(log.at(1U).err(), iris::core::error::not_found);
}

TEST(pal_mock_call_log, counts_dropped_entries_when_full)
{
    call_log<fake_call, 2> log{};
    log.record({fake_method::a, 1});
    log.record({fake_method::a, 2});
    log.record({fake_method::b, 3});
    EXPECT_EQ(log.size(), 2U);
    EXPECT_EQ(log.dropped(), 1U);
    EXPECT_EQ(log.last().value().arg, 2);
    log.clear();
    EXPECT_EQ(log.size(), 0U);
    EXPECT_EQ(log.dropped(), 0U);
}

} // namespace
