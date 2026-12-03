// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_dfu.cpp
/// @brief DFU descriptors and 11-state FSM requests (USB-DFU-001/002, Appendix A).

#include "iris/class/dfu/dfu.hpp"
#include "iris/core/error.hpp"
#include "iris/usb/types.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <span>

using iris::core::error;
using iris::dfu::dfu_device;
using iris::dfu::dfu_state;
using iris::dfu::dfu_status;
using iris::dfu::firmware_store;
using iris::dfu::functional_descriptor;
using iris::dfu::k_attr_can_dnload;
using iris::dfu::k_attr_can_upload;
using iris::dfu::k_attr_manifestation_tolerant;
using iris::dfu::k_attr_will_detach;
using iris::dfu::k_bcd_dfu_version;
using iris::dfu::k_descriptor_type_functional;
using iris::dfu::k_interface_class;
using iris::dfu::k_interface_subclass;
using iris::dfu::k_max_poll_timeout_ms;
using iris::dfu::k_protocol_dfu_mode;
using iris::dfu::k_protocol_runtime;
using iris::dfu::k_request_abort;
using iris::dfu::k_request_clr_status;
using iris::dfu::k_request_detach;
using iris::dfu::k_request_dnload;
using iris::dfu::k_request_get_state;
using iris::dfu::k_request_get_status;
using iris::dfu::k_request_upload;
using iris::dfu::status_response;
using iris::usb::setup_packet;

namespace
{

// ── fixtures ─────────────────────────────────────────────────

class ram_firmware final : public firmware_store
{
public:
    [[nodiscard]] error write_block(uint16_t, std::span<const uint8_t> data) noexcept override
    {
        ++m_writes;
        if (m_write_result != error::ok && m_write_result != error::busy)
        {
            return m_write_result;
        }
        if (m_len + data.size() > m_buf.size())
        {
            return error::no_buffer;
        }
        if (!data.empty())
        {
            std::memcpy(m_buf.data() + m_len, data.data(), data.size());
            m_len += data.size();
        }
        return m_write_result;
    }

    [[nodiscard]] iris::core::result<size_t> read_block(uint16_t block_num,
                                                        std::span<uint8_t> out) noexcept override
    {
        if (m_read_fails)
        {
            return error::io_error;
        }
        const size_t offset = static_cast<size_t>(block_num) * 64U;
        if (offset >= m_len)
        {
            return size_t{0U};
        }
        const size_t avail = m_len - offset;
        const size_t n = avail < out.size() ? avail : out.size();
        std::memcpy(out.data(), m_buf.data() + offset, n);
        return n;
    }

    [[nodiscard]] size_t image_size() const noexcept override
    {
        return m_len;
    }

    [[nodiscard]] error manifest() noexcept override
    {
        ++m_manifest_calls;
        return m_manifest_result;
    }

    [[nodiscard]] error verify() noexcept override
    {
        ++m_verify_calls;
        return m_verify_result;
    }

    [[nodiscard]] error seed(std::span<const uint8_t> bytes) noexcept
    {
        m_len = 0U;
        return write_block(0U, bytes);
    }

    error m_write_result{error::ok};
    error m_manifest_result{error::ok};
    error m_verify_result{error::ok};
    bool m_read_fails{false};
    int m_writes{0};
    int m_manifest_calls{0};
    int m_verify_calls{0};

private:
    std::array<uint8_t, 512U> m_buf{};
    size_t m_len{0U};
};

functional_descriptor
make_desc(const uint8_t attrs = static_cast<uint8_t>(k_attr_can_dnload | k_attr_can_upload |
                                                     k_attr_manifestation_tolerant)) noexcept
{
    functional_descriptor d{};
    d.bm_attributes = attrs;
    d.w_detach_timeout = 1000U;
    d.w_transfer_size = 64U;
    d.bcd_dfu_version = k_bcd_dfu_version;
    return d;
}

constexpr setup_packet k_get_status{0xA1U, k_request_get_status, 0U, 0U, 6U};
constexpr setup_packet k_get_state{0xA1U, k_request_get_state, 0U, 0U, 1U};
constexpr setup_packet k_abort{0x21U, k_request_abort, 0U, 0U, 0U};
constexpr setup_packet k_clr_status{0x21U, k_request_clr_status, 0U, 0U, 0U};

setup_packet dnload(const uint16_t block, const uint16_t len) noexcept
{
    return setup_packet{0x21U, k_request_dnload, block, 0U, len};
}

setup_packet upload(const uint16_t block, const uint16_t len) noexcept
{
    return setup_packet{0xA1U, k_request_upload, block, 0U, len};
}

/// Issues DFU_GETSTATUS and returns the decoded response (asserts success).
status_response get_status(dfu_device& dfu) noexcept
{
    std::array<uint8_t, 6U> buf{};
    const auto r = dfu.handle_request(k_get_status, buf);
    EXPECT_TRUE(r.has_value());
    const auto decoded = status_response::decode(buf);
    EXPECT_TRUE(decoded.has_value());
    return decoded.value_or(status_response{});
}

/// Downloads one 4-byte block from dfuIDLE / dfuDNLOAD-IDLE.
void send_block(dfu_device& dfu, const uint16_t block) noexcept
{
    std::array<uint8_t, 4U> payload{{0xDEU, 0xADU, 0xBEU, 0xEFU}};
    const auto r = dfu.handle_request(dnload(block, 4U), payload);
    EXPECT_TRUE(r.has_value());
}

/// Drives a fresh dfuIDLE device through one block and into dfuDNLOAD-IDLE.
void download_one_block(dfu_device& dfu) noexcept
{
    send_block(dfu, 0U);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_dnload_sync);
    const status_response st = get_status(dfu);
    EXPECT_EQ(st.b_state, static_cast<uint8_t>(dfu_state::dfu_dnload_idle));
}

} // namespace

// ── functional descriptor ────────────────────────────────────

TEST(dfu_descriptors, functional_and_interface_constants)
{
    EXPECT_EQ(k_interface_class, 0xFEU);
    EXPECT_EQ(k_interface_subclass, 0x01U);
    EXPECT_EQ(k_protocol_runtime, 0x01U);
    EXPECT_EQ(k_protocol_dfu_mode, 0x02U);

    const functional_descriptor in = make_desc();
    std::array<uint8_t, 9U> bytes{};
    ASSERT_EQ(in.encode(bytes), error::ok);
    EXPECT_EQ(bytes[0], 9U);
    EXPECT_EQ(bytes[1], k_descriptor_type_functional);
    EXPECT_EQ(bytes[7], 0x10U);
    EXPECT_EQ(bytes[8], 0x01U);
    const auto out = functional_descriptor::decode(bytes);
    ASSERT_TRUE(out.has_value());
    EXPECT_EQ(out.value().bcd_dfu_version, k_bcd_dfu_version);
    EXPECT_EQ(out.value().w_transfer_size, 64U);
}

TEST(dfu_descriptors, decode_rejects_reserved_attribute_bits)
{
    for (uint8_t bit = 4U; bit < 8U; ++bit)
    {
        std::array<uint8_t, 9U> bytes{{9U, 0x21U, 0x07U, 0xE8U, 0x03U, 0x40U, 0x00U, 0x10U, 0x01U}};
        bytes[2] = static_cast<uint8_t>(bytes[2] | (1U << bit));
        EXPECT_EQ(functional_descriptor::decode(bytes).err(), error::malformed) << int{bit};
    }
}

TEST(dfu_descriptors, decode_rejects_zero_bcd_version)
{
    const std::array<uint8_t, 9U> bytes{{9U, 0x21U, 0x07U, 0xE8U, 0x03U, 0x40U, 0x00U, 0U, 0U}};
    EXPECT_EQ(functional_descriptor::decode(bytes).err(), error::malformed);
}

TEST(dfu_descriptors, decode_rejects_bad_header_and_short_input)
{
    std::array<uint8_t, 9U> bytes{{9U, 0x21U, 0x07U, 0xE8U, 0x03U, 0x40U, 0x00U, 0x10U, 0x01U}};
    EXPECT_EQ(functional_descriptor::decode(std::span<const uint8_t>(bytes).first(8U)).err(),
              error::invalid_length);
    bytes[0] = 7U;
    EXPECT_EQ(functional_descriptor::decode(bytes).err(), error::malformed);
    bytes[0] = 9U;
    bytes[1] = 0x04U;
    EXPECT_EQ(functional_descriptor::decode(bytes).err(), error::malformed);
}

TEST(dfu_descriptors, encode_rejects_invalid_fields)
{
    std::array<uint8_t, 9U> bytes{};
    functional_descriptor d = make_desc();
    EXPECT_EQ(d.encode(std::span<uint8_t>(bytes).first(8U)), error::invalid_length);
    d.bm_attributes = 0x10U;
    EXPECT_EQ(d.encode(bytes), error::invalid_argument);
    d = make_desc();
    d.bcd_dfu_version = 0U;
    EXPECT_EQ(d.encode(bytes), error::invalid_argument);
}

TEST(dfu_descriptors, status_response_codec)
{
    status_response in{};
    in.b_status = static_cast<uint8_t>(dfu_status::ok);
    in.bw_poll_timeout = 0x010203U;
    in.b_state = static_cast<uint8_t>(dfu_state::dfu_dnbusy);
    std::array<uint8_t, 6U> bytes{};
    ASSERT_EQ(in.encode(bytes), error::ok);
    EXPECT_EQ(bytes[1], 0x03U);
    EXPECT_EQ(bytes[2], 0x02U);
    EXPECT_EQ(bytes[3], 0x01U);
    const auto out = status_response::decode(bytes);
    ASSERT_TRUE(out.has_value());
    EXPECT_EQ(out.value().bw_poll_timeout, 0x010203U);
    EXPECT_EQ(out.value().b_state, static_cast<uint8_t>(dfu_state::dfu_dnbusy));
    EXPECT_EQ(in.encode(std::span<uint8_t>(bytes).first(5U)), error::invalid_length);
    EXPECT_EQ(status_response::decode(std::span<const uint8_t>(bytes).first(5U)).err(),
              error::invalid_length);
}

TEST(dfu_descriptors, transfer_size_clamped_to_max_transfer)
{
    functional_descriptor d = make_desc();
    d.w_transfer_size = 4096U;
    const dfu_device dfu{0U, d, true, nullptr};
    EXPECT_EQ(dfu.descriptor().w_transfer_size, dfu_device::k_max_transfer);
}

// ── runtime / detach ─────────────────────────────────────────

TEST(dfu_detach, detach_then_reset_enters_dfu_mode)
{
    ram_firmware store{};
    dfu_device dfu{0U, make_desc(), false, &store};
    EXPECT_EQ(dfu.state(), dfu_state::app_idle);

    ASSERT_TRUE(dfu.handle_request(setup_packet{0x21U, k_request_detach, 500U, 0U, 0U}, {}));
    EXPECT_EQ(dfu.state(), dfu_state::app_detach);
    EXPECT_TRUE(dfu.wants_usb_reset_to_dfu());
    EXPECT_FALSE(dfu.will_self_detach());

    dfu.on_usb_reset();
    EXPECT_EQ(dfu.state(), dfu_state::dfu_idle);
    EXPECT_FALSE(dfu.wants_usb_reset_to_dfu());
}

TEST(dfu_detach, detach_timer_expiry_returns_to_app_idle)
{
    dfu_device dfu{0U, make_desc(), false, nullptr};
    dfu.tick(100U);
    ASSERT_TRUE(dfu.handle_request(setup_packet{0x21U, k_request_detach, 5000U, 0U, 0U}, {}));
    // wValue is clamped to wDetachTimeout (1000 ms).
    dfu.tick(1099U);
    EXPECT_EQ(dfu.state(), dfu_state::app_detach);
    dfu.tick(1100U);
    EXPECT_EQ(dfu.state(), dfu_state::app_idle);
    dfu.on_usb_reset();
    EXPECT_EQ(dfu.state(), dfu_state::app_idle);
}

TEST(dfu_detach, detach_timer_is_wrap_safe)
{
    dfu_device dfu{0U, make_desc(), false, nullptr};
    dfu.tick(0xFFFFFF00U);
    ASSERT_TRUE(dfu.handle_request(setup_packet{0x21U, k_request_detach, 512U, 0U, 0U}, {}));
    dfu.tick(0xFFFFFFF0U);
    EXPECT_EQ(dfu.state(), dfu_state::app_detach);
    dfu.tick(0x00000010U); // wrapped, still before 0x100
    EXPECT_EQ(dfu.state(), dfu_state::app_detach);
    dfu.tick(0x00000100U);
    EXPECT_EQ(dfu.state(), dfu_state::app_idle);
}

TEST(dfu_detach, will_detach_skips_detach_timer)
{
    dfu_device dfu{0U, make_desc(static_cast<uint8_t>(k_attr_can_dnload | k_attr_will_detach)),
                   false, nullptr};
    ASSERT_TRUE(dfu.handle_request(setup_packet{0x21U, k_request_detach, 10U, 0U, 0U}, {}));
    EXPECT_TRUE(dfu.will_self_detach());
    dfu.tick(1U);
    dfu.tick(100000U);
    EXPECT_EQ(dfu.state(), dfu_state::app_detach);
    EXPECT_TRUE(dfu.wants_usb_reset_to_dfu());
    dfu.on_usb_reset();
    EXPECT_EQ(dfu.state(), dfu_state::dfu_idle);
    EXPECT_FALSE(dfu.will_self_detach());
}

TEST(dfu_detach, other_request_in_app_detach_aborts_and_clears_will_detach)
{
    dfu_device dfu{0U, make_desc(static_cast<uint8_t>(k_attr_can_dnload | k_attr_will_detach)),
                   false, nullptr};
    ASSERT_TRUE(dfu.handle_request(setup_packet{0x21U, k_request_detach, 10U, 0U, 0U}, {}));
    ASSERT_TRUE(dfu.will_self_detach());

    // GETSTATUS / GETSTATE keep appDETACH (A.2.2).
    const status_response st = get_status(dfu);
    EXPECT_EQ(st.b_state, static_cast<uint8_t>(dfu_state::app_detach));
    std::array<uint8_t, 1U> state{};
    ASSERT_TRUE(dfu.handle_request(k_get_state, state));
    EXPECT_EQ(state[0], static_cast<uint8_t>(dfu_state::app_detach));

    EXPECT_EQ(dfu.handle_request(k_abort, {}).err(), error::stall);
    EXPECT_EQ(dfu.state(), dfu_state::app_idle);
    EXPECT_FALSE(dfu.will_self_detach());
    EXPECT_FALSE(dfu.wants_usb_reset_to_dfu());
    dfu.on_usb_reset();
    EXPECT_EQ(dfu.state(), dfu_state::app_idle);
}

TEST(dfu_detach, app_idle_stalls_without_state_change)
{
    ram_firmware store{};
    dfu_device dfu{0U, make_desc(), false, &store};
    std::array<uint8_t, 4U> payload{};
    EXPECT_EQ(dfu.handle_request(dnload(0U, 4U), payload).err(), error::stall);
    EXPECT_EQ(dfu.handle_request(upload(0U, 4U), payload).err(), error::stall);
    EXPECT_EQ(dfu.handle_request(k_clr_status, {}).err(), error::stall);
    EXPECT_EQ(dfu.handle_request(k_abort, {}).err(), error::stall);
    EXPECT_EQ(dfu.state(), dfu_state::app_idle);
    EXPECT_EQ(dfu.status(), dfu_status::ok);
    EXPECT_TRUE(dfu.firmware_valid());
}

// ── request routing ──────────────────────────────────────────

TEST(dfu_routing, foreign_interface_and_non_class_requests_are_unsupported)
{
    dfu_device dfu{1U, make_desc(), true, nullptr};
    std::array<uint8_t, 6U> buf{};
    EXPECT_EQ(dfu.handle_request(setup_packet{0xA1U, k_request_get_status, 0U, 0U, 6U}, buf).err(),
              error::unsupported);
    EXPECT_EQ(dfu.handle_request(setup_packet{0xC1U, k_request_get_status, 0U, 1U, 6U}, buf).err(),
              error::unsupported);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_idle);
}

TEST(dfu_routing, wrong_direction_in_dfu_mode_enters_error_stalledpkt)
{
    const std::array<setup_packet, 7U> wrong{{
        {0xA1U, k_request_detach, 0U, 0U, 0U},
        {0xA1U, k_request_dnload, 0U, 0U, 4U},
        {0x21U, k_request_upload, 0U, 0U, 4U},
        {0x21U, k_request_get_status, 0U, 0U, 6U},
        {0xA1U, k_request_clr_status, 0U, 0U, 0U},
        {0x21U, k_request_get_state, 0U, 0U, 1U},
        {0xA1U, k_request_abort, 0U, 0U, 0U},
    }};
    for (const setup_packet& s : wrong)
    {
        ram_firmware store{};
        dfu_device dfu{0U, make_desc(), true, &store};
        std::array<uint8_t, 8U> buf{};
        EXPECT_EQ(dfu.handle_request(s, buf).err(), error::stall) << int{s.b_request};
        EXPECT_EQ(dfu.state(), dfu_state::dfu_error) << int{s.b_request};
        EXPECT_EQ(dfu.status(), dfu_status::err_stalledpkt) << int{s.b_request};
    }
}

TEST(dfu_routing, wrong_direction_in_app_idle_stays_app_idle)
{
    dfu_device dfu{0U, make_desc(), false, nullptr};
    EXPECT_EQ(dfu.handle_request(setup_packet{0xA1U, k_request_detach, 0U, 0U, 0U}, {}).err(),
              error::stall);
    EXPECT_EQ(dfu.state(), dfu_state::app_idle);
}

TEST(dfu_routing, unknown_request_enters_error)
{
    dfu_device dfu{0U, make_desc(), true, nullptr};
    EXPECT_EQ(dfu.handle_request(setup_packet{0x21U, 0x07U, 0U, 0U, 0U}, {}).err(), error::stall);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_error);
    EXPECT_EQ(dfu.status(), dfu_status::err_stalledpkt);
}

// ── download ─────────────────────────────────────────────────

TEST(dfu_download, full_download_manifest_marks_firmware_valid)
{
    ram_firmware store{};
    dfu_device dfu{0U, make_desc(), true, &store};
    ASSERT_TRUE(dfu.firmware_valid());

    download_one_block(dfu);
    EXPECT_FALSE(dfu.firmware_valid());
    send_block(dfu, 1U);
    EXPECT_EQ(get_status(dfu).b_state, static_cast<uint8_t>(dfu_state::dfu_dnload_idle));

    ASSERT_TRUE(dfu.handle_request(dnload(2U, 0U), {}));
    EXPECT_EQ(dfu.state(), dfu_state::dfu_manifest_sync);
    EXPECT_FALSE(dfu.firmware_valid());

    dfu.tick(10U);
    const status_response st = get_status(dfu);
    EXPECT_EQ(st.b_state, static_cast<uint8_t>(dfu_state::dfu_manifest));
    EXPECT_EQ(st.bw_poll_timeout, 1U);
    EXPECT_EQ(store.m_manifest_calls, 1);
    EXPECT_EQ(store.m_verify_calls, 1);
    EXPECT_TRUE(dfu.firmware_valid());
    EXPECT_EQ(dfu.state(), dfu_state::dfu_manifest);

    dfu.tick(11U);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_manifest_sync);
    EXPECT_EQ(get_status(dfu).b_state, static_cast<uint8_t>(dfu_state::dfu_idle));
    EXPECT_EQ(store.image_size(), 8U);

    dfu.on_usb_reset();
    EXPECT_EQ(dfu.state(), dfu_state::app_idle);
}

TEST(dfu_download, first_block_invalidates_firmware_and_abort_reset_enters_error)
{
    ram_firmware store{};
    dfu_device dfu{0U, make_desc(), true, &store};
    download_one_block(dfu);
    EXPECT_FALSE(dfu.firmware_valid());

    ASSERT_TRUE(dfu.handle_request(k_abort, {}));
    EXPECT_EQ(dfu.state(), dfu_state::dfu_idle);

    dfu.on_usb_reset();
    EXPECT_EQ(dfu.state(), dfu_state::dfu_error);
    EXPECT_EQ(dfu.status(), dfu_status::err_firmware);
    EXPECT_EQ(get_status(dfu).b_status, static_cast<uint8_t>(dfu_status::err_firmware));
}

TEST(dfu_download, write_failure_then_reset_enters_error_firmware)
{
    ram_firmware store{};
    store.m_write_result = error::io_error;
    dfu_device dfu{0U, make_desc(), true, &store};
    std::array<uint8_t, 4U> payload{};
    EXPECT_EQ(dfu.handle_request(dnload(0U, 4U), payload).err(), error::stall);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_error);
    EXPECT_EQ(dfu.status(), dfu_status::err_write);

    dfu.on_usb_reset();
    EXPECT_EQ(dfu.state(), dfu_state::dfu_error);
    EXPECT_EQ(dfu.status(), dfu_status::err_firmware);
}

TEST(dfu_download, reset_without_download_reverts_to_application)
{
    dfu_device dfu{0U, make_desc(), true, nullptr};
    dfu.on_usb_reset();
    EXPECT_EQ(dfu.state(), dfu_state::app_idle);
}

TEST(dfu_download, set_firmware_valid_controls_reset_target)
{
    dfu_device dfu{0U, make_desc(), true, nullptr};
    dfu.set_firmware_valid(false);
    EXPECT_FALSE(dfu.firmware_valid());
    dfu.on_usb_reset();
    EXPECT_EQ(dfu.state(), dfu_state::dfu_error);
    EXPECT_EQ(dfu.status(), dfu_status::err_firmware);

    ASSERT_TRUE(dfu.handle_request(k_clr_status, {}));
    EXPECT_EQ(dfu.state(), dfu_state::dfu_idle);
    dfu.set_firmware_valid(true);
    dfu.on_usb_reset();
    EXPECT_EQ(dfu.state(), dfu_state::app_idle);
}

TEST(dfu_download, null_store_dnload_stalls_err_target)
{
    dfu_device dfu{0U, make_desc(), true, nullptr};
    std::array<uint8_t, 4U> payload{};
    EXPECT_EQ(dfu.handle_request(dnload(0U, 4U), payload).err(), error::stall);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_error);
    EXPECT_EQ(dfu.status(), dfu_status::err_target);
    EXPECT_TRUE(dfu.firmware_valid());
}

TEST(dfu_download, zero_length_or_disabled_dnload_in_idle_errors)
{
    ram_firmware store{};
    dfu_device dfu{0U, make_desc(), true, &store};
    EXPECT_EQ(dfu.handle_request(dnload(0U, 0U), {}).err(), error::stall);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_error);
    EXPECT_EQ(dfu.status(), dfu_status::err_stalledpkt);

    dfu_device no_dn{0U, make_desc(k_attr_can_upload), true, &store};
    std::array<uint8_t, 4U> payload{};
    EXPECT_EQ(no_dn.handle_request(dnload(0U, 4U), payload).err(), error::stall);
    EXPECT_EQ(no_dn.state(), dfu_state::dfu_error);
    EXPECT_EQ(store.m_writes, 0);
}

TEST(dfu_download, oversize_block_and_short_data_stall)
{
    ram_firmware store{};
    dfu_device dfu{0U, make_desc(), true, &store};
    std::array<uint8_t, 65U> big{};
    EXPECT_EQ(dfu.handle_request(dnload(0U, 65U), big).err(), error::stall);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_error);

    dfu_device dfu2{0U, make_desc(), true, &store};
    std::array<uint8_t, 2U> small{};
    EXPECT_EQ(dfu2.handle_request(dnload(0U, 4U), small).err(), error::stall);
    EXPECT_EQ(dfu2.state(), dfu_state::dfu_error);
    EXPECT_EQ(store.m_writes, 0);
}

TEST(dfu_download, eof_when_device_disagrees_is_err_notdone)
{
    ram_firmware store{};
    dfu_device dfu{0U, make_desc(), true, &store};
    dfu.set_download_complete(false);
    download_one_block(dfu);
    EXPECT_EQ(dfu.handle_request(dnload(1U, 0U), {}).err(), error::stall);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_error);
    EXPECT_EQ(dfu.status(), dfu_status::err_notdone);
}

TEST(dfu_download, requests_in_dnload_sync_other_than_status_error)
{
    ram_firmware store{};
    dfu_device dfu{0U, make_desc(), true, &store};
    send_block(dfu, 0U);
    std::array<uint8_t, 1U> state{};
    ASSERT_TRUE(dfu.handle_request(k_get_state, state));
    EXPECT_EQ(state[0], static_cast<uint8_t>(dfu_state::dfu_dnload_sync));
    EXPECT_EQ(dfu.handle_request(k_abort, {}).err(), error::stall);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_error);
}

// ── dfuDNBUSY ────────────────────────────────────────────────

TEST(dfu_dnbusy, begin_block_busy_reports_poll_timeout_and_holds_until_complete)
{
    ram_firmware store{};
    dfu_device dfu{0U, make_desc(), true, &store};
    dfu.tick(1000U);
    send_block(dfu, 0U);
    ASSERT_EQ(dfu.begin_block_busy(50U), error::ok);

    status_response st = get_status(dfu);
    EXPECT_EQ(st.b_state, static_cast<uint8_t>(dfu_state::dfu_dnbusy));
    EXPECT_EQ(st.bw_poll_timeout, 50U);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_dnbusy);

    dfu.tick(1049U);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_dnbusy);
    dfu.tick(1050U);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_dnload_sync);

    // Still programming: the next GETSTATUS re-enters dfuDNBUSY.
    st = get_status(dfu);
    EXPECT_EQ(st.b_state, static_cast<uint8_t>(dfu_state::dfu_dnbusy));
    dfu.complete_block();
    dfu.tick(1100U);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_dnload_sync);
    st = get_status(dfu);
    EXPECT_EQ(st.b_state, static_cast<uint8_t>(dfu_state::dfu_dnload_idle));
    EXPECT_EQ(st.bw_poll_timeout, 0U);
}

TEST(dfu_dnbusy, store_signalled_busy_enters_dnbusy)
{
    ram_firmware store{};
    store.m_write_result = error::busy;
    dfu_device dfu{0U, make_desc(), true, &store};
    dfu.set_poll_timeout_ms(20U);
    send_block(dfu, 0U);
    const status_response st = get_status(dfu);
    EXPECT_EQ(st.b_state, static_cast<uint8_t>(dfu_state::dfu_dnbusy));
    EXPECT_EQ(st.bw_poll_timeout, 20U);
}

TEST(dfu_dnbusy, any_request_in_dnbusy_enters_error)
{
    ram_firmware store{};
    dfu_device dfu{0U, make_desc(), true, &store};
    send_block(dfu, 0U);
    ASSERT_EQ(dfu.begin_block_busy(5U), error::ok);
    ASSERT_EQ(get_status(dfu).b_state, static_cast<uint8_t>(dfu_state::dfu_dnbusy));

    std::array<uint8_t, 6U> buf{};
    EXPECT_EQ(dfu.handle_request(k_get_status, buf).err(), error::stall);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_error);
    EXPECT_EQ(dfu.status(), dfu_status::err_stalledpkt);
}

TEST(dfu_dnbusy, fail_block_reports_error)
{
    ram_firmware store{};
    dfu_device dfu{0U, make_desc(), true, &store};
    send_block(dfu, 0U);
    ASSERT_EQ(dfu.begin_block_busy(5U), error::ok);
    ASSERT_EQ(get_status(dfu).b_state, static_cast<uint8_t>(dfu_state::dfu_dnbusy));
    dfu.fail_block(dfu_status::err_prog);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_error);
    EXPECT_EQ(dfu.status(), dfu_status::err_prog);
}

TEST(dfu_dnbusy, begin_block_busy_outside_dnload_sync_is_invalid_state)
{
    dfu_device dfu{0U, make_desc(), true, nullptr};
    EXPECT_EQ(dfu.begin_block_busy(5U), error::invalid_state);
}

TEST(dfu_dnbusy, poll_timeout_clamped_to_24_bits_and_wrap_safe)
{
    ram_firmware store{};
    dfu_device dfu{0U, make_desc(), true, &store};
    dfu.set_poll_timeout_ms(0xFFFFFFFFU);
    EXPECT_EQ(dfu.poll_timeout_ms(), k_max_poll_timeout_ms);

    dfu.tick(0xFFFFFFF0U);
    send_block(dfu, 0U);
    ASSERT_EQ(dfu.begin_block_busy(0x20U), error::ok);
    ASSERT_EQ(get_status(dfu).b_state, static_cast<uint8_t>(dfu_state::dfu_dnbusy));
    dfu.tick(0x00000005U); // wrapped, deadline is 0x10
    EXPECT_EQ(dfu.state(), dfu_state::dfu_dnbusy);
    dfu.tick(0x00000010U);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_dnload_sync);
}

// ── dfuMANIFEST ──────────────────────────────────────────────

TEST(dfu_manifest, async_manifestation_held_until_complete)
{
    ram_firmware store{};
    store.m_manifest_result = error::busy;
    dfu_device dfu{0U, make_desc(), true, &store};
    dfu.set_poll_timeout_ms(100U);
    download_one_block(dfu);
    ASSERT_TRUE(dfu.handle_request(dnload(1U, 0U), {}));

    status_response st = get_status(dfu);
    EXPECT_EQ(st.b_state, static_cast<uint8_t>(dfu_state::dfu_manifest));
    EXPECT_EQ(st.bw_poll_timeout, 100U);
    EXPECT_EQ(store.m_manifest_calls, 1);
    EXPECT_FALSE(dfu.firmware_valid());

    // Poll timeout elapses but manifestation is still running: back to MANIFEST-SYNC, then the
    // next GETSTATUS reports dfuMANIFEST again instead of completing.
    dfu.tick(100U);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_manifest_sync);
    st = get_status(dfu);
    EXPECT_EQ(st.b_state, static_cast<uint8_t>(dfu_state::dfu_manifest));
    EXPECT_EQ(store.m_manifest_calls, 1);
    EXPECT_FALSE(dfu.firmware_valid());

    dfu.complete_manifestation();
    EXPECT_TRUE(dfu.firmware_valid());
    EXPECT_EQ(store.m_verify_calls, 1);
    dfu.tick(200U);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_manifest_sync);
    EXPECT_EQ(get_status(dfu).b_state, static_cast<uint8_t>(dfu_state::dfu_idle));
}

TEST(dfu_manifest, non_tolerant_waits_for_completion_before_wait_reset)
{
    ram_firmware store{};
    store.m_manifest_result = error::busy;
    dfu_device dfu{0U, make_desc(k_attr_can_dnload), true, &store};
    download_one_block(dfu);
    ASSERT_TRUE(dfu.handle_request(dnload(1U, 0U), {}));
    ASSERT_EQ(get_status(dfu).b_state, static_cast<uint8_t>(dfu_state::dfu_manifest));

    dfu.tick(1000U);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_manifest);
    dfu.complete_manifestation();
    dfu.tick(1001U);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_manifest_wait_reset);

    // A.2.9: requests are ignored (stall) without leaving the state.
    std::array<uint8_t, 6U> buf{};
    EXPECT_EQ(dfu.handle_request(k_get_status, buf).err(), error::stall);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_manifest_wait_reset);

    dfu.on_usb_reset();
    EXPECT_EQ(dfu.state(), dfu_state::app_idle);
}

TEST(dfu_manifest, request_during_manifest_enters_error)
{
    ram_firmware store{};
    store.m_manifest_result = error::busy;
    dfu_device dfu{0U, make_desc(), true, &store};
    download_one_block(dfu);
    ASSERT_TRUE(dfu.handle_request(dnload(1U, 0U), {}));
    ASSERT_EQ(get_status(dfu).b_state, static_cast<uint8_t>(dfu_state::dfu_manifest));
    std::array<uint8_t, 1U> state{};
    EXPECT_EQ(dfu.handle_request(k_get_state, state).err(), error::stall);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_error);
    EXPECT_EQ(dfu.status(), dfu_status::err_stalledpkt);
}

TEST(dfu_manifest, manifest_failure_reports_err_prog_and_keeps_firmware_invalid)
{
    ram_firmware store{};
    store.m_manifest_result = error::io_error;
    dfu_device dfu{0U, make_desc(), true, &store};
    download_one_block(dfu);
    ASSERT_TRUE(dfu.handle_request(dnload(1U, 0U), {}));
    ASSERT_EQ(get_status(dfu).b_state, static_cast<uint8_t>(dfu_state::dfu_manifest));
    EXPECT_EQ(dfu.state(), dfu_state::dfu_error);
    EXPECT_EQ(dfu.status(), dfu_status::err_prog);
    EXPECT_FALSE(dfu.firmware_valid());
    dfu.on_usb_reset();
    EXPECT_EQ(dfu.status(), dfu_status::err_firmware);
}

TEST(dfu_manifest, verify_failure_reports_err_verify)
{
    ram_firmware store{};
    store.m_verify_result = error::crc_error;
    dfu_device dfu{0U, make_desc(), true, &store};
    download_one_block(dfu);
    ASSERT_TRUE(dfu.handle_request(dnload(1U, 0U), {}));
    ASSERT_EQ(get_status(dfu).b_state, static_cast<uint8_t>(dfu_state::dfu_manifest));
    EXPECT_EQ(dfu.state(), dfu_state::dfu_error);
    EXPECT_EQ(dfu.status(), dfu_status::err_verify);
    EXPECT_FALSE(dfu.firmware_valid());
    dfu.on_usb_reset();
    EXPECT_EQ(dfu.state(), dfu_state::dfu_error);
    EXPECT_EQ(dfu.status(), dfu_status::err_firmware);
}

TEST(dfu_manifest, fail_manifestation_reports_status)
{
    ram_firmware store{};
    store.m_manifest_result = error::busy;
    dfu_device dfu{0U, make_desc(), true, &store};
    download_one_block(dfu);
    ASSERT_TRUE(dfu.handle_request(dnload(1U, 0U), {}));
    ASSERT_EQ(get_status(dfu).b_state, static_cast<uint8_t>(dfu_state::dfu_manifest));
    dfu.fail_manifestation(dfu_status::err_erase);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_error);
    EXPECT_EQ(dfu.status(), dfu_status::err_erase);
    // Completion after failure is ignored.
    dfu.complete_manifestation();
    EXPECT_FALSE(dfu.firmware_valid());
}

// ── upload ───────────────────────────────────────────────────

TEST(dfu_upload, short_frame_ends_upload_and_abort)
{
    ram_firmware store{};
    const std::array<uint8_t, 5U> image{{1U, 2U, 3U, 4U, 5U}};
    ASSERT_EQ(store.seed(image), error::ok);
    dfu_device dfu{0U, make_desc(), true, &store};

    std::array<uint8_t, 64U> up{};
    auto r = dfu.handle_request(upload(0U, 64U), up);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 5U);
    EXPECT_EQ(up[4], 5U);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_idle);

    std::array<uint8_t, 80U> big{};
    big.fill(0xA5U);
    ASSERT_EQ(store.seed(big), error::ok);
    r = dfu.handle_request(upload(0U, 64U), up);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 64U);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_upload_idle);
    EXPECT_EQ(get_status(dfu).b_state, static_cast<uint8_t>(dfu_state::dfu_upload_idle));

    ASSERT_TRUE(dfu.handle_request(k_abort, {}));
    EXPECT_EQ(dfu.state(), dfu_state::dfu_idle);
}

TEST(dfu_upload, short_frame_measured_against_buffer_not_wlength)
{
    ram_firmware store{};
    std::array<uint8_t, 80U> big{};
    ASSERT_EQ(store.seed(big), error::ok);
    dfu_device dfu{0U, make_desc(), true, &store};
    // EP0 buffer is smaller than wLength: a full buffer is not a short frame.
    std::array<uint8_t, 32U> up{};
    const auto r = dfu.handle_request(upload(0U, 64U), up);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 32U);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_upload_idle);
}

TEST(dfu_upload, multi_block_upload_ends_on_short_frame)
{
    ram_firmware store{};
    std::array<uint8_t, 80U> big{};
    ASSERT_EQ(store.seed(big), error::ok);
    dfu_device dfu{0U, make_desc(), true, &store};
    std::array<uint8_t, 64U> up{};
    ASSERT_TRUE(dfu.handle_request(upload(0U, 64U), up));
    EXPECT_EQ(dfu.state(), dfu_state::dfu_upload_idle);
    const auto r = dfu.handle_request(upload(1U, 64U), up);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 16U);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_idle);
}

TEST(dfu_upload, zero_wlength_upload_enters_error)
{
    ram_firmware store{};
    dfu_device dfu{0U, make_desc(), true, &store};
    EXPECT_EQ(dfu.handle_request(upload(0U, 0U), {}).err(), error::stall);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_error);
    EXPECT_EQ(dfu.status(), dfu_status::err_stalledpkt);
}

TEST(dfu_upload, rejections)
{
    ram_firmware store{};
    std::array<uint8_t, 128U> up{};

    dfu_device no_up{0U, make_desc(k_attr_can_dnload), true, &store};
    EXPECT_EQ(no_up.handle_request(upload(0U, 64U), up).err(), error::stall);
    EXPECT_EQ(no_up.state(), dfu_state::dfu_error);

    dfu_device oversize{0U, make_desc(), true, &store};
    EXPECT_EQ(oversize.handle_request(upload(0U, 65U), up).err(), error::stall);
    EXPECT_EQ(oversize.state(), dfu_state::dfu_error);

    dfu_device no_store{0U, make_desc(), true, nullptr};
    EXPECT_EQ(no_store.handle_request(upload(0U, 64U), up).err(), error::stall);
    EXPECT_EQ(no_store.status(), dfu_status::err_target);

    store.m_read_fails = true;
    dfu_device read_fail{0U, make_desc(), true, &store};
    EXPECT_EQ(read_fail.handle_request(upload(0U, 64U), up).err(), error::stall);
    EXPECT_EQ(read_fail.state(), dfu_state::dfu_error);
    EXPECT_EQ(read_fail.status(), dfu_status::err_unknown);
}

TEST(dfu_upload, dnload_in_upload_idle_enters_error)
{
    ram_firmware store{};
    std::array<uint8_t, 80U> big{};
    ASSERT_EQ(store.seed(big), error::ok);
    dfu_device dfu{0U, make_desc(), true, &store};
    std::array<uint8_t, 64U> up{};
    ASSERT_TRUE(dfu.handle_request(upload(0U, 64U), up));
    ASSERT_EQ(dfu.state(), dfu_state::dfu_upload_idle);
    EXPECT_EQ(dfu.handle_request(dnload(0U, 4U), up).err(), error::stall);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_error);
}

// ── error state ──────────────────────────────────────────────

TEST(dfu_error_state, preserves_status_and_clears_with_clrstatus)
{
    ram_firmware store{};
    dfu_device dfu{0U, make_desc(), true, &store};
    std::array<uint8_t, 4U> payload{};
    dfu_device null_store{0U, make_desc(), true, nullptr};
    EXPECT_EQ(null_store.handle_request(dnload(0U, 4U), payload).err(), error::stall);
    ASSERT_EQ(null_store.status(), dfu_status::err_target);

    // A.2.11: other requests stall and keep the original status.
    EXPECT_EQ(null_store.handle_request(k_abort, {}).err(), error::stall);
    EXPECT_EQ(null_store.state(), dfu_state::dfu_error);
    EXPECT_EQ(null_store.status(), dfu_status::err_target);
    const status_response st = get_status(null_store);
    EXPECT_EQ(st.b_status, static_cast<uint8_t>(dfu_status::err_target));
    EXPECT_EQ(st.b_state, static_cast<uint8_t>(dfu_state::dfu_error));

    ASSERT_TRUE(null_store.handle_request(k_clr_status, {}));
    EXPECT_EQ(null_store.state(), dfu_state::dfu_idle);
    EXPECT_EQ(null_store.status(), dfu_status::ok);

    // CLRSTATUS outside dfuERROR is itself a protocol error.
    EXPECT_EQ(dfu.handle_request(k_clr_status, {}).err(), error::stall);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_error);
}

TEST(dfu_error_state, get_state_and_get_status_buffers)
{
    dfu_device dfu{0U, make_desc(), true, nullptr};
    EXPECT_EQ(dfu.handle_request(k_get_state, {}).err(), error::invalid_length);
    std::array<uint8_t, 5U> short_buf{};
    EXPECT_EQ(dfu.handle_request(k_get_status, short_buf).err(), error::invalid_length);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_idle);
    std::array<uint8_t, 1U> state{};
    ASSERT_TRUE(dfu.handle_request(k_get_state, state));
    EXPECT_EQ(state[0], static_cast<uint8_t>(dfu_state::dfu_idle));
    ASSERT_TRUE(dfu.handle_request(k_abort, {}));
    EXPECT_EQ(dfu.state(), dfu_state::dfu_idle);
}
