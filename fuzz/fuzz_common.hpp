// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file fuzz_common.hpp
/// @brief Shared helpers for Iris parser fuzz harnesses and smoke corpora.

#pragma once

#include "iris/core/error.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <span>

namespace iris::fuzz
{

/// @brief Named deterministic input.
struct corpus_item
{
    const char* name;
    std::span<const uint8_t> bytes;
};

/// @brief Fail even in release builds when a parser invariant is violated.
inline void require(bool condition, const char* file = __builtin_FILE(),
                    int line = __builtin_LINE()) noexcept
{
    if (!condition)
    {
        std::fprintf(stderr, "%s:%d: parser invariant failed\n", file, line);
        std::abort();
    }
}

/// @brief Check canonical encode/decode stability, allowing reserved-byte normalization.
/// @param bytes Untrusted input. @param decode Decoder. @param encode Encoder.
template <typename Decode, typename Encode>
void round_trip(std::span<const uint8_t> bytes, Decode decode, Encode encode) noexcept
{
    const auto value = decode(bytes);
    if (!value.has_value())
    {
        return;
    }
    std::array<uint8_t, 4096> first{};
    std::array<uint8_t, 4096> second{};
    const size_t length = std::min(bytes.size(), first.size());
    const std::span<uint8_t> out(first.data(), length);
    require(encode(value.value(), out) == core::error::ok);
    const auto again = decode(out);
    require(again.has_value());
    require(encode(again.value(), std::span<uint8_t>(second.data(), length)) == core::error::ok);
    require(first == second);
}

/// @brief Exercise codecs exposing static decode and member encode.
template <typename Codec>
void codec(std::span<const uint8_t> bytes) noexcept
{
    round_trip(
        bytes, [](std::span<const uint8_t> in) noexcept { return Codec::decode(in); },
        [](const Codec& value, std::span<uint8_t> out) noexcept { return value.encode(out); });
}

} // namespace iris::fuzz
