# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_test_executable(test_network_interface
    SOURCES
        test_network_interface.cpp
    DEPS
        iris::bridge
)
