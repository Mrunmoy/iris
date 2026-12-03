# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

add_subdirectory(chipidea)
add_subdirectory(dwc2)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/xhci/CMakeLists.txt")
    add_subdirectory(xhci)
endif()
