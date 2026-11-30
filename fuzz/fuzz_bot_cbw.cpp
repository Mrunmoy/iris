// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file fuzz_bot_cbw.cpp
/// @brief libFuzzer entry for MSC BOT CBW/CSW codecs (USB-MSC-BOT-1.0 Tables 5.1–5.2).

#include "fuzz_common.hpp"
#include "iris/class/msc/bot.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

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

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    const auto bytes = std::span<const uint8_t>(data, size);
    const auto cbw = iris::msc::cbw::decode(bytes);
    if (cbw.has_value())
    {
        (void)cbw.value().data_in();
        uint8_t out[iris::msc::k_cbw_size]{};
        (void)cbw.value().encode(out);
    }
    const auto csw = iris::msc::csw::decode(bytes);
    if (csw.has_value())
    {
        uint8_t out[iris::msc::k_csw_size]{};
        (void)csw.value().encode(out);
    }
    return 0;
}

#if defined(IRIS_FUZZ_SMOKE)

namespace iris::fuzz
{

[[nodiscard]] std::span<const corpus_item> smoke_corpus() noexcept
{
    static const corpus_item items[] = {
        {"valid_cbw", std::span<const uint8_t>(k_valid_cbw)},
        {"valid_csw", std::span<const uint8_t>(k_valid_csw)},
        {"bad_signature", std::span<const uint8_t>(k_bad_sig)},
        {"short", std::span<const uint8_t>(k_short)},
    };
    return items;
}

} // namespace iris::fuzz

#endif
