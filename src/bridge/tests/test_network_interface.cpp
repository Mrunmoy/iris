// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_network_interface.cpp
/// @brief Stub network_interface covering the Charon-shaped bridge contract.

#include "iris/bridge/network_interface.hpp"
#include "iris/core/error.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace
{

class stub_network final : public iris::bridge::network_interface
{
public:
    [[nodiscard]] iris::core::error link_up() noexcept override
    {
        m_up = true;
        return iris::core::error::ok;
    }

    [[nodiscard]] iris::core::error link_down() noexcept override
    {
        m_up = false;
        return iris::core::error::ok;
    }

    [[nodiscard]] iris::core::error send_frame(std::span<const uint8_t> frame) noexcept override
    {
        if (!m_up)
        {
            return iris::core::error::invalid_state;
        }
        if (frame.size() > max_frame_bytes())
        {
            return iris::core::error::invalid_length;
        }
        m_last_tx_len = frame.size();
        return iris::core::error::ok;
    }

    [[nodiscard]] iris::core::result<size_t> poll_rx(std::span<uint8_t> buffer) noexcept override
    {
        if (m_rx_len == 0U)
        {
            return iris::core::error::would_block;
        }
        if (buffer.size() < m_rx_len)
        {
            return iris::core::error::no_buffer;
        }
        for (size_t i = 0U; i < m_rx_len; ++i)
        {
            buffer[i] = m_rx[i];
        }
        const size_t n = m_rx_len;
        m_rx_len = 0U;
        return n;
    }

    [[nodiscard]] size_t max_frame_bytes() const noexcept override
    {
        return m_max_frame;
    }

    void set_max_frame_bytes(const size_t bytes) noexcept
    {
        m_max_frame = bytes;
    }

    [[nodiscard]] const std::array<uint8_t, 6U>& mac_address() const noexcept override
    {
        return m_mac;
    }

    void queue_rx(std::span<const uint8_t> frame) noexcept
    {
        m_rx_len = frame.size() < m_rx.size() ? frame.size() : m_rx.size();
        for (size_t i = 0U; i < m_rx_len; ++i)
        {
            m_rx[i] = frame[i];
        }
    }

    [[nodiscard]] bool up() const noexcept
    {
        return m_up;
    }

    [[nodiscard]] size_t last_tx_len() const noexcept
    {
        return m_last_tx_len;
    }

private:
    bool m_up{false};
    size_t m_max_frame{1514U};
    size_t m_last_tx_len{0U};
    size_t m_rx_len{0U};
    std::array<uint8_t, 6U> m_mac{{0x02U, 0x00U, 0x00U, 0x00U, 0x00U, 0x01U}};
    std::array<uint8_t, 1514U> m_rx{};
};

} // namespace

TEST(network_interface, link_and_mac)
{
    stub_network net{};
    EXPECT_FALSE(net.up());
    EXPECT_EQ(net.link_up(), iris::core::error::ok);
    EXPECT_TRUE(net.up());
    EXPECT_EQ(net.max_frame_bytes(), 1514U);
    EXPECT_EQ(net.mtu(), 1500U);
    EXPECT_EQ(net.mac_address()[0], 0x02U);
    EXPECT_EQ(net.link_down(), iris::core::error::ok);
    EXPECT_FALSE(net.up());
}

TEST(network_interface, send_and_poll_rx)
{
    stub_network net{};
    ASSERT_EQ(net.link_up(), iris::core::error::ok);
    const std::array<uint8_t, 14U> frame{0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0x02U,
                                         0x00U, 0x00U, 0x00U, 0x00U, 0x01U, 0x08U, 0x00U};
    EXPECT_EQ(net.send_frame(frame), iris::core::error::ok);
    EXPECT_EQ(net.last_tx_len(), 14U);

    std::array<uint8_t, 64U> rx{};
    EXPECT_EQ(net.poll_rx(rx).err(), iris::core::error::would_block);
    net.queue_rx(frame);
    const auto n = net.poll_rx(rx);
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(n.value(), 14U);
    EXPECT_EQ(rx[12], 0x08U);
}

namespace
{

/// Implements only the pure virtuals so the defaulted sizing contract is observable.
class minimal_network final : public iris::bridge::network_interface
{
public:
    [[nodiscard]] iris::core::error link_up() noexcept override
    {
        return iris::core::error::ok;
    }
    [[nodiscard]] iris::core::error link_down() noexcept override
    {
        return iris::core::error::ok;
    }
    [[nodiscard]] iris::core::error send_frame(std::span<const uint8_t>) noexcept override
    {
        return iris::core::error::ok;
    }
    [[nodiscard]] iris::core::result<size_t> poll_rx(std::span<uint8_t>) noexcept override
    {
        return iris::core::error::would_block;
    }
    [[nodiscard]] const std::array<uint8_t, 6U>& mac_address() const noexcept override
    {
        return m_mac;
    }

private:
    std::array<uint8_t, 6U> m_mac{};
};

} // namespace

TEST(network_interface, default_frame_sizing_excludes_fcs)
{
    const minimal_network net{};
    EXPECT_EQ(iris::bridge::network_interface::k_ethernet_header_bytes, 14U);
    EXPECT_EQ(net.max_frame_bytes(), iris::bridge::network_interface::k_default_max_frame_bytes);
    EXPECT_EQ(net.max_frame_bytes(), 1514U);
    EXPECT_EQ(net.mtu(), 1500U);
}

TEST(network_interface, mtu_tracks_overridden_max_frame)
{
    stub_network net{};
    net.set_max_frame_bytes(9014U); // jumbo
    EXPECT_EQ(net.mtu(), 9000U);
    net.set_max_frame_bytes(10U); // degenerate: never underflows
    EXPECT_EQ(net.mtu(), 0U);
}

TEST(network_interface, send_rejects_frame_above_max_frame_bytes)
{
    stub_network net{};
    ASSERT_EQ(net.link_up(), iris::core::error::ok);
    std::array<uint8_t, 1515U> big{};
    EXPECT_EQ(net.send_frame(big), iris::core::error::invalid_length);
    EXPECT_EQ(net.send_frame(std::span<const uint8_t>(big.data(), 1514U)), iris::core::error::ok);
}

TEST(network_interface, send_rejected_when_link_down)
{
    stub_network net{};
    const std::array<uint8_t, 14U> frame{};
    EXPECT_EQ(net.send_frame(frame), iris::core::error::invalid_state);
}
