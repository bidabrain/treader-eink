/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：小纸 Pico 的 board_pages.h：关于本机（app_home.c）、设备自检（app_selftest.c、pmu_selftest.c）和出厂 VCOM 标定
 * （vcom_setup.c）。这个文件夹只在小纸 Pico 上编，可以直接用它的板级头文件。
 *
 * English: Read Pico's board_pages.h: the device page (app_home.c), the self-test (app_selftest.c, pmu_selftest.c)
 * and factory VCOM calibration (vcom_setup.c). This folder builds on Read Pico only and may use its board headers
 * directly.
 */

#include "board_pages.h"

#include "pico_board.h"
#include "pmu_selftest.h"
#include "vcom_setup.h"

extern const app_desc_t app_home;
extern const app_desc_t app_selftest;

const app_desc_t* board_pages_device(void) { return &app_home; }
const app_desc_t* board_pages_selftest(void) { return &app_selftest; }

void board_pages_bind(void) {
    pmu_selftest_bind(pico_board_hw()->sensor);
}

bool board_pages_resume(void) {
    return pmu_selftest_boot_resume();
}

void board_pages_vcom_gate(EpdiyHighlevelState* hl, uint8_t* fb) {
    vcom_setup_run(hl, fb, pico_board_hw()->touch);
}
