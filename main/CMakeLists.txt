idf_component_register(
    SRCS "app_main.c" "shoal.c" "shoal_render.c" "shoal_display.c" "shoal_touch.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES esp-gsp esp_lcd esp_driver_gpio esp_driver_i2c esp_driver_uart
                  esp_driver_usb_serial_jtag esp_app_format esp_hw_support esp_timer esp_psram
)
set(assets "${CMAKE_CURRENT_LIST_DIR}/../assets")
target_add_binary_data(${COMPONENT_LIB} "${assets}/habitat.rgb565" BINARY RENAME_TO shoal_habitat ALIGN 4)
target_add_binary_data(${COMPONENT_LIB} "${assets}/habitat-mask.bin" BINARY RENAME_TO shoal_mask ALIGN 4)
target_add_binary_data(${COMPONENT_LIB} "${assets}/fish-atlas.bin" BINARY RENAME_TO shoal_fish ALIGN 4)
foreach(scene riverbank blackwater)
    target_add_binary_data(${COMPONENT_LIB} "${assets}/${scene}.rgb565" BINARY RENAME_TO shoal_${scene} ALIGN 4)
    target_add_binary_data(${COMPONENT_LIB} "${assets}/${scene}-mask.bin" BINARY RENAME_TO shoal_${scene}_mask ALIGN 4)
endforeach()

# Both frontends use the same authored scene and generated binding IDs.
gsp_add_bundle(${COMPONENT_LIB} SCENES ../scenes/aquarium.json PIXEL_FORMAT rgb565)
