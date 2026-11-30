# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_test_executable(test_pal
    SOURCES
        test_sim_bus.cpp
        test_contracts.cpp
        test_manual_clock.cpp
        test_mock_detail.cpp
        test_mock_device_controller.cpp
        test_mock_host_controller.cpp
    DEPS
        iris::pal
)
