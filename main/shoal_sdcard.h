// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stdio.h>
#include <stdint.h>
#include "esp_err.h"

#define SHOAL_SD_MOUNT_POINT "/sdcard"
#define SHOAL_SD_PACK_DIR    "/sdcard/shoal"

esp_err_t shoal_sdcard_mount(void);
void shoal_sdcard_unmount(void);
bool shoal_sdcard_mounted(void);

// Print card name, capacity, free FAT space, and /sdcard/shoal status to log.
void shoal_sdcard_log_info(void);
void shoal_sdcard_list_dir(const char *rel_dir);

// Uploads stage one file at a time and leave the previous copy recoverable.
bool shoal_sdcard_pack_path(const char *relative, char *path, size_t capacity);
FILE *shoal_sdcard_begin_upload(const char *relative);
bool shoal_sdcard_finish_upload(const char *relative, bool verified);
