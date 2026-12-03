# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_test_executable(test_chipidea
    SOURCES
        test_ehci_structures.cpp
        test_ehci_mmio.cpp
        test_chipidea_hcd_dcd.cpp
    DEPS
        iris::chipidea
        iris::device
)
