#SPDX - License - Identifier : MIT
#Copyright(c) 2026 Mrunmoy < mrunmoy @gmail.com>
#
#Parser fuzz harnesses.Host - debug always builds deterministic smoke runners that
#exercise LLVMFuzzerTestOneInput with fixed corpora.When IRIS_ENABLE_LIBFUZZER is
#ON and the compiler is Clang, also build standalone libFuzzer binaries.

set(_iris_fuzz_harnesses fuzz_setup_packet fuzz_descriptors fuzz_bot_cbw)

#harness->public dependency
    set(_fuzz_setup_packet_deps iris::usb) set(_fuzz_descriptors_deps iris::usb) set(
        _fuzz_bot_cbw_deps iris::msc)

        foreach (_harness IN LISTS _iris_fuzz_harnesses) set(_deps ${_${_harness} _deps})

#Deterministic smoke runner for CI / host - debug(no libFuzzer required).
            add_executable(${_harness} _smoke ${_harness}.cpp fuzz_smoke_main.cpp)
                target_compile_features(${_harness} _smoke PRIVATE cxx_std_20) iris_apply_warnings(
                    ${_harness} _smoke) if (IRIS_ENABLE_SANITIZERS AND NOT CMAKE_CROSSCOMPILING)
                    target_compile_options(${_harness} _smoke PRIVATE - fsanitize = address,
                                           undefined - fno - sanitize = vptr - fno - omit - frame -
                                                                        pointer)
                        target_link_options(${_harness} _smoke PRIVATE - fsanitize = address,
                                            undefined - fno - sanitize = vptr) endif()
                            target_compile_definitions(${_harness} _smoke PRIVATE IRIS_FUZZ_SMOKE =
                                                           1 IRIS_FUZZ_HARNESS_NAME = "${_harness}")
                                target_link_libraries(${_harness} _smoke PRIVATE ${
                                    _deps}) target_include_directories(${
                                    _harness} _smoke PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")

                                    add_test(NAME ${_harness} _smoke COMMAND ${
                                        _harness} _smoke) set_tests_properties(${
                                        _harness} _smoke PROPERTIES LABELS "fuzz")

                                        if (IRIS_ENABLE_LIBFUZZER AND CMAKE_CXX_COMPILER_ID MATCHES
                                            "Clang") add_executable(${_harness} ${_harness}.cpp)
                                            target_compile_features(${_harness} PRIVATE cxx_std_20)
                                                iris_apply_warnings(${_harness})
                                                    target_compile_options(${_harness} PRIVATE -
                                                                               fsanitize = fuzzer,
                                                                           address,
                                                                           undefined - fno - omit -
                                                                               frame - pointer)
                                                        target_link_options(${_harness} PRIVATE -
                                                                                fsanitize = fuzzer,
                                                                            address, undefined)
                                                            target_link_libraries(${
                                                                _harness} PRIVATE ${_deps})
                                                                target_include_directories(
                                                                    ${_harness} PRIVATE
                                                                    "${CMAKE_CURRENT_SOURCE_DIR}")
                                                                    endif() endforeach()
