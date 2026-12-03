// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file uac_device.hpp
/// @brief Bounded UAC2 speaker and microphone device adapter.
#pragma once

#include "iris/class/uac/pcm_ring.hpp"
#include "iris/class/uac/uac.hpp"
#include "iris/device/device_stack.hpp"

#include <array>

namespace iris::uac
{
// ── configuration ────────────────────────────────────────────
/// @brief Interface and endpoint identities matching application-supplied descriptors.
struct uac_device_config
{
    uint8_t ac_interface{0U};                    ///< AudioControl interface.
    uint8_t speaker_as_interface{0xFFU};         ///< 0xFF disables the speaker.
    uint8_t mic_as_interface{0xFFU};             ///< 0xFF disables the microphone.
    usb::endpoint_address speaker_ep_out{0x01U}; ///< Speaker data endpoint.
    usb::endpoint_address mic_ep_in{0x82U};      ///< Microphone data endpoint.
    usb::endpoint_address feedback_ep_in{};      ///< EP0 disables nominal-rate feedback.
    uint16_t speaker_packet_bytes{192U}; ///< Maximum bytes per service interval (up to 3072).
    uint16_t mic_packet_bytes{192U};     ///< Fixed PCM bytes per service interval (up to 3072).
    uint8_t feature_unit_id{3U};         ///< Feature Unit entity address.
    uint8_t clock_source_id{4U};         ///< Clock Source entity address.
};

/// @brief UAC2 streaming handler with caller-owned speaker RX and microphone TX rings.
/// @note Register this handler for AC and each enabled AS interface. The stack and controller
/// must refer to the same bus and outlive this object. All calls use the stack's single context.
/// The device stack owns endpoint opening/closing; the controller submits transfer buffers.
class uac_device final : public device::control_handler
{
public:
    // ── construction ─────────────────────────────────────────
    /// @brief Bind the stack, its controller, descriptor identities, and caller-owned rings.
    uac_device(device::device_stack_core& stack, pal::device_controller& controller,
               const uac_device_config& config, std::span<uint8_t> speaker_rx_ring,
               std::span<uint8_t> mic_tx_ring) noexcept;
    /// @brief Preserve transfer buffer identity.
    uac_device(const uac_device&) = delete;
    /// @brief Preserve transfer buffer identity.
    uac_device& operator=(const uac_device&) = delete;

    // ── stack callbacks ───────────────────────────────────────
    /// @brief Route entity-addressed Feature Unit and Clock Source controls.
    [[nodiscard]] core::result<size_t> handle_request(const usb::setup_packet& setup,
                                                      std::span<uint8_t> data) noexcept override;
    /// @brief Prime alt 1 or stop alt 0 after the stack changes endpoint layout.
    [[nodiscard]] core::error on_interface_changed(uint8_t interface_number,
                                                   uint8_t alternate_setting) noexcept override;
    /// @brief Consume successful audio transfers and prime the next service interval.
    void on_transfer_complete(const pal::dcd_event& event) noexcept override;
    /// @brief Reset stream state and rings on every configuration change.
    void on_configuration_changed(uint8_t configuration_value) noexcept override;
    /// @brief Reset stream state after the stack has closed endpoints on a bus reset.
    /// @note The stack also delivers on_configuration_changed(0) when deconfiguring.
    void on_bus_reset() noexcept;

    // ── application ───────────────────────────────────────────
    /// @brief Consume received speaker bytes; return count copied to out.
    [[nodiscard]] size_t read_speaker_pcm(std::span<uint8_t> out) noexcept;
    /// @brief Queue microphone bytes; return count accepted (partial on ring overflow).
    [[nodiscard]] size_t write_mic_pcm(std::span<const uint8_t> samples) noexcept;
    /// @brief Whether the speaker alternate setting is active.
    [[nodiscard]] bool speaker_active() const noexcept
    {
        return m_speaker_active;
    }
    /// @brief Whether the microphone alternate setting is active.
    [[nodiscard]] bool mic_active() const noexcept
    {
        return m_mic_active;
    }
    /// @brief Feature Unit state and configurable volume limits.
    [[nodiscard]] feature_unit_controls_uac2& controls() noexcept
    {
        return m_controls;
    }
    /// @brief Clock state and configurable frequency limits.
    [[nodiscard]] clock_source_controls& clock() noexcept
    {
        return m_clock;
    }
    /// @brief Most recent streaming submission or overflow error.
    [[nodiscard]] core::error last_error() const noexcept
    {
        return m_error;
    }

private:
    [[nodiscard]] core::error prime_microphone() noexcept;
    [[nodiscard]] core::error prime_feedback() noexcept;
    device::device_stack_core& m_stack;
    pal::device_controller& m_controller;
    uac_device_config m_config;
    pcm_ring m_speaker_ring;
    pcm_ring m_mic_ring;
    feature_unit_controls_uac2 m_controls{};
    clock_source_controls m_clock{};
    std::array<uint8_t, 3072U> m_speaker_packet{};
    std::array<uint8_t, 3072U> m_mic_packet{};
    std::array<uint8_t, 4U> m_feedback{};
    core::error m_error{core::error::ok};
    size_t m_speaker_retired{0U};
    size_t m_mic_retired{0U};
    bool m_speaker_pending{false};
    bool m_mic_pending{false};
    bool m_speaker_active{false};
    bool m_mic_active{false};
};
} // namespace iris::uac
