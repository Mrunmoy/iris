// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file bot.cpp
/// @brief BOT CBW/CSW codecs and device state machine (USB-BOT-001..003).
/// @note Spec: USB-MSC-BOT-1.0 (`usbmassbulk_10.pdf`) Tables 3.1–3.2, 5.1–5.3, §6.2–§6.7.

#include "iris/class/msc/bot.hpp"

#include "iris/core/byte_order.hpp"

namespace iris::msc
{

core::error cbw::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_cbw_size)
    {
        return core::error::invalid_length;
    }
    (void)core::store_le32(out, 0U, d_cbw_signature);
    (void)core::store_le32(out, 4U, d_cbw_tag);
    (void)core::store_le32(out, 8U, d_cbw_data_transfer_length);
    out[12] = bm_cbw_flags;
    out[13] = b_cbw_lun;
    out[14] = b_cbw_cb_length;
    for (size_t i = 0U; i < cbwcb.size(); ++i)
    {
        out[15U + i] = cbwcb[i];
    }
    return core::error::ok;
}

core::result<cbw> cbw::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() != k_cbw_size)
    {
        return core::error::invalid_length;
    }
    const auto signature = core::load_le32(bytes, 0U);
    const auto tag = core::load_le32(bytes, 4U);
    const auto length = core::load_le32(bytes, 8U);
    if (!signature.has_value() || !tag.has_value() || !length.has_value())
    {
        return core::error::invalid_length;
    }
    cbw out{};
    out.d_cbw_signature = signature.value();
    out.d_cbw_tag = tag.value();
    out.d_cbw_data_transfer_length = length.value();
    out.bm_cbw_flags = bytes[12];
    out.b_cbw_lun = static_cast<uint8_t>(bytes[13] & 0x0FU);
    out.b_cbw_cb_length = static_cast<uint8_t>(bytes[14] & 0x1FU);
    for (size_t i = 0U; i < out.cbwcb.size(); ++i)
    {
        out.cbwcb[i] = bytes[15U + i];
    }
    return out;
}

core::error csw::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_csw_size)
    {
        return core::error::invalid_length;
    }
    (void)core::store_le32(out, 0U, d_csw_signature);
    (void)core::store_le32(out, 4U, d_csw_tag);
    (void)core::store_le32(out, 8U, d_csw_data_residue);
    out[12] = static_cast<uint8_t>(b_csw_status);
    return core::error::ok;
}

core::result<csw> csw::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() != k_csw_size)
    {
        return core::error::invalid_length;
    }
    const auto signature = core::load_le32(bytes, 0U);
    const auto tag = core::load_le32(bytes, 4U);
    const auto residue = core::load_le32(bytes, 8U);
    if (!signature.has_value() || !tag.has_value() || !residue.has_value())
    {
        return core::error::invalid_length;
    }
    csw out{};
    out.d_csw_signature = signature.value();
    out.d_csw_tag = tag.value();
    out.d_csw_data_residue = residue.value();
    out.b_csw_status = static_cast<csw_status>(bytes[12]);
    return out;
}

bot_device::bot_device(scsi_block_device& scsi, bot_endpoint_control& endpoints,
                       const uint8_t max_lun, const uint8_t interface_number) noexcept
    : m_scsi(scsi)
    , m_endpoints(endpoints)
    , m_max_lun(max_lun > 15U ? 15U : max_lun)
    , m_interface(interface_number)
{
}

core::result<size_t> bot_device::handle_request(const usb::setup_packet& setup,
                                                const std::span<uint8_t> data) noexcept
{
    // USB-BOT-001: Tables 3.1 / 3.2.
    if (setup.bm_request_type == k_bot_bm_request_type_out &&
        setup.b_request == k_bot_request_reset && setup.w_value == 0U && setup.w_length == 0U &&
        (setup.w_index & 0xFFU) == m_interface)
    {
        m_needs_reset = false;
        m_phase = phase::idle;
        m_data_length = 0U;
        m_data_offset = 0U;
        m_csw_ready = false;
        return size_t{0U};
    }
    if (setup.bm_request_type == k_bot_bm_request_type_in &&
        setup.b_request == k_bot_request_get_max_lun && setup.w_value == 0U &&
        setup.w_length == 1U && (setup.w_index & 0xFFU) == m_interface)
    {
        if (data.empty())
        {
            return core::error::invalid_length;
        }
        data[0] = m_max_lun;
        return size_t{1U};
    }
    return core::error::unsupported;
}

void bot_device::on_endpoint_halt_cleared(usb::endpoint_address /*address*/) noexcept
{
    // Reset recovery step (b)/(c): host clears HALT after Bulk-Only Reset (§5.3.4).
}

core::error bot_device::feed_bulk_out(const std::span<const uint8_t> bytes) noexcept
{
    if (m_needs_reset)
    {
        return core::error::invalid_state;
    }
    if (m_phase == phase::idle)
    {
        return accept_cbw(bytes);
    }
    if (m_phase == phase::data_out)
    {
        const uint32_t remaining = m_data_length - m_data_offset;
        if (bytes.size() > remaining)
        {
            prepare_csw(csw_status::phase_error, 0U);
            m_phase = phase::status;
            return core::error::babble;
        }
        for (size_t i = 0U; i < bytes.size(); ++i)
        {
            m_data[m_data_offset + static_cast<uint32_t>(i)] = bytes[i];
        }
        m_data_offset += static_cast<uint32_t>(bytes.size());
        if (m_data_offset >= m_data_length)
        {
            const scsi_command_result result =
                m_scsi.execute(std::span<const uint8_t>{m_cbw.cbwcb}.first(m_cbw.b_cbw_cb_length),
                               std::span<uint8_t>{m_data}.first(m_data_length));
            const uint32_t residue = m_cbw.d_cbw_data_transfer_length > m_data_length
                                         ? m_cbw.d_cbw_data_transfer_length - m_data_length
                                         : 0U;
            prepare_csw(result.success ? csw_status::passed : csw_status::failed, residue);
            m_phase = phase::status;
        }
        return core::error::ok;
    }
    return core::error::invalid_state;
}

core::result<size_t> bot_device::pull_bulk_in(const std::span<uint8_t> out) noexcept
{
    if (m_needs_reset)
    {
        return core::error::invalid_state;
    }
    if (m_phase == phase::data_in)
    {
        const uint32_t remaining = m_data_length - m_data_offset;
        const size_t n = out.size() < remaining ? out.size() : remaining;
        for (size_t i = 0U; i < n; ++i)
        {
            out[i] = m_data[m_data_offset + static_cast<uint32_t>(i)];
        }
        m_data_offset += static_cast<uint32_t>(n);
        if (m_data_offset >= m_data_length)
        {
            const uint32_t residue = m_cbw.d_cbw_data_transfer_length > m_data_length
                                         ? m_cbw.d_cbw_data_transfer_length - m_data_length
                                         : 0U;
            prepare_csw(csw_status::passed, residue);
            // If SCSI already failed, overwrite.
            if (m_csw.b_csw_status == csw_status::failed)
            {
                // keep failed
            }
            m_phase = phase::status;
        }
        return n;
    }
    if (m_phase == phase::status && m_csw_ready)
    {
        if (out.size() < k_csw_size)
        {
            return core::error::invalid_length;
        }
        const core::error err = m_csw.encode(out.first(k_csw_size));
        if (err != core::error::ok)
        {
            return err;
        }
        m_csw_ready = false;
        m_phase = phase::idle;
        return k_csw_size;
    }
    return core::error::invalid_state;
}

core::error bot_device::accept_cbw(const std::span<const uint8_t> bytes) noexcept
{
    // USB-BOT-002 §6.2.1: valid CBW is exactly 31 bytes with signature 43425355h.
    if (bytes.size() != k_cbw_size)
    {
        enter_needs_reset();
        return core::error::malformed;
    }
    const core::result<cbw> decoded = cbw::decode(bytes);
    if (!decoded.has_value() || decoded.value().d_cbw_signature != k_cbw_signature)
    {
        enter_needs_reset();
        return core::error::malformed;
    }
    m_cbw = decoded.value();
    // Meaningful CBW §6.2.2: reserved bits clear, LUN in range, CB length 1..16.
    if ((m_cbw.bm_cbw_flags & 0x3FU) != 0U || (bytes[13] & 0xF0U) != 0U ||
        (bytes[14] & 0xE0U) != 0U || m_cbw.b_cbw_lun > m_max_lun || m_cbw.b_cbw_cb_length < 1U ||
        m_cbw.b_cbw_cb_length > 16U)
    {
        // Response to non-meaningful CBW is unspecified; stall and require reset.
        enter_needs_reset();
        return core::error::malformed;
    }

    const uint32_t host_len = m_cbw.d_cbw_data_transfer_length;
    const bool host_in = m_cbw.data_in();

    if (host_len == 0U)
    {
        // Hn: execute with empty data buffer.
        const scsi_command_result result =
            m_scsi.execute(std::span<const uint8_t>{m_cbw.cbwcb}.first(m_cbw.b_cbw_cb_length), {});
        prepare_csw(result.success ? csw_status::passed : csw_status::failed, 0U);
        // If the device wanted data (Di/Do) but host said none → phase error (Hn/Di, Hn/Do).
        if (result.data_length != 0U)
        {
            prepare_csw(csw_status::phase_error, 0U);
        }
        m_phase = phase::status;
        return core::error::ok;
    }

    if (host_in)
    {
        // Hi: device produces data-in.
        std::span<uint8_t> buf{m_data};
        if (host_len < buf.size())
        {
            buf = buf.first(host_len);
        }
        const scsi_command_result result =
            m_scsi.execute(std::span<const uint8_t>{m_cbw.cbwcb}.first(m_cbw.b_cbw_cb_length), buf);
        if (!result.data_in && result.data_length == 0U && result.success)
        {
            // Hi/Dn: host expects IN, device has none → phase error / STALL IN.
            (void)m_endpoints.halt_bulk_in();
            prepare_csw(csw_status::phase_error, host_len);
            m_phase = phase::status;
            return core::error::ok;
        }
        m_data_length = result.data_length <= host_len ? result.data_length : host_len;
        if (!result.success)
        {
            prepare_csw(csw_status::failed,
                        host_len > m_data_length ? host_len - m_data_length : 0U);
        }
        m_data_offset = 0U;
        m_phase = phase::data_in;
        if (m_data_length == 0U)
        {
            if (!m_csw_ready)
            {
                prepare_csw(result.success ? csw_status::passed : csw_status::failed, host_len);
            }
            m_phase = phase::status;
        }
        return core::error::ok;
    }

    // Ho: accept data-out then execute.
    if (host_len > m_data.size())
    {
        prepare_csw(csw_status::phase_error, host_len);
        m_phase = phase::status;
        (void)m_endpoints.halt_bulk_out();
        return core::error::no_buffer;
    }
    m_data_length = host_len;
    m_data_offset = 0U;
    m_phase = phase::data_out;
    return core::error::ok;
}

void bot_device::prepare_csw(const csw_status status, const uint32_t residue) noexcept
{
    m_csw.d_csw_signature = k_csw_signature;
    m_csw.d_csw_tag = m_cbw.d_cbw_tag;
    m_csw.d_csw_data_residue = residue;
    m_csw.b_csw_status = status;
    m_csw_ready = true;
}

void bot_device::enter_needs_reset() noexcept
{
    m_needs_reset = true;
    m_phase = phase::idle;
    (void)m_endpoints.halt_bulk_in();
    (void)m_endpoints.halt_bulk_out();
}

} // namespace iris::msc
