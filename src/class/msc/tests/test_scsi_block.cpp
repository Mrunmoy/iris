// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_scsi_block.cpp
/// @brief SCSI block engine tests (USB-SCSI-001).

#include "iris/class/msc/scsi_block.hpp"
#include "iris/core/error.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

using iris::core::error;
using iris::msc::block_store;
using iris::msc::k_scsi_inquiry;
using iris::msc::k_scsi_read_10;
using iris::msc::k_scsi_read_capacity_10;
using iris::msc::k_scsi_test_unit_ready;
using iris::msc::k_scsi_write_10;
using iris::msc::k_sense_key_illegal_request;
using iris::msc::scsi_block_device;

namespace
{

class ram_store final : public block_store
{
public:
    explicit ram_store(const uint32_t blocks = 16U, const uint32_t block_size = 512U)
        : m_block_size(block_size)
        , m_data(blocks * block_size, 0U)
    {
    }

    [[nodiscard]] uint32_t block_count() const noexcept override
    {
        return static_cast<uint32_t>(m_data.size() / m_block_size);
    }
    [[nodiscard]] uint32_t block_size() const noexcept override
    {
        return m_block_size;
    }
    [[nodiscard]] error read_blocks(const uint32_t lba, const uint32_t count,
                                    const std::span<uint8_t> out) noexcept override
    {
        const size_t off = static_cast<size_t>(lba) * m_block_size;
        const size_t n = static_cast<size_t>(count) * m_block_size;
        if (off + n > m_data.size() || out.size() < n)
        {
            return error::invalid_argument;
        }
        for (size_t i = 0U; i < n; ++i)
        {
            out[i] = m_data[off + i];
        }
        return error::ok;
    }
    [[nodiscard]] error write_blocks(const uint32_t lba, const uint32_t count,
                                     const std::span<const uint8_t> in) noexcept override
    {
        const size_t off = static_cast<size_t>(lba) * m_block_size;
        const size_t n = static_cast<size_t>(count) * m_block_size;
        if (off + n > m_data.size() || in.size() < n)
        {
            return error::invalid_argument;
        }
        for (size_t i = 0U; i < n; ++i)
        {
            m_data[off + i] = in[i];
        }
        return error::ok;
    }

private:
    uint32_t m_block_size;
    std::vector<uint8_t> m_data;
};

} // namespace

TEST(scsi_block, inquiry_and_capacity)
{
    ram_store store{};
    scsi_block_device scsi{store};
    std::array<uint8_t, 36U> inquiry{};
    std::array<uint8_t, 6U> cdb{k_scsi_inquiry, 0, 0, 0, 36, 0};
    auto result = scsi.execute(cdb, inquiry);
    ASSERT_TRUE(result.success);
    EXPECT_EQ(result.data_length, 36U);
    EXPECT_EQ(inquiry[0], 0x00U);

    std::array<uint8_t, 8U> capacity{};
    std::array<uint8_t, 10U> cap_cdb{};
    cap_cdb[0] = k_scsi_read_capacity_10;
    result = scsi.execute(cap_cdb, capacity);
    ASSERT_TRUE(result.success);
    EXPECT_EQ(capacity[3], 15U); // last LBA = 15
    EXPECT_EQ(capacity[7], 0x00U);
    EXPECT_EQ(capacity[6], 0x02U); // 512 = 0x00000200
}

TEST(scsi_block, read_write_round_trip)
{
    ram_store store{};
    scsi_block_device scsi{store};
    std::array<uint8_t, 512U> pattern{};
    pattern.fill(0xA5U);
    std::array<uint8_t, 10U> write_cdb{};
    write_cdb[0] = k_scsi_write_10;
    write_cdb[5] = 1U; // LBA 1
    write_cdb[8] = 1U; // 1 block
    auto result = scsi.execute(write_cdb, pattern);
    ASSERT_TRUE(result.success);

    std::array<uint8_t, 512U> readback{};
    std::array<uint8_t, 10U> read_cdb{};
    read_cdb[0] = k_scsi_read_10;
    read_cdb[5] = 1U;
    read_cdb[8] = 1U;
    result = scsi.execute(read_cdb, readback);
    ASSERT_TRUE(result.success);
    EXPECT_EQ(readback, pattern);
}

TEST(scsi_block, unknown_opcode_sets_sense)
{
    ram_store store{};
    scsi_block_device scsi{store};
    std::array<uint8_t, 6U> cdb{0xFFU, 0, 0, 0, 0, 0};
    std::array<uint8_t, 1U> data{};
    const auto result = scsi.execute(cdb, data);
    EXPECT_FALSE(result.success);
    EXPECT_EQ(scsi.sense_key(), k_sense_key_illegal_request);
}

TEST(scsi_block, test_unit_ready)
{
    ram_store store{};
    scsi_block_device scsi{store};
    std::array<uint8_t, 6U> cdb{k_scsi_test_unit_ready, 0, 0, 0, 0, 0};
    const auto result = scsi.execute(cdb, {});
    EXPECT_TRUE(result.success);
}
