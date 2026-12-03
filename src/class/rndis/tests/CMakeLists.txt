# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_test_executable(test_rndis
    SOURCES test_rndis.cpp
    DEPS iris::rndis
)

iris_add_test_executable(test_rndis_host_integration
    SOURCES test_rndis_host_integration.cpp
    DEPS iris::rndis
)
target_include_directories(test_rndis_host_integration PRIVATE ${PROJECT_SOURCE_DIR}/src/class/cdc/tests)
