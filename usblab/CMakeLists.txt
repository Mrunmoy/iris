# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>
#
# UsbLab: host-side Linux USB/IP + vhci_hcd interop harness.
# Enabled by IRIS_BUILD_USBLAB when the Linux adapter is on.

add_library(iris_usblab STATIC
    vhci_interop.cpp
)
add_library(iris::usblab ALIAS iris_usblab)

target_include_directories(iris_usblab PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
target_compile_features(iris_usblab PUBLIC cxx_std_20)
iris_apply_warnings(iris_usblab)
target_link_libraries(iris_usblab PUBLIC iris::usbip)

# Host-only tooling may use the heap (std::string / iostreams).
if(IRIS_ENABLE_SANITIZERS AND NOT CMAKE_CROSSCOMPILING)
    target_compile_options(iris_usblab PRIVATE -fsanitize=address,undefined -fno-sanitize=vptr -fno-omit-frame-pointer)
    target_link_options(iris_usblab PRIVATE -fsanitize=address,undefined -fno-sanitize=vptr)
endif()

if(NOT CMAKE_CROSSCOMPILING)
    add_executable(iris_usblab_server usblab_server.cpp)
    target_compile_features(iris_usblab_server PRIVATE cxx_std_20)
    iris_apply_warnings(iris_usblab_server)
    target_link_libraries(iris_usblab_server PRIVATE
        iris::usblab iris::device iris::msc iris::cdc iris::rndis iris::hid iris::dfu
        iris::composite iris::usb iris::core
    )
    if(IRIS_ENABLE_SANITIZERS)
        target_compile_options(iris_usblab_server PRIVATE -fsanitize=address,undefined -fno-sanitize=vptr -fno-omit-frame-pointer)
        target_link_options(iris_usblab_server PRIVATE -fsanitize=address,undefined -fno-sanitize=vptr)
    endif()
endif()

iris_tests_enabled(usblab _usblab_tests_on)
if(_usblab_tests_on AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
    add_subdirectory(tests)
endif()
