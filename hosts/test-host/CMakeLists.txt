add_executable(vise_offline_smoke main.cpp)
target_link_libraries(vise_offline_smoke PRIVATE vise::sdk ${CMAKE_DL_LIBS})

if(MSVC)
    target_compile_options(vise_offline_smoke PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(vise_offline_smoke PRIVATE -Wall -Wextra -Wpedantic)
endif()
if(MINGW)
    target_link_options(vise_offline_smoke PRIVATE -municode)
endif()

if(BUILD_TESTING AND TARGET hello_asi)
    add_dependencies(vise_offline_smoke hello_asi)
    add_test(NAME vise.offline.hello_asi
             COMMAND vise_offline_smoke "$<TARGET_FILE:hello_asi>")
    set_tests_properties(vise.offline.hello_asi PROPERTIES TIMEOUT 15)
endif()
