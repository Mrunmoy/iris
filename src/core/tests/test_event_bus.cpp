// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/core/event_bus.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <limits>
#include <utility>

using namespace iris::core;

// ── file-local ───────────────────────────────────────────────

namespace
{
class observer final : public event_observer<int>
{
public:
    void on_event(const int& event) noexcept override
    {
        last = event;
        ++count;
        if (bus != nullptr)
        {
            EXPECT_EQ(bus->dispatch(), 0U);
            EXPECT_EQ(bus->publish(event + 1), error::ok);
        }
    }
    int last{0};
    size_t count{0};
    event_bus<int, 2, 4>* bus{nullptr};
};
} // namespace

// ── tests ───────────────────────────────────────────────────

TEST(core_event_bus, bounded_non_recursive_delivery_and_overflow)
{
    event_bus<int, 2, 4> bus;
    observer first;
    observer second;
    EXPECT_EQ(bus.subscriber_count(), 0U);
    EXPECT_EQ(bus.pending_events(), 0U);
    EXPECT_EQ(bus.dispatch(), 0U);
    result<subscription_handle> h1 = bus.subscribe(first);
    result<subscription_handle> h2 = bus.subscribe(second);
    ASSERT_TRUE(h1);
    ASSERT_TRUE(h2);
    EXPECT_TRUE(h1.value().valid());
    EXPECT_EQ(bus.subscribe(first).err(), error::table_full);
    first.bus = &bus;
    EXPECT_EQ(bus.publish(1), error::ok);
    EXPECT_EQ(bus.dispatch(0), 0U);
    EXPECT_EQ(bus.dispatch(), 4U);
    EXPECT_EQ(first.count, 4U);
    EXPECT_EQ(second.last, 4);
    EXPECT_EQ(bus.pending_events(), 1U);
    first.bus = nullptr;
    EXPECT_EQ(bus.dispatch(), 1U);
    for (size_t i = 0; i < 4; ++i)
    {
        EXPECT_EQ(bus.publish(7), error::ok);
    }
    EXPECT_EQ(bus.publish(8), error::queue_full);
    EXPECT_EQ(bus.dropped_events(), 1U);
    EXPECT_EQ(bus.dispatch(2), 2U);
    EXPECT_EQ(bus.pending_events(), 2U);
    EXPECT_EQ(bus.unsubscribe(h2.value()), error::ok);
    EXPECT_EQ(bus.unsubscribe(h2.value()), error::not_found);
    EXPECT_EQ(bus.subscriber_count(), 1U);
    result<subscription_handle> replacement = bus.subscribe(second);
    ASSERT_TRUE(replacement);
    EXPECT_EQ(bus.unsubscribe(h2.value()), error::not_found);
    EXPECT_EQ(bus.unsubscribe({}), error::not_found);
    EXPECT_EQ(bus.unsubscribe({2, 1}), error::not_found);
    EXPECT_EQ(bus.unsubscribe(h1.value()), error::ok);
    EXPECT_EQ(bus.unsubscribe(replacement.value()), error::ok);
    EXPECT_EQ(bus.dispatch(), 2U);
}

TEST(core_event_bus, generation_skips_zero)
{
    event_bus<int, 1, 1> bus;
    observer obs;
    for (size_t i = 0; i < 65536; ++i)
    {
        result<subscription_handle> handle = bus.subscribe(obs);
        ASSERT_TRUE(handle);
        ASSERT_TRUE(handle.value().valid());
        ASSERT_EQ(bus.unsubscribe(handle.value()), error::ok);
    }
}
TEST(core_event_bus, duplicate_subscriptions_and_callback_removal)
{
    event_bus<int, 2, 2> bus;
    class removing_observer final : public event_observer<int>
    {
    public:
        explicit removing_observer(event_bus<int, 2, 2>& owner) noexcept
            : bus(owner)
        {
        }
        void on_event(const int&) noexcept override
        {
            ++count;
            EXPECT_EQ(bus.unsubscribe(other), error::ok);
        }
        event_bus<int, 2, 2>& bus;
        subscription_handle other{};
        size_t count{0};
    } obs(bus);
    result<subscription_handle> first = bus.subscribe(obs);
    result<subscription_handle> second = bus.subscribe(obs);
    ASSERT_TRUE(first);
    ASSERT_TRUE(second);
    obs.other = second.value();
    EXPECT_EQ(bus.publish(1), error::ok);
    EXPECT_EQ(bus.dispatch(), 1U);
    EXPECT_EQ(obs.count, 1U);
    EXPECT_EQ(bus.subscriber_count(), 1U);
}
