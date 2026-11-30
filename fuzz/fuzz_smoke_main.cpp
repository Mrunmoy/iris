// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file fuzz_smoke_main.cpp
/// @brief Deterministic runner that feeds fixed corpora into LLVMFuzzerTestOneInput.

#include "fuzz_common.hpp"

#include <cstdio>
#include <cstdlib>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size);

namespace iris::fuzz
{
[[nodiscard]] std::span<const corpus_item> smoke_corpus() noexcept;
}

int main()
{
    const auto corpus = iris::fuzz::smoke_corpus();
    int failures = 0;
    for (const auto& item : corpus)
    {
        const int rc = LLVMFuzzerTestOneInput(item.bytes.data(), item.bytes.size());
        if (rc != 0)
        {
            std::fprintf(stderr, "fuzz smoke %s/%s returned %d\n", IRIS_FUZZ_HARNESS_NAME,
                         item.name, rc);
            ++failures;
        }
    }
    if (failures != 0)
    {
        return EXIT_FAILURE;
    }
    std::printf("fuzz smoke %s: %zu corpora ok\n", IRIS_FUZZ_HARNESS_NAME, corpus.size());
    return EXIT_SUCCESS;
}
