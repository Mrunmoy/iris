# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

add_subdirectory(core)
add_subdirectory(usb)
add_subdirectory(pal)
add_subdirectory(device)
add_subdirectory(host)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/otg/CMakeLists.txt")
    add_subdirectory(otg)
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/drivers/CMakeLists.txt")
    add_subdirectory(drivers)
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/class/CMakeLists.txt")
    add_subdirectory(class)
endif()
