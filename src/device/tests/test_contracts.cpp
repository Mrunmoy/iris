// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/device/control_handler.hpp"
#include "iris/device/descriptor_provider.hpp"

#include <gtest/gtest.h>

#include <type_traits>

namespace
{

static_assert(std::is_abstract_v<iris::device::descriptor_provider>);
static_assert(std::is_abstract_v<iris::device::control_handler>);
static_assert(!std::is_destructible_v<iris::device::descriptor_provider>);
static_assert(!std::is_destructible_v<iris::device::control_handler>);

TEST(device_contracts, interfaces_are_pure)
{
    SUCCEED();
}

} // namespace
