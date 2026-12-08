// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_display_present_config.h"

// GSP's ESP-LCD presenter owns framebuffer acquisition, scanout and release.
esp_err_t shoal_display_init(esp_display_present_target_config_t *out);

// Returns the first contact in native 1024 x 600 display coordinates.
bool shoal_display_touch(int *x, int *y);
