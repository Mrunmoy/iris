// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file rndis.cpp
/// @brief RNDIS message codecs and encapsulated command engine (USB-RNDIS-001).

#include "iris/class/rndis/rndis.hpp"

#include "iris/core/byte_order.hpp"

namespace iris::rndis
{
namespace
{

[[nodiscard]] core::error store_msg_type_length(std::span<uint8_t> out, const uint32_t type,
                                                const uint32_t length) noexcept
{
    if (out.size() < length)
    {
        return core::error::invalid_length;
    }
    (void)core::store_le32(out, 0U, type);
    (void)core::store_le32(out, 4U, length);
    return core::error::ok;
}

} // namespace

core::error packet_msg_header::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    (void)core::store_le32(out, 0U, message_type);
    (void)core::store_le32(out, 4U, message_length);
    (void)core::store_le32(out, 8U, data_offset);
    (void)core::store_le32(out, 12U, data_length);
    (void)core::store_le32(out, 16U, oob_data_offset);
    (void)core::store_le32(out, 20U, oob_data_length);
    (void)core::store_le32(out, 24U, num_oob_elements);
    (void)core::store_le32(out, 28U, per_packet_info_offset);
    (void)core::store_le32(out, 32U, per_packet_info_length);
    (void)core::store_le32(out, 36U, reserved0);
    (void)core::store_le32(out, 40U, reserved1);
    return core::error::ok;
}

core::result<packet_msg_header>
packet_msg_header::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    packet_msg_header out{};
    const auto type = core::load_le32(bytes, 0U);
    const auto length = core::load_le32(bytes, 4U);
    const auto data_off = core::load_le32(bytes, 8U);
    const auto data_len = core::load_le32(bytes, 12U);
    const auto oob_off = core::load_le32(bytes, 16U);
    const auto oob_len = core::load_le32(bytes, 20U);
    const auto num_oob = core::load_le32(bytes, 24U);
    const auto ppi_off = core::load_le32(bytes, 28U);
    const auto ppi_len = core::load_le32(bytes, 32U);
    const auto r0 = core::load_le32(bytes, 36U);
    const auto r1 = core::load_le32(bytes, 40U);
    if (!type.has_value() || !length.has_value() || !data_off.has_value() ||
        !data_len.has_value() || !oob_off.has_value() || !oob_len.has_value() ||
        !num_oob.has_value() || !ppi_off.has_value() || !ppi_len.has_value() || !r0.has_value() ||
        !r1.has_value())
    {
        return core::error::invalid_length;
    }
    if (type.value() != k_msg_packet)
    {
        return core::error::malformed;
    }
    out.message_type = type.value();
    out.message_length = length.value();
    out.data_offset = data_off.value();
    out.data_length = data_len.value();
    out.oob_data_offset = oob_off.value();
    out.oob_data_length = oob_len.value();
    out.num_oob_elements = num_oob.value();
    out.per_packet_info_offset = ppi_off.value();
    out.per_packet_info_length = ppi_len.value();
    out.reserved0 = r0.value();
    out.reserved1 = r1.value();
    return out;
}

core::error initialize_msg::encode(const std::span<uint8_t> out) const noexcept
{
    const auto err = store_msg_type_length(out, k_msg_initialize, k_size);
    if (err != core::error::ok)
    {
        return err;
    }
    (void)core::store_le32(out, 8U, request_id);
    (void)core::store_le32(out, 12U, major_version);
    (void)core::store_le32(out, 16U, minor_version);
    (void)core::store_le32(out, 20U, max_transfer_size);
    return core::error::ok;
}

core::result<initialize_msg> initialize_msg::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    const auto type = core::load_le32(bytes, 0U);
    const auto length = core::load_le32(bytes, 4U);
    const auto req = core::load_le32(bytes, 8U);
    const auto major = core::load_le32(bytes, 12U);
    const auto minor = core::load_le32(bytes, 16U);
    const auto max_xfer = core::load_le32(bytes, 20U);
    if (!type.has_value() || !length.has_value() || !req.has_value() || !major.has_value() ||
        !minor.has_value() || !max_xfer.has_value())
    {
        return core::error::invalid_length;
    }
    if (type.value() != k_msg_initialize || length.value() < k_size)
    {
        return core::error::malformed;
    }
    initialize_msg out{};
    out.request_id = req.value();
    out.major_version = major.value();
    out.minor_version = minor.value();
    out.max_transfer_size = max_xfer.value();
    return out;
}

core::error initialize_cmplt::encode(const std::span<uint8_t> out) const noexcept
{
    const auto err = store_msg_type_length(out, k_msg_initialize_cmplt, k_size);
    if (err != core::error::ok)
    {
        return err;
    }
    (void)core::store_le32(out, 8U, request_id);
    (void)core::store_le32(out, 12U, status);
    (void)core::store_le32(out, 16U, major_version);
    (void)core::store_le32(out, 20U, minor_version);
    (void)core::store_le32(out, 24U, device_flags);
    (void)core::store_le32(out, 28U, medium);
    (void)core::store_le32(out, 32U, max_packets_per_transfer);
    (void)core::store_le32(out, 36U, max_transfer_size);
    (void)core::store_le32(out, 40U, packet_alignment_factor);
    (void)core::store_le32(out, 44U, af_list_offset);
    (void)core::store_le32(out, 48U, af_list_size);
    return core::error::ok;
}

core::result<keepalive_msg> keepalive_msg::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    const auto type = core::load_le32(bytes, 0U);
    const auto length = core::load_le32(bytes, 4U);
    const auto req = core::load_le32(bytes, 8U);
    if (!type.has_value() || !length.has_value() || !req.has_value())
    {
        return core::error::invalid_length;
    }
    if (type.value() != k_msg_keepalive)
    {
        return core::error::malformed;
    }
    keepalive_msg out{};
    out.request_id = req.value();
    return out;
}

core::error keepalive_cmplt::encode(const std::span<uint8_t> out) const noexcept
{
    const auto err = store_msg_type_length(out, k_msg_keepalive_cmplt, k_size);
    if (err != core::error::ok)
    {
        return err;
    }
    (void)core::store_le32(out, 8U, request_id);
    (void)core::store_le32(out, 12U, status);
    return core::error::ok;
}

core::error reset_cmplt::encode(const std::span<uint8_t> out) const noexcept
{
    const auto err = store_msg_type_length(out, k_msg_reset_cmplt, k_size);
    if (err != core::error::ok)
    {
        return err;
    }
    (void)core::store_le32(out, 8U, status);
    (void)core::store_le32(out, 12U, addressing_reset);
    return core::error::ok;
}

core::result<size_t> build_packet_msg(const std::span<uint8_t> out,
                                      const std::span<const uint8_t> frame) noexcept
{
    const size_t total = k_packet_msg_header_size + frame.size();
    if (out.size() < total)
    {
        return core::error::invalid_length;
    }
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

core::result<size_t> parse_packet_msg(const std::span<const uint8_t> msg,
                                      const std::span<uint8_t> frame_out) noexcept
{
    const auto hdr = packet_msg_header::decode(msg);
    if (!hdr.has_value())
    {
        return hdr.err();
    }
    // Payload starts at DataOffset field (offset 8) + data_offset.
    const size_t payload_off = 8U + static_cast<size_t>(hdr.value().data_offset);
    const size_t payload_len = hdr.value().data_length;
    if (payload_off + payload_len > msg.size() || msg.size() < hdr.value().message_length)
    {
        return core::error::malformed;
    }
    if (frame_out.size() < payload_len)
    {
        return core::error::no_buffer;
    }
    for (size_t i = 0U; i < payload_len; ++i)
    {
        frame_out[i] = msg[payload_off + i];
    }
    return payload_len;
}

rndis_device::rndis_device(bridge::network_interface& net, const uint8_t interface_number) noexcept
    : m_net(net)
    , m_interface(interface_number)
{
}

core::error rndis_device::process_command(const std::span<const uint8_t> command) noexcept
{
    if (command.size() < 8U)
    {
        return core::error::invalid_length;
    }
    const auto type = core::load_le32(command, 0U);
    if (!type.has_value())
    {
        return core::error::invalid_length;
    }

    m_response_len = 0U;
    switch (type.value())
    {
        case k_msg_initialize:
        {
            const auto init = initialize_msg::decode(command);
            if (!init.has_value())
            {
                return init.err();
            }
            if (init.value().max_transfer_size != 0U)
            {
                m_max_transfer_size = init.value().max_transfer_size;
            }
            initialize_cmplt cmplt{};
            cmplt.request_id = init.value().request_id;
            cmplt.max_transfer_size = m_max_transfer_size;
            const auto err = cmplt.encode(m_response);
            if (err != core::error::ok)
            {
                return err;
            }
            m_response_len = initialize_cmplt::k_size;
            (void)m_net.link_up();
            return core::error::ok;
        }
        case k_msg_keepalive:
        {
            const auto ka = keepalive_msg::decode(command);
            if (!ka.has_value())
            {
                return ka.err();
            }
            keepalive_cmplt cmplt{};
            cmplt.request_id = ka.value().request_id;
            const auto err = cmplt.encode(m_response);
            if (err != core::error::ok)
            {
                return err;
            }
            m_response_len = keepalive_cmplt::k_size;
            return core::error::ok;
        }
        case k_msg_reset:
        {
            reset_cmplt cmplt{};
            const auto err = cmplt.encode(m_response);
            if (err != core::error::ok)
            {
                return err;
            }
            m_response_len = reset_cmplt::k_size;
            return core::error::ok;
        }
        case k_msg_halt:
            m_response_len = 0U;
            (void)m_net.link_down();
            return core::error::ok;
        default: return core::error::unsupported;
    }
}

core::result<size_t> rndis_device::handle_request(const usb::setup_packet& setup,
                                                  const std::span<uint8_t> data) noexcept
{
    constexpr uint8_t k_class_out = 0x21U;
    constexpr uint8_t k_class_in = 0xA1U;
    if (static_cast<uint8_t>(setup.w_index & 0xFFU) != m_interface)
    {
        return core::error::unsupported;
    }

    if (setup.bm_request_type == k_class_out && setup.b_request == k_send_encapsulated_command)
    {
        const auto err = process_command(data.first(
            data.size() < setup.w_length ? data.size() : static_cast<size_t>(setup.w_length)));
        if (err != core::error::ok)
        {
            return err;
        }
        return size_t{0U};
    }

    if (setup.bm_request_type == k_class_in && setup.b_request == k_get_encapsulated_response)
    {
        if (m_response_len == 0U)
        {
            return core::error::would_block;
        }
        const size_t n = data.size() < m_response_len ? data.size() : m_response_len;
        for (size_t i = 0U; i < n; ++i)
        {
            data[i] = m_response[i];
        }
        m_response_len = 0U;
        return n;
    }

    return core::error::unsupported;
}

} // namespace iris::rndis
