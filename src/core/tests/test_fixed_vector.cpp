// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/core/fixed_vector.hpp"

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

TEST(core_fixed_vector, push_erase_swap_and_capacity)
{
    fixed_vector<int, 3U> vec;
    EXPECT_EQ(vec.push_back(10), error::ok);
    EXPECT_EQ(vec.push_back(20), error::ok);
    EXPECT_EQ(vec.push_back(30), error::ok);
    EXPECT_EQ(vec.push_back(40), error::table_full);

    EXPECT_EQ(vec.erase_swap(0U), error::ok);
    EXPECT_EQ(vec.size(), 2U);
    EXPECT_EQ(vec[0], 30);
    EXPECT_EQ(vec[1], 20);
    EXPECT_EQ(vec.erase_swap(5U), error::invalid_argument);
}

TEST(core_fixed_vector, observers_copy_move_clear_and_single_capacity)
{
    fixed_vector<int, 1> vec;
    const fixed_vector<int, 1>& view = vec;
    EXPECT_EQ(vec.capacity(), 1U);
    EXPECT_TRUE(vec.empty());
    EXPECT_FALSE(vec.full());
    EXPECT_EQ(vec.data(), nullptr);
    EXPECT_EQ(view.data(), nullptr);
    EXPECT_EQ(vec.begin(), vec.end());
    EXPECT_EQ(view.begin(), view.end());
    EXPECT_TRUE(vec.span().empty());
    EXPECT_TRUE(view.span().empty());
    EXPECT_EQ(vec.erase_swap(0), error::invalid_argument);
    const int value = 7;
    ASSERT_EQ(vec.push_back(value), error::ok);
    EXPECT_TRUE(vec.full());
    EXPECT_EQ(view[0], 7);
    EXPECT_EQ(vec.span()[0], 7);
    EXPECT_EQ(view.span()[0], 7);
    EXPECT_EQ(vec.end() - vec.begin(), 1);
    EXPECT_EQ(view.end() - view.begin(), 1);
    vec.pop_back();
    EXPECT_TRUE(vec.empty());
    ASSERT_EQ(vec.push_back(8), error::ok);
    EXPECT_EQ(vec.erase_swap(0), error::ok);
    vec.clear();
}

TEST(core_fixed_vector, move_only_lifetime_and_reverse_destruction)
{
    int live = 0;
    {
        fixed_vector<tracked_move_only, 3> vec;
        ASSERT_EQ(vec.emplace_back(1, &live), error::ok);
        ASSERT_EQ(vec.push_back(tracked_move_only{2, &live}), error::ok);
        EXPECT_EQ(live, 2);
        EXPECT_EQ(vec.erase_swap(0), error::ok);
        EXPECT_EQ(vec[0].value, 2);
        EXPECT_EQ(live, 1);
        vec.clear();
        EXPECT_EQ(live, 0);
        ASSERT_EQ(vec.emplace_back(3, &live), error::ok);
    }
    EXPECT_EQ(live, 0);
}
TEST(core_fixed_vector, destruction_order_and_overaligned_contiguous_storage)
{
    struct alignas(64) item
    {
        int value;
        std::array<int, 3>* order;
        size_t* count;
        item(int v, std::array<int, 3>* log, size_t* size) noexcept
            : value(v)
            , order(log)
            , count(size)
        {
        }
        ~item() noexcept
        {
            (*order)[(*count)++] = value;
        }
    };
    std::array<int, 3> order{};
    size_t count = 0;
    {
        fixed_vector<item, 3> vec;
        for (int i = 0; i < 3; ++i)
        {
            ASSERT_EQ(vec.emplace_back(i, &order, &count), error::ok);
        }
        EXPECT_EQ(reinterpret_cast<uintptr_t>(vec.data()) % alignof(item), 0U);
        for (size_t i = 0; i < 3; ++i)
        {
            EXPECT_EQ(vec.span()[i].value, static_cast<int>(i));
        }
    }
    EXPECT_EQ(count, 3U);
    EXPECT_EQ(order, (std::array<int, 3>{2, 1, 0}));
}
