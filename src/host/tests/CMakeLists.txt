# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_test_executable(test_host
    SOURCES
        test_bandwidth_scheduler.cpp
        test_hub.cpp
        test_hub_host.cpp
        test_host_enumeration.cpp
    DEPS
        iris::host
        iris::device
)
