// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#if defined(IRIS_FUZZ_SMOKE)

#include "fuzz_common.hpp"

#include <cstdio>
#include <cstdlib>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size);
namespace iris::fuzz
{
[[nodiscard]] std::span<const corpus_item> smoke_corpus() noexcept;
}
namespace
{
[[nodiscard]] uint32_t next_random(uint32_t& state) noexcept
{
    state ^= state << 13U;
    state ^= state >> 17U;
    state ^= state << 5U;
    return state;
}
} // namespace
int main()
{
    uint32_t random = 0x49524953U;
    size_t runs = 0;
    const auto run = [&](std::span<const uint8_t> bytes) noexcept
    {
        iris::fuzz::require(LLVMFuzzerTestOneInput(bytes.data(), bytes.size()) == 0);
        ++runs;
    };
    for (const auto& item : iris::fuzz::smoke_corpus())
    {
        run(item.bytes);
        for (size_t mutation = 0; mutation < 200; ++mutation)
        {
            std::array<uint8_t, 4096> buffer{};
            iris::fuzz::require(item.bytes.size() + 32 <= buffer.size());
            std::copy(item.bytes.begin(), item.bytes.end(), buffer.begin());
            size_t length = item.bytes.size();
            const size_t offset = length == 0 ? 0 : next_random(random) % length;
            switch (mutation % 5)
            {
                case 0:
                    if (length != 0)
                    {
                        buffer[offset] ^= static_cast<uint8_t>(1U << (next_random(random) % 8));
                    }
                    break;
                case 1: length = next_random(random) % (length + 1); break;
                case 2:
                {
                    const size_t extra = 1 + next_random(random) % 32;
                    for (size_t i = 0; i < extra; ++i)
                    {
                        buffer[length++] = static_cast<uint8_t>(next_random(random));
                    }
                    break;
                }
                case 3:
                    if (length != 0)
                    {
                        buffer[offset] = 0;
                    }
                    break;
                default:
                    if (length != 0)
                    {
                        buffer[offset] = 0xff;
                    }
                    break;
            }
            run(std::span<const uint8_t>(buffer).first(length));
        }
    }
    // Guarantee every length 0..128, then continue the same seeded stream.
    for (size_t i = 0; i < 500; ++i)
    {
        std::array<uint8_t, 128> buffer{};
        const size_t length = i < 129 ? i : next_random(random) % 129;
        for (size_t j = 0; j < length; ++j)
        {
            buffer[j] = static_cast<uint8_t>(next_random(random));
        }
        run(std::span<const uint8_t>(buffer).first(length));
    }
    std::printf("%s: %zu deterministic inputs passed\n", IRIS_FUZZ_HARNESS_NAME, runs);
    return EXIT_SUCCESS;
}

#endif
