// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/core/object_pool.hpp"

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

TEST(core_object_pool, lease_exhaustion_and_raii_return)
{
    int live = 0;
    object_pool<tracked_move_only, 2U> pool;
    EXPECT_EQ(pool.available(), 2U);

    {
        result<pool_lease<tracked_move_only>> l1 = pool.acquire(100, &live);
        result<pool_lease<tracked_move_only>> l2 = pool.acquire(200, &live);
        ASSERT_TRUE(l1.has_value());
        ASSERT_TRUE(l2.has_value());
        EXPECT_EQ(pool.available(), 0U);
        EXPECT_EQ(live, 2);

        result<pool_lease<tracked_move_only>> l3 = pool.acquire(300, &live);
        EXPECT_FALSE(l3.has_value());
        EXPECT_EQ(l3.err(), error::no_buffer);
    }

    EXPECT_EQ(pool.available(), 2U);
    EXPECT_EQ(live, 0);
}

TEST(core_object_pool, lease_move_reset_reuse_and_single_capacity)
{
    object_pool<tracked_move_only, 2> pool;
    EXPECT_EQ(pool.capacity(), 2U);
    EXPECT_EQ(pool.used(), 0U);
    pool_lease<tracked_move_only> empty;
    EXPECT_FALSE(empty.valid());
    EXPECT_FALSE(static_cast<bool>(empty));
    EXPECT_EQ(empty.get(), nullptr);
    empty.reset();
    int live = 0;
    result<pool_lease<tracked_move_only>> first = pool.acquire(1, &live);
    result<pool_lease<tracked_move_only>> second = pool.acquire(2, &live);
    ASSERT_TRUE(first);
    ASSERT_TRUE(second);
    pool_lease<tracked_move_only> lease(std::move(first.value()));
    EXPECT_FALSE(first.value().valid());
    EXPECT_TRUE(static_cast<bool>(lease));
    EXPECT_EQ((*lease).value, 1);
    EXPECT_EQ(lease->value, 1);
    EXPECT_EQ(lease.get(), &*lease);
    lease = std::move(second.value());
    EXPECT_EQ(live, 1);
    EXPECT_EQ(pool.used(), 1U);
    pool_lease<tracked_move_only>& alias = lease;
    lease = std::move(alias);
    EXPECT_EQ(lease->value, 2);
    lease.reset();
    lease.reset();
    EXPECT_EQ(live, 0);
    result<pool_lease<tracked_move_only>> reused = pool.acquire(3, &live);
    ASSERT_TRUE(reused);
    EXPECT_EQ(reused.value()->value, 3);
    object_pool<int, 1> single;
    result<pool_lease<int>> value = single.acquire(42);
    ASSERT_TRUE(value);
    EXPECT_EQ(single.acquire(0).err(), error::no_buffer);
}
