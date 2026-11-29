// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/core/ring_buffer.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <limits>
#include <utility>

using namespace iris::core;

// ── file-local ───────────────────────────────────────────────

namespace
{
struct tracked_move_only
{
    int value{0};
    int* live_count{nullptr};

    tracked_move_only() noexcept = default;

    tracked_move_only(const int v, int* const counter) noexcept
        : value(v)
        , live_count(counter)
    {
        if (live_count != nullptr)
        {
            ++(*live_count);
        }
    }

    ~tracked_move_only() noexcept
    {
        if (live_count != nullptr)
        {
            --(*live_count);
        }
    }

    tracked_move_only(const tracked_move_only&) = delete;
    tracked_move_only& operator=(const tracked_move_only&) = delete;

    tracked_move_only(tracked_move_only&& other) noexcept
        : value(other.value)
        , live_count(other.live_count)
    {
        other.live_count = nullptr;
    }

    tracked_move_only& operator=(tracked_move_only&& other) noexcept
    {
        if (this != &other)
        {
            if (live_count != nullptr)
            {
                --(*live_count);
            }
            value = other.value;
            live_count = other.live_count;
            other.live_count = nullptr;
        }
        return *this;
    }
};

} // namespace

// ── tests ───────────────────────────────────────────────────

TEST(core_ring_buffer, fifo_wraparound_and_exhaustion)
{
    int live = 0;
    {
        ring_buffer<tracked_move_only, 4U> rb;
        EXPECT_TRUE(rb.empty());
        EXPECT_EQ(rb.emplace(1, &live), error::ok);
        EXPECT_EQ(rb.emplace(2, &live), error::ok);
        EXPECT_EQ(rb.emplace(3, &live), error::ok);
        EXPECT_EQ(rb.emplace(4, &live), error::ok);
        EXPECT_TRUE(rb.full());
        EXPECT_EQ(rb.emplace(5, &live), error::queue_full);
        EXPECT_EQ(live, 4);

        tracked_move_only out;
        ASSERT_TRUE(rb.pop(out));
        EXPECT_EQ(out.value, 1);
        ASSERT_TRUE(rb.pop(out));
        EXPECT_EQ(out.value, 2);

        EXPECT_EQ(rb.emplace(5, &live), error::ok);
        EXPECT_EQ(rb.emplace(6, &live), error::ok);
        EXPECT_EQ(rb.size(), 4U);

        ASSERT_TRUE(rb.pop(out));
        EXPECT_EQ(out.value, 3);
    }
    EXPECT_EQ(live, 0);
}

TEST(core_ring_buffer, observers_empty_copy_move_drop_and_clear)
{
    ring_buffer<int, 1> ring;
    const ring_buffer<int, 1>& view = ring;
    EXPECT_EQ(ring.capacity(), 1U);
    EXPECT_EQ(ring.size(), 0U);
    int out = 9;
    EXPECT_FALSE(ring.pop(out));
    EXPECT_EQ(out, 9);
    EXPECT_FALSE(ring.drop_front());
    const int value = 4;
    ASSERT_EQ(ring.push(value), error::ok);
    EXPECT_EQ(ring.front(), 4);
    EXPECT_EQ(view.front(), 4);
    EXPECT_EQ(ring.push(8), error::queue_full);
    ASSERT_TRUE(ring.drop_front());
    ASSERT_EQ(ring.push(8), error::ok);
    ring.clear();
    ring.clear();
    EXPECT_TRUE(ring.empty());
    ASSERT_EQ(ring.emplace(3), error::ok);
    ASSERT_TRUE(ring.pop(out));
    EXPECT_EQ(out, 3);
}

TEST(core_ring_buffer, repeated_wraparound_preserves_entire_fifo)
{
    ring_buffer<int, 4> ring;
    for (int cycle = 0; cycle < 16; ++cycle)
    {
        for (int i = 0; i < 4; ++i)
        {
            ASSERT_EQ(ring.push(cycle * 4 + i), error::ok);
        }
        for (int i = 0; i < 4; ++i)
        {
            int out = 0;
            ASSERT_TRUE(ring.pop(out));
            EXPECT_EQ(out, cycle * 4 + i);
        }
    }
}
TEST(core_ring_buffer, moving_an_element_and_dropping_destroys_once)
{
    int live = 0;
    ring_buffer<tracked_move_only, 2> ring;
    ASSERT_EQ(ring.push(tracked_move_only{1, &live}), error::ok);
    EXPECT_EQ(live, 1);
    EXPECT_TRUE(ring.drop_front());
    EXPECT_EQ(live, 0);
    ASSERT_EQ(ring.emplace(2, &live), error::ok);
    ring.clear();
    EXPECT_EQ(live, 0);
}
