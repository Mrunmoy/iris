// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file rndis.cpp
/// @brief RNDIS message codecs, control state machine, and data plane (USB-RNDIS-001).

#include "iris/class/rndis/rndis.hpp"

#include "iris/core/byte_order.hpp"

namespace iris::rndis
{
namespace
{

// ── file-local ───────────────────────────────────────────────

constexpr uint8_t k_class_out = 0x21U;
constexpr uint8_t k_class_in = 0xA1U;
constexpr size_t k_common_header_size = 8U;       // MessageType + MessageLength.
constexpr size_t k_request_id_offset = 8U;        // Info buffer offsets are relative to this.
constexpr size_t k_query_cmplt_header_size = 24U; // MS-RNDIS §2.2.10.
constexpr size_t k_set_cmplt_size = 16U;          // MS-RNDIS §2.2.11.
constexpr size_t k_indicate_status_size = 20U;    // MS-RNDIS §2.2.7, no StatusBuffer.
constexpr size_t k_halt_reset_min_size = 12U;     // MS-RNDIS §§2.2.3, 2.2.6.
constexpr size_t k_mac_size = 6U;
constexpr size_t k_min_frame_bytes = bridge::network_interface::k_ethernet_header_bytes;

[[nodiscard]] core::error store_words(const std::span<uint8_t> out, const size_t offset,
                                      const std::span<const uint32_t> words) noexcept
{
    for (size_t i = 0U; i < words.size(); ++i)
    {
        const auto err = core::store_le32(out, offset + (i * 4U), words[i]);
        if (err != core::error::ok)
        {
            return err;
        }
    }
    return core::error::ok;
}

[[nodiscard]] core::error load_words(const std::span<const uint8_t> bytes, const size_t offset,
                                     const std::span<uint32_t> words) noexcept
{
    for (size_t i = 0U; i < words.size(); ++i)
    {
        const auto value = core::load_le32(bytes, offset + (i * 4U));
        if (!value.has_value())
        {
            return value.err();
        }
        words[i] = value.value();
    }
    return core::error::ok;
}

[[nodiscard]] core::result<size_t> store_u32_info(const std::span<uint8_t> info,
                                                  const uint32_t value) noexcept
{
    const auto err = core::store_le32(info, 0U, value);
    if (err != core::error::ok)
    {
        return err;
    }
    return size_t{4U};
}

[[nodiscard]] core::result<size_t> copy_info(const std::span<uint8_t> info,
                                             const std::span<const uint8_t> src) noexcept
{
    if (info.size() < src.size())
    {
        return core::error::invalid_length;
    }
    for (size_t i = 0U; i < src.size(); ++i)
    {
        info[i] = src[i];
    }
    return src.size();
}

[[nodiscard]] constexpr size_t min_size(const size_t a, const size_t b) noexcept
{
    return a < b ? a : b;
}

} // namespace

// ── message codecs ───────────────────────────────────────────

core::error packet_msg_header::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    const std::array<uint32_t, 11U> words{
        message_type,           message_length,  data_offset,      data_length,
        oob_data_offset,        oob_data_length, num_oob_elements, per_packet_info_offset,
        per_packet_info_length, reserved0,       reserved1};
    return store_words(out, 0U, words);
}

core::result<packet_msg_header>
packet_msg_header::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    std::array<uint32_t, 11U> w{};
    const auto err = load_words(bytes, 0U, w);
    if (err != core::error::ok)
    {
        return err;
    }
    if (w[0] != k_msg_packet)
    {
        return core::error::malformed;
    }
    packet_msg_header out{};
    out.message_type = w[0];
    out.message_length = w[1];
    out.data_offset = w[2];
    out.data_length = w[3];
    out.oob_data_offset = w[4];
    out.oob_data_length = w[5];
    out.num_oob_elements = w[6];
    out.per_packet_info_offset = w[7];
    out.per_packet_info_length = w[8];
    out.reserved0 = w[9];
    out.reserved1 = w[10];
    return out;
}

core::error initialize_msg::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    const std::array<uint32_t, 6U> words{k_msg_initialize, static_cast<uint32_t>(k_size),
                                         request_id,       major_version,
                                         minor_version,    max_transfer_size};
    return store_words(out, 0U, words);
}

core::result<initialize_msg> initialize_msg::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    std::array<uint32_t, 6U> w{};
    const auto err = load_words(bytes, 0U, w);
    if (err != core::error::ok)
    {
        return err;
    }
    if (w[0] != k_msg_initialize || w[1] < k_size)
    {
        return core::error::malformed;
    }
    initialize_msg out{};
    out.request_id = w[2];
    out.major_version = w[3];
    out.minor_version = w[4];
    out.max_transfer_size = w[5];
    return out;
}

core::error initialize_cmplt::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    const std::array<uint32_t, 13U> words{k_msg_initialize_cmplt,
                                          static_cast<uint32_t>(k_size),
                                          request_id,
                                          status,
                                          major_version,
                                          minor_version,
                                          device_flags,
                                          medium,
                                          max_packets_per_transfer,
                                          max_transfer_size,
                                          packet_alignment_factor,
                                          af_list_offset,
                                          af_list_size};
    return store_words(out, 0U, words);
}

core::result<keepalive_msg> keepalive_msg::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    std::array<uint32_t, 3U> w{};
    const auto err = load_words(bytes, 0U, w);
    if (err != core::error::ok)
    {
        return err;
    }
    if (w[0] != k_msg_keepalive || w[1] < k_size)
    {
        return core::error::malformed;
    }
    keepalive_msg out{};
    out.request_id = w[2];
    return out;
}

core::error keepalive_cmplt::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    const std::array<uint32_t, 4U> words{k_msg_keepalive_cmplt, static_cast<uint32_t>(k_size),
                                         request_id, status};
    return store_words(out, 0U, words);
}

core::error reset_cmplt::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    const std::array<uint32_t, 4U> words{k_msg_reset_cmplt, static_cast<uint32_t>(k_size), status,
                                         addressing_reset};
    return store_words(out, 0U, words);
}

core::result<size_t> oid_request::encode(const std::span<uint8_t> out) const noexcept
{
    if (info.size() > out.size() || out.size() - info.size() < k_header_size)
    {
        return core::error::invalid_length;
    }
    const size_t total = k_header_size + info.size();
    const uint32_t info_offset =
        info.empty() ? 0U : static_cast<uint32_t>(k_header_size - k_request_id_offset);
    const std::array<uint32_t, 7U> words{
        message_type, static_cast<uint32_t>(total),       request_id,
        oid,          static_cast<uint32_t>(info.size()), info_offset,
        reserved};
    const auto err = store_words(out, 0U, words);
    if (err != core::error::ok)
    {
        return err;
    }
    for (size_t i = 0U; i < info.size(); ++i)
    {
        out[k_header_size + i] = info[i];
    }
    return total;
}

core::result<oid_request> oid_request::decode(const std::span<const uint8_t> bytes,
                                              const uint32_t expected_type) noexcept
{
    if (bytes.size() < k_header_size)
    {
        return core::error::invalid_length;
    }
    std::array<uint32_t, 7U> w{};
    const auto err = load_words(bytes, 0U, w);
    if (err != core::error::ok)
    {
        return err;
    }
    const uint32_t message_length = w[1];
    const uint32_t info_length = w[4];
    const uint32_t info_offset = w[5];
    if (w[0] != expected_type || message_length < k_header_size || message_length > bytes.size())
    {
        return core::error::malformed;
    }
    oid_request out{};
    out.message_type = w[0];
    out.request_id = w[2];
    out.oid = w[3];
    out.reserved = w[6];
    if (info_length != 0U)
    {
        // InformationBufferOffset counts from RequestID (MS-RNDIS §2.2.4); keep every
        // comparison subtraction-based so hostile values cannot wrap.
        const size_t usable = message_length - k_request_id_offset;
        if (info_offset < (k_header_size - k_request_id_offset) || info_offset > usable ||
            info_length > usable - info_offset)
        {
            return core::error::malformed;
        }
        out.info = bytes.subspan(k_request_id_offset + info_offset, info_length);
    }
    return out;
}

core::result<size_t> build_query_cmplt(const std::span<uint8_t> out, const uint32_t request_id,
                                       const uint32_t status,
                                       const std::span<const uint8_t> info) noexcept
{
    if (info.size() > out.size() || out.size() - info.size() < k_query_cmplt_header_size)
    {
        return core::error::invalid_length;
    }
    const size_t total = k_query_cmplt_header_size + info.size();
    const uint32_t info_offset =
        info.empty() ? 0U : static_cast<uint32_t>(k_query_cmplt_header_size - k_request_id_offset);
    const std::array<uint32_t, 6U> words{k_msg_query_cmplt,
                                         static_cast<uint32_t>(total),
                                         request_id,
                                         status,
                                         static_cast<uint32_t>(info.size()),
                                         info_offset};
    const auto err = store_words(out, 0U, words);
    if (err != core::error::ok)
    {
        return err;
    }
    for (size_t i = 0U; i < info.size(); ++i)
    {
        out[k_query_cmplt_header_size + i] = info[i];
    }
    return total;
}

core::result<size_t> build_set_cmplt(const std::span<uint8_t> out, const uint32_t request_id,
                                     const uint32_t status) noexcept
{
    const std::array<uint32_t, 4U> words{k_msg_set_cmplt, static_cast<uint32_t>(k_set_cmplt_size),
                                         request_id, status};
    const auto err = store_words(out, 0U, words);
    if (err != core::error::ok)
    {
        return err;
    }
    return k_set_cmplt_size;
}

core::result<size_t> build_indicate_status(const std::span<uint8_t> out,
                                           const uint32_t status) noexcept
{
    const std::array<uint32_t, 5U> words{
        k_msg_indicate_status, static_cast<uint32_t>(k_indicate_status_size), status, 0U, 0U};
    const auto err = store_words(out, 0U, words);
    if (err != core::error::ok)
    {
        return err;
    }
    return k_indicate_status_size;
}

// ── PACKET_MSG data ──────────────────────────────────────────

core::result<size_t> build_packet_msg(const std::span<uint8_t> out,
                                      const std::span<const uint8_t> frame) noexcept
{
    if (frame.size() > out.size() || out.size() - frame.size() < k_packet_msg_header_size)
    {
        return core::error::invalid_length;
    }
    const size_t total = k_packet_msg_header_size + frame.size();
    packet_msg_header hdr{};
    hdr.message_length = static_cast<uint32_t>(total);
    hdr.data_offset = k_packet_data_offset;
    hdr.data_length = static_cast<uint32_t>(frame.size());
    const auto err = hdr.encode(out);
    if (err != core::error::ok)
    {
        return err;
    }
    for (size_t i = 0U; i < frame.size(); ++i)
    {
        out[k_packet_msg_header_size + i] = frame[i];
    }
    return total;
}

core::result<std::span<const uint8_t>>
packet_msg_payload(const std::span<const uint8_t> msg) noexcept
{
    const auto hdr = packet_msg_header::decode(msg);
    if (!hdr.has_value())
    {
        return hdr.err();
    }
    // MS-RNDIS §2.2.14: DataOffset counts from the DataOffset field (byte 8). Every bound is
    // checked by subtraction from an already-validated quantity so nothing can wrap.
    const size_t message_length = hdr.value().message_length;
    const size_t data_offset = hdr.value().data_offset;
    const size_t data_length = hdr.value().data_length;
    if (message_length < k_packet_msg_header_size || message_length > msg.size())
    {
        return core::error::malformed;
    }
    if (data_offset < k_packet_data_offset || data_offset > message_length - k_data_offset_field)
    {
        return core::error::malformed;
    }
    if (data_length > message_length - k_data_offset_field - data_offset)
    {
        return core::error::malformed;
    }
    return msg.subspan(k_data_offset_field + data_offset, data_length);
}

core::result<size_t> parse_packet_msg(const std::span<const uint8_t> msg,
                                      const std::span<uint8_t> frame_out) noexcept
{
    const auto payload = packet_msg_payload(msg);
    if (!payload.has_value())
    {
        return payload.err();
    }
    const std::span<const uint8_t> data = payload.value();
    if (frame_out.size() < data.size())
    {
        return core::error::no_buffer;
    }
    for (size_t i = 0U; i < data.size(); ++i)
    {
        frame_out[i] = data[i];
    }
    return data.size();
}

// ── device: construction ─────────────────────────────────────

rndis_device::rndis_device(bridge::network_interface& net, const uint8_t interface_number) noexcept
    : m_net(net)
    , m_interface(interface_number)
    , m_device_max_transfer(static_cast<uint32_t>(k_packet_msg_header_size + net.max_frame_bytes()))
{
}

// ── device: control requests ─────────────────────────────────

core::result<size_t> rndis_device::handle_request(const usb::setup_packet& setup,
                                                  const std::span<uint8_t> data) noexcept
{
    if (static_cast<uint8_t>(setup.w_index & 0xFFU) != m_interface)
    {
        return core::error::unsupported;
    }

    if (setup.bm_request_type == k_class_out && setup.b_request == k_send_encapsulated_command)
    {
        const auto err =
            process_command(data.first(min_size(data.size(), static_cast<size_t>(setup.w_length))));
        if (err != core::error::ok)
        {
            return err;
        }
        return size_t{0U};
    }

    if (setup.bm_request_type == k_class_in && setup.b_request == k_get_encapsulated_response)
    {
        if (m_response_count == 0U)
        {
            // Established RNDIS convention: a single zero byte, not a STALL, when idle.
            if (data.empty())
            {
                return size_t{0U};
            }
            data[0] = 0x00U;
            return size_t{1U};
        }
        const response_slot& slot = m_responses[m_response_head];
        const size_t n = min_size(data.size(), slot.length);
        for (size_t i = 0U; i < n; ++i)
        {
            data[i] = slot.bytes[i];
        }
        m_responses[m_response_head].length = 0U;
        m_response_head = (m_response_head + 1U) % k_response_queue_depth;
        --m_response_count;
        return n;
    }

    return core::error::unsupported;
}

void rndis_device::on_configuration_changed(const uint8_t /*configuration_value*/) noexcept
{
    // A bus reset or SET_CONFIGURATION is the Halt transition (MS-RNDIS §3.2.1.2).
    if (m_state != rndis_state::uninitialized)
    {
        m_last_link_error = m_net.link_down();
    }
    reset_session();
    m_state = rndis_state::uninitialized;
    m_host_max_transfer = 0U;
    clear_responses();
}

// ── device: notifications ────────────────────────────────────

core::result<size_t> rndis_device::pop_response_available(const std::span<uint8_t> out) noexcept
{
    if (m_notifications_pending == 0U)
    {
        return core::error::would_block;
    }
    if (out.size() < k_notification_size)
    {
        return core::error::invalid_length;
    }
    out[0] = k_class_in;
    out[1] = k_notification_response_available;
    out[2] = 0x00U;
    out[3] = 0x00U;
    out[4] = m_interface;
    out[5] = 0x00U;
    out[6] = 0x00U;
    out[7] = 0x00U;
    --m_notifications_pending;
    return k_notification_size;
}

// ── device: link ─────────────────────────────────────────────

core::error rndis_device::set_media_connected(const bool connected) noexcept
{
    if (connected == m_media_connected)
    {
        return core::error::ok;
    }
    m_media_connected = connected;
    if (m_state == rndis_state::uninitialized)
    {
        return core::error::ok;
    }
    return indicate_status(connected ? k_status_media_connect : k_status_media_disconnect);
}

// ── device: data plane ───────────────────────────────────────

core::error rndis_device::feed_bulk_out(const std::span<const uint8_t> transfer) noexcept
{
    if (m_state != rndis_state::data_initialized)
    {
        return core::error::invalid_state;
    }
    if (transfer.size() > m_device_max_transfer)
    {
        return core::error::invalid_length;
    }
    const size_t max_frame = m_net.max_frame_bytes();
    size_t offset = 0U;
    // Each iteration consumes at least one 44-byte header, bounding the loop by the transfer.
    while (offset < transfer.size())
    {
        const std::span<const uint8_t> rest = transfer.subspan(offset);
        if (rest.size() < k_packet_msg_header_size)
        {
            // Hosts may pad a transfer to avoid a ZLP; anything else is a framing error.
            for (const uint8_t b : rest)
            {
                if (b != 0x00U)
                {
                    return core::error::malformed;
                }
            }
            return core::error::ok;
        }
        const auto payload = packet_msg_payload(rest);
        if (!payload.has_value())
        {
            return payload.err();
        }
        const std::span<const uint8_t> frame = payload.value();
        if (frame.size() < k_min_frame_bytes || frame.size() > max_frame)
        {
            return core::error::invalid_length;
        }
        const auto err = m_net.send_frame(frame);
        if (err != core::error::ok)
        {
            return err;
        }
        const auto length = core::load_le32(rest, 4U);
        if (!length.has_value())
        {
            return length.err();
        }
        offset += length.value();
    }
    return core::error::ok;
}

core::result<size_t> rndis_device::pull_bulk_in(const std::span<uint8_t> out) noexcept
{
    if (m_state != rndis_state::data_initialized)
    {
        return core::error::invalid_state;
    }
    const size_t limit = min_size(out.size(), static_cast<size_t>(m_host_max_transfer));
    if (limit <= k_packet_msg_header_size)
    {
        return core::error::no_buffer;
    }
    const size_t room = min_size(limit - k_packet_msg_header_size, m_net.max_frame_bytes());
    const std::span<uint8_t> payload = out.subspan(k_packet_msg_header_size, room);
    const auto received = m_net.poll_rx(payload);
    if (!received.has_value())
    {
        return received.err();
    }
    if (received.value() > room)
    {
        return core::error::overflow;
    }
    packet_msg_header hdr{};
    hdr.message_length = static_cast<uint32_t>(k_packet_msg_header_size + received.value());
    hdr.data_length = static_cast<uint32_t>(received.value());
    const auto err = hdr.encode(out);
    if (err != core::error::ok)
    {
        return err;
    }
    return k_packet_msg_header_size + received.value();
}

// ── device: private ──────────────────────────────────────────

core::error rndis_device::process_command(const std::span<const uint8_t> command) noexcept
{
    std::array<uint32_t, 2U> w{};
    if (command.size() < k_common_header_size || load_words(command, 0U, w) != core::error::ok)
    {
        if (m_state == rndis_state::uninitialized)
        {
            return core::error::invalid_length;
        }
        return indicate_status(k_status_invalid_data);
    }
    const uint32_t type = w[0];
    const uint32_t length = w[1];
    // MS-RNDIS §3.2.5: bound by MessageLength and the device's Effective Max Transfer Size.
    if (length < k_common_header_size || length > command.size() || length > m_device_max_transfer)
    {
        if (m_state == rndis_state::uninitialized)
        {
            return core::error::malformed;
        }
        return indicate_status(k_status_invalid_data);
    }
    const std::span<const uint8_t> msg = command.first(length);

    if (type == k_msg_initialize)
    {
        return handle_initialize(msg);
    }
    if (type == k_msg_halt)
    {
        return handle_halt(msg);
    }
    if (m_state == rndis_state::uninitialized)
    {
        return core::error::invalid_state;
    }
    switch (type)
    {
        case k_msg_query: return handle_query(msg);
        case k_msg_set: return handle_set(msg);
        case k_msg_reset: return handle_reset(msg);
        case k_msg_keepalive: return handle_keepalive(msg);
        // PACKET_MSG belongs on the data channel; everything else is unrecognised (§3.2.5).
        case k_msg_packet: return indicate_status(k_status_invalid_data);
        default: return indicate_status(k_status_not_supported);
    }
}

core::error rndis_device::handle_initialize(const std::span<const uint8_t> command) noexcept
{
    const auto init = initialize_msg::decode(command);
    if (!init.has_value())
    {
        if (m_state == rndis_state::uninitialized)
        {
            return init.err();
        }
        return indicate_status(k_status_invalid_data);
    }
    response_slot* slot = reserve_response();
    if (slot == nullptr)
    {
        return core::error::queue_full;
    }

    initialize_cmplt cmplt{};
    cmplt.request_id = init.value().request_id;
    cmplt.max_transfer_size = m_device_max_transfer;
    if (init.value().major_version != 1U || init.value().minor_version != 0U ||
        init.value().max_transfer_size < k_packet_msg_header_size)
    {
        cmplt.status = k_status_not_supported;
    }
    else
    {
        // Hosts re-send INITIALIZE after a driver reload without a bus reset; treat it as an
        // implicit Halt followed by Init_Succeeded so the session restarts from a clean slate.
        reset_session();
        const auto link = m_net.link_up();
        if (link != core::error::ok)
        {
            m_state = rndis_state::uninitialized;
            m_host_max_transfer = 0U;
            cmplt.status = k_status_failure;
        }
        else
        {
            m_state = rndis_state::initialized;
            m_host_max_transfer = init.value().max_transfer_size;
        }
    }
    const auto err = cmplt.encode(slot->bytes);
    if (err != core::error::ok)
    {
        return err;
    }
    commit_response(initialize_cmplt::k_size);
    return core::error::ok;
}

core::error rndis_device::handle_halt(const std::span<const uint8_t> command) noexcept
{
    if (command.size() < k_halt_reset_min_size)
    {
        if (m_state == rndis_state::uninitialized)
        {
            return core::error::malformed;
        }
        return indicate_status(k_status_invalid_data);
    }
    if (m_state == rndis_state::uninitialized)
    {
        return core::error::ok;
    }
    // HALT has no completion; drop queued responses the host will never fetch.
    reset_session();
    clear_responses();
    m_state = rndis_state::uninitialized;
    m_host_max_transfer = 0U;
    return m_net.link_down();
}

core::error rndis_device::handle_query(const std::span<const uint8_t> command) noexcept
{
    const auto req = oid_request::decode(command, k_msg_query);
    if (!req.has_value())
    {
        return indicate_status(k_status_invalid_data);
    }
    response_slot* slot = reserve_response();
    if (slot == nullptr)
    {
        return core::error::queue_full;
    }
    const std::span<uint8_t> info =
        std::span<uint8_t>(slot->bytes).subspan(k_query_cmplt_header_size);
    uint32_t status = k_status_success;
    const auto produced = query_oid(req.value().oid, info, status);
    if (!produced.has_value())
    {
        return produced.err();
    }
    // Build the header in place; the information buffer already sits at offset 24.
    const std::array<uint32_t, 6U> words{
        k_msg_query_cmplt,
        static_cast<uint32_t>(k_query_cmplt_header_size + produced.value()),
        req.value().request_id,
        status,
        static_cast<uint32_t>(produced.value()),
        produced.value() == 0U
            ? 0U
            : static_cast<uint32_t>(k_query_cmplt_header_size - k_request_id_offset)};
    const auto err = store_words(slot->bytes, 0U, words);
    if (err != core::error::ok)
    {
        return err;
    }
    commit_response(k_query_cmplt_header_size + produced.value());
    return core::error::ok;
}

core::error rndis_device::handle_set(const std::span<const uint8_t> command) noexcept
{
    const auto req = oid_request::decode(command, k_msg_set);
    if (!req.has_value())
    {
        return indicate_status(k_status_invalid_data);
    }
    response_slot* slot = reserve_response();
    if (slot == nullptr)
    {
        return core::error::queue_full;
    }
    // MS-RNDIS §2.2.5: a non-zero Reserved field MUST be treated as an error.
    const uint32_t status = req.value().reserved != 0U ? k_status_invalid_data
                                                       : set_oid(req.value().oid, req.value().info);
    const auto built = build_set_cmplt(slot->bytes, req.value().request_id, status);
    if (!built.has_value())
    {
        return built.err();
    }
    commit_response(built.value());
    return core::error::ok;
}

core::error rndis_device::handle_reset(const std::span<const uint8_t> command) noexcept
{
    if (command.size() < k_halt_reset_min_size)
    {
        return indicate_status(k_status_invalid_data);
    }
    // Reset discards in-flight responses, then returns to RNDIS_INITIALIZED with
    // AddressingReset=1 so the host re-sends its filter and multicast list.
    clear_responses();
    reset_session();
    m_state = rndis_state::initialized;
    response_slot* slot = reserve_response();
    if (slot == nullptr)
    {
        return core::error::queue_full;
    }
    const reset_cmplt cmplt{};
    const auto err = cmplt.encode(slot->bytes);
    if (err != core::error::ok)
    {
        return err;
    }
    commit_response(reset_cmplt::k_size);
    return core::error::ok;
}

core::error rndis_device::handle_keepalive(const std::span<const uint8_t> command) noexcept
{
    const auto ka = keepalive_msg::decode(command);
    if (!ka.has_value())
    {
        return indicate_status(k_status_invalid_data);
    }
    response_slot* slot = reserve_response();
    if (slot == nullptr)
    {
        return core::error::queue_full;
    }
    keepalive_cmplt cmplt{};
    cmplt.request_id = ka.value().request_id;
    const auto err = cmplt.encode(slot->bytes);
    if (err != core::error::ok)
    {
        return err;
    }
    commit_response(keepalive_cmplt::k_size);
    return core::error::ok;
}

core::error rndis_device::indicate_status(const uint32_t status) noexcept
{
    response_slot* slot = reserve_response();
    if (slot == nullptr)
    {
        return core::error::queue_full;
    }
    const auto built = build_indicate_status(slot->bytes, status);
    if (!built.has_value())
    {
        return built.err();
    }
    commit_response(built.value());
    return core::error::ok;
}

core::result<size_t> rndis_device::query_oid(const uint32_t oid, const std::span<uint8_t> info,
                                             uint32_t& status) const noexcept
{
    status = k_status_success;
    switch (oid)
    {
        case k_oid_gen_supported_list:
        {
            for (size_t i = 0U; i < k_supported_oids.size(); ++i)
            {
                const auto err = core::store_le32(info, i * 4U, k_supported_oids[i]);
                if (err != core::error::ok)
                {
                    return err;
                }
            }
            return k_supported_oids.size() * 4U;
        }
        case k_oid_gen_hardware_status: return store_u32_info(info, 0U); // NdisHardwareStatusReady
        case k_oid_gen_media_supported:
        case k_oid_gen_media_in_use: return store_u32_info(info, k_medium_802_3);
        case k_oid_gen_maximum_frame_size:
            return store_u32_info(info, static_cast<uint32_t>(m_net.mtu()));
        case k_oid_gen_link_speed: return store_u32_info(info, m_link_speed_100bps);
        case k_oid_gen_transmit_block_size:
        case k_oid_gen_receive_block_size:
            return store_u32_info(info, static_cast<uint32_t>(m_net.max_frame_bytes()));
        case k_oid_gen_vendor_id: return store_u32_info(info, k_vendor_id);
        case k_oid_gen_vendor_description: return copy_info(info, k_vendor_description);
        case k_oid_gen_current_packet_filter: return store_u32_info(info, m_packet_filter);
        case k_oid_gen_maximum_total_size: return store_u32_info(info, m_device_max_transfer);
        case k_oid_gen_media_connect_status:
            return store_u32_info(info, m_media_connected ? k_media_state_connected
                                                          : k_media_state_disconnected);
        case k_oid_802_3_permanent_address:
        case k_oid_802_3_current_address: return copy_info(info, m_net.mac_address());
        case k_oid_802_3_multicast_list:
        {
            for (size_t i = 0U; i < m_multicast_count; ++i)
            {
                const auto copied = copy_info(info.subspan(i * k_mac_size), m_multicast[i]);
                if (!copied.has_value())
                {
                    return copied.err();
                }
            }
            return m_multicast_count * k_mac_size;
        }
        case k_oid_802_3_maximum_list_size:
            return store_u32_info(info, static_cast<uint32_t>(k_max_multicast));
        case k_oid_802_3_rcv_error_alignment:
        case k_oid_802_3_xmit_one_collision:
        case k_oid_802_3_xmit_more_collisions: return store_u32_info(info, 0U);
        default:
            // Unknown OIDs complete with NOT_SUPPORTED instead of stalling EP0.
            status = k_status_not_supported;
            return size_t{0U};
    }
}

uint32_t rndis_device::set_oid(const uint32_t oid, const std::span<const uint8_t> info) noexcept
{
    switch (oid)
    {
        case k_oid_gen_current_packet_filter:
        {
            const auto filter = core::load_le32(info, 0U);
            if (info.size() != 4U || !filter.has_value())
            {
                return k_status_invalid_data;
            }
            m_packet_filter = filter.value();
            // Config_For_Data_Transfer_Succeeded (MS-RNDIS §3.2.1.2); a zero filter stops data.
            m_state =
                m_packet_filter != 0U ? rndis_state::data_initialized : rndis_state::initialized;
            return k_status_success;
        }
        case k_oid_802_3_multicast_list:
        {
            if ((info.size() % k_mac_size) != 0U || (info.size() / k_mac_size) > k_max_multicast)
            {
                return k_status_invalid_data;
            }
            m_multicast_count = info.size() / k_mac_size;
            for (size_t i = 0U; i < m_multicast_count; ++i)
            {
                for (size_t j = 0U; j < k_mac_size; ++j)
                {
                    m_multicast[i][j] = info[(i * k_mac_size) + j];
                }
            }
            return k_status_success;
        }
        default: return k_status_not_supported;
    }
}

rndis_device::response_slot* rndis_device::reserve_response() noexcept
{
    if (m_response_count >= k_response_queue_depth)
    {
        return nullptr;
    }
    response_slot* slot =
        &m_responses[(m_response_head + m_response_count) % k_response_queue_depth];
    slot->length = 0U;
    return slot;
}

void rndis_device::commit_response(const size_t length) noexcept
{
    m_responses[(m_response_head + m_response_count) % k_response_queue_depth].length = length;
    ++m_response_count;
    ++m_notifications_pending;
}

void rndis_device::clear_responses() noexcept
{
    for (response_slot& slot : m_responses)
    {
        slot.length = 0U;
    }
    m_response_head = 0U;
    m_response_count = 0U;
    m_notifications_pending = 0U;
}

void rndis_device::reset_session() noexcept
{
    m_packet_filter = 0U;
    m_multicast_count = 0U;
}

} // namespace iris::rndis
