# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_test_executable(test_uvc
    SOURCES test_uvc.cpp
    DEPS iris::uvc
)

iris_add_test_executable(test_uvc_streaming
    SOURCES test_uvc_streaming.cpp
    DEPS iris::uvc iris::host iris::device iris::pal iris::composite
)
