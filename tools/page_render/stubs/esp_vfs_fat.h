/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：渲染测试用的 esp_vfs_fat.h 替身：只有查容量的声明，渲染时不调用。
 * English: esp_vfs_fat.h stand-in for the render bench: only the capacity query's declaration, never called there.
 */
#pragma once
#include <stdint.h>
#include "esp_err.h"
esp_err_t esp_vfs_fat_info(const char* base_path, uint64_t* total, uint64_t* free_bytes);
