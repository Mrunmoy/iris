// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/core/timer_scheduler.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <limits>
#include <utility>

using namespace iris::core;

// ── tests ───────────────────────────────────────────────────

TEST(core_timer_scheduler, oneshot_periodic_cancel_and_wraparound)
{
    timer_scheduler<2U> sched;
    int oneshot_hits = 0;
    int periodic_hits = 0;

    auto inc = [](void* const ctx, const timestamp_us /*now*/) noexcept
    { ++(*static_cast<int*>(ctx)); };

    const timestamp_us near_max = std::numeric_limits<uint64_t>::max() - 10ULL;
    result<timer_handle> h1 = sched.schedule_once(near_max, 20U, inc, &oneshot_hits);
    result<timer_handle> h2 = sched.schedule_periodic(near_max, 15U, inc, &periodic_hits);
    ASSERT_TRUE(h1.has_value());
    ASSERT_TRUE(h2.has_value());
    EXPECT_EQ(sched.schedule_once(near_max, 5U, inc, &oneshot_hits).err(), error::timer_full);

    // Advance across uint64_t wraparound: near_max + 15 == 4
    EXPECT_EQ(sched.service(near_max + 10ULL), 0U);
    EXPECT_EQ(sched.service(near_max + 15ULL), 1U);
    EXPECT_EQ(periodic_hits, 1);
    EXPECT_EQ(oneshot_hits, 0);

    // Advance to near_max + 20: oneshot fires and frees its slot.
    EXPECT_EQ(sched.service(near_max + 20ULL), 1U);
    EXPECT_EQ(oneshot_hits, 1);
    EXPECT_EQ(sched.active_count(), 1U);

    // Stale handle cancel fails even if slot is reused.
    result<timer_handle> h3 = sched.schedule_once(near_max + 20ULL, 100U, inc, &oneshot_hits);
    ASSERT_TRUE(h3.has_value());
    EXPECT_EQ(sched.cancel(h1.value()), error::not_found);
    EXPECT_EQ(sched.cancel(h2.value()), error::ok);
    EXPECT_EQ(sched.cancel(h3.value()), error::ok);
    EXPECT_EQ(sched.active_count(), 0U);
}
TEST(core_timer_scheduler, validation_64_bit_delays_and_boundaries)
{
    timer_scheduler<1> scheduler;
    auto callback = [](void* context, timestamp_us now) noexcept
    { *static_cast<timestamp_us*>(context) = now; };
    timestamp_us last = 0;
    constexpr duration_us k_half_range = uint64_t{1} << 63U;
    constexpr duration_us k_long_delay = uint64_t{1} << 40U;
    EXPECT_EQ(scheduler.capacity(), 1U);
    EXPECT_FALSE(timer_handle{}.valid());
    EXPECT_EQ(scheduler.schedule_once(0, 1, nullptr, nullptr).err(), error::invalid_argument);
    EXPECT_EQ(scheduler.schedule_periodic(0, 1, nullptr, nullptr).err(), error::invalid_argument);
    EXPECT_EQ(scheduler.schedule_periodic(0, 0, callback, &last).err(), error::invalid_argument);
    EXPECT_EQ(scheduler.schedule_once(0, k_half_range, callback, &last).err(),
              error::invalid_argument);
    EXPECT_EQ(scheduler.schedule_periodic(0, k_half_range, callback, &last).err(),
              error::invalid_argument);
    EXPECT_EQ(scheduler.cancel({}), error::not_found);
    EXPECT_EQ(scheduler.cancel({1, 1}), error::not_found);
    result<timer_handle> handle =
        scheduler.schedule_once(k_long_delay, k_long_delay, callback, &last);
    ASSERT_TRUE(handle);
    EXPECT_EQ(scheduler.service(2 * k_long_delay - 1), 0U);
    EXPECT_EQ(scheduler.service(2 * k_long_delay), 1U);
    EXPECT_EQ(last, 2 * k_long_delay);
    EXPECT_EQ(scheduler.cancel(handle.value()), error::not_found);
    EXPECT_TRUE(time_reached(0, std::numeric_limits<uint64_t>::max()));
    EXPECT_FALSE(time_reached(std::numeric_limits<uint64_t>::max(), 0));
    EXPECT_TRUE(time_reached(42, 42));
    EXPECT_FALSE(time_reached(0, k_half_range));
}

TEST(core_timer_scheduler, deadline_order_ties_and_periodic_coalescing)
{
    timer_scheduler<3> scheduler;
    struct record
    {
        std::array<int, 6> values{};
        size_t count{0};
    } log;
    struct context
    {
        record* log;
        int value;
    } late{&log, 3}, early{&log, 1}, tied{&log, 2};
    auto callback = [](void* raw, timestamp_us) noexcept
    {
        context& ctx = *static_cast<context*>(raw);
        ctx.log->values[ctx.log->count++] = ctx.value;
    };
    ASSERT_TRUE(scheduler.schedule_once(0, 30, callback, &late));
    ASSERT_TRUE(scheduler.schedule_periodic(0, 10, callback, &early));
    ASSERT_TRUE(scheduler.schedule_once(0, 10, callback, &tied));
    EXPECT_EQ(scheduler.service(40), 3U);
    EXPECT_EQ(log.values[0], 1);
    EXPECT_EQ(log.values[1], 2);
    EXPECT_EQ(log.values[2], 3);
    EXPECT_EQ(scheduler.service(49), 0U);
    EXPECT_EQ(scheduler.service(50), 1U);
    EXPECT_EQ(scheduler.active_count(), 1U);
}

TEST(core_timer_scheduler, callback_cancellation_and_reentrant_scheduling)
{
    timer_scheduler<2> scheduler;
    struct context
    {
        timer_scheduler<2>* scheduler;
        timer_handle other{};
        size_t hits{0};
    } ctx{&scheduler};
    auto callback = [](void* raw, timestamp_us now) noexcept
    {
        context& state = *static_cast<context*>(raw);
        ++state.hits;
        EXPECT_EQ(state.scheduler->cancel(state.other), error::ok);
        EXPECT_EQ(state.scheduler->service(now), 0U);
        auto next = [](void* value, timestamp_us) noexcept
        { ++static_cast<context*>(value)->hits; };
        EXPECT_TRUE(state.scheduler->schedule_once(now, 0, next, &state));
    };
    auto unused = [](void*, timestamp_us) noexcept { ADD_FAILURE(); };
    ASSERT_TRUE(scheduler.schedule_once(0, 0, callback, &ctx));
    result<timer_handle> other = scheduler.schedule_once(0, 0, unused, nullptr);
    ASSERT_TRUE(other);
    ctx.other = other.value();
    EXPECT_EQ(scheduler.service(0), 1U);
    EXPECT_EQ(ctx.hits, 1U);
    EXPECT_EQ(scheduler.service(0), 1U);
    EXPECT_EQ(ctx.hits, 2U);
}

TEST(core_timer_scheduler, generation_skips_zero)
{
    timer_scheduler<1> scheduler;
    auto callback = [](void*, timestamp_us) noexcept {};
    for (size_t i = 0; i < 65536; ++i)
    {
        result<timer_handle> handle = scheduler.schedule_once(0, 0, callback, nullptr);
        ASSERT_TRUE(handle);
        ASSERT_TRUE(handle.value().valid());
        ASSERT_EQ(scheduler.cancel(handle.value()), error::ok);
    }
}
TEST(core_timer_scheduler, long_periodic_interval_and_self_cancellation)
{
    timer_scheduler<1> scheduler;
    struct context
    {
        timer_service* service;
        timer_handle handle{};
        size_t hits{0};
    } state{&scheduler};
    auto callback = [](void* raw, timestamp_us) noexcept
    {
        context& ctx = *static_cast<context*>(raw);
        ++ctx.hits;
        EXPECT_EQ(ctx.service->cancel(ctx.handle), error::ok);
    };
    constexpr duration_us k_interval = uint64_t{1} << 40U;
    result<timer_handle> handle = scheduler.schedule_periodic(0, k_interval, callback, &state);
    ASSERT_TRUE(handle);
    state.handle = handle.value();
    EXPECT_EQ(scheduler.service(k_interval - 1), 0U);
    EXPECT_EQ(scheduler.service(k_interval), 1U);
    EXPECT_EQ(scheduler.service(2 * k_interval), 0U);
    EXPECT_EQ(state.hits, 1U);
    EXPECT_EQ(scheduler.active_count(), 0U);
}
