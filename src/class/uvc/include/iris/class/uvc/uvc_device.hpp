// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file uvc_device.hpp
/// @brief Zero-allocation UVC camera function: VC/VS requests and isochronous frame packetizer.
/// @note Specs: UVC 1.1 / UVC 1.5 Class §2.4.3.3 (payload headers), §4.2.1.2 (Request Error Code
///       Control), §4.3.1.1 (Probe/Commit); USB-2.0 §5.6 (isochronous transfers).

#pragma once

#include "iris/class/uvc/payload.hpp"
#include "iris/class/uvc/uvc_stream.hpp"
#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/device/control_handler.hpp"
#include "iris/pal/device_controller.hpp"
#include "iris/usb/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::uvc
{

// ── constants ────────────────────────────────────────────────

inline constexpr uint8_t k_vc_request_error_code_control = 0x02U; ///< UVC 1.5 Table A-10.

/// @brief Static wiring and payload policy of one camera function.
struct uvc_device_config
{
    uint8_t vc_interface{0U};               ///< VideoControl bInterfaceNumber.
    uint8_t vs_interface{1U};               ///< VideoStreaming bInterfaceNumber.
    usb::endpoint_address vs_ep_in{0x81U};  ///< Isochronous IN video endpoint.
    uint16_t max_payload_bytes{1024U};      ///< wMaxPacketSize x transactions of the alt.
    uvc_version version{uvc_version::v1_5}; ///< Probe/Commit layout (34 or 48 bytes).
    bool include_pts{true};                 ///< Emit dwPresentationTime (Table 2-6).
    bool include_scr{true};                 ///< Emit SCR (Table 2-6).
    bool emit_eof{true};                    ///< Set EOF on the last payload (optional, D1).
};

/// @brief Optional application hook for frame transmission results.
class uvc_device_listener
{
public:
    // ── notifications ────────────────────────────────────────

    /// @brief Every payload of the submitted frame was transmitted; its buffer is released.
    /// @param frame_bytes Video bytes sent (excluding payload headers).
    virtual void on_frame_sent(uint32_t /*frame_bytes*/) noexcept {}

    /// @brief The frame was abandoned (streaming stopped or transfer failed); buffer released.
    /// @param sent_bytes Video bytes already sent before the abort.
    virtual void on_frame_aborted(uint32_t /*sent_bytes*/) noexcept {}

protected:
    ~uvc_device_listener() noexcept = default;
};

/// @brief UVC camera device function owning the VC and VS interfaces.
/// @note Register this handler for both @ref uvc_device_config::vc_interface and
///       @ref uvc_device_config::vs_interface so DD-012 routes the video endpoint completions
///       here. Single stack context; nothing is ISR safe.
class uvc_device final : public device::control_handler
{
public:
    static constexpr size_t k_max_payload_bytes = 3072U; ///< 3 x 1024 (USB-2.0 Table 9-14).
    static constexpr size_t k_max_header_bytes = 12U;    ///< 2 + PTS(4) + SCR(6).

    static_assert(k_max_payload_bytes > k_max_header_bytes, "payload must exceed header");

    // ── construction ─────────────────────────────────────────

    /// @brief Bind to the device controller used for video endpoint submissions.
    /// @param controller Controller shared with the device stack; must outlive this object.
    /// @param config Interface/endpoint wiring and payload policy.
    /// @note The device stack exposes no class submission API, so payloads go to the same
    ///       controller the stack drives; completions still return via DD-012 routing.
    uvc_device(pal::device_controller& controller, const uvc_device_config& config) noexcept;

    uvc_device(const uvc_device&) = delete;
    uvc_device& operator=(const uvc_device&) = delete;
    uvc_device(uvc_device&&) = delete;
    uvc_device& operator=(uvc_device&&) = delete;

    // ── control_handler ──────────────────────────────────────

    /// @brief Route VS Probe/Commit to the negotiator and serve the VC error-code control.
    /// @param setup Decoded SETUP packet.
    /// @param data EP0 data stage.
    /// @return Response byte count, or an error that STALLs the request.
    [[nodiscard]] core::result<size_t> handle_request(const usb::setup_packet& setup,
                                                      std::span<uint8_t> data) noexcept override;

    /// @brief Stop streaming when the configuration is dropped.
    /// @param configuration_value New bConfigurationValue.
    void on_configuration_changed(uint8_t configuration_value) noexcept override;

    /// @brief Start (alt != 0) or stop (alt 0) the video stream on the VS interface.
    /// @param interface_number bInterfaceNumber.
    /// @param alternate_setting bAlternateSetting.
    /// @return ok, or invalid_state (STALL) when a non-zero alt is selected before Commit.
    [[nodiscard]] core::error on_interface_changed(uint8_t interface_number,
                                                   uint8_t alternate_setting) noexcept override;

    /// @brief Advance the packetizer after a video payload completes.
    /// @param event Completion reported for the video endpoint.
    void on_transfer_complete(const pal::dcd_event& event) noexcept override;

    // ── streaming ────────────────────────────────────────────

    /// @brief Queue one video frame for transmission.
    /// @param frame_bytes Caller-owned frame; must stay valid until @ref frame_complete.
    /// @param pts Presentation time stamp (same in every payload of the frame).
    /// @param scr_stc SCR source time clock.
    /// @param scr_sof SCR 11-bit SOF counter.
    /// @return ok, invalid_state when not streaming, busy while a frame or payload is in flight,
    ///         invalid_argument for an empty frame or SOF counter above 11 bits, invalid_length
    ///         beyond the committed dwMaxVideoFrameSize, or the controller's error.
    [[nodiscard]] core::error submit_frame(std::span<const uint8_t> frame_bytes, uint32_t pts,
                                           uint32_t scr_stc, uint16_t scr_sof) noexcept;

    /// @brief Build the payload for the current frame position without advancing it.
    /// @return Header plus payload bytes (borrowed, valid until the next call), or
    ///         invalid_state when no frame is queued, invalid_length when the payload limit
    ///         cannot hold the header.
    [[nodiscard]] core::result<std::span<const uint8_t>> next_payload_packet() noexcept;

    /// @brief Mark the remaining payloads of the current (or next) frame with ERR (D6).
    /// @note Models an encoder/sensor fault reported in-band (UVC 1.5 §2.4.3.3).
    void flag_stream_error() noexcept;

    /// @brief Install or clear (nullptr) the frame listener.
    /// @param listener Listener; must outlive this object or be cleared first.
    void set_listener(uvc_device_listener* listener) noexcept
    {
        m_listener = listener;
    }

    // ── observers ────────────────────────────────────────────

    /// @brief Whether no frame is queued (the last frame buffer is released).
    [[nodiscard]] bool frame_complete() const noexcept
    {
        return m_frame.empty();
    }

    /// @brief Whether the VS interface is on a non-zero alternate setting.
    [[nodiscard]] bool streaming() const noexcept
    {
        return m_streaming;
    }

    /// @brief Frame ID bit used by the next or current frame.
    [[nodiscard]] bool fid() const noexcept
    {
        return m_fid;
    }

    /// @brief Frames fully transmitted since construction.
    [[nodiscard]] uint32_t frames_sent() const noexcept
    {
        return m_frames_sent;
    }

    /// @brief Payload transfers completed since construction.
    [[nodiscard]] uint32_t packets_sent() const noexcept
    {
        return m_packets_sent;
    }

    /// @brief Current Request Error Code Control value (Table 4-7).
    [[nodiscard]] uint8_t request_error_code() const noexcept
    {
        return m_error_code;
    }

    /// @brief Probe/Commit negotiator (to install capabilities via set_defaults).
    [[nodiscard]] uvc_stream_negotiator& negotiator() noexcept
    {
        return m_negotiator;
    }

    /// @brief Read-only Probe/Commit negotiator.
    [[nodiscard]] const uvc_stream_negotiator& negotiator() const noexcept
    {
        return m_negotiator;
    }

private:
    [[nodiscard]] core::result<size_t> handle_vc_request(const usb::setup_packet& setup,
                                                         std::span<uint8_t> data) noexcept;
    [[nodiscard]] size_t payload_capacity() const noexcept;
    [[nodiscard]] core::error submit_next() noexcept;
    void finish_frame(bool sent) noexcept;

    pal::device_controller& m_controller;
    uvc_device_config m_config;
    uvc_stream_negotiator m_negotiator;
    uvc_device_listener* m_listener{nullptr};
    std::array<uint8_t, k_max_payload_bytes> m_packet{};
    std::span<const uint8_t> m_frame{};
    size_t m_offset{0U};
    size_t m_chunk{0U};
    uint32_t m_pts{0U};
    uint32_t m_scr_stc{0U};
    uint16_t m_scr_sof{0U};
    uint32_t m_frames_sent{0U};
    uint32_t m_packets_sent{0U};
    uint8_t m_error_code{0U};
    bool m_fid{false};
    bool m_error_flag{false};
    bool m_streaming{false};
    bool m_inflight{false};
};

} // namespace iris::uvc
