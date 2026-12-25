/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：渲染测试用的 FatFs ff.h 替身：打开目录总失败，页面退回 opendir。
 * English: FatFs ff.h stand-in for the render bench: opening a folder always fails, so pages fall back to opendir.
 */
#pragma once
#include <stdint.h>
typedef int FRESULT;
#define FR_OK 0
#define AM_HID 0x02
#define AM_SYS 0x04
#define AM_DIR 0x10
#define FF_MIN_SS 512
#define FF_MAX_SS 512
typedef struct { uint32_t csize; } FATFS;
typedef struct { struct { FATFS* fs; } obj; } FF_DIR;
typedef struct { uint64_t fsize; uint8_t fattrib; char fname[256]; } FILINFO;
static inline FRESULT f_opendir(FF_DIR* d, const char* p) { (void)d; (void)p; return 1; }
static inline FRESULT f_readdir(FF_DIR* d, FILINFO* f) { (void)d; f->fname[0] = 0; return 1; }
static inline FRESULT f_closedir(FF_DIR* d) { (void)d; return FR_OK; }
static inline int read_pico_sd_fat_drive(void) { return -1; }
