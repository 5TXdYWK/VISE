add_library(vise_offline_core STATIC
    src/offline_core.cpp
    src/pattern_scanner.cpp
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
