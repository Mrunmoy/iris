# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_test_executable(test_xhci_seams
    SOURCES
        test_xhci_seams.cpp
    DEPS
        iris::xhci
        iris::host
)
