set(srcs "app_main.c" "shoal_display.c" "shoal_touch.c" "shoal_sdcard.c")
if(CONFIG_SHOAL_P4_KDP)
    list(APPEND srcs "shoal_wide_view.c")
    set(scene ../scenes/wide/aquarium.json)
else()
    set(scene ../scenes/aquarium.json)
endif()
if(CONFIG_SHOAL_ASSETS_FLASH)
    list(APPEND srcs "shoal_assets.S")
endif()

set(reqs shoal_core esp-gsp esp_lcd esp_driver_gpio esp_driver_i2c esp_driver_uart
         esp_driver_usb_serial_jtag esp_driver_sdmmc fatfs sdmmc esp_app_format
         esp_hw_support esp_timer esp_psram)
if(IDF_TARGET STREQUAL "esp32p4")
    list(APPEND reqs esp_mm)
endif()

idf_component_register(
    SRCS ${srcs}
    INCLUDE_DIRS "."
    PRIV_REQUIRES ${reqs}
)

if(CONFIG_SHOAL_ASSETS_FLASH)
    set(assets "${CMAKE_CURRENT_LIST_DIR}/../assets")
    set(asset_files habitat.rgb565 habitat-mask.bin fish-atlas.bin riverbank.rgb565
                    riverbank-mask.bin blackwater.rgb565 blackwater-mask.bin)
    list(TRANSFORM asset_files PREPEND "${assets}/")
    set_source_files_properties(shoal_assets.S PROPERTIES
        COMPILE_OPTIONS "-Wa,-I,${assets}"
        OBJECT_DEPENDS "${asset_files}"
    )
endif()

gsp_add_bundle(${COMPONENT_LIB} SCENES ${scene} PIXEL_FORMAT rgb565)
