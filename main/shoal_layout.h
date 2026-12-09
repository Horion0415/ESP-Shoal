// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdatomic.h>
#include "esp_gsp_esp_lcd.h"

// Each runtime retains its own timer and Canvas binding while its LCD is suspended.
typedef struct {
    uint16_t habitat;
    void *timer;
    int timer_fps;
    atomic_uint coverage;
} ShoalView;

esp_err_t shoal_layout_start(const esp_gsp_config_t *builtin, uint16_t habitat,
                             const esp_gsp_esp_lcd_config_t *lcd, esp_gsp_esp_lcd_prepare_cb_t prepare,
                             esp_gsp_handle_t *ui);
const char *shoal_layout_request(const char *args);
bool shoal_layout_owns_console(void);
bool shoal_layout_switching(void);
typedef bool (*ShoalReadExact)(uint8_t *data, size_t size, int timeout_ms);
typedef void (*ShoalReply)(const char *line);
const char *shoal_layout_service(esp_gsp_handle_t *ui, ShoalReadExact read_exact, ShoalReply reply);
bool shoal_layout_check_tile(ShoalView *view, const esp_gsp_canvas_surface_t *tile);
