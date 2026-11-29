# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_module(iris_device
    ALIAS iris::device
    INTERFACE
    PUBLIC_DEPS iris::core iris::usb iris::pal
)

iris_add_tests(device)
