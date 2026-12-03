include(FetchContent)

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

set(sample "${CMAKE_CURRENT_SOURCE_DIR}/tick.luau")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${sample}")
file(READ "${sample}" sample_source)
configure_file(tick_source.hpp.in tick_source.hpp @ONLY)

add_executable(vise_offline_luau luau_smoke.cpp)
target_include_directories(vise_offline_luau PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(vise_offline_luau PRIVATE vise::offline_core Luau.Compiler Luau.VM)
vise_offline_warnings(vise_offline_luau)

add_test(NAME vise.offline.luau_reload COMMAND vise_offline_luau)
set_tests_properties(vise.offline.luau_reload PROPERTIES TIMEOUT 15)
