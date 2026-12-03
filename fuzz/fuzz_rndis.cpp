// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "fuzz_common.hpp"
#include "fuzz_network.hpp"
#include "iris/class/rndis/rndis.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    const std::span<const uint8_t> wire(data, size);
    iris::fuzz::codec<iris::rndis::packet_msg_header>(wire);
    iris::fuzz::codec<iris::rndis::initialize_msg>(wire);
    const auto keepalive = iris::rndis::keepalive_msg::decode(wire);
    if (keepalive.has_value())
    {
        iris::fuzz::require(size >= iris::rndis::keepalive_msg::k_size);
    }
    std::array<uint8_t, 4096> buffer{};
    const auto payload = iris::rndis::packet_msg_payload(wire);
    const auto parsed = iris::rndis::parse_packet_msg(wire, buffer);
    if (parsed.has_value())
    {
        iris::fuzz::require(payload.has_value() && parsed.value() == payload.value().size());
        iris::fuzz::require(
            std::equal(payload.value().begin(), payload.value().end(), buffer.begin()));
    }
    // process_command is private; SEND_ENCAPSULATED_COMMAND is its public entry.
    for (bool initialized : {false, true})
    {
        iris::fuzz::network net;
        iris::rndis::rndis_device device(net);
        iris::usb::setup_packet setup{};
        setup.bm_request_type = 0x21;
        if (initialized)
        {
            iris::rndis::initialize_msg init{};
            init.max_transfer_size = 4096;
            iris::fuzz::require(init.encode(buffer) == iris::core::error::ok);
            setup.w_length = iris::rndis::initialize_msg::k_size;
            const auto result =
                device.handle_request(setup, std::span<uint8_t>(buffer).first(setup.w_length));
            iris::fuzz::require(result.has_value() && result.value() == 0);
        }
        const size_t length = std::min(wire.size(), buffer.size());
        std::copy_n(wire.begin(), length, buffer.begin());
        setup.w_length = static_cast<uint16_t>(length);
        const auto sent = device.handle_request(setup, std::span<uint8_t>(buffer).first(length));
        if (sent.has_value())
        {
            iris::fuzz::require(sent.value() == 0);
        }
        setup.bm_request_type = 0xa1;
        setup.b_request = 1;
        setup.w_length = static_cast<uint16_t>(buffer.size());
        const auto received = device.handle_request(setup, buffer);
        if (received.has_value())
        {
            iris::fuzz::require(received.value() <= buffer.size());
        }
    }

    return 0;
}

#if defined(IRIS_FUZZ_SMOKE)
namespace iris::fuzz
{
[[nodiscard]] std::span<const corpus_item> smoke_corpus() noexcept
{
    static constexpr uint8_t seed_0[] = {2, 0, 0, 0, 24, 0, 0, 0, 1, 0,  0, 0,
                                         1, 0, 0, 0, 0,  0, 0, 0, 0, 16, 0, 0};
    static constexpr uint8_t seed_1[] = {8, 0, 0, 0, 12, 0, 0, 0, 1, 0, 0, 0};
    static constexpr uint8_t seed_2[] = {1, 0, 0, 0, 60, 0, 0, 0, 36, 0, 0, 0, 16, 0, 0,
                                         0, 0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0,
                                         0, 0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0,
                                         0, 0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0};
    static constexpr uint8_t seed_3[] = {3, 0, 0, 0, 12, 0, 0, 0, 1, 0, 0, 0};
    static constexpr uint8_t seed_4[] = {6, 0, 0, 0, 8, 0, 0, 0};
    static constexpr uint8_t seed_5[] = {4, 0, 0, 0, 28, 0, 0, 0, 1, 0, 0, 0, 1, 1,
                                         1, 0, 0, 0, 0,  0, 0, 0, 0, 0, 0, 0, 0, 0};
    static constexpr uint8_t seed_6[] = {5, 0, 0, 0, 32, 0, 0, 0, 1, 0, 0, 0, 14, 1, 1, 0,
                                         4, 0, 0, 0, 20, 0, 0, 0, 0, 0, 0, 0, 1,  0, 0, 0};
    static const corpus_item items[] = {
        {"initialize", seed_0}, {"keepalive", seed_1}, {"packet", seed_2}, {"halt", seed_3},
        {"reset", seed_4},      {"query", seed_5},     {"set", seed_6},    {"empty", {}},
    };
    return items;
}
} // namespace iris::fuzz
#endif
