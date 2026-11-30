# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_module(iris_chipidea
    ALIAS iris::chipidea
    SOURCES
        ehci_mmio.cpp
    PUBLIC_DEPS iris::core
)

iris_add_tests(chipidea)
