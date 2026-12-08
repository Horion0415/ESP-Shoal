// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "sdkconfig.h"
#include "esp_err.h"
#include "esp_gsp_esp_lcd.h"

// GSP's ESP-LCD presenter owns framebuffer acquisition, scanout and release.
esp_err_t shoal_display_init(esp_gsp_esp_lcd_config_t *out);

#if CONFIG_IDF_TARGET_ESP32S31
esp_err_t shoal_display_set_pclk(unsigned mhz);
unsigned shoal_display_vsync_count(void);
#endif
