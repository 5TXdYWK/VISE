# Example and first-party plugins. Only trees with a CMakeLists.txt are added.

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/hello-asi/CMakeLists.txt")
    add_subdirectory(hello-asi)
endif()
