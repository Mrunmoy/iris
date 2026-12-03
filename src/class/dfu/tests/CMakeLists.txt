# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_test_executable(test_dfu
    SOURCES test_dfu.cpp
    DEPS iris::dfu
)
