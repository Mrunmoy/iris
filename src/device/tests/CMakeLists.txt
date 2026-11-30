# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_test_executable(test_device
    SOURCES
        test_contracts.cpp
        test_control_pipe.cpp
        test_control_transfers.cpp
        test_device_state.cpp
        test_request_routing.cpp
        test_sim_integration.cpp
        test_standard_requests.cpp
    DEPS
        iris::device
)
