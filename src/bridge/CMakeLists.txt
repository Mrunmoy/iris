# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_module(iris_bridge
    INTERFACE
    ALIAS iris::bridge
    PUBLIC_DEPS iris::core
)

iris_add_tests(bridge)
