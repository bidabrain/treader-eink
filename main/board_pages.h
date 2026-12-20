/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：板子自带的出厂和设备页（小纸 Pico：关于本机、设备自检、出厂 VCOM 标定，在 main/pico/）。别的板编
 * board_pages_none.c，没有这些页，设置里也不显示对应的行。
 *
 * English: A board's own factory and device pages (Read Pico: the device page, the self-test and factory VCOM
 * calibration, in main/pico/). Other boards build board_pages_none.c with no such pages, and Settings hides their rows.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "app.h"

#ifdef __cplusplus
extern "C" {
#endif

/// 设备信息页（关于本机）；没有就是 NULL。/ The device information page; NULL when there is none.
const app_desc_t* board_pages_device(void);

/// 设备自检页；没有就是 NULL。/ The device self-test page; NULL when there is none.
const app_desc_t* board_pages_selftest(void);

/// 开机时登记自检要用的硬件（读设置之后）。/ Register the hardware the self-test uses at boot (after settings load).
void board_pages_bind(void);

/// 自检跑到一半断过电就返回 true，开机直接回自检页接着跑。/ True when a self-test was cut off by power loss; boot then
/// goes straight back to the self-test page.
bool board_pages_resume(void);

/// VCOM 没标定时拦住开机，标定完才返回（只在 TR_BOARD_CAP_FACTORY_VCOM 时调）。/ Gate boot while VCOM is unset;
/// returns only once it is calibrated (called only with TR_BOARD_CAP_FACTORY_VCOM).
void board_pages_vcom_gate(EpdiyHighlevelState* hl, uint8_t* fb);

#ifdef __cplusplus
}
#endif
