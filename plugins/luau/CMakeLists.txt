include(FetchContent)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Luau 0.748. Populate here, then exclude the upstream CLI, tooling and
# dependency-only projects from the default build.
FetchContent_Declare(vise_luau
    URL "https://codeload.github.com/luau-lang/luau/tar.gz/3d91c9d5c280c95bfc4be63aac46012cf861d394"
    URL_HASH SHA256=4d88a27f5811761fced8ac81b5191dbeef2803b07127fc866272fb53f1c2ec90
    DOWNLOAD_EXTRACT_TIMESTAMP FALSE
    SOURCE_SUBDIR vise-populate-only
)
FetchContent_MakeAvailable(vise_luau)

set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
set(LUAU_BUILD_CLI OFF)
set(LUAU_BUILD_TESTS OFF)
set(LUAU_BUILD_WEB OFF)
set(LUAU_BUILD_SHARED OFF)
set(_vise_had_werror FALSE)
if(DEFINED CMAKE_COMPILE_WARNING_AS_ERROR)
    set(_vise_had_werror TRUE)
    set(_vise_saved_werror "${CMAKE_COMPILE_WARNING_AS_ERROR}")
endif()
set(CMAKE_COMPILE_WARNING_AS_ERROR OFF)
add_subdirectory("${vise_luau_SOURCE_DIR}" "${vise_luau_BINARY_DIR}" EXCLUDE_FROM_ALL)
if(_vise_had_werror)
    set(CMAKE_COMPILE_WARNING_AS_ERROR "${_vise_saved_werror}")
else()
    unset(CMAKE_COMPILE_WARNING_AS_ERROR)
endif()

foreach(_luau_target IN ITEMS Luau.Common Luau.Ast Luau.Bytecode Luau.Compiler Luau.VM)
    if(TARGET ${_luau_target})
        set_target_properties(${_luau_target} PROPERTIES POSITION_INDEPENDENT_CODE ON)
    endif()
endforeach()

add_library(vise_luau_plugin SHARED src/plugin.cpp src/directory_watch.cpp)
target_compile_features(vise_luau_plugin PRIVATE cxx_std_20)
target_link_libraries(vise_luau_plugin PRIVATE vise_luau_host_api Luau.Compiler Luau.VM)
if(WIN32)
    set_target_properties(vise_luau_plugin PROPERTIES
        PREFIX ""
        OUTPUT_NAME "vise-luau"
        SUFFIX ".asi"
    )
else()
    find_package(Threads REQUIRED)
    target_link_libraries(vise_luau_plugin PRIVATE Threads::Threads)
    set_target_properties(vise_luau_plugin PROPERTIES
        PREFIX "lib"
        OUTPUT_NAME "vise-luau"
        SUFFIX ".so"
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
    )
    if(UNIX AND NOT APPLE)
        target_link_options(vise_luau_plugin PRIVATE -Wl,--exclude-libs,ALL)
    endif()
endif()
if(MSVC)
    target_compile_options(vise_luau_plugin PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(vise_luau_plugin PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(VISE_BUILD_LUAU_PLUGIN)
    install(TARGETS vise_luau_plugin
        RUNTIME DESTINATION bin
        LIBRARY DESTINATION bin
    )
    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/README.md" DESTINATION .)
    install(FILES "${vise_luau_SOURCE_DIR}/LICENSE.txt" DESTINATION licenses RENAME Luau.txt)
    install(FILES "${PROJECT_SOURCE_DIR}/scripts/examples/hello.lua"
        DESTINATION examples RENAME hello.luau)
endif()
