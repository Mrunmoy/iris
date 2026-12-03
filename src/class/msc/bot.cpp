// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file bot.cpp
/// @brief BOT CBW/CSW codecs and device state machine (USB-BOT-001..003).
/// @note Spec: USB-MSC-BOT-1.0 (`usbmassbulk_10.pdf`) Tables 3.1–3.2, 5.1–5.3, §5.3.4,
///       §6.2–§6.7.

#include "iris/class/msc/bot.hpp"

#include "iris/core/byte_order.hpp"

namespace iris::msc
{

// ── file-local ───────────────────────────────────────────────

namespace
{

constexpr uint8_t k_cbw_flags_reserved_mask = 0x7FU; // §5.1: bits 6..0 reserved/obsolete.
constexpr uint8_t k_cbw_lun_reserved_mask = 0xF0U;
constexpr uint8_t k_cbw_cb_length_reserved_mask = 0xE0U;
constexpr uint8_t k_cbw_max_cb_length = 16U;

[[nodiscard]] constexpr uint32_t min_u32(const uint32_t a, const uint32_t b) noexcept
{
    return a < b ? a : b;
}

[[nodiscard]] constexpr csw_status status_of(const bool success) noexcept
{
    return success ? csw_status::passed : csw_status::failed;
}

} // namespace

// ── codecs ───────────────────────────────────────────────────

core::error cbw::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_cbw_size)
    {
        return core::error::invalid_length;
    }
    core::error err = core::store_le32(out, 0U, d_cbw_signature);
    if (err == core::error::ok)
    {
        err = core::store_le32(out, 4U, d_cbw_tag);
    }
    if (err == core::error::ok)
    {
        err = core::store_le32(out, 8U, d_cbw_data_transfer_length);
    }
    if (err != core::error::ok)
    {
        return err;
    }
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
    const core::result<uint32_t> signature = core::load_le32(bytes, 0U);
    const core::result<uint32_t> tag = core::load_le32(bytes, 4U);
    const core::result<uint32_t> length = core::load_le32(bytes, 8U);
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
    core::error err = core::store_le32(out, 0U, d_csw_signature);
    if (err == core::error::ok)
    {
        err = core::store_le32(out, 4U, d_csw_tag);
    }
    if (err == core::error::ok)
    {
        err = core::store_le32(out, 8U, d_csw_data_residue);
    }
    if (err != core::error::ok)
    {
        return err;
    }
    out[12] = static_cast<uint8_t>(b_csw_status);
    return core::error::ok;
}

core::result<csw> csw::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() != k_csw_size)
    {
        return core::error::invalid_length;
    }
    const core::result<uint32_t> signature = core::load_le32(bytes, 0U);
    const core::result<uint32_t> tag = core::load_le32(bytes, 4U);
    const core::result<uint32_t> residue = core::load_le32(bytes, 8U);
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

// ── construction ─────────────────────────────────────────────

bot_device::bot_device(scsi_block_device& scsi, bot_endpoint_control& endpoints,
                       const uint8_t interface_number) noexcept
    : m_lun_count(1U)
    , m_endpoints(endpoints)
    , m_interface(interface_number)
{
    m_luns[0] = &scsi;
}

bot_device::bot_device(const std::span<scsi_block_device* const> luns,
                       bot_endpoint_control& endpoints, const uint8_t interface_number) noexcept
    : m_endpoints(endpoints)
    , m_interface(interface_number)
{
    // §3.2: LUNs are contiguous from 0; never alias several LUNs onto one engine.
    for (size_t i = 0U; i < luns.size() && i < m_luns.size(); ++i)
    {
        if (luns[i] == nullptr)
        {
            break;
        }
        m_luns[i] = luns[i];
        ++m_lun_count;
    }
}

// ── control requests ─────────────────────────────────────────

core::result<size_t> bot_device::handle_request(const usb::setup_packet& setup,
                                                const std::span<uint8_t> data) noexcept
{
    // §3.1 / §3.2: wIndex is the full 16-bit interface number; a non-zero high byte does
    // not address this interface.
    const bool addressed = setup.w_index == static_cast<uint16_t>(m_interface);
    if (addressed && setup.bm_request_type == k_bot_bm_request_type_out &&
        setup.b_request == k_bot_request_reset && setup.w_value == 0U && setup.w_length == 0U)
    {
        mass_storage_reset();
        return size_t{0U};
    }
    if (addressed && setup.bm_request_type == k_bot_bm_request_type_in &&
        setup.b_request == k_bot_request_get_max_lun && setup.w_value == 0U &&
        setup.w_length == 1U && m_lun_count != 0U)
    {
        if (data.empty())
        {
            return core::error::invalid_length;
        }
        data[0] = static_cast<uint8_t>(m_lun_count - 1U);
        return size_t{1U};
    }
    return core::error::unsupported;
}

// ── lifecycle notifications ──────────────────────────────────

void bot_device::on_configuration_changed(const uint8_t /*configuration_value*/) noexcept
{
    // SET_CONFIGURATION re-initialises the bulk endpoints (halt cleared, toggles reset).
    reset_transport();
}

void bot_device::on_bus_reset() noexcept
{
    reset_transport();
}

void bot_device::on_endpoint_halt_cleared(const usb::endpoint_address address) noexcept
{
    const bool is_in = address.dir() == usb::direction::in;
    if (m_state == bot_state::recovery_wait_reset)
    {
        // §6.6.1: the STALL is maintained until a Reset Recovery, which starts with the
        // Mass Storage Reset; a clear that arrives first is undone.
        const core::error err = is_in ? m_endpoints.halt_bulk_in() : m_endpoints.halt_bulk_out();
        if (err != core::error::ok)
        {
            m_last_error = err;
            if (is_in)
            {
                m_in_halted = false;
            }
            else
            {
                m_out_halted = false;
            }
        }
        return;
    }
    if (is_in)
    {
        m_in_halted = false;
        m_in_cleared = true;
    }
    else
    {
        m_out_halted = false;
        m_out_cleared = true;
    }
    // §5.3.4 (b)/(c): recovery completes only after both pipes are cleared.
    if (m_state == bot_state::recovery_wait_halt_clear && m_in_cleared && m_out_cleared)
    {
        m_state = bot_state::idle;
    }
}

void bot_device::on_transfer_complete(const pal::dcd_event& event) noexcept
{
    if (event.type != pal::dcd_event_type::transfer_complete ||
        event.endpoint.dir() != usb::direction::in ||
        event.status != pal::transfer_status::completed)
    {
        return;
    }
    core::error err = core::error::ok;
    if (m_state == bot_state::data_in && m_in_flight != 0U)
    {
        err = on_data_in_sent(event.actual_length);
    }
    else if (m_state == bot_state::csw_in_flight)
    {
        err = on_csw_sent();
    }
    if (err != core::error::ok)
    {
        m_last_error = err;
    }
}

// ── bulk data path ───────────────────────────────────────────

core::error bot_device::feed_bulk_out(const std::span<const uint8_t> bytes) noexcept
{
    switch (m_state)
    {
        case bot_state::recovery_wait_reset:
        case bot_state::recovery_wait_halt_clear: return core::error::stall;
        case bot_state::csw_in_flight:
            // §6.2.1: a CBW is valid once the CSW has been sent; the host only sends it after
            // receiving the CSW, so its arrival implies the IN completion.
            m_state = bot_state::idle;
            [[fallthrough]];
        case bot_state::idle:
            if (m_out_halted)
            {
                return core::error::stall;
            }
            return accept_cbw(bytes);
        case bot_state::data_out:
            if (m_out_halted)
            {
                return core::error::stall;
            }
            return consume_data_out(bytes);
        case bot_state::data_in:
        case bot_state::status:
            if (m_out_halted)
            {
                // Trailing Ho bytes after a case (9)/(10)/(11)/(13) STALL are discarded.
                return core::error::stall;
            }
            // §6.2.1: a CBW received before the CSW was sent is not valid.
            return enter_recovery(core::error::malformed);
    }
    return core::error::invalid_state;
}

core::result<size_t> bot_device::pull_bulk_in(const std::span<uint8_t> out) noexcept
{
    switch (m_state)
    {
        case bot_state::recovery_wait_reset:
        case bot_state::recovery_wait_halt_clear: return core::error::stall;
        case bot_state::data_in:
        {
            if (m_in_halted)
            {
                return core::error::stall;
            }
            if (m_in_flight != 0U)
            {
                return core::error::busy;
            }
            const uint32_t remaining = m_xfer_length - m_xfer_done;
            uint32_t chunk = out.size() < remaining ? static_cast<uint32_t>(out.size()) : remaining;
            if (chunk < remaining)
            {
                chunk -= chunk % m_scsi->transfer_granularity();
            }
            if (chunk == 0U)
            {
                return core::error::invalid_length;
            }
            const core::error err = m_scsi->read_chunk(m_xfer_done, out.first(chunk));
            if (err != core::error::ok)
            {
                // §6.7.2 (4)/(5): end the data phase early, STALL, report the residue.
                m_command_failed = true;
                const core::error finished = finish_data_in();
                if (finished != core::error::ok)
                {
                    return finished;
                }
                return core::error::stall;
            }
            m_in_flight = chunk;
            return size_t{chunk};
        }
        case bot_state::status:
        {
            if (m_in_halted)
            {
                return core::error::stall;
            }
            if (out.size() < k_csw_size)
            {
                return core::error::invalid_length;
            }
            const core::error err = m_csw.encode(out.first(k_csw_size));
            if (err != core::error::ok)
            {
                return err;
            }
            m_state = bot_state::csw_in_flight;
            return k_csw_size;
        }
        case bot_state::csw_in_flight: return core::error::busy;
        case bot_state::idle:
        case bot_state::data_out: return core::error::invalid_state;
    }
    return core::error::invalid_state;
}

core::error bot_device::on_data_in_sent(const size_t bytes) noexcept
{
    if (m_state != bot_state::data_in || m_in_flight == 0U)
    {
        return core::error::invalid_state;
    }
    const uint32_t sent = bytes < m_in_flight ? static_cast<uint32_t>(bytes) : m_in_flight;
    m_xfer_done += sent;
    m_in_flight = 0U;
    if (m_xfer_done >= m_xfer_length)
    {
        return finish_data_in();
    }
    return core::error::ok;
}

core::error bot_device::on_csw_sent() noexcept
{
    if (m_state != bot_state::csw_in_flight)
    {
        return core::error::invalid_state;
    }
    m_state = bot_state::idle;
    return core::error::ok;
}

// ── command dispatch ─────────────────────────────────────────

core::error bot_device::accept_cbw(const std::span<const uint8_t> bytes) noexcept
{
    // §6.2.1 valid CBW: 31 bytes, signature 43425355h.
    if (bytes.size() != k_cbw_size)
    {
        return enter_recovery(core::error::malformed);
    }
    const core::result<cbw> decoded = cbw::decode(bytes);
    if (!decoded.has_value() || decoded.value().d_cbw_signature != k_cbw_signature)
    {
        return enter_recovery(core::error::malformed);
    }
    const cbw& command = decoded.value();
    // §6.2.2 meaningful CBW: no reserved bits, supported LUN, CB length 1..16.
    if ((command.bm_cbw_flags & k_cbw_flags_reserved_mask) != 0U ||
        (bytes[13] & k_cbw_lun_reserved_mask) != 0U ||
        (bytes[14] & k_cbw_cb_length_reserved_mask) != 0U || command.b_cbw_lun >= m_lun_count ||
        command.b_cbw_cb_length == 0U || command.b_cbw_cb_length > k_cbw_max_cb_length)
    {
        return enter_recovery(core::error::malformed);
    }

    clear_command();
    m_cbw = command;
    m_scsi = m_luns[m_cbw.b_cbw_lun];
    m_host_length = m_cbw.d_cbw_data_transfer_length;

    const std::span<const uint8_t> cdb =
        std::span<const uint8_t>{m_cbw.cbwcb}.first(m_cbw.b_cbw_cb_length);
    // §6.7: resolve the thirteen cases from the side-effect-free plan before anything runs.
    const scsi_command_plan planned = m_scsi->plan(cdb);

    if (m_host_length == 0U)
    {
        // §6.7.1 — Hn (direction bit ignored).
        if (planned.direction == scsi_command_plan::data_dir::none)
        {
            // Case (1) Hn = Dn.
            const scsi_command_result result = m_scsi->begin(cdb);
            return complete(status_of(result.success), 0U);
        }
        // Cases (2) Hn < Di, (3) Hn < Do: nothing executed, nothing transferred.
        return complete(csw_status::phase_error, 0U);
    }
    if (m_cbw.data_in())
    {
        return dispatch_data_in(planned, cdb);
    }
    return dispatch_data_out(planned, cdb);
}

core::error bot_device::dispatch_data_in(const scsi_command_plan& planned,
                                         const std::span<const uint8_t> cdb) noexcept
{
    // §6.7.2 — Hi.
    if (planned.direction == scsi_command_plan::data_dir::none)
    {
        // Case (4) Hi > Dn: attempt the command, STALL IN, residue = Hi.
        const scsi_command_result result = m_scsi->begin(cdb);
        const core::error err = stall_in();
        if (err != core::error::ok)
        {
            return err;
        }
        return complete(status_of(result.success), m_host_length);
    }
    if (planned.direction == scsi_command_plan::data_dir::out ||
        planned.device_length > m_host_length)
    {
        // Case (8) Hi <> Do, case (7) Hi < Di: STALL IN without sending any data.
        const core::error err = stall_in();
        if (err != core::error::ok)
        {
            return err;
        }
        return complete(csw_status::phase_error, m_host_length);
    }
    // Cases (5) Hi > Di, (6) Hi = Di.
    const scsi_command_result result = m_scsi->begin(cdb);
    if (!result.success || result.data_length != planned.device_length)
    {
        const core::error err = stall_in();
        if (err != core::error::ok)
        {
            return err;
        }
        return complete(csw_status::failed, m_host_length);
    }
    m_xfer_length = planned.device_length;
    m_state = bot_state::data_in;
    return core::error::ok;
}

core::error bot_device::dispatch_data_out(const scsi_command_plan& planned,
                                          const std::span<const uint8_t> cdb) noexcept
{
    // §6.7.3 — Ho.
    if (planned.direction == scsi_command_plan::data_dir::none)
    {
        // Case (9) Ho > Dn: STALL OUT, attempt the command, residue = Ho.
        const core::error err = stall_out();
        if (err != core::error::ok)
        {
            return err;
        }
        const scsi_command_result result = m_scsi->begin(cdb);
        return complete(status_of(result.success), m_host_length);
    }
    if (planned.direction == scsi_command_plan::data_dir::in ||
        planned.device_length > m_host_length)
    {
        // Case (10) Ho <> Di, case (13) Ho < Do: STALL OUT before any storage write.
        const core::error err = stall_out();
        if (err != core::error::ok)
        {
            return err;
        }
        return complete(csw_status::phase_error, m_host_length);
    }
    // Cases (11) Ho > Do, (12) Ho = Do.
    const scsi_command_result result = m_scsi->begin(cdb);
    const uint32_t granularity = m_scsi->transfer_granularity();
    const uint32_t capacity = static_cast<uint32_t>(k_bot_staging_bytes) -
                              (static_cast<uint32_t>(k_bot_staging_bytes) % granularity);
    if (!result.success || capacity == 0U)
    {
        // Blocks larger than the staging buffer cannot be streamed; fail without writing.
        const core::error err = stall_out();
        if (err != core::error::ok)
        {
            return err;
        }
        return complete(csw_status::failed, m_host_length);
    }
    m_chunk_capacity = capacity;
    m_xfer_length = planned.device_length;
    m_state = bot_state::data_out;
    return core::error::ok;
}

core::error bot_device::consume_data_out(const std::span<const uint8_t> bytes) noexcept
{
    size_t pos = 0U;
    while (pos < bytes.size() && m_received < m_host_length)
    {
        const uint32_t host_remaining = m_host_length - m_received;
        const uint32_t input_remaining = static_cast<uint32_t>(
            (bytes.size() - pos) < host_remaining ? (bytes.size() - pos) : host_remaining);
        if (m_xfer_done >= m_xfer_length)
        {
            // Case (11): bytes beyond Do are received but not processed.
            m_received += input_remaining;
            break;
        }
        const uint32_t target = min_u32(m_chunk_capacity, m_xfer_length - m_xfer_done);
        const uint32_t take = min_u32(target - m_staged, input_remaining);
        for (uint32_t i = 0U; i < take; ++i)
        {
            m_staging[m_staged + i] = bytes[pos + i];
        }
        m_staged += take;
        m_received += take;
        pos += take;
        if (m_staged == target)
        {
            const core::error err =
                m_scsi->write_chunk(m_xfer_done, std::span<const uint8_t>{m_staging}.first(target));
            m_staged = 0U;
            if (err != core::error::ok)
            {
                m_command_failed = true;
                return finish_data_out();
            }
            m_xfer_done += target;
        }
    }
    if (m_xfer_done >= m_xfer_length || m_received >= m_host_length)
    {
        return finish_data_out();
    }
    return core::error::ok;
}

core::error bot_device::finish_data_in() noexcept
{
    // Cases (5)/(6): residue = Hi - relevant data sent; STALL when the host gets less.
    const uint32_t residue = m_host_length - m_xfer_done;
    if (residue != 0U)
    {
        const core::error err = stall_in();
        if (err != core::error::ok)
        {
            return err;
        }
    }
    return complete(m_command_failed ? csw_status::failed : csw_status::passed, residue);
}

core::error bot_device::finish_data_out() noexcept
{
    // Cases (11)/(12): residue = Ho - bytes actually processed; end early with a STALL
    // when the host still has data to send.
    const uint32_t residue = m_host_length - m_xfer_done;
    if (m_received < m_host_length)
    {
        const core::error err = stall_out();
        if (err != core::error::ok)
        {
            return err;
        }
    }
    return complete(m_command_failed ? csw_status::failed : csw_status::passed, residue);
}

// ── halts and recovery ───────────────────────────────────────

core::error bot_device::stall_in() noexcept
{
    const core::error err = m_endpoints.halt_bulk_in();
    if (err != core::error::ok)
    {
        // §6.6.2: without a working STALL the only reliable recovery is a reset.
        return enter_recovery(err);
    }
    m_in_halted = true;
    return core::error::ok;
}

core::error bot_device::stall_out() noexcept
{
    const core::error err = m_endpoints.halt_bulk_out();
    if (err != core::error::ok)
    {
        return enter_recovery(err);
    }
    m_out_halted = true;
    return core::error::ok;
}

core::error bot_device::halt_both() noexcept
{
    const core::error in_err = m_endpoints.halt_bulk_in();
    if (in_err == core::error::ok)
    {
        m_in_halted = true;
    }
    const core::error out_err = m_endpoints.halt_bulk_out();
    if (out_err == core::error::ok)
    {
        m_out_halted = true;
    }
    return in_err != core::error::ok ? in_err : out_err;
}

core::error bot_device::enter_recovery(const core::error cause) noexcept
{
    // §6.6.1: STALL Bulk-IN and Bulk-OUT and hold that state until Reset Recovery.
    clear_command();
    m_state = bot_state::recovery_wait_reset;
    m_in_cleared = false;
    m_out_cleared = false;
    const core::error halt_err = halt_both();
    if (halt_err != core::error::ok)
    {
        m_last_error = halt_err;
        return halt_err;
    }
    m_last_error = cause;
    return cause;
}

core::error bot_device::complete(const csw_status status, const uint32_t residue) noexcept
{
    m_csw.d_csw_signature = k_csw_signature;
    m_csw.d_csw_tag = m_cbw.d_cbw_tag; // §6.2: tag is only echoed.
    m_csw.d_csw_data_residue = residue;
    m_csw.b_csw_status = status;
    m_state = bot_state::status;
    return core::error::ok;
}

void bot_device::mass_storage_reset() noexcept
{
    // §3.1: ready for the next CBW, but endpoint STALL conditions are preserved.
    clear_command();
    if (m_state == bot_state::recovery_wait_reset || m_state == bot_state::recovery_wait_halt_clear)
    {
        m_state = bot_state::recovery_wait_halt_clear;
        m_in_cleared = false;
        m_out_cleared = false;
        return;
    }
    m_state = bot_state::idle;
}

void bot_device::reset_transport() noexcept
{
    clear_command();
    m_state = bot_state::idle;
    m_in_halted = false;
    m_out_halted = false;
    m_in_cleared = false;
    m_out_cleared = false;
}

void bot_device::clear_command() noexcept
{
    m_command_failed = false;
    m_host_length = 0U;
    m_xfer_length = 0U;
    m_xfer_done = 0U;
    m_received = 0U;
    m_in_flight = 0U;
    m_chunk_capacity = 0U;
    m_staged = 0U;
}

} // namespace iris::msc
