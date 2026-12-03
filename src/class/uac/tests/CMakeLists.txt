# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_test_executable(test_uac
    SOURCES test_uac.cpp
    DEPS iris::uac
)

iris_add_test_executable(test_uac_streaming
    SOURCES test_uac_streaming.cpp
    DEPS iris::uac iris::host iris::device iris::pal iris::composite
)
