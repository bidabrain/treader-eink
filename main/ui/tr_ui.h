/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Treader 界面原语：状态栏、底部标签栏、文字封面、进度条、胶囊按钮、线条图标、自动换行。
 * 风格是 Material 3 灰阶，版式见 docs/design/ui.html；灰色只用下面的 TR_GRAY_* 几级。图片封面交给 book_cover 画。
 * 会被 DU 局部刷新的控件（进度条、按下态、描边按钮）只用 DU 下也能分清的深色，浅灰只做整页刷新的底色。
 *
 * Treader UI primitives: status bar, tab bar, text covers, progress, pills, line icons, wrapped text. The style is
 * Material 3 in grays, laid out per docs/design/ui.html, using only the TR_GRAY_* levels below; image covers come from
 * book_cover. Controls that DU area updates touch (progress, pressed states, outlined pills) use only dark tones that
 * survive DU; light grays are backgrounds for page refreshes.
 *
 * 冻结：纯绘制，不读文件、不碰 I2C；页面在 on_enter/on_tick 里准备数据。
 * Frozen: drawing only, no file or I2C access; pages prepare data in on_enter/on_tick.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "epdiy.h"
#include "ui_scale.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TR_W 684
#define TR_H 1216
#define TR_MARGIN 40   // 页边距不随显示大小放大 / Side margins do not scale
/// 按显示大小换算长度，见 ui_scale.h。/ Scale a length by the display size; see ui_scale.h.
#define TR_S(v) UI_S(v)
#define TR_STATUS_Y TR_S(22)
#define TR_TITLE_Y TR_S(88)
#define TR_TABS_Y (TR_H - TR_S(122))
#define TR_GRAY_LINE 0xC0
/// Material 3 灰阶：底色、选中、描边与次要文字（8 位，高 4 位是墨水级）。/ Material 3 grays: surface, selected,
/// outline and secondary text (8-bit; the high nibble is the ink level).
#define TR_GRAY_SURFACE 0xE0     ///< #EEE 卡片、标签栏、圆按钮底 / Cards, tab bar, round buttons
#define TR_GRAY_SELECTED 0xC0    ///< #CCC 选中的标签底、分段选中 / Selected tab indicator and segment
#define TR_GRAY_OUTLINE 0x50     ///< #555 描边（DU 下按黑处理）/ Outlines (black under DU)
/// 次要文字的灰度，随“文字深浅”变（标准 #333、深 #111、更深 #000）。/ Secondary text gray, following Text
/// darkness (#333 standard, #111 dark, #000 darker).
extern uint8_t tr_gray_secondary;
#define TR_GRAY_SECONDARY tr_gray_secondary
/// 文字深浅档数。/ Number of text-darkness levels.
#define TR_TEXT_DEPTHS 3
/// 套用文字深浅：正文字重（含阅读正文）、粗体字重和次要文字灰度。/ Apply a text-darkness level: body weight (reading
/// text included), bold weight and the secondary-text gray.
void tr_text_depth_apply(uint8_t level);

/// 底部标签栏上的功能，也是它们在底部的位置。/ Features on the bottom bar, which is also their position there.
typedef enum {
    TR_TAB_HOME = 0, TR_TAB_LIBRARY, TR_TAB_COMIC, TR_TAB_SETTINGS, TR_TAB_MAX
} tr_tab_t;

typedef enum {
    TR_ICON_HOME, TR_ICON_BOOKS, TR_ICON_TOMATO, TR_ICON_SETTINGS,
    TR_ICON_SEARCH, TR_ICON_SYNC, TR_ICON_IMPORT,
    TR_ICON_TOC, TR_ICON_MENU, TR_ICON_REFRESH, TR_ICON_BALL, TR_ICON_COMIC,
    TR_ICON_XHS, TR_ICON_FONT, TR_ICON_TABS, TR_ICON_WIFI, TR_ICON_SOURCE, TR_ICON_POWER, TR_ICON_USB, TR_ICON_WEIBO, TR_ICON_X,
    TR_ICON_KEY, TR_ICON_LOCK, TR_ICON_PROXY, TR_ICON_GLOBE, TR_ICON_IMAGE, TR_ICON_CLOUD,
} tr_icon_t;

/// 文字，按行上沿定位；bold 用可变字体 700 字重。/ Text by line top; bold uses VF weight 700.
void tr_text(uint8_t* fb, int x, int y_top, int px, const char* text, enum EpdFontFlags align, bool bold);
/// 画在灰底上的文字：fg、bg 是 8 位灰，抗锯齿边缘向 bg 过渡，不出白边。/ Text on a gray fill: fg and bg are 8-bit
/// grays and anti-aliased edges blend toward bg, so no white fringe.
void tr_text_on(uint8_t* fb, int x, int y_top, int px, const char* text, enum EpdFontFlags align, bool bold,
                uint8_t fg, uint8_t bg);
/// 次要文字：白底上的深灰字。/ Secondary text: dark gray on white.
void tr_text_dim(uint8_t* fb, int x, int y_top, int px, const char* text, enum EpdFontFlags align);
/// 白字（画在黑底上）。/ White text for black fills.
void tr_text_inv(uint8_t* fb, int x, int y_top, int px, const char* text, enum EpdFontFlags align, bool bold);
/// 截断到 max_w 像素并加省略号，按 UTF-8 边界。/ Fit into max_w with an ellipsis on UTF-8 boundaries.
void tr_fit(char* text, int px, int max_w);
/// 放不下先缩小字号（最多缩到 80%），还放不下再像 tr_fit 一样截断；返回用的字号。界面固定文字用它，书名这类数据仍用
/// tr_fit。/ Shrink first (to 80% at most), then cut like tr_fit; returns the size used. For fixed UI text; data
/// such as book titles keep tr_fit.
int tr_fit_shrink(char* text, int px, int max_w);
/// 提示文字：一行放得下就在 y_one 用 px 画一行；放不下就从 y_two 起用小 4 号的字画两行（还不够就省略号）。
/// 返回画了几行。调用方给两行留好位置，原因（括号里的部分）就不会被截掉。
/// Message text: one line at y_one in px when it fits; otherwise two lines 4 px smaller from y_two (ellipsis if still
/// too long). Returns the lines drawn. Callers reserve room for two lines so the cause in brackets is not cut off.
int tr_message(uint8_t* fb, int x, int y_one, int y_two, int w, int px, const char* text,
               enum EpdFontFlags align, bool bold);
/// 从 text 开始一行能放下多少字节（遇换行停，至少一个字符）。/ Bytes of text that fit on one line of width w
/// (stops at a newline, at least one character).
size_t tr_line_bytes(const char* text, int px, int w);
/// 能完整放进 w 的最长尾巴（输入框显示末尾用），按字符边界。/ Longest tail that fits in w, on a character boundary.
const char* tr_tail_fit(const char* text, int px, int w);
/// 自动换行，最多 max_lines 行，超出加省略号；返回实际行数。fb 为 NULL 时只数行不画。/ Wrap into at most max_lines;
/// returns lines drawn. With a NULL fb it only counts lines.
int tr_wrap(uint8_t* fb, int x, int y_top, int w, int px, int line_h, const char* text, int max_lines);

/// 细线；soft 用浅灰。/ Hairline; soft uses light gray.
void tr_hline(uint8_t* fb, int y, int x, int w, bool soft);

/// Treader 2.0 logo 的尺寸：竖版（开机、关机）或横版（关于、唤醒）。/ Size of the Treader 2.0 logo: vertical (boot,
/// power off) or horizontal (About, wake).
void tr_logo_size(bool horizontal, int* w, int* h);
/// 把 logo 画在 (x, y) 左上角，背景透明，按不透明度和底色混合。/ Draw the logo with its top-left at (x, y); the
/// background is transparent and edges blend with the fill underneath.
void tr_logo(uint8_t* fb, bool horizontal, int x, int y);
/// 顶部状态栏：时间（未对时则不显示）与电量。/ Status bar: time (hidden until set) and battery.
void tr_status_bar(uint8_t* fb);
/// 页标题（大号粗体）。/ Page title (large bold).
void tr_title(uint8_t* fb, const char* title);
/// 同 tr_title，但到 right 放不下时缩小字号（最小 30）。/ Like tr_title, but shrinks (down to 30) when it does not
/// fit before right.
void tr_title_fit(uint8_t* fb, const char* title, int right);
/// 远山一样的两道淡弧线（右半屏），y 是外面那道的底。/ Two faint far-hill arcs on the right half; y is the base of
/// the outer one.
void tr_hill_arcs(uint8_t* fb, int y);
/// 单选圆点：选中是实心点外加一圈。/ Radio button: a ring, with a solid dot when selected.
void tr_radio(uint8_t* fb, int cx, int cy, bool on);

/// 功能名和图标。/ Feature label and icon.
const char* tr_tab_label(tr_tab_t tab);
tr_icon_t tr_tab_icon(tr_tab_t tab);
/// 底部标签栏：书库、漫画、设置。/ Bottom bar: library, comics, settings.
void tr_tab_bar(uint8_t* fb, tr_tab_t active);
/// 命中的格子（功能号），未命中返回 -1。/ Hit cell (a feature id), or -1.
int tr_tab_hit(uint16_t x, uint16_t y);
/// 标签栏区域。/ Tab bar area.
EpdRect tr_tab_area(void);

void tr_icon(uint8_t* fb, tr_icon_t icon, int cx, int cy, bool white);
/// 画在灰底上的图标：ink 是线条色，bg 是镂空处要补的底色。/ Icon on a gray fill: ink for strokes, bg for cut-outs.
void tr_icon_on(uint8_t* fb, tr_icon_t icon, int cx, int cy, uint8_t ink, uint8_t bg);

/// 文字封面：双线框，作者、书名、格式。dark 为黑底白字。/ Text cover: double frame, author, title, format; dark = inverted.
void tr_cover(uint8_t* fb, EpdRect r, const char* title, const char* author, const char* format, bool dark);
/// 列表用小封面：竖排前几个字。/ Small list cover: first characters stacked vertically.
void tr_mini_cover(uint8_t* fb, EpdRect r, const char* title, bool dark);
/// 有图片封面就画图（读完的书加“读完”角标），否则画文字封面。只读缓存，不解码。
/// Draw the image cover when there is one (finished books get a "done" band), else the text cover. Cache only.
void tr_book_cover(uint8_t* fb, EpdRect r, const char* path, const char* title, const char* author,
                   const char* format, bool done);
/// 书架行里的小封面版本。/ Small shelf-row variant.
void tr_book_mini_cover(uint8_t* fb, EpdRect r, const char* path, const char* title, bool done);

/// 进度：已读部分是圆头实心条，剩余部分是一条细轨道（DU 下也看得见）。/ Progress: a round-capped solid bar for the read
/// part on a thin track that stays visible under DU.
void tr_progress(uint8_t* fb, int x, int y, int w, int pct);
/// 小标记胶囊，右边缘对齐 right、上沿 y；filled 为黑底白字，否则深灰描边黑字（DU 局部刷新也画得对）。返回宽度。
/// A small badge capsule, right edge at right and top at y; filled is black with white text, else a dark gray outline
/// with black text (correct under DU area updates too). Returns its width.
int tr_badge(uint8_t* fb, int right, int y, const char* label, bool filled, int px);
/// 胶囊按钮。filled 为黑底白字，否则深灰描边。/ Pill button; filled = black with white text, else a dark outline.
void tr_pill(uint8_t* fb, EpdRect r, const char* label, bool filled, int px);
/// 番茄页“书架 / 书城”分段按钮的位置。/ Where the Tomato "shelf / store" segment sits.
#define TR_SEGMENT_RECT (EpdRect){TR_MARGIN, TR_S(160), TR_W - 2 * TR_MARGIN, TR_S(64)}
/// 分段按钮（Material 3）：描边胶囊，选中段灰底加勾、粗体。/ Material 3 segmented button: outlined capsule; the active
/// segment gets a gray fill, a check mark and bold text.
void tr_segment(uint8_t* fb, EpdRect r, const char* const* labels, int n, int active);
/// 命中的段，未命中返回 -1。/ Hit segment, or -1.
int tr_segment_hit(EpdRect r, int n, uint16_t x, uint16_t y);
/// 分页指示：两侧灰底圆钮，中间“1 / 5”。/ Pager: gray round buttons either side of "1 / 5".
void tr_pager(uint8_t* fb, int y, int page, int pages);
/// 后面还能再拉、总页数未定时的分页指示：“3 / 5+”，只有一页也画。/ Pager when more can still be fetched and the total
/// is open: "3 / 5+", drawn even for a single page.
void tr_pager_more(uint8_t* fb, int y, int page, int pages);
/// 分页指示的左右热区。返回 -1 上一页、1 下一页、0 未命中。/ Pager hit: -1 prev, 1 next, 0 none.
int tr_pager_hit(int y, uint16_t x, uint16_t y_touch);

/// 去掉目录和扩展名得到书名。/ Book title from a path: no directory, no extension.
void tr_title_from_path(const char* path, char* out, size_t cap);

#ifdef __cplusplus
}
#endif
