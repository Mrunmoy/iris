# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_test_executable(test_otg
    SOURCES
        test_otg_descriptor.cpp
        test_otg_fsm.cpp
    DEPS
        iris::otg
)
