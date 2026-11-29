// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/pal/critical_section.hpp"
#include "iris/pal/device_controller.hpp"
#include "iris/pal/host_controller.hpp"
#include "iris/pal/logger.hpp"
#include "iris/pal/monotonic_clock.hpp"

#include <gtest/gtest.h>

#include <type_traits>

namespace
{

// The contracts are pure interfaces: no public destructor, so they cannot be deleted through a
// base pointer, and no state.
static_assert(std::is_abstract_v<iris::pal::device_controller>);
static_assert(std::is_abstract_v<iris::pal::host_controller>);
static_assert(std::is_abstract_v<iris::pal::monotonic_clock>);
static_assert(!std::is_destructible_v<iris::pal::device_controller>);
static_assert(!std::is_destructible_v<iris::pal::host_controller>);

TEST(pal_contracts, critical_guard_enters_and_exits)
{
    struct counting final : iris::pal::critical_section
    {
        void enter() noexcept override
        {
            ++depth;
        }
        void exit() noexcept override
        {
            --depth;
        }
        int depth{0};
    } section;

    {
        const iris::pal::critical_guard guard{section};
        EXPECT_EQ(section.depth, 1);
    }
    EXPECT_EQ(section.depth, 0);
}

} // namespace
