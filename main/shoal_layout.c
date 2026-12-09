// SPDX-License-Identifier: Apache-2.0
#include "shoal_layout.h"
#include "shoal.h"
#define GSP_BUNDLE_ENABLE_RAW_IDS
#include "bundle_gsp.h"
#include "esp_crc.h"
#include "esp_gsp_deployable.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>

enum { LAYOUT_LIMIT = 2 * 1024 * 1024, RIGHT = 1, BOTTOM = 2, BAD_TILE = 4 };
enum { CANVAS_W = SHOAL_WIDTH, CANVAS_H = SHOAL_HEIGHT };

typedef struct {
    ShoalView view;
    esp_gsp_handle_t ui;
    esp_gsp_config_t config;
    uint8_t *bytes;
    esp_gsp_deployable_bundle_t *bundle;
} Layout;

static Layout builtin, *active;
static esp_gsp_esp_lcd_prepare_cb_t prepare_view;
static esp_gsp_esp_lcd_session_t *session;
enum { IDLE, RECEIVING, SWITCHING };
static atomic_uint phase;
static bool recover_builtin;
static size_t requested_size;
static uint32_t requested_crc;

esp_err_t shoal_layout_start(const esp_gsp_config_t *config, uint16_t habitat,
                             const esp_gsp_esp_lcd_config_t *lcd, esp_gsp_esp_lcd_prepare_cb_t prepare,
                             esp_gsp_handle_t *ui)
{
    builtin.view.habitat = habitat;
    prepare_view = prepare;
    esp_err_t err = esp_gsp_esp_lcd_start_prepared(config, lcd, prepare, &builtin.view, &builtin.ui);
    if (err == ESP_OK && !builtin.view.timer)
        err = ESP_ERR_INVALID_STATE;
    if (err == ESP_OK) {
        active = &builtin;
        *ui = builtin.ui;
    }
    return err;
}

bool shoal_layout_check_tile(ShoalView *view, const esp_gsp_canvas_surface_t *tile)
{
    unsigned x2 = tile->x + tile->width, y2 = tile->y + tile->height;
    if (tile->pixel_format != ESP_GSP_CANVAS_PIXEL_RGB565 || x2 > CANVAS_W || y2 > CANVAS_H) {
        atomic_store(&view->coverage, BAD_TILE);
        return false;
    }
    unsigned edge = (x2 == CANVAS_W ? RIGHT : 0) | (y2 == CANVAS_H ? BOTTOM : 0);
    if (edge && atomic_load(&view->coverage) < (RIGHT | BOTTOM))
        atomic_fetch_or(&view->coverage, edge);
    return true;
}

const char *shoal_layout_request(const char *args)
{
    unsigned size;
    uint32_t crc;
    char extra;
    if (sscanf(args, "%u %" SCNx32 " %c", &size, &crc, &extra) != 2 || !size || size > LAYOUT_LIMIT)
        return "LAYOUT ERR args\n";
    if (atomic_load(&phase) != IDLE)
        return "LAYOUT ERR busy\n";
    requested_size = size;
    requested_crc = crc;
    atomic_store(&phase, RECEIVING);
    return NULL;
}

bool shoal_layout_owns_console(void)
{
    return atomic_load(&phase) != IDLE;
}

bool shoal_layout_switching(void)
{
    return atomic_load(&phase) == SWITCHING;
}

static bool find_habitat(Layout *layout)
{
    const esp_gsp_config_t *config = &layout->config;
    if (config->directory_count != 1 || !config->directories || !config->directories[0])
        return false;
    const gsp_component_directory_t *dir = config->directories[0];
    for (unsigned i = 0; i < dir->count; ++i) {
        const gsp_component_entry_t *e = &dir->entries[i];
        if (e->key != GSP_AQUARIUM_OBJ_KEY_HABITAT)
            continue;
        for (unsigned j = 0; j < e->prop_count; ++j) {
            if (e->props[j].prop == GSP_COMPONENT_PROP_RESOURCE && e->props[j].key == GSP_AQUARIUM_PROP_KEY_RESOURCE) {
                layout->view.habitat = e->props[j].bind;
                return true;
            }
        }
    }
    return false;
}

static const char *receive_candidate(Layout *layout, ShoalReadExact read_exact, ShoalReply reply)
{
    const size_t n = requested_size;
    layout->bytes = heap_caps_aligned_alloc(64, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!layout->bytes)
        return "LAYOUT ERR memory\n";
    reply("LAYOUT_READY\n");
    for (size_t used = 0; used < n; ) {
        size_t block = n - used > 4096 ? 4096 : n - used;
        uint8_t *dst = layout->bytes + used;
        for (int attempt = 1; ; ++attempt) {
            uint8_t wire[4];
            if (!read_exact(dst, block, 8000) || !read_exact(wire, sizeof(wire), 2000))
                return "LAYOUT ERR timeout\n";
            uint32_t crc = (uint32_t)wire[0] | (uint32_t)wire[1] << 8 |
                           (uint32_t)wire[2] << 16 | (uint32_t)wire[3] << 24;
            if (esp_crc32_le(0, dst, block) == crc)
                break;
            if (attempt == 4)
                return "LAYOUT ERR block\n";
            reply("NAK\n");
        }
        used += block;
        reply("ACK\n");
    }
    if (esp_crc32_le(0, layout->bytes, n) != requested_crc)
        return "LAYOUT ERR verify\n";
    if (esp_gsp_deployable_bundle_open(layout->bytes, n, true, &layout->bundle) != ESP_OK ||
        esp_gsp_deployable_bundle_make_config(layout->bundle, &layout->config) != ESP_OK)
        return "LAYOUT ERR bundle\n";
    return find_habitat(layout) ? NULL : "LAYOUT ERR habitat\n";
}

// Only the management task changes the session or releases borrowed bundle bytes.
static esp_err_t switch_layout(Layout *to)
{
    if (active == to)
        return ESP_OK;
    if (!session) {
        esp_err_t err = esp_gsp_esp_lcd_suspend(builtin.ui, &session);
        if (session)
            active = NULL;
        if (err != ESP_OK)
            return err;
    }
    esp_gsp_esp_lcd_session_result_t result = ESP_GSP_ESP_LCD_SESSION_RESULT_INIT();
    esp_gsp_handle_t current = active ? active->ui : NULL;
    esp_gsp_handle_t next = NULL;
    esp_err_t err;
    if (to == &builtin) {
        err = esp_gsp_esp_lcd_resume_ex(&session, current, &next, &result);
    } else {
        to->view.timer = NULL;
        atomic_store(&to->view.coverage, 0);
        if (current) {
            err = esp_gsp_esp_lcd_replace_on_session_prepared_ex(&session, current, &to->config,
                                                                  prepare_view, &to->view, &next, &result);
        } else {
            err = esp_gsp_esp_lcd_start_on_session_prepared_ex(&session, &to->config, prepare_view,
                                                                &to->view, &next, &result);
        }
    }
    switch (result.outcome) {
    case ESP_GSP_ESP_LCD_SESSION_APP_STARTED:
        active = to;
        to->ui = next;
        break;
    case ESP_GSP_ESP_LCD_SESSION_HUB_RESUMED:
        active = &builtin;
        break;
    case ESP_GSP_ESP_LCD_SESSION_EMPTY:
        active = NULL;
        break;
    default: // UNCHANGED and APP_RETAINED preserve the previous callback contexts.
        break;
    }
    return err;
}

static bool view_ready(Layout *layout)
{
    if (active != layout || !layout->view.timer)
        return false;
    TickType_t start = xTaskGetTickCount();
    while (xTaskGetTickCount() - start < pdMS_TO_TICKS(1500)) {
        unsigned flags = atomic_load(&layout->view.coverage);
        if (flags >= (RIGHT | BOTTOM))
            return flags == (RIGHT | BOTTOM);
        vTaskDelay(1);
    }
    return false;
}

static void release_layout(Layout *layout)
{
    if (layout && layout != &builtin && layout != active) {
        if (layout->bundle)
            esp_gsp_deployable_bundle_close(layout->bundle);
        free(layout->bytes);
        free(layout);
    }
}

const char *shoal_layout_service(esp_gsp_handle_t *ui, ShoalReadExact read_exact, ShoalReply reply)
{
    if (atomic_load(&phase) == IDLE) {
        if (recover_builtin) {
            Layout *retained = active;
            switch_layout(&builtin);
            release_layout(retained);
            *ui = active ? active->ui : NULL;
            recover_builtin = active != &builtin;
            if (recover_builtin)
                vTaskDelay(pdMS_TO_TICKS(100));
        }
        return NULL;
    }
    Layout *previous = active;
    Layout *candidate = calloc(1, sizeof(*candidate));
    const char *error = candidate ? receive_candidate(candidate, read_exact, reply) : "LAYOUT ERR memory\n";
    if (!error) {
        atomic_store(&phase, SWITCHING);
        if (switch_layout(candidate) != ESP_OK)
            error = "LAYOUT ERR activate\n";
        else if (!view_ready(candidate))
            error = "LAYOUT ERR canvas\n";
        // Replacement can resume the built-in UI on failure. Restore the last
        // accepted uploaded layout from its retained bytes before replying.
        if (error && active != previous && previous &&
            (switch_layout(previous) != ESP_OK || !view_ready(previous))) {
            switch_layout(&builtin);
            error = "LAYOUT ERR rollback\n";
        }
    }
    recover_builtin = !active || (error && active == candidate);
    release_layout(previous);
    release_layout(candidate);
    *ui = active ? active->ui : NULL;
    atomic_store(&phase, IDLE);
    return error ? error : "LAYOUT OK\n";
}
