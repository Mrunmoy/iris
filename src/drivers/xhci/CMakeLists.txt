# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

# Header-only forward-compat seams for xHCI (no schedule / port bring-up).
iris_add_module(iris_xhci
    ALIAS iris::xhci
    INTERFACE
)

iris_add_tests(xhci)
