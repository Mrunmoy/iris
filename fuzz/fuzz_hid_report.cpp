// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "fuzz_common.hpp"
#include "iris/class/hid/hid.hpp"
#include "iris/class/hid/report_parser.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    const std::span<const uint8_t> wire(data, size);
    const auto descriptor = iris::hid::hid_descriptor::decode(wire);
    if (descriptor.has_value())
    {
        if (descriptor.value().b_num_descriptors == 1)
        {
            iris::fuzz::codec<iris::hid::hid_descriptor>(wire);
        }
        else
        {
            std::array<uint8_t, 9> out{};
            iris::fuzz::require(descriptor.value().encode(out) ==
                                iris::core::error::invalid_argument);
        }
    }
    iris::hid::parse_result parsed;
    const auto error = iris::hid::parse_report_descriptor(wire, parsed);
    if (error == iris::core::error::ok)
    {
        iris::fuzz::require(parsed.collection_depth == 0);
        iris::fuzz::require(parsed.items.size() <= wire.size());
    }

    return 0;
}

#if defined(IRIS_FUZZ_SMOKE)
namespace iris::fuzz
{
[[nodiscard]] std::span<const corpus_item> smoke_corpus() noexcept
{
    static constexpr uint8_t seed_0[] = {9, 33, 17, 1, 0, 1, 34, 16, 0};
    static constexpr uint8_t seed_1[] = {5, 1, 9, 2, 161, 1, 117, 8, 149, 1, 9, 48, 129, 2, 192};
    static constexpr uint8_t seed_2[] = {5, 1, 164, 5, 9, 9, 1, 117, 1, 149, 1, 129, 2, 180};
    static constexpr uint8_t seed_3[] = {5, 9, 25, 1, 41, 3, 117, 1, 149, 3, 129, 2};
    static constexpr uint8_t seed_4[] = {180};
    static constexpr uint8_t seed_5[] = {254, 3, 1, 1, 2, 3};
    static constexpr uint8_t seed_6[] = {11, 48, 0, 1, 0, 117, 8, 149, 1, 129, 2};
    static const corpus_item items[] = {
        {"hid", seed_0},
        {"report", seed_1},
        {"push_pop", seed_2},
        {"local_range", seed_3},
        {"pop_underflow", seed_4},
        {"long", seed_5},
        {"extended_usage", seed_6},
        {"empty", {}},
    };
    return items;
}
} // namespace iris::fuzz
#endif
