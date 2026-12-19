/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 * 中文：宿主布局测试的字体契约。/ English: Font contract for host layout tests.
 * 冻结：仅供测试。/ Frozen: Tests only.
 */
#pragma once
#include <stdbool.h>
#include "epdiy.h"
int ttf_text_width_px(int px, const char* text);
void ttf_set_weight(int wght);
int ttf_get_weight(void);
int ttf_base_weight(void);
bool ttf_font_has_weight(void);
void ttf_set_slant(int pct);
int ttf_ascender_px(int px);
void ttf_draw_text_px(uint8_t* fb, int x, int y, int px, const char* text, enum EpdFontFlags align, uint8_t fg, uint8_t bg);
