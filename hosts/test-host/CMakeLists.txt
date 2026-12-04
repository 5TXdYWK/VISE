function(vise_offline_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 $<$<COMPILE_LANGUAGE:CXX>:/permissive-> /utf-8)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()

if(BUILD_TESTING)
    add_executable(vise_offline_core_tests core_tests.cpp)
    target_link_libraries(vise_offline_core_tests PRIVATE vise::offline_core)
    vise_offline_warnings(vise_offline_core_tests)

    foreach(scenario IN ITEMS registration dispatch lifecycle shutdown deferred_stop)
        add_test(NAME vise.offline.core.${scenario}
                 COMMAND vise_offline_core_tests ${scenario})
        set_tests_properties(vise.offline.core.${scenario} PROPERTIES TIMEOUT 15)
    endforeach()
endif()

if(TARGET hello_asi)
    add_library(vise_rejected_fixture SHARED rejected_fixture.cpp)
    target_link_libraries(vise_rejected_fixture PRIVATE vise::sdk)
    set_target_properties(vise_rejected_fixture PROPERTIES
        PREFIX ""
        OUTPUT_NAME "rejected"
        SUFFIX ".asi"
    )
    vise_offline_warnings(vise_rejected_fixture)

    add_library(vise_c_abi_fixture SHARED c_abi_fixture.c)
    target_link_libraries(vise_c_abi_fixture PRIVATE vise::sdk)
    set_target_properties(vise_c_abi_fixture PROPERTIES PREFIX "" OUTPUT_NAME "c-abi" SUFFIX ".asi")
    vise_offline_warnings(vise_c_abi_fixture)

    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/fixtures.hpp" CONTENT [=[
#pragma once
constexpr auto hello_fixture = u8R"vise($<TARGET_FILE:hello_asi>)vise";
constexpr auto rejected_fixture = u8R"vise($<TARGET_FILE:vise_rejected_fixture>)vise";
constexpr auto c_fixture = u8R"vise($<TARGET_FILE:vise_c_abi_fixture>)vise";
]=])

    add_executable(vise_offline_smoke main.cpp)
    target_include_directories(vise_offline_smoke PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>")
    target_link_libraries(vise_offline_smoke PRIVATE vise::offline_core ${CMAKE_DL_LIBS})
    add_dependencies(vise_offline_smoke hello_asi vise_rejected_fixture vise_c_abi_fixture)
    vise_offline_warnings(vise_offline_smoke)

    if(BUILD_TESTING)
        add_test(NAME vise.offline.hello_asi COMMAND vise_offline_smoke)
        add_test(NAME vise.offline.c_abi COMMAND vise_offline_smoke c_abi)
        set_tests_properties(vise.offline.hello_asi vise.offline.c_abi PROPERTIES TIMEOUT 15)
    endif()
endif()

if(VISE_BUILD_LUAU_TESTS)
    if(NOT BUILD_TESTING)
        message(FATAL_ERROR "VISE_BUILD_LUAU_TESTS requires BUILD_TESTING")
    endif()
    add_subdirectory(luau)
endif()
