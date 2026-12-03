// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file dfu.cpp
/// @brief DFU descriptors and 11-state request FSM (USB-DFU-001/002).

#include "iris/class/dfu/dfu.hpp"

#include "iris/core/byte_order.hpp"

#include <algorithm>

namespace iris::dfu
{

// ── file-local ───────────────────────────────────────────────

namespace
{

constexpr uint8_t k_class_out = 0x21U;
constexpr uint8_t k_class_in = 0xA1U;

/// Direction each DFU request must use (Table 3.2); anything else is a protocol error.
[[nodiscard]] bool direction_valid(const uint8_t request, const uint8_t bm_request_type) noexcept
{
    switch (request)
    {
        case k_request_upload:
        case k_request_get_status:
        case k_request_get_state: return bm_request_type == k_class_in;
        default: return bm_request_type == k_class_out;
    }
}

} // namespace

// ── wire codecs ──────────────────────────────────────────────

core::error functional_descriptor::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    if ((bm_attributes & k_attr_reserved_mask) != 0U || bcd_dfu_version == 0U)
    {
        return core::error::invalid_argument;
    }
    out[0] = static_cast<uint8_t>(k_size);
    out[1] = k_descriptor_type_functional;
    out[2] = bm_attributes;
    core::error err = core::store_le16(out, 3U, w_detach_timeout);
    if (err != core::error::ok)
    {
        return err;
    }
    err = core::store_le16(out, 5U, w_transfer_size);
    if (err != core::error::ok)
    {
        return err;
    }
    return core::store_le16(out, 7U, bcd_dfu_version);
}

core::result<functional_descriptor>
functional_descriptor::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    if (bytes[0] != k_size || bytes[1] != k_descriptor_type_functional)
    {
        return core::error::malformed;
    }
    // Table 4.2: bmAttributes bits 7..4 are reserved and must be zero.
    if ((bytes[2] & k_attr_reserved_mask) != 0U)
    {
        return core::error::malformed;
    }
    const auto detach = core::load_le16(bytes, 3U);
    const auto xfer = core::load_le16(bytes, 5U);
    const auto bcd = core::load_le16(bytes, 7U);
    if (!detach.has_value() || !xfer.has_value() || !bcd.has_value())
    {
        return core::error::invalid_length;
    }
    if (bcd.value() == 0U)
    {
        return core::error::malformed;
    }
    functional_descriptor out{};
    out.bm_attributes = bytes[2];
    out.w_detach_timeout = detach.value();
    out.w_transfer_size = xfer.value();
    out.bcd_dfu_version = bcd.value();
    return out;
}

core::error status_response::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    out[0] = b_status;
    const uint32_t t = bw_poll_timeout & k_max_poll_timeout_ms;
    out[1] = static_cast<uint8_t>(t & 0xFFU);
    out[2] = static_cast<uint8_t>((t >> 8U) & 0xFFU);
    out[3] = static_cast<uint8_t>((t >> 16U) & 0xFFU);
    out[4] = b_state;
    out[5] = i_string;
    return core::error::ok;
}

core::result<status_response> status_response::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    status_response out{};
    out.b_status = bytes[0];
    out.bw_poll_timeout = static_cast<uint32_t>(bytes[1]) |
                          (static_cast<uint32_t>(bytes[2]) << 8U) |
                          (static_cast<uint32_t>(bytes[3]) << 16U);
    out.b_state = bytes[4];
    out.i_string = bytes[5];
    return out;
}

// ── device ───────────────────────────────────────────────────

dfu_device::dfu_device(const uint8_t interface_number, const functional_descriptor& desc,
                       const bool start_in_dfu_mode, firmware_store* store) noexcept
    : m_interface(interface_number)
    , m_desc(desc)
    , m_store(store)
    , m_state(start_in_dfu_mode ? dfu_state::dfu_idle : dfu_state::app_idle)
{
    // The EP0 buffer bounds what a single block can carry; advertise only what is enforced.
    if (m_desc.w_transfer_size > k_max_transfer)
    {
        m_desc.w_transfer_size = static_cast<uint16_t>(k_max_transfer);
    }
}

// ── configuration ────────────────────────────────────────────

void dfu_device::set_poll_timeout_ms(const uint32_t poll_ms) noexcept
{
    m_poll_timeout_ms = std::min(poll_ms, k_max_poll_timeout_ms);
}

// ── events ───────────────────────────────────────────────────

void dfu_device::on_usb_reset() noexcept
{
    if (m_state == dfu_state::app_idle)
    {
        return;
    }
    if (m_state == dfu_state::app_detach)
    {
        // A.2.2: reset while the detach window is open enters DFU mode.
        m_state = m_awaiting_reset_to_dfu ? dfu_state::dfu_idle : dfu_state::app_idle;
        m_status = dfu_status::ok;
        m_awaiting_reset_to_dfu = false;
        m_will_self_detach = false;
        return;
    }

    // A.2.3–A.2.11: every DFU-mode state reverts to the application only if it is valid.
    m_block_busy = false;
    m_manifest_busy = false;
    m_manifest_started = false;
    if (m_firmware_valid)
    {
        m_state = dfu_state::app_idle;
        m_status = dfu_status::ok;
    }
    else
    {
        enter_error(dfu_status::err_firmware);
    }
}

void dfu_device::tick(const uint32_t now_ms) noexcept
{
    m_now_ms = now_ms;

    // With bitWillDetach the device detaches itself; no detach timer runs (A.2.1).
    if (m_state == dfu_state::app_detach && m_awaiting_reset_to_dfu && !m_will_self_detach &&
        deadline_reached(m_detach_deadline_ms))
    {
        m_state = dfu_state::app_idle;
        m_awaiting_reset_to_dfu = false;
    }

    // A.2.5: poll timeout returns to dfuDNLOAD-SYNC; a still-busy block re-enters dfuDNBUSY on
    // the next GETSTATUS.
    if (m_state == dfu_state::dfu_dnbusy && deadline_reached(m_busy_deadline_ms))
    {
        m_state = dfu_state::dfu_dnload_sync;
    }

    // A.2.8: a tolerant device returns to dfuMANIFEST-SYNC, which reports dfuMANIFEST again
    // while still busy. A non-tolerant device only gives up the bus once manifestation is done.
    if (m_state == dfu_state::dfu_manifest && deadline_reached(m_busy_deadline_ms))
    {
        if (manifestation_tolerant())
        {
            m_state = dfu_state::dfu_manifest_sync;
        }
        else if (!m_manifest_busy)
        {
            m_state = dfu_state::dfu_manifest_wait_reset;
        }
    }
}

core::error dfu_device::begin_block_busy(const uint32_t poll_ms) noexcept
{
    if (m_state != dfu_state::dfu_dnload_sync)
    {
        return core::error::invalid_state;
    }
    m_block_busy = true;
    set_poll_timeout_ms(poll_ms);
    return core::error::ok;
}

void dfu_device::complete_block() noexcept
{
    m_block_busy = false;
}

void dfu_device::fail_block(const dfu_status st) noexcept
{
    m_block_busy = false;
    if (m_state == dfu_state::dfu_dnload_sync || m_state == dfu_state::dfu_dnbusy)
    {
        enter_error(st);
    }
}

void dfu_device::complete_manifestation() noexcept
{
    if (!m_manifest_busy ||
        (m_state != dfu_state::dfu_manifest && m_state != dfu_state::dfu_manifest_sync))
    {
        return;
    }
    finish_manifestation();
}

void dfu_device::fail_manifestation(const dfu_status st) noexcept
{
    if (m_state == dfu_state::dfu_manifest || m_state == dfu_state::dfu_manifest_sync)
    {
        enter_error(st);
    }
}

// ── private helpers ──────────────────────────────────────────

bool dfu_device::interface_matches(const usb::setup_packet& setup) const noexcept
{
    return static_cast<uint8_t>(setup.w_index & 0xFFU) == m_interface;
}

bool dfu_device::can_dnload() const noexcept
{
    return (m_desc.bm_attributes & k_attr_can_dnload) != 0U;
}

bool dfu_device::can_upload() const noexcept
{
    return (m_desc.bm_attributes & k_attr_can_upload) != 0U;
}

bool dfu_device::manifestation_tolerant() const noexcept
{
    return (m_desc.bm_attributes & k_attr_manifestation_tolerant) != 0U;
}

bool dfu_device::will_detach_attr() const noexcept
{
    return (m_desc.bm_attributes & k_attr_will_detach) != 0U;
}

bool dfu_device::deadline_reached(const uint32_t deadline_ms) const noexcept
{
    // Signed difference keeps the comparison correct across 32-bit millisecond wrap.
    return static_cast<int32_t>(m_now_ms - deadline_ms) >= 0;
}

uint32_t dfu_device::busy_poll_ms() const noexcept
{
    return m_poll_timeout_ms != 0U ? m_poll_timeout_ms : 1U;
}

void dfu_device::enter_error(const dfu_status st) noexcept
{
    m_status = st;
    m_state = dfu_state::dfu_error;
    m_block_busy = false;
    m_manifest_busy = false;
    m_manifest_started = false;
}

core::result<size_t> dfu_device::stall_error(const dfu_status st) noexcept
{
    switch (m_state)
    {
        case dfu_state::app_idle:
            // A.2.1: stall, stay in appIDLE.
            break;
        case dfu_state::app_detach:
            // A.2.2: any other request aborts the detach and returns to appIDLE.
            m_state = dfu_state::app_idle;
            m_awaiting_reset_to_dfu = false;
            m_will_self_detach = false;
            break;
        case dfu_state::dfu_manifest_wait_reset:
            // A.2.9: do nothing.
            break;
        case dfu_state::dfu_error:
            // A.2.11: stall, keep the original failure status for DFU_GETSTATUS.
            break;
        default: enter_error(st); break;
    }
    return core::error::stall;
}

void dfu_device::start_manifestation() noexcept
{
    m_manifest_started = true;
    if (m_store == nullptr)
    {
        finish_manifestation();
        return;
    }
    const core::error err = m_store->manifest();
    if (err == core::error::ok)
    {
        finish_manifestation();
    }
    else if (err != core::error::busy)
    {
        enter_error(dfu_status::err_prog);
    }
}

void dfu_device::finish_manifestation() noexcept
{
    m_manifest_busy = false;
    if (m_store != nullptr && m_store->verify() != core::error::ok)
    {
        enter_error(dfu_status::err_verify);
        return;
    }
    m_firmware_valid = true;
}

// ── request handlers ─────────────────────────────────────────

core::result<size_t> dfu_device::handle_detach(const usb::setup_packet& setup) noexcept
{
    if (m_state != dfu_state::app_idle)
    {
        return stall_error(dfu_status::err_stalledpkt);
    }
    const uint16_t timeout = std::min(setup.w_value, m_desc.w_detach_timeout);
    m_state = dfu_state::app_detach;
    m_status = dfu_status::ok;
    m_awaiting_reset_to_dfu = true;
    m_will_self_detach = will_detach_attr();
    if (!m_will_self_detach)
    {
        m_detach_deadline_ms = m_now_ms + timeout;
    }
    return size_t{0U};
}

core::result<size_t> dfu_device::handle_dnload(const usb::setup_packet& setup,
                                               const std::span<uint8_t> data) noexcept
{
    const uint16_t block = setup.w_value;
    const uint16_t length = setup.w_length;

    if (m_state == dfu_state::dfu_idle)
    {
        if (length == 0U || !can_dnload())
        {
            return stall_error(dfu_status::err_stalledpkt);
        }
    }
    else if (m_state == dfu_state::dfu_dnload_idle)
    {
        if (length == 0U)
        {
            if (!m_download_agrees_complete)
            {
                return stall_error(dfu_status::err_notdone);
            }
            m_state = dfu_state::dfu_manifest_sync;
            m_status = dfu_status::ok;
            m_manifest_busy = true;
            m_manifest_started = false;
            return size_t{0U};
        }
    }
    else
    {
        return stall_error(dfu_status::err_stalledpkt);
    }

    if (m_store == nullptr)
    {
        return stall_error(dfu_status::err_target);
    }
    if (length > m_desc.w_transfer_size || data.size() < length)
    {
        return stall_error(dfu_status::err_stalledpkt);
    }
    if (m_state == dfu_state::dfu_idle)
    {
        // The application image is about to be overwritten; it stays invalid until
        // manifestation and verification succeed.
        m_firmware_valid = false;
    }
    return write_block(block, data.first(length));
}

core::result<size_t> dfu_device::write_block(const uint16_t block,
                                             const std::span<const uint8_t> payload) noexcept
{
    const core::error err = m_store->write_block(block, payload);
    if (err == core::error::busy)
    {
        m_block_busy = true;
    }
    else if (err == core::error::ok)
    {
        m_block_busy = false;
    }
    else
    {
        enter_error(dfu_status::err_write);
        return core::error::stall;
    }
    m_state = dfu_state::dfu_dnload_sync;
    m_status = dfu_status::ok;
    return size_t{0U};
}

core::result<size_t> dfu_device::handle_upload(const usb::setup_packet& setup,
                                               const std::span<uint8_t> data) noexcept
{
    if (m_state != dfu_state::dfu_idle && m_state != dfu_state::dfu_upload_idle)
    {
        return stall_error(dfu_status::err_stalledpkt);
    }
    if (!can_upload())
    {
        return stall_error(dfu_status::err_stalledpkt);
    }
    if (m_store == nullptr)
    {
        return stall_error(dfu_status::err_target);
    }

    const uint16_t length = setup.w_length;
    if (length == 0U || length > m_desc.w_transfer_size)
    {
        return stall_error(dfu_status::err_stalledpkt);
    }
    const size_t requested = std::min(data.size(), static_cast<size_t>(length));
    if (requested == 0U)
    {
        return stall_error(dfu_status::err_stalledpkt);
    }

    const auto read = m_store->read_block(setup.w_value, data.first(requested));
    if (!read.has_value() || read.value() > requested)
    {
        return stall_error(dfu_status::err_unknown);
    }
    const size_t produced = read.value();

    // A.2.10: a short frame ends the upload.
    m_state = (produced < requested) ? dfu_state::dfu_idle : dfu_state::dfu_upload_idle;
    m_status = dfu_status::ok;
    return produced;
}

core::result<size_t> dfu_device::handle_get_status(const std::span<uint8_t> data) noexcept
{
    dfu_state next = m_state;
    uint32_t poll = 0U;

    switch (m_state)
    {
        case dfu_state::app_idle:
        case dfu_state::app_detach:
        case dfu_state::dfu_idle:
        case dfu_state::dfu_dnload_idle:
        case dfu_state::dfu_upload_idle:
        case dfu_state::dfu_error: break;

        case dfu_state::dfu_dnload_sync:
            if (m_block_busy)
            {
                next = dfu_state::dfu_dnbusy;
                poll = busy_poll_ms();
            }
            else
            {
                next = dfu_state::dfu_dnload_idle;
            }
            break;

        case dfu_state::dfu_manifest_sync:
            if (m_manifest_busy)
            {
                next = dfu_state::dfu_manifest;
                poll = busy_poll_ms();
            }
            else if (manifestation_tolerant())
            {
                next = dfu_state::dfu_idle;
            }
            else
            {
                next = dfu_state::dfu_manifest_wait_reset;
            }
            break;

        default: return stall_error(dfu_status::err_stalledpkt);
    }

    status_response resp{};
    resp.b_status = static_cast<uint8_t>(m_status);
    resp.bw_poll_timeout = poll;
    resp.b_state = static_cast<uint8_t>(next);
    const core::error enc = resp.encode(data);
    if (enc != core::error::ok)
    {
        return enc;
    }
    m_state = next;
    if (poll != 0U)
    {
        m_busy_deadline_ms = m_now_ms + poll;
    }
    if (next == dfu_state::dfu_manifest && !m_manifest_started)
    {
        start_manifestation();
    }
    return status_response::k_size;
}

core::result<size_t> dfu_device::handle_clr_status() noexcept
{
    if (m_state != dfu_state::dfu_error)
    {
        return stall_error(dfu_status::err_stalledpkt);
    }
    m_status = dfu_status::ok;
    m_state = dfu_state::dfu_idle;
    return size_t{0U};
}

core::result<size_t> dfu_device::handle_get_state(const std::span<uint8_t> data) noexcept
{
    if (data.empty())
    {
        return core::error::invalid_length;
    }
    data[0] = static_cast<uint8_t>(m_state);
    return size_t{1U};
}

core::result<size_t> dfu_device::handle_abort() noexcept
{
    switch (m_state)
    {
        case dfu_state::dfu_idle: return size_t{0U};
        case dfu_state::dfu_dnload_idle:
        case dfu_state::dfu_upload_idle:
            m_state = dfu_state::dfu_idle;
            m_status = dfu_status::ok;
            return size_t{0U};
        default: return stall_error(dfu_status::err_stalledpkt);
    }
}

// ── control requests ─────────────────────────────────────────

core::result<size_t> dfu_device::handle_request(const usb::setup_packet& setup,
                                                const std::span<uint8_t> data) noexcept
{
    if (!interface_matches(setup))
    {
        return core::error::unsupported;
    }
    if (setup.bm_request_type != k_class_out && setup.bm_request_type != k_class_in)
    {
        return core::error::unsupported;
    }

    // A.2.5 / A.2.8: any request while busy is a protocol error; A.2.9 ignores everything.
    if (m_state == dfu_state::dfu_dnbusy || m_state == dfu_state::dfu_manifest ||
        m_state == dfu_state::dfu_manifest_wait_reset)
    {
        return stall_error(dfu_status::err_stalledpkt);
    }

    if (!direction_valid(setup.b_request, setup.bm_request_type))
    {
        return stall_error(dfu_status::err_stalledpkt);
    }

    switch (setup.b_request)
    {
        case k_request_detach: return handle_detach(setup);
        case k_request_dnload: return handle_dnload(setup, data);
        case k_request_upload: return handle_upload(setup, data);
        case k_request_get_status: return handle_get_status(data);
        case k_request_clr_status: return handle_clr_status();
        case k_request_get_state: return handle_get_state(data);
        case k_request_abort: return handle_abort();
        default: return stall_error(dfu_status::err_stalledpkt);
    }
}

} // namespace iris::dfu
