// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file fuzz_bot_cbw.cpp
/// @brief libFuzzer entry for MSC BOT CBW/CSW codecs (USB-MSC-BOT-1.0 Tables 5.1–5.2).

#include "fuzz_common.hpp"
#include "iris/class/msc/bot.hpp"
#include "iris/class/msc/scsi_block.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

#if defined(IRIS_FUZZ_SMOKE)
namespace
{

// Valid CBW: INQUIRY (6-byte CDB), data-in, LUN 0 (USB-MSC-BOT-1.0 Table 5.1).
constexpr uint8_t k_valid_cbw[] = {
    0x55U, 0x53U, 0x42U, 0x43U, // dCBWSignature "USBC"
    0x01U, 0x00U, 0x00U, 0x00U, // dCBWTag
    0x24U, 0x00U, 0x00U, 0x00U, // dCBWDataTransferLength = 36
    0x80U,                      // bmCBWFlags data-in
    0x00U,                      // bCBWLUN
    0x06U,                      // bCBWCBLength
    0x12U, 0x00U, 0x00U, 0x00U, 0x24U, 0x00U, 0x00U, 0x00U,
    0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
};

constexpr uint8_t k_valid_csw[] = {
    0x55U, 0x53U, 0x42U, 0x53U, // dCSWSignature "USBS"
    0x01U, 0x00U, 0x00U, 0x00U, // dCSWTag
    0x00U, 0x00U, 0x00U, 0x00U, // dCSWDataResidue
    0x00U,                      // bCSWStatus = Passed
};

constexpr uint8_t k_bad_sig[] = {
    0x00U, 0x00U, 0x00U, 0x00U, 0x01U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
    0x00U, 0x00U, 0x00U, 0x06U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
    0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
};

constexpr uint8_t k_short[] = {0x55U, 0x53U, 0x42U, 0x43U};

} // namespace
#endif

namespace
{
class memory_store final : public iris::msc::block_store
{
public:
    [[nodiscard]] uint32_t block_count() const noexcept override
    {
        return 8;
    }
    [[nodiscard]] uint32_t block_size() const noexcept override
    {
        return 64;
    }
    [[nodiscard]] iris::core::error read_blocks(uint32_t lba, uint32_t count,
                                                std::span<uint8_t> out) noexcept override
    {
        iris::fuzz::require(lba <= 8 && count <= 8 - lba && out.size() == count * 64U);
        std::copy_n(m_bytes.begin() + lba * 64U, out.size(), out.begin());
        return iris::core::error::ok;
    }
    [[nodiscard]] iris::core::error write_blocks(uint32_t lba, uint32_t count,
                                                 std::span<const uint8_t> in) noexcept override
    {
        iris::fuzz::require(lba <= 8 && count <= 8 - lba && in.size() == count * 64U);
        std::copy(in.begin(), in.end(), m_bytes.begin() + lba * 64U);
        return iris::core::error::ok;
    }

private:
    std::array<uint8_t, 512> m_bytes{};
};
void exercise_scsi(std::span<const uint8_t> cdb) noexcept
{
    memory_store store;
    iris::msc::scsi_block_device device(store);
    std::array<uint8_t, 512> buffer{};
    const auto plan = device.plan(cdb);
    const auto result = device.execute(cdb, buffer);
    if (result.success)
    {
        iris::fuzz::require(plan.valid_cdb && result.data_length == plan.device_length);
        iris::fuzz::require(result.data_length <= buffer.size());
    }
}
} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    const std::span<const uint8_t> wire(data, size);
    iris::fuzz::codec<iris::msc::cbw>(wire);
    iris::fuzz::codec<iris::msc::csw>(wire);
    exercise_scsi(wire);
    const auto cbw = iris::msc::cbw::decode(wire);
    if (cbw.has_value())
    {
        exercise_scsi(
            std::span<const uint8_t>(cbw.value().cbwcb).first(cbw.value().b_cbw_cb_length));
    }
    return 0;
}

#if defined(IRIS_FUZZ_SMOKE)

namespace iris::fuzz
{

[[nodiscard]] std::span<const corpus_item> smoke_corpus() noexcept
{
    static constexpr uint8_t read[] = {0x28, 0, 0, 0, 0, 0, 0, 0, 1, 0};
    static constexpr uint8_t write[] = {0x2a, 0, 0, 0, 0, 0, 0, 0, 1, 0};
    static constexpr uint8_t capacity[] = {0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    static constexpr uint8_t sense[] = {3, 0, 0, 0, 18, 0};
    static const corpus_item items[] = {
        {"read", read},
        {"write", write},
        {"capacity", capacity},
        {"sense", sense},
        {"valid_cbw", std::span<const uint8_t>(k_valid_cbw)},
        {"valid_csw", std::span<const uint8_t>(k_valid_csw)},
        {"bad_signature", std::span<const uint8_t>(k_bad_sig)},
        {"short", std::span<const uint8_t>(k_short)},
    };
    return items;
}

} // namespace iris::fuzz

#endif
