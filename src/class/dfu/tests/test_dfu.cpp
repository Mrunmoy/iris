// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_dfu.cpp
/// @brief DFU descriptors and 11-state FSM requests (USB-DFU-001/002).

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
using iris::dfu::k_bcd_dfu_version;
using iris::dfu::k_descriptor_type_functional;
using iris::dfu::k_interface_class;
using iris::dfu::k_interface_subclass;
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

class ram_firmware final : public firmware_store
{
public:
    [[nodiscard]] error write_block(uint16_t, std::span<const uint8_t> data) noexcept override
    {
        if (m_len + data.size() > m_buf.size())
        {
            return error::no_buffer;
        }
        if (!data.empty())
        {
            std::memcpy(m_buf.data() + m_len, data.data(), data.size());
            m_len += data.size();
        }
        return error::ok;
    }

    [[nodiscard]] iris::core::result<size_t> read_block(uint16_t block_num,
                                                        std::span<uint8_t> out) noexcept override
    {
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

    void seed(std::span<const uint8_t> bytes) noexcept
    {
        m_len = 0U;
        (void)write_block(0U, bytes);
    }

private:
    std::array<uint8_t, 512U> m_buf{};
    size_t m_len{0U};
};

functional_descriptor make_desc() noexcept
{
    functional_descriptor d{};
    d.bm_attributes =
        static_cast<uint8_t>(k_attr_can_dnload | k_attr_can_upload | k_attr_manifestation_tolerant);
    d.w_detach_timeout = 1000U;
    d.w_transfer_size = 64U;
    d.bcd_dfu_version = k_bcd_dfu_version;
    return d;
}

} // namespace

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

TEST(dfu_state_machine_and_requests, detach_reset_download_manifest)
{
    ram_firmware store{};
    dfu_device dfu{0U, make_desc(), false, &store};
    EXPECT_EQ(dfu.state(), dfu_state::app_idle);

    setup_packet detach{0x21U, k_request_detach, 500U, 0U, 0U};
    auto r = dfu.handle_request(detach, {});
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(dfu.state(), dfu_state::app_detach);
    EXPECT_TRUE(dfu.wants_usb_reset_to_dfu());

    dfu.on_usb_reset();
    EXPECT_EQ(dfu.state(), dfu_state::dfu_idle);

    std::array<uint8_t, 4U> block{{0xDEU, 0xADU, 0xBEU, 0xEFU}};
    setup_packet dnload{0x21U, k_request_dnload, 0U, 0U, 4U};
    r = dfu.handle_request(dnload, block);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(dfu.state(), dfu_state::dfu_dnload_sync);

    std::array<uint8_t, 6U> status{};
    setup_packet get_status{0xA1U, k_request_get_status, 0U, 0U, 6U};
    r = dfu.handle_request(get_status, status);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 6U);
    EXPECT_EQ(status[0], static_cast<uint8_t>(dfu_status::ok));
    EXPECT_EQ(status[4], static_cast<uint8_t>(dfu_state::dfu_dnload_idle));
    EXPECT_EQ(dfu.state(), dfu_state::dfu_dnload_idle);

    setup_packet eof{0x21U, k_request_dnload, 1U, 0U, 0U};
    r = dfu.handle_request(eof, {});
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(dfu.state(), dfu_state::dfu_manifest_sync);

    r = dfu.handle_request(get_status, status);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(status[4], static_cast<uint8_t>(dfu_state::dfu_manifest));
    EXPECT_EQ(dfu.state(), dfu_state::dfu_manifest);

    dfu.complete_manifestation();
    EXPECT_EQ(dfu.state(), dfu_state::dfu_manifest_sync);

    r = dfu.handle_request(get_status, status);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(status[4], static_cast<uint8_t>(dfu_state::dfu_idle));
    EXPECT_EQ(dfu.state(), dfu_state::dfu_idle);
    EXPECT_EQ(store.image_size(), 4U);
}

TEST(dfu_state_machine_and_requests, upload_abort_error_clr)
{
    ram_firmware store{};
    std::array<uint8_t, 5U> image{{1U, 2U, 3U, 4U, 5U}};
    store.seed(image);
    dfu_device dfu{0U, make_desc(), true, &store};
    EXPECT_EQ(dfu.state(), dfu_state::dfu_idle);

    std::array<uint8_t, 64U> up{};
    setup_packet upload{0xA1U, k_request_upload, 0U, 0U, 64U};
    auto r = dfu.handle_request(upload, up);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 5U); // short frame → dfuIDLE
    EXPECT_EQ(up[0], 1U);
    EXPECT_EQ(up[4], 5U);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_idle);

    // Start a longer upload then abort.
    store.seed(std::array<uint8_t, 80U>{});
    // Fill 80 bytes
    std::array<uint8_t, 80U> big{};
    big.fill(0xA5U);
    store.seed(big);
    r = dfu.handle_request(upload, up);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 64U);
    EXPECT_EQ(dfu.state(), dfu_state::dfu_upload_idle);

    setup_packet abort{0x21U, k_request_abort, 0U, 0U, 0U};
    r = dfu.handle_request(abort, {});
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(dfu.state(), dfu_state::dfu_idle);

    // Unexpected request in dfuIDLE with wLength=0 DNLOAD → error.
    setup_packet bad{0x21U, k_request_dnload, 0U, 0U, 0U};
    r = dfu.handle_request(bad, {});
    ASSERT_FALSE(r.has_value());
    EXPECT_EQ(dfu.state(), dfu_state::dfu_error);

    setup_packet clr{0x21U, k_request_clr_status, 0U, 0U, 0U};
    r = dfu.handle_request(clr, {});
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(dfu.state(), dfu_state::dfu_idle);
    EXPECT_EQ(dfu.status(), dfu_status::ok);

    std::array<uint8_t, 1U> state{};
    setup_packet get_state{0xA1U, k_request_get_state, 0U, 0U, 1U};
    r = dfu.handle_request(get_state, state);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(state[0], static_cast<uint8_t>(dfu_state::dfu_idle));
}

TEST(dfu_state_machine_and_requests, status_response_codec)
{
    status_response in{};
    in.b_status = static_cast<uint8_t>(dfu_status::ok);
    in.bw_poll_timeout = 0x010203U;
    in.b_state = static_cast<uint8_t>(dfu_state::dfu_dnbusy);
    in.i_string = 0U;
    std::array<uint8_t, 6U> bytes{};
    ASSERT_EQ(in.encode(bytes), error::ok);
    EXPECT_EQ(bytes[1], 0x03U);
    EXPECT_EQ(bytes[2], 0x02U);
    EXPECT_EQ(bytes[3], 0x01U);
    const auto out = status_response::decode(bytes);
    ASSERT_TRUE(out.has_value());
    EXPECT_EQ(out.value().bw_poll_timeout, 0x010203U);
    EXPECT_EQ(out.value().b_state, static_cast<uint8_t>(dfu_state::dfu_dnbusy));
}
