# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_test_executable(test_composite
    SOURCES test_composite_builder.cpp
    DEPS iris::composite
)
