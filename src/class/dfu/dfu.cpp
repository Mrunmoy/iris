// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file dfu.cpp
/// @brief DFU descriptors and 11-state request FSM (USB-DFU-001/002).

#include "iris/class/dfu/dfu.hpp"

#include "iris/core/byte_order.hpp"

#include <algorithm>

namespace iris::dfu
{
namespace
{

constexpr uint8_t k_class_out = 0x21U;
constexpr uint8_t k_class_in = 0xA1U;

} // namespace

core::error functional_descriptor::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    out[0] = static_cast<uint8_t>(k_size);
    out[1] = k_descriptor_type_functional;
    out[2] = bm_attributes;
    (void)core::store_le16(out, 3U, w_detach_timeout);
    (void)core::store_le16(out, 5U, w_transfer_size);
    (void)core::store_le16(out, 7U, bcd_dfu_version);
    return core::error::ok;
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
    const auto detach = core::load_le16(bytes, 3U);
    const auto xfer = core::load_le16(bytes, 5U);
    const auto bcd = core::load_le16(bytes, 7U);
    if (!detach.has_value() || !xfer.has_value() || !bcd.has_value())
    {
        return core::error::invalid_length;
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
    const uint32_t t = bw_poll_timeout & 0x00FFFFFFU;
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

dfu_device::dfu_device(const uint8_t interface_number, const functional_descriptor& desc,
                       const bool start_in_dfu_mode, firmware_store* store) noexcept
    : m_interface(interface_number)
    , m_desc(desc)
    , m_store(store)
    , m_state(start_in_dfu_mode ? dfu_state::dfu_idle : dfu_state::app_idle)
{
}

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

void dfu_device::enter_error(const dfu_status st) noexcept
{
    m_status = st;
    m_state = dfu_state::dfu_error;
    m_block_busy = false;
    m_manifest_busy = false;
}

core::result<size_t> dfu_device::stall_error(const dfu_status st) noexcept
{
    // appIDLE / appDETACH stay in application states on unexpected requests (Appendix A.2.1–A.2.2).
    if (m_state == dfu_state::app_idle || m_state == dfu_state::app_detach)
    {
        if (m_state == dfu_state::app_detach && st == dfu_status::err_stalledpkt)
        {
            m_state = dfu_state::app_idle;
            m_awaiting_reset_to_dfu = false;
        }
        return core::error::stall;
    }
    enter_error(st);
    return core::error::stall;
}

void dfu_device::on_usb_reset() noexcept
{
    if (m_state == dfu_state::app_detach && m_awaiting_reset_to_dfu)
    {
        m_state = dfu_state::dfu_idle;
        m_status = dfu_status::ok;
        m_awaiting_reset_to_dfu = false;
        m_will_self_detach = false;
        return;
    }

    if (m_state == dfu_state::app_idle || m_state == dfu_state::app_detach)
    {
        return;
    }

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
    if (m_state == dfu_state::app_detach && m_awaiting_reset_to_dfu)
    {
        if (now_ms >= m_detach_deadline_ms)
        {
            m_state = dfu_state::app_idle;
            m_awaiting_reset_to_dfu = false;
            m_will_self_detach = false;
        }
    }
    if (m_state == dfu_state::dfu_dnbusy && now_ms >= m_busy_deadline_ms)
    {
        m_state = dfu_state::dfu_dnload_sync;
        m_block_busy = false;
    }
    if (m_state == dfu_state::dfu_manifest && now_ms >= m_busy_deadline_ms)
    {
        m_manifest_busy = false;
        if (manifestation_tolerant())
        {
            m_state = dfu_state::dfu_manifest_sync;
        }
        else
        {
            m_state = dfu_state::dfu_manifest_wait_reset;
        }
    }
}

void dfu_device::complete_block() noexcept
{
    m_block_busy = false;
    if (m_state == dfu_state::dfu_dnbusy)
    {
        m_state = dfu_state::dfu_dnload_sync;
    }
}

void dfu_device::complete_manifestation() noexcept
{
    m_manifest_busy = false;
    if (m_state == dfu_state::dfu_manifest)
    {
        if (manifestation_tolerant())
        {
            m_state = dfu_state::dfu_manifest_sync;
        }
        else
        {
            m_state = dfu_state::dfu_manifest_wait_reset;
        }
    }
}

core::result<size_t> dfu_device::handle_detach(const usb::setup_packet& setup) noexcept
{
    if (m_state != dfu_state::app_idle)
    {
        return stall_error(dfu_status::err_stalledpkt);
    }
    uint16_t timeout = setup.w_value;
    if (timeout > m_desc.w_detach_timeout)
    {
        timeout = m_desc.w_detach_timeout;
    }
    m_state = dfu_state::app_detach;
    m_status = dfu_status::ok;
    if (will_detach_attr())
    {
        m_will_self_detach = true;
        m_awaiting_reset_to_dfu = true;
    }
    else
    {
        m_awaiting_reset_to_dfu = true;
        m_detach_deadline_ms = m_now_ms + timeout;
    }
    return 0U;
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
        if (length > m_desc.w_transfer_size || data.size() < length)
        {
            return stall_error(dfu_status::err_stalledpkt);
        }
        if (m_store != nullptr)
        {
            const core::error w = m_store->write_block(block, data.first(length));
            if (w != core::error::ok)
            {
                enter_error(dfu_status::err_write);
                return core::error::stall;
            }
        }
        m_block_busy = false; // Instant complete by default; tests may set busy via tick path.
        m_state = dfu_state::dfu_dnload_sync;
        m_status = dfu_status::ok;
        return 0U;
    }

    if (m_state == dfu_state::dfu_dnload_idle)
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
            return 0U;
        }
        if (length > m_desc.w_transfer_size || data.size() < length)
        {
            return stall_error(dfu_status::err_stalledpkt);
        }
        if (m_store != nullptr)
        {
            const core::error w = m_store->write_block(block, data.first(length));
            if (w != core::error::ok)
            {
                enter_error(dfu_status::err_write);
                return core::error::stall;
            }
        }
        m_block_busy = false;
        m_state = dfu_state::dfu_dnload_sync;
        m_status = dfu_status::ok;
        return 0U;
    }

    return stall_error(dfu_status::err_stalledpkt);
}

core::result<size_t> dfu_device::handle_upload(const usb::setup_packet& setup,
                                               const std::span<uint8_t> data) noexcept
{
    if (!can_upload())
    {
        return stall_error(dfu_status::err_stalledpkt);
    }
    if (m_state != dfu_state::dfu_idle && m_state != dfu_state::dfu_upload_idle)
    {
        return stall_error(dfu_status::err_stalledpkt);
    }

    const uint16_t block = setup.w_value;
    const uint16_t length = setup.w_length;
    if (length > m_desc.w_transfer_size)
    {
        return stall_error(dfu_status::err_stalledpkt);
    }

    size_t produced = 0U;
    if (m_store != nullptr)
    {
        const auto read = m_store->read_block(
            block, data.first(std::min(data.size(), static_cast<size_t>(length))));
        if (!read.has_value())
        {
            enter_error(dfu_status::err_unknown);
            return core::error::stall;
        }
        produced = read.value();
    }

    m_state = (produced < length) ? dfu_state::dfu_idle : dfu_state::dfu_upload_idle;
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
            // Optional in appIDLE; supported here. bwPollTimeout ignored.
            break;

        case dfu_state::dfu_idle:
        case dfu_state::dfu_dnload_idle:
        case dfu_state::dfu_upload_idle:
        case dfu_state::dfu_error: break;

        case dfu_state::dfu_dnload_sync:
            if (m_block_busy)
            {
                next = dfu_state::dfu_dnbusy;
                poll = m_poll_timeout_ms != 0U ? m_poll_timeout_ms : 1U;
                m_busy_deadline_ms = m_now_ms + poll;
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
                poll = m_poll_timeout_ms != 0U ? m_poll_timeout_ms : 1U;
                m_busy_deadline_ms = m_now_ms + poll;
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

        case dfu_state::dfu_dnbusy:
        case dfu_state::dfu_manifest:
        case dfu_state::dfu_manifest_wait_reset: return stall_error(dfu_status::err_stalledpkt);

        default: return stall_error(dfu_status::err_stalledpkt);
    }

    status_response resp{};
    resp.b_status = static_cast<uint8_t>(m_status);
    resp.bw_poll_timeout = poll;
    resp.b_state = static_cast<uint8_t>(next);
    resp.i_string = 0U;
    const core::error enc = resp.encode(data);
    if (enc != core::error::ok)
    {
        return enc;
    }
    m_state = next;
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
    return 0U;
}

core::result<size_t> dfu_device::handle_get_state(const std::span<uint8_t> data) noexcept
{
    // Allowed in most states; no state change (Appendix A).
    if (data.empty())
    {
        return core::error::invalid_length;
    }
    data[0] = static_cast<uint8_t>(m_state);
    return 1U;
}

core::result<size_t> dfu_device::handle_abort() noexcept
{
    switch (m_state)
    {
        case dfu_state::dfu_idle: return 0U;
        case dfu_state::dfu_dnload_idle:
        case dfu_state::dfu_upload_idle:
            m_state = dfu_state::dfu_idle;
            m_status = dfu_status::ok;
            return 0U;
        default: return stall_error(dfu_status::err_stalledpkt);
    }
}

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

    // dfuDNBUSY / dfuMANIFEST / dfuMANIFEST-WAIT-RESET: any DFU request stalls (Appendix A).
    if (m_state == dfu_state::dfu_dnbusy || m_state == dfu_state::dfu_manifest ||
        m_state == dfu_state::dfu_manifest_wait_reset)
    {
        if (m_state == dfu_state::dfu_manifest_wait_reset)
        {
            return core::error::stall;
        }
        return stall_error(dfu_status::err_stalledpkt);
    }

    switch (setup.b_request)
    {
        case k_request_detach:
            if (setup.bm_request_type != k_class_out)
            {
                return core::error::unsupported;
            }
            return handle_detach(setup);

        case k_request_dnload:
            if (setup.bm_request_type != k_class_out)
            {
                return core::error::unsupported;
            }
            return handle_dnload(setup, data);

        case k_request_upload:
            if (setup.bm_request_type != k_class_in)
            {
                return core::error::unsupported;
            }
            return handle_upload(setup, data);

        case k_request_get_status:
            if (setup.bm_request_type != k_class_in)
            {
                return core::error::unsupported;
            }
            return handle_get_status(data);

        case k_request_clr_status:
            if (setup.bm_request_type != k_class_out)
            {
                return core::error::unsupported;
            }
            return handle_clr_status();

        case k_request_get_state:
            if (setup.bm_request_type != k_class_in)
            {
                return core::error::unsupported;
            }
            return handle_get_state(data);

        case k_request_abort:
            if (setup.bm_request_type != k_class_out)
            {
                return core::error::unsupported;
            }
            return handle_abort();

        default: return stall_error(dfu_status::err_stalledpkt);
    }
}

} // namespace iris::dfu
