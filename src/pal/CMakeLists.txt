# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_module(iris_pal
    ALIAS iris::pal
    INTERFACE
    PUBLIC_DEPS iris::core iris::usb
)

iris_add_tests(pal)
