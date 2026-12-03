// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file fuzz_setup_packet.cpp
/// @brief libFuzzer entry for SETUP data decode (USB-2.0 §9.3 Table 9-2).

#include "fuzz_common.hpp"
#include "iris/usb/packet.hpp"
#include "iris/usb/setup_packet.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

#if defined(IRIS_FUZZ_SMOKE)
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
#endif

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    const std::span<const uint8_t> wire(data, size);
    iris::fuzz::round_trip(wire, iris::usb::decode_setup, iris::usb::encode_setup);
    iris::fuzz::round_trip(wire, iris::usb::decode_token, iris::usb::encode_token);
    iris::fuzz::round_trip(wire, iris::usb::decode_sof, iris::usb::encode_sof);
    if (!wire.empty())
    {
        const auto pid = iris::usb::decode_pid_byte(wire[0]);
        if (pid.has_value())
        {
            iris::fuzz::require(iris::usb::encode_pid_byte(pid.value()) == wire[0]);
        }
    }
    return 0;
}

#if defined(IRIS_FUZZ_SMOKE)

namespace iris::fuzz
{

[[nodiscard]] std::span<const corpus_item> smoke_corpus() noexcept
{
    static const std::array<uint8_t, 3> token = []() noexcept
    {
        std::array<uint8_t, 3> out{};
        require(iris::usb::encode_token({iris::usb::pid::setup, 1, 0}, out) ==
                iris::core::error::ok);
        return out;
    }();
    static const std::array<uint8_t, 3> sof = []() noexcept
    {
        std::array<uint8_t, 3> out{};
        require(iris::usb::encode_sof(2047, out) == iris::core::error::ok);
        return out;
    }();
    static constexpr uint8_t pid[] = {0xd2};
    static constexpr uint8_t bad_crc[] = {0x2d, 1, 0};
    static const corpus_item items[] = {
        {"ack_pid", pid},
        {"bad_crc", bad_crc},
        {"token", token},
        {"sof", sof},
        {"valid_get_descriptor", std::span<const uint8_t>(k_valid_get_descriptor)},
        {"truncated", std::span<const uint8_t>(k_truncated)},
        {"oversized", std::span<const uint8_t>(k_oversized_prefix)},
        {"empty", std::span<const uint8_t>()},
    };
    return items;
}

} // namespace iris::fuzz

#endif
