/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 可变 TTF 字形缓存：卡上字体或内置子集，按字重光栅化后画到 framebuffer。
 *
 * Variable TTF glyph cache: SD fonts or the built-in subset, rasterized
 * at the current weight onto the framebuffer.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "epdiy.h"
#include "esp_err.h"

#define TTF_SIZE_SMALL 0
#define TTF_SIZE_LARGE 1

#define TTF_FONT_MAX 24
#define TTF_FONT_NAME_MAX 64
#define TTF_FONT_PATH_MAX 160

typedef struct {
    char name[TTF_FONT_NAME_MAX];
    char path[TTF_FONT_PATH_MAX];
} ttf_font_item_t;

typedef struct {
    uint32_t glyphs;
    uint32_t hits;
    uint32_t misses;
    int64_t read_us;
    int64_t raster_us;
    int64_t total_us;
} ttf_bench_stats_t;

#define TTF_FONT_BUILTIN "builtin"

/// 灰阶字覆盖率伽马。小于 1 抬中间覆盖率，抗锯齿边缘更深；满墨仍是 0。
/// Coverage gamma for gray glyphs. Below 1 lifts mid coverage so AA edges are darker; full ink stays 0.
#ifndef TTF_COVER_GAMMA
#define TTF_COVER_GAMMA 0.6f
#endif

esp_err_t ttf_font_init(void);
esp_err_t ttf_font_open(const char* path);
esp_err_t ttf_font_open_builtin(void);
/// 控制任务独占传字体时切内置并暂停 SD 打开；停服后解除，保留字体设置。/ Switch to built-in and suspend SD opens on the owner task for font transfer; resume after stop without changing settings.
esp_err_t ttf_font_suspend_sd(bool suspend);
/// SD 字体是否正处于暂停（传书期间）。/ Whether SD font opens are suspended (during transfer).
bool ttf_font_sd_suspended(void);
bool ttf_font_is_builtin(void);
bool ttf_font_path_is_builtin(const char* path);
void ttf_font_unload(void);
/// 别的任务（阅读页预排版）用字体画字时拿着这把锁，换字体和卸字体会等它放开；主循环自己画字不用拿。
/// Other tasks (the reader's prep) hold this while drawing glyphs, so switching or unloading the font waits for them;
/// the main loop's own drawing needs no lock.
void ttf_font_lock(void);
void ttf_font_unlock(void);
int ttf_font_scan(void);
int ttf_font_count(void);
const ttf_font_item_t* ttf_font_item(int index);
const char* ttf_font_path(void);
const char* ttf_font_display_name(void);
bool ttf_font_ready(void);
int ttf_ascender(int size);
int ttf_ascender_px(int pixel_height);

void ttf_draw_text(
    uint8_t* framebuffer, int x, int y, int size, const char* text,
    enum EpdFontFlags align, uint8_t fg, uint8_t bg
);

void ttf_draw_text_px(
    uint8_t* framebuffer, int x, int y, int pixel_height, const char* text,
    enum EpdFontFlags align, uint8_t fg, uint8_t bg
);
/// 覆盖率过半才落墨，像素只有 fg/bg。/ Ink only when coverage is over half; pixels are fg/bg only.
void ttf_draw_text_px_bw(
    uint8_t* framebuffer, int x, int y, int pixel_height, const char* text,
    enum EpdFontFlags align, uint8_t fg, uint8_t bg
);

void ttf_measure_line(int size, const char* text, int* above, int* below);
void ttf_measure_line_px(int pixel_height, const char* text, int* above, int* below);
/// 当前字体（或韩文子集）有没有这个字；缺的会画成方框。/ Whether the current font (or the Korean subset) has a character;
/// missing ones draw as a box.
bool ttf_font_has_glyph(uint32_t codepoint);
/// 弯引号的窄字形：ttf_* 遇到这几个专用码位就画字体里给西文用的窄版 ‘ ’ “ ”（cp 只能是这四个）。中文字体的弯引号默认
/// 一个汉字宽，排版在西文里换成这些码位。
/// Narrow curly quotes: at these private code points ttf_* draws the font's Western-width ‘ ’ “ ” (cp must be one of the
/// four). CJK fonts make curly quotes a full character wide by default, so layout swaps these in for Western text.
#define TTF_NARROW_BASE 0x10FF00u
#define TTF_NARROW_QUOTE(cp) (TTF_NARROW_BASE + ((cp) - 0x2018u))
int ttf_text_width_px(int pixel_height, const char* text);
/// 全角标点能收掉的空白（像素，最多半个字）：逗号、句号、右括号这类是右边，*opening 为假；左括号、左引号是左边，
/// *opening 为真。按字形实际的空白算，不是全角标点或没有空白返回 0。
/// The blank a full-width mark can give up, in pixels and at most half a character: on the right for commas, full stops and
/// closing marks (*opening false), on the left for opening ones (*opening true). Taken from the glyph's real blank; 0 for
/// other characters or marks without one.
int ttf_punct_trim_px(int pixel_height, uint32_t codepoint, bool* opening);
void ttf_set_weight(int wght);
int ttf_get_weight(void);
/// 基础字重：加载字体时和各页用完粗体后恢复到它（设置 › 文字深浅）。/ Base weight: applied when a font loads and
/// restored by pages after bold text (Settings › Text darkness).
void ttf_set_base_weight(int wght);
int ttf_base_weight(void);
/// 字体有没有字重轴（能画真粗体）；没有时调用方自己描粗。/ Whether the font has a weight axis (real bold); without
/// one callers embolden themselves.
bool ttf_font_has_weight(void);
/// 斜体倾斜：每高一像素右移 pct/100 像素，0 是正体；只影响 ttf_draw_text_px，不影响测宽。
/// Italic slant: shift right pct/100 px per pixel above the baseline, 0 for upright; affects ttf_draw_text_px only, not
/// measurement.
void ttf_set_slant(int pct);

void ttf_font_cache_clear(void);
void ttf_bench_begin(void);
void ttf_bench_end(ttf_bench_stats_t* out);
