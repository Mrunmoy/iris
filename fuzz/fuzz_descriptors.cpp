// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file fuzz_descriptors.cpp
/// @brief libFuzzer entry for USB descriptor codecs and configuration_walker.

#include "fuzz_common.hpp"
#include "iris/usb/ch9.hpp"
#include "iris/usb/descriptors.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

#if defined(IRIS_FUZZ_SMOKE)
namespace
{

using iris::usb::bos_descriptor;
using iris::usb::configuration_descriptor;
using iris::usb::configuration_walker;
using iris::usb::device_descriptor;
using iris::usb::endpoint_descriptor;
using iris::usb::interface_descriptor;
using iris::usb::ch9::k_descriptor_configuration;
using iris::usb::ch9::k_descriptor_device;
using iris::usb::ch9::k_descriptor_endpoint;
using iris::usb::ch9::k_descriptor_interface;

// Minimal DEVICE descriptor (USB-2.0 Table 9-8, 18 bytes).
constexpr uint8_t k_device[] = {
    0x12U, k_descriptor_device,
    0x00U, 0x02U,
    0x00U, 0x00U,
    0x00U, 0x40U,
    0x34U, 0x12U,
    0x78U, 0x56U,
    0x00U, 0x01U,
    0x00U, 0x00U,
    0x00U, 0x01U,
};

// CONFIG + INTERFACE + ENDPOINT blob (wTotalLength = 25).
constexpr uint8_t k_config_blob[] = {
    0x09U, k_descriptor_configuration, 0x19U, 0x00U, 0x01U, 0x01U, 0x00U, 0x80U, 0x32U,
    0x09U, k_descriptor_interface,     0x00U, 0x00U, 0x01U, 0x08U, 0x06U, 0x50U, 0x00U,
    0x07U, k_descriptor_endpoint,      0x81U, 0x02U, 0x40U, 0x00U, 0x00U,
};

constexpr uint8_t k_bos[] = {0x05U, 0x0FU, 0x05U, 0x00U, 0x00U};
constexpr uint8_t k_truncated_device[] = {0x12U, k_descriptor_device, 0x00U};
constexpr uint8_t k_bad_type[] = {0x12U, 0xFFU, 0x00U, 0x02U, 0x00U, 0x00U, 0x00U, 0x40U, 0x00U,
                                  0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x01U};

} // namespace
#endif

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    const std::span<const uint8_t> wire(data, size);
    iris::fuzz::codec<iris::usb::device_descriptor>(wire);
    iris::fuzz::codec<iris::usb::device_qualifier_descriptor>(wire);
    iris::fuzz::codec<iris::usb::configuration_descriptor>(wire);
    iris::fuzz::codec<iris::usb::other_speed_configuration_descriptor>(wire);
    iris::fuzz::codec<iris::usb::interface_descriptor>(wire);
    iris::fuzz::codec<iris::usb::endpoint_descriptor>(wire);
    iris::fuzz::codec<iris::usb::interface_association_descriptor>(wire);
    iris::fuzz::codec<iris::usb::bos_descriptor>(wire);
    iris::fuzz::codec<iris::usb::usb20_extension_descriptor>(wire);
    iris::fuzz::codec<iris::usb::string_zero_descriptor>(wire);
    iris::fuzz::codec<iris::usb::string_descriptor>(wire);
    auto walker = iris::usb::configuration_walker::create(wire);
    if (walker.has_value())
    {
        for (size_t i = 0; i <= wire.size(); ++i)
        {
            const auto next = walker.value().next();
            if (!next.has_value())
            {
                break;
            }
            iris::fuzz::require(i < wire.size());
        }
    }
    iris::usb::descriptor_walker raw(wire);
    size_t consumed = 0;
    while (consumed < wire.size())
    {
        const auto next = raw.next();
        if (!next.has_value())
        {
            break;
        }
        iris::fuzz::require(next.value().size() >= 2 &&
                            next.value().size() <= wire.size() - consumed);
        consumed += next.value().size();
    }
    return 0;
}

#if defined(IRIS_FUZZ_SMOKE)

namespace iris::fuzz
{

[[nodiscard]] std::span<const corpus_item> smoke_corpus() noexcept
{
    static constexpr uint8_t ss[] = {10, 16, 3, 0, 14, 0,  1, 0, 0, 0, 6, 48,
                                     0,  0,  0, 0, 8,  49, 0, 0, 0, 0, 0, 0};
    static constexpr uint8_t iad[] = {8, 11, 0, 2, 2, 2, 1, 0};
    static constexpr uint8_t interface[] = {9, 4, 0, 0, 1, 8, 6, 80, 0};
    static constexpr uint8_t endpoint[] = {7, 5, 129, 2, 64, 0, 0};
    static const corpus_item items[] = {
        {"superspeed_layouts", ss},
        {"iad", iad},
        {"interface", interface},
        {"endpoint", endpoint},
        {"device", std::span<const uint8_t>(k_device)},
        {"config_blob", std::span<const uint8_t>(k_config_blob)},
        {"bos", std::span<const uint8_t>(k_bos)},
        {"truncated_device", std::span<const uint8_t>(k_truncated_device)},
        {"bad_type", std::span<const uint8_t>(k_bad_type)},
    };
    return items;
}

} // namespace iris::fuzz

#endif
