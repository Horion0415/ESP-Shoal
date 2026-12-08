cmake_minimum_required(VERSION 3.22)
project(esp_shoal_simulator LANGUAGES C)
add_subdirectory("${ESP_GSP_COMPONENT_DIR}/tools/sim_bridge" sim_bridge)
add_subdirectory(../../components/shoal_core shoal_core)

gsp_add_backend(aquarium SOURCES aquarium.c assets.c
    SCENES "${CMAKE_CURRENT_SOURCE_DIR}/../../scenes/aquarium.json")
target_link_libraries(aquarium PRIVATE shoal_core)
target_link_libraries(aquarium_module PRIVATE shoal_core)

add_executable(aquarium_check_assets check_assets.c assets.c)
target_link_libraries(aquarium_check_assets PRIVATE shoal_core)
add_dependencies(aquarium aquarium_check_assets)
