// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "fuzz_common.hpp"
#include "iris/class/uac/descriptors.hpp"
#include "iris/class/uac/midi.hpp"
#include "iris/class/uac/uac.hpp"
#include "iris/class/uvc/descriptors.hpp"
#include "iris/class/uvc/payload.hpp"
#include "iris/class/uvc/uvc_stream.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    const std::span<const uint8_t> wire(data, size);
    iris::fuzz::codec<iris::uac::ac_header_descriptor_uac1>(wire);
    iris::fuzz::codec<iris::uac::input_terminal_descriptor>(wire);
    iris::fuzz::codec<iris::uac::output_terminal_descriptor>(wire);
    iris::fuzz::codec<iris::uac::feature_unit_descriptor_uac1>(wire);
    iris::fuzz::codec<iris::uac::clock_source_descriptor>(wire);
    iris::fuzz::codec<iris::uac::as_general_descriptor_uac1>(wire);
    iris::fuzz::codec<iris::uac::type_i_format_descriptor>(wire);
    iris::fuzz::codec<iris::uac::ac_header_descriptor_uac2>(wire);
    iris::fuzz::codec<iris::uac::as_general_descriptor_uac2>(wire);
    iris::fuzz::codec<iris::uac::type_i_format_descriptor_uac2>(wire);
    iris::fuzz::codec<iris::uvc::vc_header_descriptor>(wire);
    iris::fuzz::codec<iris::uvc::camera_terminal_descriptor>(wire);
    iris::fuzz::codec<iris::uvc::processing_unit_descriptor>(wire);
    iris::fuzz::codec<iris::uvc::output_terminal_descriptor>(wire);
    iris::fuzz::codec<iris::uvc::format_uncompressed_descriptor>(wire);
    iris::fuzz::codec<iris::uvc::frame_uncompressed_descriptor>(wire);
    iris::fuzz::codec<iris::uvc::format_mjpeg_descriptor>(wire);
    iris::fuzz::codec<iris::uvc::frame_mjpeg_descriptor>(wire);
    iris::fuzz::codec<iris::uvc::vs_input_header_descriptor>(wire);
    iris::fuzz::codec<iris::uac::midi_event_packet>(wire);
    iris::fuzz::codec<iris::uvc::payload_header>(wire);
    iris::fuzz::round_trip(wire, iris::uac::decode_feedback_fs, iris::uac::encode_feedback_fs);
    iris::fuzz::round_trip(wire, iris::uac::decode_feedback_hs, iris::uac::encode_feedback_hs);
    for (const auto version : {iris::uvc::uvc_version::v1_1, iris::uvc::uvc_version::v1_5})
    {
        iris::fuzz::round_trip(
            wire,
            [version](std::span<const uint8_t> in) noexcept
            { return iris::uvc::probe_commit_controls::decode(in, version); },
            [](const iris::uvc::probe_commit_controls& value, std::span<uint8_t> out) noexcept
            { return value.encode(out); });
    }

    return 0;
}

#if defined(IRIS_FUZZ_SMOKE)
namespace iris::fuzz
{
[[nodiscard]] std::span<const corpus_item> smoke_corpus() noexcept
{
    static constexpr uint8_t seed_0[] = {9, 36, 1, 0, 1, 9, 0, 1, 1};
    static constexpr uint8_t seed_1[] = {9, 36, 1, 0, 2, 1, 9, 0, 0};
    static constexpr uint8_t seed_2[] = {8, 36, 10, 1, 1, 1, 0, 0};
    static constexpr uint8_t seed_3[] = {9, 144, 60, 100};
    static constexpr uint8_t seed_4[] = {0, 0, 12, 0};
    static constexpr uint8_t seed_5[] = {2, 128};
    static constexpr uint8_t seed_6[] = {0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                         0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    static constexpr uint8_t seed_7[] = {0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                         0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                         0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    static constexpr uint8_t seed_8[] = {13, 36, 1, 16, 1, 13, 0, 0, 108, 220, 2, 1, 1};
    static const corpus_item items[] = {
        {"uac1_header", seed_0}, {"uac2_header", seed_1}, {"clock", seed_2},   {"midi", seed_3},
        {"feedback", seed_4},    {"payload", seed_5},     {"probe11", seed_6}, {"probe15", seed_7},
        {"uvc_header", seed_8},  {"empty", {}},
    };
    return items;
}
} // namespace iris::fuzz
#endif
