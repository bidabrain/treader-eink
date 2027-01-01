/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 * 中文：宿主布局测试的字体契约。/ English: Font contract for host layout tests.
 * 冻结：仅供测试。/ Frozen: Tests only.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "epdiy.h"
/// 弯引号的窄字形：ttf_* 遇到这几个专用码位就画字体里给西文用的窄版 ‘ ’ “ ”（cp 只能是这四个）。中文字体的弯引号默认
/// 一个汉字宽，排版在西文里换成这些码位。
/// Narrow curly quotes: at these private code points ttf_* draws the font's Western-width ‘ ’ “ ” (cp must be one of the
/// four). CJK fonts make curly quotes a full character wide by default, so layout swaps these in for Western text.
#define TTF_NARROW_BASE 0x10FF00u
#define TTF_NARROW_QUOTE(cp) (TTF_NARROW_BASE + ((cp) - 0x2018u))
int ttf_text_width_px(int px, const char* text);
int ttf_punct_trim_px(int px, uint32_t codepoint, bool* opening);
void ttf_set_weight(int wght);
int ttf_get_weight(void);
int ttf_base_weight(void);
bool ttf_font_has_weight(void);
void ttf_set_slant(int pct);
int ttf_ascender_px(int px);
void ttf_draw_text_px(uint8_t* fb, int x, int y, int px, const char* text, enum EpdFontFlags align, uint8_t fg, uint8_t bg);
