// SPDX-License-Identifier: Apache-2.0
#include "shoal_sdcard.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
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
#define SYNC_DIR SHOAL_SD_PACK_DIR "/.shoal-sync"
#define SYNC_NEW SYNC_DIR "/new"
#define SYNC_OLD SYNC_DIR "/old"
#define SYNC_NAME SYNC_DIR "/target"
static bool recover_upload(void);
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
    host.max_freq_khz = SDMMC_FREQ_HIGHSPEED;

    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 4;
    slot.cd = SDMMC_SLOT_NO_CD;
    slot.wp = SDMMC_SLOT_NO_WP;

#if CONFIG_IDF_TARGET_ESP32P4
#if CONFIG_SHOAL_P4_KDP
    // GPIO5 selects the medium; GPIO49 holds eMMC in reset while SD is active.
    const gpio_config_t pins = {.mode = GPIO_MODE_OUTPUT, .pin_bit_mask = (1ULL << 5) | (1ULL << 49)};
    ESP_RETURN_ON_ERROR(gpio_config(&pins), TAG, "storage select pins");
#if CONFIG_SHOAL_KDP_EMMC
    const int emmc = 1;
    // Eight-bit transfers on the KDP can read the FAT but fail block writes.
    host.max_freq_khz = SDMMC_FREQ_DEFAULT;
    host.flags &= ~SDMMC_HOST_FLAG_DDR;
#else
    const int emmc = 0;
#endif
    host.flags = (host.flags & ~(SDMMC_HOST_FLAG_1BIT | SDMMC_HOST_FLAG_8BIT)) | SDMMC_HOST_FLAG_4BIT;
    ESP_RETURN_ON_ERROR(gpio_set_level(5, emmc), TAG, "storage select");
    ESP_RETURN_ON_ERROR(gpio_set_level(49, emmc), TAG, "eMMC reset");
    slot.flags = SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
#else
    slot.flags = 0;
#endif
    // P4 Slot 0 uses dedicated IO MUX pins and LDO4.
    sd_pwr_ctrl_ldo_config_t ldo_cfg = {.ldo_chan_id = 4};
    ESP_RETURN_ON_ERROR(sd_pwr_ctrl_new_on_chip_ldo(&ldo_cfg, &s_pwr_ctrl), TAG, "SD LDO4 init");
    host.pwr_ctrl_handle = s_pwr_ctrl;
    ESP_LOGI(TAG, "mounting P4 SDMMC %d-bit (Slot 0 IO MUX, LDO4, %d MHz max)",
             slot.width, host.max_freq_khz / 1000);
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
        ESP_LOGW(TAG, "SDMMC mount failed (%s); cycling LDO4 and retrying at %d MHz max",
                 esp_err_to_name(ret), SDMMC_FREQ_DEFAULT / 1000);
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
    if (!recover_upload())
        ESP_LOGW(TAG, "Incomplete SD transfer requires recovery");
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

static bool mkdir_parents(const char *full_path)
{
    char tmp[256];
    size_t len = strlen(full_path);
    if (len == 0 || len >= sizeof(tmp))
        return false;
    memcpy(tmp, full_path, len + 1);
    for (char *p = tmp + strlen(SHOAL_SD_MOUNT_POINT) + 1; *p; ++p) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0755) != 0 && errno != EEXIST)
                return false;
            *p = '/';
        }
    }
    return true;
}

bool shoal_sdcard_pack_path(const char *relative, char *path, size_t capacity)
{
    if (!relative || !*relative || strlen(relative) > 159)
        return false;
    for (const char *part = relative; ; ) {
        size_t n = strcspn(part, "/");
        if (!n || part[n - 1] == '.' ||
            (part == relative && ((n == 4 && !strncasecmp(part, "save", n)) ||
                                  (n == 11 && !strncasecmp(part, ".shoal-sync", n)))) ||
            (n == 12 && (!strncasecmp(part, "aquarium.sav", n) ||
                         !strncasecmp(part, "aquarium.bak", n) ||
                         !strncasecmp(part, "aquarium.tmp", n))))
            return false;
        for (size_t i = 0; i < n; ++i) {
            unsigned char c = (unsigned char)part[i];
            if (!(isalnum(c) || c == '-' || c == '_' || c == '.'))
                return false;
        }
        if (!part[n])
            break;
        part += n + 1;
    }
    int length = snprintf(path, capacity, "%s/%s", SHOAL_SD_PACK_DIR, relative);
    return length >= 0 && (size_t)length < capacity;
}

static bool remove_if_present(const char *path)
{
    return remove(path) == 0 || errno == ENOENT;
}

// FAT cannot rename onto an existing entry. Record the destination before moving
// the original so a reset between the two renames can restore it at mount.
static bool recover_upload(void)
{
    FILE *f = fopen(SYNC_NAME, "rb");
    if (!f)
        return errno == ENOENT;
    char rel[160], path[192];
    size_t n = fread(rel, 1, sizeof(rel), f);
    bool valid = n && n < sizeof(rel) && !ferror(f);
    fclose(f);
    rel[n < sizeof(rel) ? n : 0] = 0;
    struct stat original;
    if (stat(SYNC_OLD, &original) == 0) {
        if (!valid || !shoal_sdcard_pack_path(rel, path, sizeof(path)))
            return false;
        struct stat current;
        if (stat(path, &current) != 0) {
            if (errno != ENOENT || rename(SYNC_OLD, path) != 0)
                return false;
        } else if (!S_ISREG(current.st_mode) || !remove_if_present(SYNC_OLD)) {
            return false;
        }
    } else if (errno != ENOENT) {
        return false;
    }
    return remove_if_present(SYNC_NEW) && remove_if_present(SYNC_NAME);
}

FILE *shoal_sdcard_begin_upload(const char *relative)
{
    char path[192];
    if (!shoal_sdcard_pack_path(relative, path, sizeof(path)) ||
        !mkdir_parents(SYNC_NEW) || !recover_upload() || !mkdir_parents(path))
        return NULL;
    return fopen(SYNC_NEW, "wb");
}

bool shoal_sdcard_finish_upload(const char *relative, bool verified)
{
    char path[192];
    if (!verified || !shoal_sdcard_pack_path(relative, path, sizeof(path))) {
        remove_if_present(SYNC_NEW);
        return false;
    }
    FILE *journal = fopen(SYNC_NAME, "wb");
    if (!journal)
        return false;
    bool recorded = fputs(relative, journal) >= 0;
    if (fclose(journal) != 0 || !recorded)
        return false;
    struct stat current;
    if (stat(path, &current) == 0) {
        if (!S_ISREG(current.st_mode) || rename(path, SYNC_OLD) != 0)
            return false;
    } else if (errno != ENOENT) {
        return false;
    }
    bool installed = rename(SYNC_NEW, path) == 0;
    return recover_upload() && installed;
}
