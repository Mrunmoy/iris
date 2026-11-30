# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_module(iris_device
    ALIAS iris::device
    SOURCES
        ch9_handler.cpp
        control_pipe.cpp
        device_stack.cpp
    PUBLIC_DEPS iris::core iris::usb iris::pal
)

# Module-private Chapter 9 constants (not visible to dependents).
target_include_directories(iris_device PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/private")

iris_add_tests(device)
