// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "fuzz_common.hpp"
#include "fuzz_network.hpp"
#include "iris/class/cdc/descriptors.hpp"
#include "iris/class/cdc/eem.hpp"
#include "iris/class/cdc/ncm.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    const std::span<const uint8_t> wire(data, size);
    iris::fuzz::codec<iris::cdc::nth16>(wire);
    iris::fuzz::codec<iris::cdc::nth32>(wire);
    iris::fuzz::codec<iris::cdc::ndp16<8>>(wire);
    iris::fuzz::codec<iris::cdc::ndp32<8>>(wire);
    iris::fuzz::codec<iris::cdc::ntb_parameters>(wire);
    iris::fuzz::codec<iris::cdc::eem_header>(wire);
    iris::fuzz::codec<iris::cdc::header_functional_descriptor>(wire);
    iris::fuzz::codec<iris::cdc::call_management_functional_descriptor>(wire);
    iris::fuzz::codec<iris::cdc::acm_functional_descriptor>(wire);
    iris::fuzz::codec<iris::cdc::union_functional_descriptor>(wire);
    iris::fuzz::codec<iris::cdc::ethernet_networking_functional_descriptor>(wire);
    iris::fuzz::codec<iris::cdc::ncm_functional_descriptor>(wire);

    for (bool crc : {false, true})
    {
        iris::cdc::ntb_parse_options options{};
        options.crc_mode = crc;
        options.max_datagrams = 32;
        size_t count = 0;
        const auto sink = [&](std::span<const uint8_t> frame) noexcept
        {
            iris::fuzz::require(frame.size() <= wire.size());
            ++count;
            return iris::core::error::ok;
        };
        const auto ntb16 = iris::cdc::for_each_ntb16_datagram(wire, sink, options);
        if (ntb16.has_value())
        {
            iris::fuzz::require(ntb16.value() == count);
        }
        count = 0;
        const auto ntb32 = iris::cdc::for_each_ntb32_datagram(wire, sink, options);
        if (ntb32.has_value())
        {
            iris::fuzz::require(ntb32.value() == count);
        }
    }
    iris::fuzz::network net;
    iris::cdc::eem_device eem(net);
    std::array<uint8_t, 2048> response{};
    const auto result = eem.handle_transfer(wire, response);
    if (result.has_value())
    {
        iris::fuzz::require(result.value().response_bytes <= response.size());
        iris::fuzz::require(result.value().frames <= result.value().packets);
    }

    return 0;
}

#if defined(IRIS_FUZZ_SMOKE)
namespace iris::fuzz
{
[[nodiscard]] std::span<const corpus_item> smoke_corpus() noexcept
{
    static constexpr uint8_t seed_0[] = {78, 67, 77, 72, 12, 0,  0, 0,  44, 0, 12, 0, 78, 67, 77,
                                         48, 16, 0,  0,  0,  28, 0, 16, 0,  0, 0,  0, 0,  0,  0,
                                         0,  0,  0,  0,  0,  0,  0, 0,  0,  0, 0,  0, 0,  0};
    static constexpr uint8_t seed_1[] = {110, 99, 109, 104, 16, 0, 0, 0, 64, 0, 0, 0, 16, 0, 0, 0,
                                         110, 99, 109, 48,  32, 0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0,
                                         48,  0,  0,   0,   16, 0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0,
                                         0,   0,  0,   0,   0,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0};
    static constexpr uint8_t seed_2[] = {3, 128, 1, 2, 3};
    static constexpr uint8_t seed_3[] = {0, 0};
    static constexpr uint8_t seed_4[] = {5, 36, 0, 16, 1};
    static constexpr uint8_t seed_5[] = {5, 36, 6, 0, 1};
    static constexpr uint8_t seed_6[] = {6, 36, 26, 0, 1, 0};
    static constexpr uint8_t seed_7[] = {13, 36, 15, 0, 0, 0, 0, 0, 234, 5, 0, 0, 0};
    static const corpus_item items[] = {
        {"ntb16", seed_0},    {"ntb32", seed_1},        {"eem_echo", seed_2},
        {"eem_zero", seed_3}, {"cdc_header", seed_4},   {"cdc_union", seed_5},
        {"cdc_ncm", seed_6},  {"cdc_ethernet", seed_7}, {"empty", {}},
    };
    return items;
}
} // namespace iris::fuzz
#endif
