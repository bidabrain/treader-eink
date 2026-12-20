/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：没有自带出厂和设备页的板子用的空实现。
 *
 * English: The empty implementation for boards without their own factory and device pages.
 */

#include "board_pages.h"

const app_desc_t* board_pages_device(void) { return NULL; }
const app_desc_t* board_pages_selftest(void) { return NULL; }
void board_pages_bind(void) {}
bool board_pages_resume(void) { return false; }
void board_pages_vcom_gate(EpdiyHighlevelState* hl, uint8_t* fb) {
    (void)hl;
    (void)fb;
}
