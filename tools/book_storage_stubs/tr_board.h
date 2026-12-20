/* SPDX-License-Identifier: Apache-2.0 */
// 主机替身：板级接口里书库和进度用到的 TF 卡部分，由测试提供。/ Host stand-in: the TF card part of the board interface
// the library and progress code use, supplied by the test.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
typedef struct {
    bool present, mounted, needs_format;
    char name[8];
    uint64_t capacity_bytes, free_bytes;
    esp_err_t error;
} tr_sd_info_t;
esp_err_t tr_board_sd_get_info(tr_sd_info_t* info);
uint32_t tr_board_sd_generation(void);
