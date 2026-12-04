# Example and first-party plugins. Only trees with a CMakeLists.txt are added.

option(VISE_BUILD_MENU_PLUGIN "Build the clean-room VISE Menu .asi trainer plugin" ${WIN32})

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/hello-asi/CMakeLists.txt")
    add_subdirectory(hello-asi)
endif()

if(WIN32 AND VISE_BUILD_MENU_PLUGIN AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/vise-menu/CMakeLists.txt")
    add_subdirectory(vise-menu)
endif()
