# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_test_executable(test_core
    SOURCES
        test_error.cpp
    DEPS
        iris::core
)
