// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"

#include <gtest/gtest.h>

#include <cstdint>

namespace
{

using iris::core::error;
using iris::core::result;

TEST(core_error, every_code_has_a_distinct_name)
{
    EXPECT_EQ(iris::core::to_string(error::ok), "ok");
    EXPECT_EQ(iris::core::to_string(error::stall), "stall");
    EXPECT_EQ(iris::core::to_string(error::bandwidth_exceeded), "bandwidth_exceeded");
    for (uint8_t i = 0; i <= static_cast<uint8_t>(error::bandwidth_exceeded); ++i)
    {
        EXPECT_NE(iris::core::to_string(static_cast<error>(i)), "unknown") << int{i};
    }
}

TEST(core_result, holds_value_or_error)
{
    const result<uint16_t> good{uint16_t{512}};
    ASSERT_TRUE(good.has_value());
    EXPECT_EQ(good.value(), 512U);
    EXPECT_EQ(good.err(), error::ok);

    const result<uint16_t> bad{error::stall};
    EXPECT_FALSE(bad.has_value());
    EXPECT_EQ(bad.err(), error::stall);
    EXPECT_EQ(bad.value_or(7U), 7U);
}

} // namespace
