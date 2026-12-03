# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>
#
# End-to-end specification conformance suites. Every test name embeds the
# requirement ID from docs/SPEC_TRACEABILITY.md; all tests carry the
# "conformance" CTest label so they can be selected with `ctest -L conformance`.

function(iris_add_conformance_test name)
    cmake_parse_arguments(ARG "" "" "SOURCES;DEPS" ${ARGN})

    add_executable(${name} ${ARG_SOURCES})
    target_compile_features(${name} PRIVATE cxx_std_20)
    iris_apply_warnings(${name})
    if(IRIS_ENABLE_SANITIZERS AND NOT CMAKE_CROSSCOMPILING)
        target_compile_options(${name} PRIVATE
            -fsanitize=address,undefined -fno-sanitize=vptr -fno-omit-frame-pointer)
        target_link_options(${name} PRIVATE -fsanitize=address,undefined -fno-sanitize=vptr)
    endif()
    target_link_libraries(${name} PRIVATE ${ARG_DEPS} GTest::gtest_main GTest::gmock)
    gtest_discover_tests(${name}
        DISCOVERY_TIMEOUT 30
        PROPERTIES LABELS "conformance"
    )
endfunction()

iris_add_conformance_test(test_conformance_ch9_sim
    SOURCES test_conformance_ch9_sim.cpp
    DEPS iris::host iris::device iris::pal iris::usb iris::core
)

iris_add_conformance_test(test_conformance_host_otg_msc
    SOURCES test_conformance_host_otg_msc.cpp
    DEPS iris::host iris::otg iris::chipidea iris::dwc2 iris::msc iris::device iris::pal
         iris::usb iris::core
)

iris_add_conformance_test(test_conformance_net_hid_dfu
    SOURCES test_conformance_net_hid_dfu.cpp
    DEPS iris::cdc iris::rndis iris::hid iris::dfu iris::device iris::pal iris::usb iris::core
)

iris_add_conformance_test(test_conformance_av_composite_usbip
    SOURCES test_conformance_av_composite_usbip.cpp
    DEPS iris::uac iris::uvc iris::composite iris::usbip iris::xhci iris::device iris::pal
         iris::usb iris::core
)

iris_add_conformance_test(test_conformance_drivers_host_classes
    SOURCES test_conformance_drivers_host_classes.cpp
    DEPS iris::msc iris::chipidea iris::dwc2 iris::host iris::device iris::pal iris::usb iris::core
)
