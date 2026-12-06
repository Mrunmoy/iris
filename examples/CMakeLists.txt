# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>
#
# Runnable, zero-heap C++20 examples for every USB class and porting pattern.

if(CMAKE_CROSSCOMPILING)
    return()
endif()

function(iris_add_example name source)
    add_executable(${name} "${source}")
    target_compile_features(${name} PRIVATE cxx_std_20)
    iris_apply_warnings(${name})
    iris_apply_embedded_flags(${name})
    target_link_libraries(${name} PRIVATE ${ARGN})
    if(IRIS_BUILD_TESTS)
        add_test(NAME ${name} COMMAND ${name})
        set_tests_properties(${name} PROPERTIES LABELS "examples")
    endif()
endfunction()

iris_add_example(example_01_cdc_acm_serial 01_cdc_acm_serial.cpp
    iris::cdc iris::device iris::host iris::pal iris::usb iris::core)

iris_add_example(example_02_msc_flash_drive 02_msc_flash_drive.cpp
    iris::msc iris::device iris::host iris::pal iris::usb iris::core)

iris_add_example(example_03_hid_keyboard 03_hid_keyboard.cpp
    iris::hid iris::device iris::host iris::pal iris::usb iris::core)

iris_add_example(example_04_usb_ethernet 04_usb_ethernet.cpp
    iris::cdc iris::bridge iris::device iris::host iris::pal iris::usb iris::core)

iris_add_example(example_05_dfu_firmware_update 05_dfu_firmware_update.cpp
    iris::dfu iris::device iris::usb iris::core)

iris_add_example(example_06_uac_audio_stream 06_uac_audio_stream.cpp
    iris::uac iris::composite iris::device iris::host iris::pal iris::usb iris::core)

iris_add_example(example_07_uvc_camera_stream 07_uvc_camera_stream.cpp
    iris::uvc iris::composite iris::device iris::host iris::pal iris::usb iris::core)

iris_add_example(example_08_composite_iad 08_composite_iad.cpp
    iris::composite iris::cdc iris::hid iris::device iris::host iris::pal iris::usb iris::core)

iris_add_example(example_09_otg_dual_role 09_otg_dual_role.cpp
    iris::otg iris::usb iris::core)

iris_add_example(example_10_rtos_and_hardware_port 10_rtos_and_hardware_port.cpp
    iris::dwc2 iris::cdc iris::device iris::pal iris::usb iris::core)
