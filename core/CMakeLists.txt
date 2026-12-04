add_library(vise_offline_core STATIC
    src/offline_core.cpp
    src/pattern_scanner.cpp
    src/process_scanner.cpp
    src/profile.cpp
)
add_library(vise::offline_core ALIAS vise_offline_core)
target_include_directories(vise_offline_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(vise_offline_core PUBLIC vise::sdk)
target_compile_features(vise_offline_core PUBLIC cxx_std_20)

if(MSVC)
    target_compile_options(vise_offline_core PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(vise_offline_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(WIN32 AND (VISE_BUILD_ADAPTERS OR (VISE_BUILD_HOSTS AND VISE_BUILD_PLUGINS)))
    add_library(vise_core_dll SHARED
        src/core_dll.cpp
    )
    set_target_properties(vise_core_dll PROPERTIES
        OUTPUT_NAME "vise_core"
        PREFIX ""
        SUFFIX ".dll"
    )
    target_compile_definitions(vise_core_dll PRIVATE VISE_BUILDING_CORE_DLL)
    target_include_directories(vise_core_dll PRIVATE "${PROJECT_SOURCE_DIR}/hosts")
    target_link_libraries(vise_core_dll PRIVATE vise::offline_core)
    target_compile_features(vise_core_dll PRIVATE cxx_std_20)

    if(MSVC)
        target_compile_options(vise_core_dll PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(vise_core_dll PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endif()
