cmake_minimum_required(VERSION 3.20)
project(esp_shoal_simulator LANGUAGES C)
add_subdirectory("${ESP_GSP_COMPONENT_DIR}/tools/sim_bridge" sim_bridge)

set(engine "${CMAKE_CURRENT_SOURCE_DIR}/../../main")
gsp_add_backend(aquarium SOURCES aquarium.c "${engine}/shoal.c" "${engine}/shoal_render.c"
    INCLUDE_DIRECTORIES "${engine}" SCENES "${CMAKE_CURRENT_SOURCE_DIR}/../../scenes/aquarium.json")
if(UNIX)
    target_link_libraries(aquarium PRIVATE m)
    target_link_libraries(aquarium_module PRIVATE m)
endif()
