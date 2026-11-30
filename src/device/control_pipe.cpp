// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/device/control_pipe.hpp"

#include "iris/core/error.hpp"
#include "iris/pal/device_controller.hpp"
#include "iris/usb/types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::device
{
namespace
{

// ── file-local ───────────────────────────────────────────────

[[nodiscard]] constexpr core::error first_error(const core::error first,
                                                const core::error second) noexcept
{
    return first != core::error::ok ? first : second;
}

} // namespace

// ── construction ─────────────────────────────────────────────

control_pipe::control_pipe(pal::device_controller& controller,
                           const std::span<uint8_t> buffer) noexcept
    : m_controller(controller)
    , m_buffer(buffer)
{
}

// ── transfer control ─────────────────────────────────────────

void control_pipe::abort() noexcept
{
    // USB-2.0 §5.5.5 (p.43): a SETUP before the previous transfer finished aborts it. The
    // controller completes the aborted stages as cancelled (DD-009); the pending flags stay
    // set until those completions arrive so the buffer is never handed out twice.
    m_stage = stage::idle;
    m_expected = 0U;
    m_received = 0U;
    m_zlp_pending = false;
}

core::error control_pipe::start_read(const size_t length, const uint16_t requested_length,
                                     const uint16_t max_packet_size) noexcept
{
    // USB-2.0 §9.3.5 (p.249): never return more than wLength.
    if (length > requested_length || length > m_buffer.size() || max_packet_size == 0U)
    {
        return core::error::invalid_argument;
    }
    if (m_in_pending || m_out_pending)
    {
        return core::error::busy;
    }
    // USB-2.0 §5.5.3 (p.39) and §8.5.3.2 (p.228): a Data stage shorter than wLength ends with
    // a short packet; when its length is a non-zero multiple of wMaxPacketSize that short
    // packet has to be an explicit zero-length packet. A zero-byte reply is itself one.
    m_zlp_pending = length != 0U && length < requested_length && (length % max_packet_size) == 0U;
    m_received = 0U;
    core::error err = submit(k_ep0_in, m_buffer.first(length));
    if (err != core::error::ok)
    {
        m_zlp_pending = false;
        return err;
    }
    m_stage = stage::data_in;
    // Prime the Status stage OUT now: the host may start it as soon as it has the data, and
    // that start also confirms delivery of the last IN (USB-2.0 §8.5.3.3, p.228).
    err = submit(k_ep0_out, m_buffer.first(0U));
    return err;
}

core::error control_pipe::start_write(const uint16_t length) noexcept
{
    if (length > m_buffer.size())
    {
        return core::error::no_buffer;
    }
    if (m_out_pending)
    {
        return core::error::busy;
    }
    m_expected = length;
    m_received = 0U;
    const core::error err = submit(k_ep0_out, m_buffer.first(length));
    if (err == core::error::ok)
    {
        m_stage = stage::data_out;
    }
    return err;
}

core::error control_pipe::start_status_in() noexcept
{
    if (m_in_pending)
    {
        return core::error::busy;
    }
    // USB-2.0 §8.5.3.1 Table 8-7 (p.227): a zero-length data packet reports completion.
    const core::error err = submit(k_ep0_in, m_buffer.first(0U));
    if (err == core::error::ok)
    {
        m_stage = stage::status_in;
    }
    return err;
}

core::error control_pipe::stall() noexcept
{
    // USB-2.0 §8.5.3.4 (p.228): protocol STALL on every IN or OUT until the next SETUP, which
    // the controller clears itself. Both directions are attempted even if one fails.
    m_stage = stage::stalled;
    m_zlp_pending = false;
    const core::error in_err = m_controller.stall_endpoint(k_ep0_in);
    const core::error out_err = m_controller.stall_endpoint(k_ep0_out);
    return first_error(in_err, out_err);
}

control_pipe::completion control_pipe::on_transfer_complete(const pal::dcd_event& event) noexcept
{
    if (event.type != pal::dcd_event_type::transfer_complete)
    {
        return {};
    }
    if (event.endpoint == k_ep0_in)
    {
        return on_in_complete(event);
    }
    if (event.endpoint == k_ep0_out)
    {
        return on_out_complete(event);
    }
    return {};
}

// ── internals ────────────────────────────────────────────────

core::error control_pipe::submit(const usb::endpoint_address address,
                                 const std::span<uint8_t> data) noexcept
{
    const core::error err = m_controller.submit_transfer(address, data);
    if (err == core::error::ok)
    {
        bool& pending = address == k_ep0_in ? m_in_pending : m_out_pending;
        pending = true;
    }
    return err;
}

control_pipe::completion control_pipe::on_in_complete(const pal::dcd_event& event) noexcept
{
    if (!m_in_pending)
    {
        return {};
    }
    m_in_pending = false;
    if (m_stage != stage::data_in && m_stage != stage::status_in)
    {
        // A stage abandoned by abort() or stall(); only its buffer ownership matters.
        return {};
    }
    if (event.status != pal::transfer_status::completed)
    {
        return fail(event.status);
    }
    if (m_stage == stage::status_in)
    {
        m_stage = stage::idle;
        return {outcome::completed, core::error::ok};
    }
    if (m_zlp_pending)
    {
        m_zlp_pending = false;
        const core::error err = submit(k_ep0_in, m_buffer.first(0U));
        if (err != core::error::ok)
        {
            return {outcome::aborted, first_error(err, stall())};
        }
        return {};
    }
    m_stage = stage::status_out;
    return {};
}

control_pipe::completion control_pipe::on_out_complete(const pal::dcd_event& event) noexcept
{
    if (!m_out_pending)
    {
        return {};
    }
    m_out_pending = false;
    const bool read_status = m_stage == stage::data_in || m_stage == stage::status_out;
    if (!read_status && m_stage != stage::data_out)
    {
        return {};
    }
    if (event.status != pal::transfer_status::completed)
    {
        return fail(event.status);
    }
    if (read_status)
    {
        m_stage = stage::idle;
        m_zlp_pending = false;
        return {outcome::completed, core::error::ok};
    }
    // USB-2.0 §9.3.5 (p.249): wLength is the exact amount the host sends; anything else is a
    // malformed transfer and is refused.
    if (event.actual_length != m_expected)
    {
        return {outcome::aborted, stall()};
    }
    m_received = m_expected;
    return {outcome::data_received, core::error::ok};
}

control_pipe::completion control_pipe::fail(const pal::transfer_status status) noexcept
{
    m_zlp_pending = false;
    if (status == pal::transfer_status::cancelled)
    {
        // Cancelled stages belong to a reset or a newer SETUP; nothing to answer.
        m_stage = stage::idle;
        return {outcome::aborted, core::error::ok};
    }
    return {outcome::aborted, stall()};
}

} // namespace iris::device
