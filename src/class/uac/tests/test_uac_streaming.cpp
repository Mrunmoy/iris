// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_uac_streaming.cpp
/// @brief USB-UAC-001/002: controls and duplex PCM through real stacks on sim_bus.

#include "iris/class/uac/uac_device.hpp"
#include "iris/class/uac/uac_host.hpp"
#include "iris/pal/mock/manual_clock.hpp"
#include "iris/pal/sim/sim_bus.hpp"
#include "iris/usb/composite/builder.hpp"
#include "iris/usb/composite/provider.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>

namespace
{
using iris::core::error;
namespace usb = iris::usb;
namespace pal = iris::pal;
namespace uac = iris::uac;

// ── descriptor fixture ────────────────────────────────────────
// USB-UAC-2.0 §4.7/4.9/4.10 and Formats 2.0 §2.3.1: stereo 16-bit PCM, 48 kHz.
constexpr std::array<uint8_t, 212U> k_headset{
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
constexpr pal::dcd_endpoint_config k_speaker{usb::endpoint_address{0x01U},
                                             usb::transfer_type::isochronous, 192U, 1U, 1U};
constexpr pal::dcd_endpoint_config k_microphone{usb::endpoint_address{0x82U},
                                                usb::transfer_type::isochronous, 192U, 1U, 1U};

class UacStreaming : public testing::Test
{
protected:
    void SetUp() override
    {
        usb::interface_association_descriptor iad{};
        iad.b_interface_count = 3U;
        iad.b_function_class = 1U;
        iad.b_function_sub_class = 0U;
        iad.b_function_protocol = 0x20U;
        ASSERT_EQ(builder.add_associated_function(iad, k_headset), error::ok);
        ASSERT_EQ(builder.bind_endpoints({0U, 0U, {}}), error::ok);
        ASSERT_EQ(builder.bind_endpoints({1U, 0U, {}}), error::ok);
        ASSERT_EQ(builder.bind_endpoints({1U, 1U, std::span{&k_speaker, 1U}}), error::ok);
        ASSERT_EQ(builder.bind_endpoints({2U, 0U, {}}), error::ok);
        ASSERT_EQ(builder.bind_endpoints({2U, 1U, std::span{&k_microphone, 1U}}), error::ok);
        ASSERT_TRUE(builder.finish(1U, 0U, 0x80U, 50U));
        usb::device_descriptor desc{};
        desc.bcd_usb = 0x0200U;
        desc.b_max_packet_size0 = 64U;
        desc.id_vendor = 0x1209U;
        desc.id_product = 0xA002U;
        ASSERT_EQ(provider.load(desc, builder), error::ok);
        for (uint8_t i = 0U; i < 3U; ++i)
        {
            ASSERT_EQ(device.register_interface_handler(i, adapter), error::ok);
        }
        ASSERT_EQ(host.register_class_driver(1U, 1U, 0xFFU, driver), error::ok);
        adapter.controls().volume_min = -24576;
        ASSERT_EQ(device.start(), error::ok);
        ASSERT_EQ(host.start(), error::ok);
        for (size_t i = 0U; i < 300U && !driver.bound(); ++i)
        {
            step();
        }
        ASSERT_TRUE(driver.bound());
    }
    void TearDown() override
    {
        EXPECT_EQ(host.stop(), error::ok);
        // A fault-injected cable removal already disconnected the simulated controller.
        const error stopped = device.stop();
        EXPECT_TRUE(stopped == error::ok || (cable_removed && stopped == error::invalid_state));
        EXPECT_EQ(device.poll(), error::ok);
    }

    void step()
    {
        ASSERT_EQ(bus.step(), error::ok);
        ASSERT_EQ(device.poll(), error::ok);
        ASSERT_EQ(host.poll(), error::ok);
        clock.advance_us(1000U);
    }
    void complete()
    {
        for (size_t i = 0U; i < 32U && driver.control_pending(); ++i)
        {
            step();
        }
        ASSERT_FALSE(driver.control_pending());
        ASSERT_EQ(driver.last_error(), error::ok);
    }
    bool cable_removed{false};
    pal::sim::sim_bus<8U, 16U, 64U> bus{usb::speed::full, usb::speed::full};
    usb::composite::configuration_builder builder{};
    usb::composite::composite_provider provider{};
    iris::device::device_stack<> device{bus.device(), provider};
    pal::mock::manual_clock clock{};
    iris::host::host_stack<> host{bus.host(), clock};
    std::array<uint8_t, 1024U> speaker_ring{};
    std::array<uint8_t, 1024U> mic_tx_ring{};
    std::array<uint8_t, 1024U> mic_rx_ring{};
    uac::uac_device_config config{0U, 1U, 2U};
    uac::uac_device adapter{device, bus.device(), config, speaker_ring, mic_tx_ring};
    uac::uac_host driver{host, mic_rx_ring};
};

// ── end-to-end PCM and controls ────────────────────────────────
TEST_F(UacStreaming, HeadsetControlsDuplexPcmStopAndDisconnect)
{
    EXPECT_TRUE(driver.is_uac2());
    EXPECT_EQ(driver.speaker_endpoint().address.raw(), 1U);
    EXPECT_EQ(driver.microphone_endpoint().address.raw(), 0x82U);
    EXPECT_FALSE(adapter.speaker_active());
    EXPECT_FALSE(adapter.mic_active());
    ASSERT_EQ(driver.set_mute(true), error::ok);
    EXPECT_EQ(driver.get_volume(), error::busy);
    complete();
    EXPECT_TRUE(adapter.controls().mute);
    ASSERT_EQ(driver.get_mute(), error::ok);
    complete();
    EXPECT_TRUE(driver.mute());
    ASSERT_EQ(driver.set_volume(-1536), error::ok);
    complete();
    EXPECT_EQ(adapter.controls().volume_cur, -1536);
    ASSERT_EQ(driver.get_volume(), error::ok);
    complete();
    EXPECT_EQ(driver.volume(), -1536);
    ASSERT_EQ(driver.set_sample_rate(48000U), error::ok);
    complete();
    EXPECT_EQ(adapter.clock().sample_freq_cur, 48000U);
    ASSERT_EQ(driver.get_sample_rate(), error::ok);
    complete();
    EXPECT_EQ(driver.sample_rate(), 48000U);

    std::array<uint8_t, 768U> pcm{};
    for (size_t i = 0U; i < pcm.size() / 2U; ++i)
    {
        const int16_t sample = static_cast<int16_t>(static_cast<int32_t>(i) * 131 - 24000);
        pcm[i * 2U] = static_cast<uint8_t>(sample);
        pcm[i * 2U + 1U] = static_cast<uint8_t>(static_cast<uint16_t>(sample) >> 8U);
    }
    ASSERT_EQ(adapter.write_mic_pcm(pcm), pcm.size());
    ASSERT_EQ(driver.start_speaker(), error::ok);
    complete();
    ASSERT_EQ(driver.start_microphone(), error::ok);
    complete();
    ASSERT_TRUE(adapter.speaker_active());
    ASSERT_TRUE(adapter.mic_active());
    for (size_t frame = 0U; frame < 4U; ++frame)
    {
        ASSERT_EQ(
            driver.send_speaker_frame(std::span<const uint8_t>{pcm}.subspan(frame * 192U, 192U)),
            error::ok);
        EXPECT_EQ(driver.send_speaker_frame({}), error::busy);
        ASSERT_EQ(driver.poll_microphone(), error::ok);
        EXPECT_EQ(driver.poll_microphone(), error::busy);
        step();
    }
    std::array<uint8_t, 768U> received{};
    ASSERT_EQ(adapter.read_speaker_pcm(received), pcm.size());
    EXPECT_EQ(received, pcm);
    received.fill(0U);
    ASSERT_EQ(driver.read_mic_pcm(received), pcm.size());
    EXPECT_EQ(received, pcm);
    ASSERT_EQ(driver.stop_speaker(), error::ok);
    complete();
    ASSERT_EQ(driver.stop_microphone(), error::ok);
    complete();
    EXPECT_FALSE(adapter.speaker_active());
    EXPECT_FALSE(adapter.mic_active());
    EXPECT_FALSE(driver.speaker_active());
    EXPECT_FALSE(driver.mic_active());
    EXPECT_EQ(driver.send_speaker_frame(pcm), error::not_configured);
    EXPECT_EQ(driver.poll_microphone(), error::not_configured);

    ASSERT_EQ(driver.start_speaker(), error::ok);
    complete();
    ASSERT_EQ(driver.start_microphone(), error::ok);
    complete();
    ASSERT_EQ(driver.send_speaker_frame(std::span<const uint8_t>{pcm}.first(192U)), error::ok);
    ASSERT_EQ(driver.poll_microphone(), error::ok);
    cable_removed = true;
    bus.disconnect_next_step();
    step();
    step();
    EXPECT_FALSE(driver.bound());
    EXPECT_FALSE(adapter.speaker_active());
    EXPECT_FALSE(adapter.mic_active());
    EXPECT_EQ(driver.read_mic_pcm(received), 0U);
}

TEST_F(UacStreaming, SilenceOverflowShortPacketsAndRepeatedAlternate)
{
    ASSERT_EQ(driver.start_microphone(), error::ok);
    complete();
    ASSERT_EQ(driver.poll_microphone(), error::ok);
    step();
    std::array<uint8_t, 192U> packet{};
    packet.fill(0xFFU);
    ASSERT_EQ(driver.read_mic_pcm(packet), packet.size());
    EXPECT_TRUE(std::all_of(packet.begin(), packet.end(), [](uint8_t b) { return b == 0U; }));
    std::array<uint8_t, 1200U> oversized{};
    EXPECT_EQ(adapter.write_mic_pcm(oversized), mic_tx_ring.size());
    ASSERT_EQ(driver.start_speaker(), error::ok);
    complete();
    EXPECT_EQ(driver.send_speaker_frame(oversized), error::invalid_length);
    packet.fill(0xA5U);
    for (size_t i = 0U; i < 6U; ++i)
    {
        ASSERT_EQ(driver.send_speaker_frame(packet), error::ok);
        step();
    }
    EXPECT_EQ(adapter.last_error(), error::no_buffer);
    ASSERT_EQ(adapter.read_speaker_pcm(oversized), speaker_ring.size());
    EXPECT_TRUE(std::all_of(oversized.begin(), oversized.begin() + 1024,
                            [](uint8_t b) { return b == 0xA5U; }));
    ASSERT_EQ(driver.start_speaker(), error::ok);
    complete();
    ASSERT_TRUE(adapter.speaker_active());
    ASSERT_EQ(driver.send_speaker_frame(std::span<const uint8_t>{packet}.first(12U)), error::ok);
    step();
    EXPECT_EQ(adapter.read_speaker_pcm(packet), 12U);
    ASSERT_EQ(driver.stop_microphone(), error::ok);
    complete();
    ASSERT_EQ(driver.start_microphone(), error::ok);
    complete();
    for (size_t i = 0U; i < 6U; ++i)
    {
        ASSERT_EQ(driver.poll_microphone(), error::ok);
        step();
    }
    EXPECT_EQ(driver.last_error(), error::no_buffer);
    EXPECT_EQ(driver.read_mic_pcm(oversized), mic_rx_ring.size());
}

TEST_F(UacStreaming, BusResetClearsActiveStateAndRebinds)
{
    ASSERT_EQ(driver.start_speaker(), error::ok);
    complete();
    ASSERT_EQ(driver.start_microphone(), error::ok);
    complete();
    ASSERT_EQ(driver.poll_microphone(), error::ok);
    bus.reset_next_step();
    step();
    EXPECT_FALSE(adapter.speaker_active());
    EXPECT_FALSE(adapter.mic_active());
    // The host owns reset initiation; an injected unsolicited reset needs a new attach event.
    ASSERT_EQ(bus.device().disconnect(), error::ok);
    step();
    ASSERT_FALSE(driver.bound());
    ASSERT_EQ(bus.device().connect(), error::ok);
    for (size_t i = 0U; i < 300U && !driver.bound(); ++i)
    {
        step();
    }
    ASSERT_TRUE(driver.bound());
    ASSERT_EQ(driver.start_speaker(), error::ok);
    complete();
    EXPECT_TRUE(adapter.speaker_active());
}

TEST_F(UacStreaming, FailedControlsPreserveStateAndRecover)
{
    ASSERT_EQ(driver.set_mute(true), error::ok);
    complete();
    ASSERT_EQ(driver.get_mute(), error::ok);
    complete();
    adapter.controls().entity_id = 9U;
    ASSERT_EQ(driver.get_mute(), error::ok);
    for (size_t i = 0U; i < 32U && driver.control_pending(); ++i)
    {
        step();
    }
    ASSERT_FALSE(driver.control_pending());
    EXPECT_EQ(driver.last_error(), error::stall);
    EXPECT_TRUE(driver.mute());
    adapter.controls().entity_id = 3U;
    ASSERT_EQ(driver.set_mute(false), error::ok);
    complete();
    ASSERT_EQ(driver.get_mute(), error::ok);
    complete();
    EXPECT_FALSE(driver.mute());
}

TEST_F(UacStreaming, CompletedOldFrameCannotStopNewAlternate)
{
    std::array<uint8_t, 192U> pcm{};
    ASSERT_EQ(driver.start_speaker(), error::ok);
    complete();
    // Queue SET_INTERFACE first, then audio. One bus step queues SETUP followed by PCM
    // completion; the stack closes/reopens the pipe before dispatching that old completion.
    ASSERT_EQ(driver.start_speaker(), error::ok);
    ASSERT_EQ(driver.send_speaker_frame(pcm), error::ok);
    complete();
    EXPECT_TRUE(adapter.speaker_active());
    ASSERT_EQ(driver.send_speaker_frame(pcm), error::ok);
    step();
    EXPECT_EQ(adapter.read_speaker_pcm(pcm), pcm.size());
}

// ── bounded storage and descriptor safety ──────────────────────
TEST(UacPcmRing, WrapOverflowAndEmptyStorage)
{
    std::array<uint8_t, 5U> storage{};
    uac::pcm_ring ring{storage};
    constexpr std::array<uint8_t, 4U> input{1, 2, 3, 4};
    std::array<uint8_t, 7U> out{};
    EXPECT_EQ(ring.write(input), 4U);
    EXPECT_EQ(ring.read(std::span<uint8_t>{out}.first(3U)), 3U);
    EXPECT_EQ(ring.write(input), 4U);
    EXPECT_EQ(ring.write(input), 0U);
    EXPECT_EQ(ring.read(out), 5U);
    EXPECT_EQ(out, (std::array<uint8_t, 7U>{4, 1, 2, 3, 4, 0, 0}));
    uac::pcm_ring empty{{}};
    EXPECT_EQ(empty.write(input), 0U);
    EXPECT_EQ(empty.read(out), 0U);
}

TEST(UacHostDiscovery, Uac1FeedbackFilteringHighBandwidthAndMalformedDescriptors)
{
    pal::sim::sim_bus<> bus{};
    pal::mock::manual_clock clock{};
    iris::host::host_stack<> host{bus.host(), clock};
    std::array<uint8_t, 8U> ring{};
    uac::uac_host driver{host, ring};
    // UAC1 §4.3.1: AS interface 2 belongs to this AC collection; interface 3 does not.
    std::array<uint8_t, 72U> bytes{
        9,  4, 0, 0, 0, 1, 1, 0, 0, 9, 36, 1, 0, 1, 18,  0,   1,  2,   9, 36, 6, 3,  1,  1,
        3,  3, 0, 9, 4, 2, 2, 2, 1, 2, 0,  0, 7, 5, 129, 17,  4,  0,   1, 9,  5, 1,  13, 0,
        20, 1, 0, 0, 9, 4, 3, 1, 1, 1, 2,  0, 0, 7, 5,   130, 13, 192, 0, 1,  4, 36, 0,  0};
    iris::host::interface_binding binding{};
    binding.interface_class = 1U;
    binding.interface_sub_class = 1U;
    binding.bus_speed = usb::speed::high;
    binding.config_descriptor = bytes;
    ASSERT_EQ(driver.on_bound(binding), error::ok);
    EXPECT_FALSE(driver.is_uac2());
    EXPECT_EQ(driver.speaker_endpoint().interface_number, 2U);
    EXPECT_EQ(driver.speaker_endpoint().alternate_setting, 2U);
    EXPECT_EQ(driver.speaker_endpoint().max_packet_size, 1024U);
    EXPECT_EQ(driver.speaker_endpoint().transactions_per_microframe, 3U);
    EXPECT_EQ(driver.speaker_endpoint().interval, 1U);
    EXPECT_EQ(driver.microphone_endpoint().interface_number, 0xFFU);
    EXPECT_EQ(driver.set_sample_rate(48000U), error::unsupported);
    driver.on_unbound(binding);
    for (size_t length = 1U; length < bytes.size(); ++length)
    {
        binding.config_descriptor = std::span<const uint8_t>{bytes}.first(length);
        const error result = driver.on_bound(binding);
        if (result == error::ok)
        {
            driver.on_unbound(binding);
        }
        else
        {
            EXPECT_TRUE(result == error::malformed || result == error::invalid_length ||
                        result == error::unsupported);
        }
    }
    bytes[0] = 0U;
    binding.config_descriptor = bytes;
    EXPECT_EQ(driver.on_bound(binding), error::malformed);
}
} // namespace
