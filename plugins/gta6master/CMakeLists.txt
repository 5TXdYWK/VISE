if(NOT WIN32)
    return()
endif()

include(FetchContent)

FetchContent_GetProperties(vise_imgui)
if(NOT vise_imgui_POPULATED)
    if(NOT DEFINED FETCHCONTENT_SOURCE_DIR_VISE_IMGUI AND EXISTS "F:/temp/imgui-src/imgui-1.91.6/imgui.h")
        set(FETCHCONTENT_SOURCE_DIR_VISE_IMGUI "F:/temp/imgui-src/imgui-1.91.6")
    endif()
    FetchContent_Declare(vise_imgui
        URL "https://github.com/ocornut/imgui/archive/refs/tags/v1.91.6.zip"
        URL_HASH SHA256=549963a124817c03514ceb9d3f49d4a5a4c10bdc747fdc62d3797b9b2030135f
        DOWNLOAD_EXTRACT_TIMESTAMP FALSE
        SOURCE_SUBDIR vise-populate-only
    )
    FetchContent_MakeAvailable(vise_imgui)
endif()

add_library(vise_gta6master_imgui STATIC
    "${vise_imgui_SOURCE_DIR}/imgui.cpp"
    "${vise_imgui_SOURCE_DIR}/imgui_draw.cpp"
    "${vise_imgui_SOURCE_DIR}/imgui_tables.cpp"
    "${vise_imgui_SOURCE_DIR}/imgui_widgets.cpp"
    "${vise_imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp"
    "${vise_imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp"
)
target_include_directories(vise_gta6master_imgui SYSTEM PUBLIC
    "${vise_imgui_SOURCE_DIR}"
    "${vise_imgui_SOURCE_DIR}/backends"
)
target_compile_definitions(vise_gta6master_imgui PRIVATE IMGUI_IMPL_WIN32_DISABLE_GAMEPAD)
target_link_libraries(vise_gta6master_imgui PUBLIC d3d11 dxgi user32 dwmapi)
target_compile_features(vise_gta6master_imgui PUBLIC cxx_std_11)
set_target_properties(vise_gta6master_imgui PROPERTIES COMPILE_WARNING_AS_ERROR OFF)
if(MSVC)
    target_compile_options(vise_gta6master_imgui PRIVATE /W0 /utf-8)
else()
    target_compile_options(vise_gta6master_imgui PRIVATE -w)
endif()

add_library(gta6master_asi SHARED
    src/vise_plugin_entry.cpp
    src/app.cpp
    src/native_invoker.cpp
    src/game_features.cpp
    src/trainer_features.cpp
    src/vehicle_spawn.cpp
    src/player_progress.cpp
    src/world_features.cpp
    src/saved_locations.cpp
    src/i18n.cpp
    src/logger.cpp
    src/process_memory.cpp
)

set_target_properties(gta6master_asi PROPERTIES
    PREFIX ""
    OUTPUT_NAME "gta6master"
    SUFFIX ".asi"
)

target_compile_definitions(gta6master_asi PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

target_link_libraries(gta6master_asi PRIVATE
    vise::sdk
    vise_gta6master_imgui
    d3d11
    dxgi
    dwmapi
    user32
    gdi32
    shell32
    shlwapi
    advapi32
)

target_compile_features(gta6master_asi PRIVATE cxx_std_20)

if(MSVC)
    # Keep VISE bridge and upstream trainer sources warning-clean while tolerating
    # benign upstream port narrowing/shadow warnings when /WX is enabled globally.
    target_compile_options(gta6master_asi PRIVATE
        /W3
        /utf-8
        /wd4244
        /wd4267
        /wd4305
        /wd4996
    )
else()
    target_compile_options(gta6master_asi PRIVATE -Wall -Wextra)
endif()

if(VISE_BUILD_HOSTS AND TARGET vise_offline_core)
    add_executable(gta6master_offline_smoke EXCLUDE_FROM_ALL tests/offline_smoke.cpp)
    target_link_libraries(gta6master_offline_smoke PRIVATE vise::offline_core)
    target_compile_features(gta6master_offline_smoke PRIVATE cxx_std_20)
    add_dependencies(gta6master_offline_smoke gta6master_asi)
    if(MSVC)
        target_compile_options(gta6master_offline_smoke PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(gta6master_offline_smoke PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endif()
