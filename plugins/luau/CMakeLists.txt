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
add_subdirectory("${vise_luau_SOURCE_DIR}" "${vise_luau_BINARY_DIR}" EXCLUDE_FROM_ALL)

add_library(vise_luau_host_api INTERFACE)
target_include_directories(vise_luau_host_api INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(vise_luau_host_api INTERFACE vise::sdk)

add_library(vise_luau_plugin SHARED src/plugin.cpp src/directory_watch.cpp)
target_link_libraries(vise_luau_plugin PRIVATE vise_luau_host_api Luau.Compiler Luau.VM)
set_target_properties(vise_luau_plugin PROPERTIES
    PREFIX ""
    OUTPUT_NAME "vise-luau"
    SUFFIX ".asi"
)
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
    install(FILES
        "${PROJECT_SOURCE_DIR}/sdk/include/vise.h"
        "${PROJECT_SOURCE_DIR}/sdk/include/vise.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/include/vise_luau.h"
        DESTINATION include
    )
    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/README.md" DESTINATION .)
    install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" DESTINATION licenses RENAME VISE.txt)
    install(FILES "${vise_luau_SOURCE_DIR}/LICENSE.txt" DESTINATION licenses RENAME Luau.txt)
    install(FILES "${PROJECT_SOURCE_DIR}/scripts/examples/hello.lua"
        DESTINATION examples RENAME hello.luau)
endif()
