// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file fuzz_setup_packet.cpp
/// @brief libFuzzer entry for SETUP data decode (USB-2.0 §9.3 Table 9-2).

#include "fuzz_common.hpp"
#include "iris/usb/setup_packet.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace
{

// Valid GET_DESCRIPTOR(DEVICE) SETUP (USB-2.0 Table 9-2 / Table 9-4).
constexpr uint8_t k_valid_get_descriptor[] = {
    0x80U, 0x06U, 0x00U, 0x01U, 0x00U, 0x00U, 0x12U, 0x00U,
};

constexpr uint8_t k_truncated[] = {0x80U, 0x06U, 0x00U};
constexpr uint8_t k_oversized_prefix[] = {
    0x00U, 0x05U, 0x01U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0xFFU,
};

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    const auto wire = std::span<const uint8_t>(data, size);
    const auto decoded = iris::usb::decode_setup(wire);
    if (decoded.has_value())
    {
        // Touch bmRequestType helpers so coverage includes field decode paths.
        (void)iris::usb::request_direction(decoded.value());
        (void)iris::usb::request_kind(decoded.value());
        (void)iris::usb::request_recipient(decoded.value());
        uint8_t out[iris::usb::k_setup_packet_size]{};
        (void)iris::usb::encode_setup(decoded.value(), out);
    }
    return 0;
}

#if defined(IRIS_FUZZ_SMOKE)

namespace iris::fuzz
{

[[nodiscard]] std::span<const corpus_item> smoke_corpus() noexcept
{
    static const corpus_item items[] = {
        {"valid_get_descriptor", std::span<const uint8_t>(k_valid_get_descriptor)},
        {"truncated", std::span<const uint8_t>(k_truncated)},
        {"oversized", std::span<const uint8_t>(k_oversized_prefix)},
        {"empty", std::span<const uint8_t>()},
    };
    return items;
}

} // namespace iris::fuzz

#endif
