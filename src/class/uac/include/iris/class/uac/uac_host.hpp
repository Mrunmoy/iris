// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file uac_host.hpp
/// @brief Asynchronous, bounded UAC1/UAC2 host controls and PCM streaming.
#pragma once

#include "iris/class/uac/pcm_ring.hpp"
#include "iris/host/host_stack.hpp"

#include <array>

namespace iris::uac
{
// ── stream description ────────────────────────────────────────
/// @brief First supported active alternate and data endpoint for one stream direction.
struct audio_stream_endpoint
{
    uint8_t interface_number{0xFFU};         ///< 0xFF when absent.
    uint8_t alternate_setting{0U};           ///< Active, nonzero alternate.
    usb::endpoint_address address{};         ///< Data endpoint, excluding explicit feedback.
    uint16_t max_packet_size{0U};            ///< Bytes per transaction.
    uint8_t interval{0U};                    ///< Descriptor bInterval.
    uint8_t transactions_per_microframe{1U}; ///< High-speed transaction multiplier.
};

/// @brief One AudioControl function with optional speaker OUT and microphone IN streams.
/// @note Register with class 0x01, subclass 0x01, protocol wildcard 0xFF. Single-context use.
/// All control methods enqueue one request; poll the host until control_pending() is false,
/// then inspect last_error() and the cached value. A second control returns busy.
/// Caller ring storage and this object must outlive all transfers, including cancellation.
class uac_host final : public host::class_driver
{
public:
    // ── construction ─────────────────────────────────────────
    /// @brief Bind host and caller-owned microphone receive storage.
    explicit uac_host(host::host_stack_core& host, std::span<uint8_t> mic_rx_ring) noexcept;
    /// @brief Preserve transfer buffer identity.
    uac_host(const uac_host&) = delete;
    /// @brief Preserve transfer buffer identity.
    uac_host& operator=(const uac_host&) = delete;

    // ── stack callbacks ───────────────────────────────────────
    /// @brief Discover this AudioControl function's entities and active streaming endpoints.
    [[nodiscard]] core::error on_bound(const host::interface_binding& binding) noexcept override;
    /// @brief Cancel outstanding requests and clear active state and queued microphone bytes.
    void on_unbound(const host::interface_binding& binding) noexcept override;
    /// @brief Complete controls or retain successful microphone data in the bounded ring.
    void on_transfer_complete(pal::hcd_transfer_handle handle, pal::hcd_transfer_status status,
                              uint32_t actual_length) noexcept override;

    // ── asynchronous controls ─────────────────────────────────
    /// @brief Submit master-channel SET_CUR Mute; return submission status.
    [[nodiscard]] core::error set_mute(bool mute) noexcept;
    /// @brief Submit master-channel GET_CUR Mute; inspect mute() after completion.
    [[nodiscard]] core::error get_mute() noexcept;
    /// @brief Submit master-channel SET_CUR Volume in signed 1/256 dB units.
    [[nodiscard]] core::error set_volume(int16_t volume_q8_8) noexcept;
    /// @brief Submit master-channel GET_CUR Volume; inspect volume() after completion.
    [[nodiscard]] core::error get_volume() noexcept;
    /// @brief Submit UAC2 Clock Source SET_CUR sampling frequency in Hz.
    [[nodiscard]] core::error set_sample_rate(uint32_t hz) noexcept;
    /// @brief Submit UAC2 Clock Source GET_CUR; inspect sample_rate() after completion.
    [[nodiscard]] core::error get_sample_rate() noexcept;
    /// @brief Submit SET_INTERFACE for the discovered speaker active alternate.
    [[nodiscard]] core::error start_speaker() noexcept;
    /// @brief Submit SET_INTERFACE alt 0 and cancel any outstanding speaker frame on success.
    [[nodiscard]] core::error stop_speaker() noexcept;
    /// @brief Submit SET_INTERFACE for the discovered microphone active alternate.
    [[nodiscard]] core::error start_microphone() noexcept;
    /// @brief Submit SET_INTERFACE alt 0 and cancel any outstanding microphone frame on success.
    [[nodiscard]] core::error stop_microphone() noexcept;

    // ── streaming ─────────────────────────────────────────────
    /// @brief Copy and submit one speaker interval; busy until the preceding frame completes.
    /// @param pcm At most max_packet_size * transactions_per_microframe bytes.
    [[nodiscard]] core::error send_speaker_frame(std::span<const uint8_t> pcm) noexcept;
    /// @brief Submit one microphone interval; busy while a prior IN request owns the buffer.
    [[nodiscard]] core::error poll_microphone() noexcept;
    /// @brief Consume queued microphone PCM; return copied bytes.
    [[nodiscard]] size_t read_mic_pcm(std::span<uint8_t> out) noexcept;

    // ── observers ─────────────────────────────────────────────
    /// @brief Whether a function is bound.
    [[nodiscard]] bool bound() const noexcept
    {
        return m_bound;
    }
    /// @brief Whether the bound function uses UAC2 controls.
    [[nodiscard]] bool is_uac2() const noexcept
    {
        return m_uac2;
    }
    /// @brief Whether an EP0 control is outstanding.
    [[nodiscard]] bool control_pending() const noexcept
    {
        return m_control_handle.value != 0U;
    }
    /// @brief Whether the speaker active alternate was successfully selected.
    [[nodiscard]] bool speaker_active() const noexcept
    {
        return m_speaker_active;
    }
    /// @brief Whether the microphone active alternate was successfully selected.
    [[nodiscard]] bool mic_active() const noexcept
    {
        return m_mic_active;
    }
    /// @brief Last successful mute readback.
    [[nodiscard]] bool mute() const noexcept
    {
        return m_mute;
    }
    /// @brief Last successful volume readback in signed 1/256 dB units.
    [[nodiscard]] int16_t volume() const noexcept
    {
        return m_volume;
    }
    /// @brief Last successful sample-frequency readback in Hz.
    [[nodiscard]] uint32_t sample_rate() const noexcept
    {
        return m_sample_rate;
    }
    /// @brief Most recent asynchronous completion/submission or ring overflow error.
    [[nodiscard]] core::error last_error() const noexcept
    {
        return m_error;
    }
    /// @brief Discovered speaker endpoint metadata.
    [[nodiscard]] const audio_stream_endpoint& speaker_endpoint() const noexcept
    {
        return m_speaker;
    }
    /// @brief Discovered microphone endpoint metadata.
    [[nodiscard]] const audio_stream_endpoint& microphone_endpoint() const noexcept
    {
        return m_mic;
    }

private:
    enum class operation : uint8_t
    {
        none,
        read_mute,
        read_volume,
        read_rate,
        start_speaker,
        stop_speaker,
        start_mic,
        stop_mic
    };
    [[nodiscard]] core::error control(bool get, uint8_t entity, uint8_t selector, uint16_t length,
                                      uint32_t value, operation op) noexcept;
    [[nodiscard]] core::error select_interface(const audio_stream_endpoint& stream, bool start,
                                               operation op) noexcept;
    [[nodiscard]] core::error submit_control(operation op) noexcept;
    [[nodiscard]] pal::hcd_transfer_request request() const noexcept;
    [[nodiscard]] core::error submit_audio(const audio_stream_endpoint& stream,
                                           std::span<uint8_t> bytes,
                                           pal::hcd_transfer_handle& handle) noexcept;
    void cancel(pal::hcd_transfer_handle handle) noexcept;
    host::host_stack_core& m_host;
    pcm_ring m_mic_ring;
    host::interface_binding m_binding{};
    audio_stream_endpoint m_speaker{};
    audio_stream_endpoint m_mic{};
    usb::setup_packet m_setup{};
    std::array<uint8_t, 4U> m_control_data{};
    std::array<uint8_t, 3072U> m_speaker_packet{};
    std::array<uint8_t, 3072U> m_mic_packet{};
    pal::hcd_transfer_handle m_control_handle{};
    pal::hcd_transfer_handle m_speaker_handle{};
    pal::hcd_transfer_handle m_mic_handle{};
    operation m_operation{operation::none};
    core::error m_error{core::error::ok};
    uint32_t m_sample_rate{0U};
    int16_t m_volume{0};
    uint8_t m_feature_id{0U};
    uint8_t m_clock_id{0U};
    bool m_mute{false};
    bool m_bound{false};
    bool m_uac2{false};
    bool m_speaker_active{false};
    bool m_mic_active{false};
};
} // namespace iris::uac
