// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file 06_uac_audio_stream.cpp
/// @brief Example 06: USB Audio 2.0 Full-Duplex Headset (uac_device <-> uac_host).
///
/// Demonstrates UAC 2.0 volume/mute/48 kHz clock controls and stereo 16-bit PCM streaming
/// over isochronous Speaker OUT and Microphone IN endpoints with caller-owned ring buffers.

#include "iris/class/uac/uac_device.hpp"
#include "iris/class/uac/uac_host.hpp"
#include "iris/device/device_stack.hpp"
#include "iris/host/host_stack.hpp"
#include "iris/pal/mock/manual_clock.hpp"
#include "iris/pal/sim/sim_bus.hpp"
#include "iris/usb/composite/builder.hpp"
#include "iris/usb/composite/provider.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <span>

namespace
{

using iris::core::error;

// USB-UAC-2.0 stereo 16-bit 48 kHz headset (AC + AS Speaker OUT 0x01 + AS Mic IN 0x82).
constexpr std::array<uint8_t, 212U> k_headset_desc{
    9,  4,    0,    0,   0, 1, 1,    0x20, 0,    9,    0x24, 1,    0,    2,    4,    93, 0,  0,
    8,  0x24, 10,   4,   3, 3, 0,    0,    17,   0x24, 2,    1,    1,    1,    0,    4,  2,  3,
    0,  0,    0,    0,   0, 0, 0,    18,   0x24, 6,    3,    1,    15,   0,    0,    0,  0,  0,
    0,  0,    0,    0,   0, 0, 0,    12,   0x24, 3,    2,    1,    3,    0,    3,    4,  0,  0,
    0,  17,   0x24, 2,   5, 1, 2,    0,    4,    2,    3,    0,    0,    0,    0,    0,  0,  0,
    12, 0x24, 3,    6,   1, 1, 0,    5,    4,    0,    0,    0,    9,    4,    1,    0,  0,  1,
    2,  0x20, 0,    9,   4, 1, 1,    1,    1,    2,    0x20, 0,    16,   0x24, 1,    1,  0,  1,
    1,  0,    0,    0,   2, 3, 0,    0,    0,    0,    6,    0x24, 2,    1,    2,    16, 7,  5,
    1,  0x0D, 192,  0,   1, 8, 0x25, 1,    0,    0,    0,    0,    0,    9,    4,    2,  0,  0,
    1,  2,    0x20, 0,   9, 4, 2,    1,    1,    1,    2,    0x20, 0,    16,   0x24, 1,  6,  0,
    1,  1,    0,    0,   0, 2, 3,    0,    0,    0,    0,    6,    0x24, 2,    1,    2,  16, 7,
    5,  0x82, 0x0D, 192, 0, 1, 8,    0x25, 1,    0,    0,    0,    0,    0};

constexpr iris::pal::dcd_endpoint_config k_speaker_ep{
    iris::usb::endpoint_address{0x01U}, iris::usb::transfer_type::isochronous, 192U, 1U, 1U};
constexpr iris::pal::dcd_endpoint_config k_mic_ep{
    iris::usb::endpoint_address{0x82U}, iris::usb::transfer_type::isochronous, 192U, 1U, 1U};

} // namespace

int main()
{
    iris::pal::sim::sim_bus<8U, 16U, 64U> bus{iris::usb::speed::full, iris::usb::speed::full};
    iris::pal::mock::manual_clock clock{};

    iris::usb::composite::configuration_builder builder{};
    iris::usb::interface_association_descriptor iad{0U, 3U, 1U, 0U, 0x20U, 0U};
    if (builder.add_associated_function(iad, k_headset_desc) != error::ok ||
        builder.bind_endpoints({0U, 0U, {}}) != error::ok ||
        builder.bind_endpoints({1U, 0U, {}}) != error::ok ||
        builder.bind_endpoints({1U, 1U, std::span{&k_speaker_ep, 1U}}) != error::ok ||
        builder.bind_endpoints({2U, 0U, {}}) != error::ok ||
        builder.bind_endpoints({2U, 1U, std::span{&k_mic_ep, 1U}}) != error::ok ||
        !builder.finish(1U, 0U, 0x80U, 50U).has_value())
    {
        return 1;
    }

    iris::usb::device_descriptor dev_desc{};
    dev_desc.bcd_usb = 0x0200U;
    dev_desc.b_max_packet_size0 = 64U;
    dev_desc.id_vendor = 0x1209U;
    dev_desc.id_product = 0x4910U;
    iris::usb::composite::composite_provider provider{};
    if (provider.load(dev_desc, builder) != error::ok)
    {
        return 1;
    }

    iris::device::device_stack<> dev_stack{bus.device(), provider};
    iris::host::host_stack<> host_stack{bus.host(), clock};

    // Caller-owned PCM ring buffers (zero heap).
    std::array<uint8_t, 1024U> speaker_ring{};
    std::array<uint8_t, 1024U> mic_tx_ring{};
    std::array<uint8_t, 1024U> mic_rx_ring{};
    iris::uac::uac_device_config uac_cfg{0U, 1U, 2U};
    iris::uac::uac_device uac_dev{dev_stack, bus.device(), uac_cfg, speaker_ring, mic_tx_ring};
    iris::uac::uac_host uac_host{host_stack, mic_rx_ring};
    uac_dev.controls().volume_min = -24576;

    for (uint8_t i = 0U; i < 3U; ++i)
    {
        if (dev_stack.register_interface_handler(i, uac_dev) != error::ok)
        {
            return 1;
        }
    }
    if (host_stack.register_class_driver(1U, 1U, 0xFFU, uac_host) != error::ok ||
        dev_stack.start() != error::ok || host_stack.start() != error::ok)
    {
        return 1;
    }

    auto step = [&]() -> bool
    {
        if (bus.step() != error::ok || dev_stack.poll() != error::ok ||
            host_stack.poll() != error::ok)
        {
            return false;
        }
        clock.advance_us(1000U);
        return true;
    };
    auto wait_ctrl = [&]() -> bool
    {
        for (size_t i = 0U; i < 32U && uac_host.control_pending(); ++i)
        {
            if (!step())
            {
                return false;
            }
        }
        return !uac_host.control_pending() && uac_host.last_error() == error::ok;
    };

    for (size_t i = 0U; i < 300U && !uac_host.bound(); ++i)
    {
        if (!step())
        {
            return 1;
        }
    }
    if (!uac_host.bound())
    {
        return 1;
    }

    std::array<uint8_t, 384U> pcm{};
    for (size_t i = 0U; i < pcm.size(); ++i)
    {
        pcm[i] = static_cast<uint8_t>((i * 3U + 7U) & 0xFFU);
    }
    if (uac_dev.write_mic_pcm(pcm) != pcm.size())
    {
        return 1;
    }

    // Set volume (-6 dB = -1536) and sample rate (48 kHz), then start Speaker + Mic streams.
    if (uac_host.set_volume(-1536) != error::ok || !wait_ctrl() ||
        uac_host.set_sample_rate(48000U) != error::ok || !wait_ctrl() ||
        uac_host.start_speaker() != error::ok || !wait_ctrl() ||
        uac_host.start_microphone() != error::ok || !wait_ctrl())
    {
        return 1;
    }

    for (size_t f = 0U; f < 2U; ++f)
    {
        if (uac_host.send_speaker_frame(std::span<const uint8_t>{pcm}.subspan(f * 192U, 192U)) !=
                error::ok ||
            uac_host.poll_microphone() != error::ok || !step())
        {
            return 1;
        }
    }

    std::array<uint8_t, 384U> spk_out{};
    std::array<uint8_t, 384U> mic_in{};
    if (uac_dev.read_speaker_pcm(spk_out) != pcm.size() || spk_out != pcm ||
        uac_host.read_mic_pcm(mic_in) != pcm.size() || mic_in != pcm)
    {
        return 1;
    }

    std::printf("[06_uac_audio] UAC 2.0 48 kHz duplex PCM (384 B speaker + 384 B mic) verified!\n");
    return 0;
}
