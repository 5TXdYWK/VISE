# Example and first-party plugins. Only trees with a CMakeLists.txt are added.

option(VISE_BUILD_GTA6MASTER_PLUGIN "Build the gta6master VISE .asi trainer plugin" ${WIN32})

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/hello-asi/CMakeLists.txt")
    add_subdirectory(hello-asi)
endif()

if(WIN32 AND VISE_BUILD_GTA6MASTER_PLUGIN AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/gta6master/CMakeLists.txt")
    add_subdirectory(gta6master)
endif()
