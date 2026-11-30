// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file fuzz_common.hpp
/// @brief Shared helpers for Iris parser fuzz harnesses and smoke corpora.

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::fuzz
{

struct corpus_item
{
    const char* name;
    std::span<const uint8_t> bytes;
};

} // namespace iris::fuzz
