# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_module(iris_chipidea
    ALIAS iris::chipidea
    SOURCES
        ehci_mmio.cpp
        chipidea_hcd.cpp
        chipidea_dcd.cpp
    PUBLIC_DEPS iris::core iris::pal iris::usb
)

iris_add_tests(chipidea)
