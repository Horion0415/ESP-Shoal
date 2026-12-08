// SPDX-License-Identifier: Apache-2.0
#include "shoal_sdcard.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "driver/gpio.h"
#include "driver/sdmmc_host.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdmmc_cmd.h"
#include "sdkconfig.h"

#if CONFIG_IDF_TARGET_ESP32P4
#include "sd_pwr_ctrl_by_on_chip_ldo.h"
#endif

static const char *TAG = "shoal_sd";
static sdmmc_card_t *s_card;
#if CONFIG_IDF_TARGET_ESP32P4
static sd_pwr_ctrl_handle_t s_pwr_ctrl;
#endif

esp_err_t shoal_sdcard_mount(void)
{
    if (s_card)
        return ESP_OK;

    esp_vfs_fat_sdmmc_mount_config_t mount_cfg = {
        .format_if_mount_failed = false,
        .max_files = 6,
        .allocation_unit_size = 64 * 1024,
    };

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_0;
    host.max_freq_khz = SDMMC_FREQ_HIGHSPEED; // 40 MHz 4-bit SDMMC

    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 4;
    slot.cd = SDMMC_SLOT_NO_CD;
    slot.wp = SDMMC_SLOT_NO_WP;

#if CONFIG_IDF_TARGET_ESP32P4
    // P4 Function EV Board: Slot 0 dedicated IO MUX pins, on-chip LDO channel 4
    // (DSI PHY uses LDO channel 3, so LDO4 is completely independent).
    sd_pwr_ctrl_ldo_config_t ldo_cfg = {.ldo_chan_id = 4};
    ESP_RETURN_ON_ERROR(sd_pwr_ctrl_new_on_chip_ldo(&ldo_cfg, &s_pwr_ctrl), TAG, "SD LDO4 init");
    host.pwr_ctrl_handle = s_pwr_ctrl;
    slot.flags = 0;
    ESP_LOGI(TAG, "mounting P4 SDMMC 4-bit (Slot 0 IO MUX, LDO4, 40MHz)");
#elif CONFIG_IDF_TARGET_ESP32S31
    // S31 HMI Series: GPIO39 active-LOW enables SD card power (already configured LOW by shoal_display).
    ESP_RETURN_ON_ERROR(gpio_set_level(GPIO_NUM_39, 0), TAG, "S31 SD power on");
    vTaskDelay(pdMS_TO_TICKS(30));

    host.flags &= ~(SDMMC_HOST_FLAG_1BIT | SDMMC_HOST_FLAG_4BIT | SDMMC_HOST_FLAG_8BIT);
    host.flags |= SDMMC_HOST_FLAG_4BIT;
    host.unaligned_multi_block_rw_max_chunk_size = 8;

    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
#ifdef CONFIG_SOC_SDMMC_USE_GPIO_MATRIX
    slot.clk = GPIO_NUM_24;
    slot.cmd = GPIO_NUM_25;
    slot.d0  = GPIO_NUM_20;
    slot.d1  = GPIO_NUM_21;
    slot.d2  = GPIO_NUM_22;
    slot.d3  = GPIO_NUM_23;
#endif
    ESP_LOGI(TAG, "mounting S31 SDMMC 4-bit (CLK=24 CMD=25 D0..D3=20..23 PWR=39L, 40MHz)");
#endif

    esp_err_t ret = esp_vfs_fat_sdmmc_mount(SHOAL_SD_MOUNT_POINT, &host, &slot, &mount_cfg, &s_card);
#if CONFIG_IDF_TARGET_ESP32P4
    if (ret != ESP_OK && s_pwr_ctrl) {
        // Warm reset mid-transfer can stall the card; release LDO4 for 300ms and retry at 20MHz!
        ESP_LOGW(TAG, "SD mount attempt 1 failed (%s); full LDO4 reset + 20MHz retry...", esp_err_to_name(ret));
        sd_pwr_ctrl_del_on_chip_ldo(s_pwr_ctrl);
        s_pwr_ctrl = NULL;
        vTaskDelay(pdMS_TO_TICKS(300));
        if (sd_pwr_ctrl_new_on_chip_ldo(&ldo_cfg, &s_pwr_ctrl) == ESP_OK) {
            host.pwr_ctrl_handle = s_pwr_ctrl;
            host.max_freq_khz = SDMMC_FREQ_DEFAULT;
            vTaskDelay(pdMS_TO_TICKS(60));
            ret = esp_vfs_fat_sdmmc_mount(SHOAL_SD_MOUNT_POINT, &host, &slot, &mount_cfg, &s_card);
        }
    }
#endif
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "SD card mount failed (%s); continuing without SD", esp_err_to_name(ret));
#if CONFIG_IDF_TARGET_ESP32P4
        if (s_pwr_ctrl) {
            sd_pwr_ctrl_del_on_chip_ldo(s_pwr_ctrl);
            s_pwr_ctrl = NULL;
        }
#endif
        s_card = NULL;
        return ret;
    }
    shoal_sdcard_log_info();
    return ESP_OK;
}

void shoal_sdcard_unmount(void)
{
    if (!s_card)
        return;
    esp_vfs_fat_sdcard_unmount(SHOAL_SD_MOUNT_POINT, s_card);
    s_card = NULL;
#if CONFIG_IDF_TARGET_ESP32P4
    if (s_pwr_ctrl) {
        sd_pwr_ctrl_del_on_chip_ldo(s_pwr_ctrl);
        s_pwr_ctrl = NULL;
    }
#endif
}

bool shoal_sdcard_mounted(void)
{
    return s_card != NULL;
}

void shoal_sdcard_log_info(void)
{
    if (!s_card) {
        ESP_LOGI(TAG, "SDINFO mounted=0");
        return;
    }
    uint64_t total_mb = ((uint64_t)s_card->csd.capacity * s_card->csd.sector_size) / (1024ULL * 1024ULL);
    uint64_t fat_total = 0, fat_free = 0;
    esp_vfs_fat_info(SHOAL_SD_MOUNT_POINT, &fat_total, &fat_free);
    struct stat st;
    bool has_pack = stat(SHOAL_SD_PACK_DIR "/pack.bin", &st) == 0;
    ESP_LOGI(TAG, "SDINFO mounted=1 name=%.5s cap_mb=%llu fat_free_mb=%llu has_v2_pack=%d",
             s_card->cid.name, (unsigned long long)total_mb,
             (unsigned long long)(fat_free / (1024ULL * 1024ULL)), has_pack ? 1 : 0);
}

void shoal_sdcard_list_dir(const char *rel_dir)
{
    if (!s_card) {
        ESP_LOGW(TAG, "SDLS not_mounted");
        return;
    }
    char path[192];
    if (rel_dir && rel_dir[0])
        snprintf(path, sizeof(path), "%s/%s", SHOAL_SD_MOUNT_POINT, rel_dir);
    else
        snprintf(path, sizeof(path), "%s", SHOAL_SD_MOUNT_POINT);
    DIR *d = opendir(path);
    if (!d) {
        ESP_LOGW(TAG, "SDLS cannot open %s (errno=%d)", path, errno);
        return;
    }
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        char full[512];
        snprintf(full, sizeof(full), "%s/%s", path, ent->d_name);
        struct stat st = {0};
        stat(full, &st);
        ESP_LOGI(TAG, "SDLS %s %s %ld", S_ISDIR(st.st_mode) ? "DIR " : "FILE",
                 ent->d_name, (long)st.st_size);
    }
    closedir(d);
}

bool shoal_sdcard_mkdir_p(const char *full_path)
{
    char tmp[256];
    size_t len = strlen(full_path);
    if (len == 0 || len >= sizeof(tmp))
        return false;
    memcpy(tmp, full_path, len + 1);
    for (char *p = tmp + strlen(SHOAL_SD_MOUNT_POINT) + 1; *p; ++p) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
    return true;
}
