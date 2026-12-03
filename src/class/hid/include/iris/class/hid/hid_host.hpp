// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file hid_host.hpp
/// @brief Host-side HID class driver for keyboards, mice, and generic HID interfaces.
/// @note Spec: USB-HID-1.11 §§4.2–4.3 (boot subclass/protocol), §6.2.1 (HID descriptor),
///       §7.1.1 (GET_DESCRIPTOR(Report)), §7.2.2 (SET_REPORT), §7.2.4 (SET_IDLE),
///       §7.2.6 (SET_PROTOCOL), Appendix B (boot reports). Transfers use DD-014.

#pragma once

#include "iris/class/hid/boot_protocol.hpp"
#include "iris/class/hid/report_parser.hpp"
#include "iris/core/error.hpp"
#include "iris/host/class_driver.hpp"
#include "iris/host/host_stack.hpp"
#include "iris/pal/host_controller.hpp"
#include "iris/usb/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::hid
{

// ── host types ───────────────────────────────────────────────

/// @brief Device personality derived from bInterfaceSubClass / bInterfaceProtocol (§4.2, §4.3).
enum class hid_device_kind : uint8_t
{
    generic,       ///< No boot protocol, or an unrecognised boot protocol.
    boot_keyboard, ///< Subclass 1, protocol 1.
    boot_mouse,    ///< Subclass 1, protocol 2.
};

/// @brief Bring-up and polling phase of @ref hid_host.
enum class hid_host_state : uint8_t
{
    unbound,               ///< No interface bound.
    get_report_descriptor, ///< GET_DESCRIPTOR(Report) in flight.
    set_idle,              ///< SET_IDLE in flight.
    set_protocol,          ///< SET_PROTOCOL in flight.
    running,               ///< Interrupt IN primed; output requests accepted.
    failed,                ///< Interrupt IN could not be (re)primed; see last_error().
};

/// @brief Bring-up options applied on every bind.
struct hid_host_config
{
    bool fetch_report_descriptor{true}; ///< Issue GET_DESCRIPTOR(Report) and parse it.
    uint8_t idle_rate{0U};              ///< SET_IDLE duration in 4 ms units (0 = indefinite).
    bool use_boot_protocol{false};      ///< Issue SET_PROTOCOL(Boot) on boot-subclass devices.
};

/// @brief Application sink for decoded input reports.
/// @note Called from @ref host::host_stack_core::poll; every method defaults to a no-op.
class hid_report_listener
{
public:
    // ── notifications ────────────────────────────────────────

    /// @brief Any Interrupt IN report, byte-for-byte as received.
    /// @param interface_number bInterfaceNumber of the reporting interface.
    /// @param report Report bytes; valid only for the duration of the call.
    virtual void on_input_report(uint8_t /*interface_number*/,
                                 std::span<const uint8_t> /*report*/) noexcept
    {
    }

    /// @brief A boot keyboard report decoded from an Interrupt IN report (Appendix B.1).
    /// @param report Decoded report.
    virtual void on_boot_keyboard(const boot_keyboard_report& /*report*/) noexcept {}

    /// @brief A boot mouse report decoded from an Interrupt IN report (Appendix B.2).
    /// @param report Decoded report.
    virtual void on_boot_mouse(const boot_mouse_report& /*report*/) noexcept {}

protected:
    ~hid_report_listener() noexcept = default;
};

// ── driver ───────────────────────────────────────────────────

/// @brief One HID interface instance; register for interface class 0x03.
/// @note Single stack context. Must outlive the cancellation completions issued by
///       @ref on_unbound. Zero heap: report descriptor, parsed layout, and buffers are members.
class hid_host final : public host::class_driver
{
public:
    static constexpr size_t k_max_report_descriptor = 256U; ///< Bytes fetched at most.
    static constexpr size_t k_max_report = 64U;             ///< Interrupt report capacity.

    // ── construction ─────────────────────────────────────────

    /// @brief Bind to the host stack that dispatches this driver's completions.
    /// @param host Host stack; must outlive this driver.
    /// @param config Bring-up options.
    explicit hid_host(host::host_stack_core& host, hid_host_config config = {}) noexcept;

    hid_host(const hid_host&) = delete;
    hid_host& operator=(const hid_host&) = delete;

    // ── configuration ────────────────────────────────────────

    /// @brief Install or clear (nullptr) the report listener.
    /// @param listener Listener; must outlive this driver or be cleared first.
    void set_listener(hid_report_listener* listener) noexcept
    {
        m_listener = listener;
    }

    // ── class callbacks ──────────────────────────────────────

    /// @brief Discover the HID descriptor and interrupt endpoints, then start bring-up.
    /// @param binding HID interface and its temporary configuration descriptor.
    /// @return ok; unsupported for a non-HID interface; busy while already bound or draining;
    ///         malformed for a broken descriptor or missing Interrupt IN; or a submit error.
    [[nodiscard]] core::error on_bound(const host::interface_binding& binding) noexcept override;

    /// @brief Cancel outstanding control and interrupt requests.
    /// @param binding Interface being removed.
    void on_unbound(const host::interface_binding& binding) noexcept override;

    /// @brief Advance bring-up, deliver reports, and re-prime Interrupt IN.
    /// @param handle Completed request.
    /// @param status Controller completion status.
    /// @param actual_length Bytes moved.
    void on_transfer_complete(pal::hcd_transfer_handle handle, pal::hcd_transfer_status status,
                              uint32_t actual_length) noexcept override;

    // ── output ───────────────────────────────────────────────

    /// @brief Set boot keyboard LEDs (Appendix B.1 Output report, report ID 0).
    /// @param led_mask Combination of @ref k_led_num_lock, @ref k_led_caps_lock, ...
    /// @return As @ref send_output_report.
    [[nodiscard]] core::error set_keyboard_leds(uint8_t led_mask) noexcept;

    /// @brief Send an Output report via Interrupt OUT when present, else SET_REPORT on EP0.
    /// @param report_id Report ID, or 0 when the device declares none (prefixed when nonzero).
    /// @param data Report payload.
    /// @return ok; invalid_state unless running; busy while a previous output is in flight;
    ///         invalid_length when the report exceeds @ref k_max_report; or a submit error.
    [[nodiscard]] core::error send_output_report(uint8_t report_id,
                                                 std::span<const uint8_t> data) noexcept;

    // ── observers ────────────────────────────────────────────

    /// @brief Current phase.
    [[nodiscard]] hid_host_state state() const noexcept
    {
        return m_state;
    }

    /// @brief Whether Interrupt IN polling is active.
    [[nodiscard]] bool is_running() const noexcept
    {
        return m_state == hid_host_state::running;
    }

    /// @brief Personality of the bound interface.
    [[nodiscard]] hid_device_kind kind() const noexcept
    {
        return m_kind;
    }

    /// @brief Bound bInterfaceNumber.
    [[nodiscard]] uint8_t interface_number() const noexcept
    {
        return m_binding.interface_number;
    }

    /// @brief Interrupt IN endpoint address.
    [[nodiscard]] usb::endpoint_address in_endpoint() const noexcept
    {
        return m_in_endpoint;
    }

    /// @brief Whether an Interrupt OUT endpoint was discovered.
    [[nodiscard]] bool has_out_endpoint() const noexcept
    {
        return m_has_out;
    }

    /// @brief wDescriptorLength advertised by the HID descriptor (0 when absent).
    [[nodiscard]] uint16_t report_descriptor_length() const noexcept
    {
        return m_report_descriptor_length;
    }

    /// @brief Report descriptor bytes fetched during bring-up (empty when not fetched).
    [[nodiscard]] std::span<const uint8_t> report_descriptor() const noexcept
    {
        return std::span<const uint8_t>{m_report_descriptor}.first(m_report_descriptor_size);
    }

    /// @brief Whether @ref report_layout holds a successfully parsed descriptor.
    [[nodiscard]] bool has_report_layout() const noexcept
    {
        return m_layout_valid;
    }

    /// @brief Parsed field layout of the fetched report descriptor.
    [[nodiscard]] const parse_result& report_layout() const noexcept
    {
        return m_layout;
    }

    /// @brief Most recent boot keyboard report.
    [[nodiscard]] const boot_keyboard_report& last_keyboard_report() const noexcept
    {
        return m_last_keyboard;
    }

    /// @brief Most recent boot mouse report.
    [[nodiscard]] const boot_mouse_report& last_mouse_report() const noexcept
    {
        return m_last_mouse;
    }

    /// @brief Bytes of the most recent Interrupt IN report.
    [[nodiscard]] std::span<const uint8_t> last_report() const noexcept
    {
        return std::span<const uint8_t>{m_last_report}.first(m_last_report_size);
    }

    /// @brief Number of non-empty Interrupt IN reports received since bind.
    [[nodiscard]] uint32_t report_count() const noexcept
    {
        return m_report_count;
    }

    /// @brief Number of Output reports acknowledged by the device since bind.
    [[nodiscard]] uint32_t output_count() const noexcept
    {
        return m_output_count;
    }

    /// @brief Last asynchronous failure, or ok.
    [[nodiscard]] core::error last_error() const noexcept
    {
        return m_error;
    }

private:
    /// @brief One outstanding controller request.
    struct pipe
    {
        pal::hcd_transfer_handle handle{};
        bool inflight{false};
    };

    [[nodiscard]] core::error discover(const host::interface_binding& binding) noexcept;
    [[nodiscard]] core::error control(const usb::setup_packet& setup,
                                      std::span<uint8_t> data) noexcept;
    [[nodiscard]] core::error submit(pipe& slot, const pal::hcd_transfer_request& request) noexcept;
    [[nodiscard]] pal::hcd_transfer_request base_request() const noexcept;
    void start_bring_up() noexcept;
    void advance_bring_up(hid_host_state completed) noexcept;
    void start_running() noexcept;
    void prime_in() noexcept;
    void deliver(uint32_t length) noexcept;
    void on_control_complete(pal::hcd_transfer_status status, uint32_t actual_length) noexcept;
    void on_in_complete(pal::hcd_transfer_status status, uint32_t actual_length) noexcept;
    void cancel(pipe& slot) noexcept;
    void record(core::error error) noexcept;

    host::host_stack_core& m_host;
    hid_host_config m_config{};
    hid_report_listener* m_listener{nullptr};
    host::interface_binding m_binding{};
    hid_host_state m_state{hid_host_state::unbound};
    hid_device_kind m_kind{hid_device_kind::generic};
    usb::endpoint_address m_in_endpoint{};
    uint16_t m_in_mps{0U};
    uint8_t m_in_interval{0U};
    usb::endpoint_address m_out_endpoint{};
    uint16_t m_out_mps{0U};
    uint8_t m_out_interval{0U};
    bool m_has_out{false};
    bool m_bound{false};
    uint16_t m_report_descriptor_length{0U};
    pipe m_control{};
    pipe m_in{};
    pipe m_out{};
    bool m_control_is_output{false};
    usb::setup_packet m_setup{};
    std::array<uint8_t, k_max_report_descriptor> m_report_descriptor{};
    size_t m_report_descriptor_size{0U};
    parse_result m_layout{};
    bool m_layout_valid{false};
    std::array<uint8_t, k_max_report> m_in_buffer{};
    std::array<uint8_t, k_max_report + 1U> m_out_buffer{};
    std::array<uint8_t, k_max_report> m_last_report{};
    size_t m_last_report_size{0U};
    boot_keyboard_report m_last_keyboard{};
    boot_mouse_report m_last_mouse{};
    uint32_t m_report_count{0U};
    uint32_t m_output_count{0U};
    uint8_t m_in_errors{0U};
    core::error m_error{core::error::ok};
};

} // namespace iris::hid
