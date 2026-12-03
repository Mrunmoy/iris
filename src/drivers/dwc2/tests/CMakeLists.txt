# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_test_executable(test_dwc2
    SOURCES
        test_dwc2_channel.cpp
    DEPS
        iris::dwc2
)
