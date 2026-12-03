// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "fuzz_common.hpp"
#include "iris/usbip/usbip_codec.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    const std::span<const uint8_t> wire(data, size);
    iris::fuzz::round_trip(wire, iris::usbip::decode_op_common,
                           [](const iris::usbip::op_common& value, std::span<uint8_t> out) noexcept
                           { return iris::usbip::encode_op_common(out, value); });
    iris::fuzz::round_trip(wire, iris::usbip::decode_usb_device,
                           [](const iris::usbip::usb_device& value, std::span<uint8_t> out) noexcept
                           { return iris::usbip::encode_usb_device(out, value); });
    iris::fuzz::round_trip(
        wire, iris::usbip::decode_usb_interface,
        [](const iris::usbip::usb_interface& value, std::span<uint8_t> out) noexcept
        { return iris::usbip::encode_usb_interface(out, value); });
    iris::fuzz::round_trip(
        wire, iris::usbip::decode_submit_header,
        [](const iris::usbip::submit_header& value, std::span<uint8_t> out) noexcept
        { return iris::usbip::encode_submit_header(out, value); });
    iris::fuzz::round_trip(
        wire, iris::usbip::decode_unlink_header,
        [](const iris::usbip::unlink_header& value, std::span<uint8_t> out) noexcept
        { return iris::usbip::encode_unlink_header(out, value); });
    iris::fuzz::round_trip(
        wire, iris::usbip::decode_iso_packet_descriptor,
        [](const iris::usbip::iso_packet_descriptor& value, std::span<uint8_t> out) noexcept
        { return iris::usbip::encode_iso_packet_descriptor(out, value); });
    const auto busid = iris::usbip::decode_op_req_import_busid(wire);
    if (busid.has_value())
    {
        std::array<uint8_t, 40> out{};
        iris::fuzz::require(iris::usbip::encode_op_req_import(out, busid.value()) ==
                            iris::core::error::ok);
        const auto again = iris::usbip::decode_op_req_import_busid(out);
        iris::fuzz::require(again.has_value());
        const auto end = std::find(busid.value().begin(), busid.value().end(), '\0');
        iris::fuzz::require(std::equal(busid.value().begin(), end + 1, again.value().begin()));
    }

    return 0;
}

#if defined(IRIS_FUZZ_SMOKE)
namespace iris::fuzz
{
[[nodiscard]] std::span<const corpus_item> smoke_corpus() noexcept
{
    static constexpr uint8_t seed_0[] = {1, 17, 128, 5, 0, 0, 0, 0};
    static constexpr uint8_t seed_1[] = {1, 17, 128, 3, 0, 0, 0, 0, 49, 45, 49, 0, 0, 0,
                                         0, 0,  0,   0, 0, 0, 0, 0, 0,  0,  0,  0, 0, 0,
                                         0, 0,  0,   0, 0, 0, 0, 0, 0,  0,  0,  0};
    static constexpr std::array<uint8_t, 312> seed_2 = []() noexcept
    {
        std::array<uint8_t, 312> out{};
        out[256] = '1';
        out[257] = '-';
        out[258] = '1';
        return out;
    }();
    static constexpr uint8_t seed_3[] = {0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                         0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                         0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    static constexpr uint8_t seed_4[] = {0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                         0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                         0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    static constexpr uint8_t seed_5[] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    static constexpr uint8_t seed_6[] = {0, 0, 0, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                         0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                         0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    static const corpus_item items[] = {
        {"common", seed_0}, {"import", seed_1}, {"device", seed_2},     {"submit", seed_3},
        {"unlink", seed_4}, {"iso", seed_5},    {"ret_submit", seed_6}, {"empty", {}},
    };
    return items;
}
} // namespace iris::fuzz
#endif
