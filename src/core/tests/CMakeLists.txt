# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_test_executable(test_core
    SOURCES
        test_error.cpp
        test_byte_order.cpp
        test_fixed_vector.cpp
        test_ring_buffer.cpp
        test_object_pool.cpp
        test_event_bus.cpp
        test_timer_scheduler.cpp
    DEPS
        iris::core
)
