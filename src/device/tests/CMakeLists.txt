# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_test_executable(test_device
    SOURCES
        test_contracts.cpp
    DEPS
        iris::device
)
