# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_test_executable(test_cdc_descriptors
    SOURCES test_cdc_descriptors.cpp
    DEPS iris::cdc
)

iris_add_test_executable(test_cdc_acm
    SOURCES test_cdc_acm.cpp
    DEPS iris::cdc
)

iris_add_test_executable(test_cdc_ecm
    SOURCES test_cdc_ecm.cpp
    DEPS iris::cdc
)

iris_add_test_executable(test_cdc_ncm
    SOURCES test_cdc_ncm.cpp
    DEPS iris::cdc
)

iris_add_test_executable(test_cdc_eem
    SOURCES test_cdc_eem.cpp
    DEPS iris::cdc
)

iris_add_test_executable(test_cdc_host_integration
    SOURCES test_cdc_host_integration.cpp
    DEPS iris::cdc
)
