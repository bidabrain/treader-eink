/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Treader 界面原语：状态栏、底部标签栏、文字封面、进度条、胶囊按钮、线条图标、自动换行。
 * 风格是 Metro 灰阶；灰色只用下面的 TR_GRAY_* 几级。图片封面交给 book_cover 画。
 * 会被 DU 局部刷新的控件（进度条、按下态、描边按钮）只用 DU 下也能分清的深色，浅灰只做整页刷新的底色。
 *
 * Treader UI primitives: status bar, tab bar, text covers, progress, pills, line icons, wrapped text. The style is
 * Metro in grays, using only the TR_GRAY_* levels below; image covers come from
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
/// 现在的粗体字重，给自己量粗体宽度的地方用。/ The current bold weight, for callers measuring bold text themselves.
int tr_bold_weight(void);

/// 底部标签栏上的功能，也是它们在底部的位置。/ Features on the bottom bar, which is also their position there.
typedef enum {
    TR_TAB_HOME = 0, TR_TAB_LIBRARY, TR_TAB_COMIC, TR_TAB_SETTINGS, TR_TAB_MAX
} tr_tab_t;

typedef enum {
    TR_ICON_HOME, TR_ICON_BOOKS, TR_ICON_SETTINGS, TR_ICON_SEARCH, TR_ICON_SYNC, TR_ICON_IMPORT, TR_ICON_TOC,
    TR_ICON_MENU, TR_ICON_REFRESH, TR_ICON_COMIC, TR_ICON_FONT, TR_ICON_WIFI, TR_ICON_SOURCE, TR_ICON_POWER,
    TR_ICON_USB, TR_ICON_PROXY, TR_ICON_GLOBE, TR_ICON_IMAGE, TR_ICON_CLOUD, TR_ICON_FILTER, TR_ICON_SORT,
    TR_ICON_CHECKBOX, TR_ICON_FOLDER, TR_ICON_MONITOR, TR_ICON_CARD,
    TR_ICON_BOOK, TR_ICON_FILE, TR_ICON_READ,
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
/// 同 tr_wrap，放不完不加省略号，返回没画的那部分（画完时指向结尾 0），用来分页。/ Like tr_wrap without the ellipsis:
/// returns the part not drawn (the final NUL when all of it was), for paging.
const char* tr_wrap_page(uint8_t* fb, int x, int y_top, int w, int px, int line_h, const char* text, int max_lines);

/// 细线；soft 用浅灰。/ Hairline; soft uses light gray.
void tr_hline(uint8_t* fb, int y, int x, int w, bool soft);

/// Treader 2.0 logo 的尺寸：竖版（开机、关机）或横版（关于、唤醒）。/ Size of the Treader 2.0 logo: vertical (boot,
/// power off) or horizontal (About, wake).
void tr_logo_size(bool horizontal, int* w, int* h);
/// 把 logo 画在 (x, y) 左上角，背景透明，按不透明度和底色混合。/ Draw the logo with its top-left at (x, y); the
/// background is transparent and edges blend with the fill underneath.
void tr_logo(uint8_t* fb, bool horizontal, int x, int y);
/// 锁屏左上角的小号横版 logo（原图缩一半）。floating 为假时按原图的灰度画在白底上；为真时和锁屏悬浮文字一样：
/// 整个 logo 用 ink 一种颜色，外面一圈 halo 色描边，壁纸深浅都看得清。返回画出的宽度。/ The small horizontal logo for
/// the lock screen's top-left corner (half size). Without floating it keeps the original grays on white; with floating
/// it looks like the lock screen's floating text: the whole logo in the one ink color with a halo outline, readable on
/// light and dark wallpapers. Returns the width drawn.
int tr_logo_lock(uint8_t* fb, int x, int y, bool floating, uint8_t ink, uint8_t halo);
/// 任意高度的横版 logo（按块平均缩小，不能放大），其余同 tr_logo_lock；返回画出的宽度。/ The horizontal logo at any
/// height (shrunk by block averaging, never enlarged), otherwise like tr_logo_lock; returns the width drawn.
int tr_logo_small(uint8_t* fb, int x, int y, int h, bool floating, uint8_t ink, uint8_t halo);
/// 顶部状态栏：时间（未对时则不显示）与电量。/ Status bar: time (hidden until set) and battery.
void tr_status_bar(uint8_t* fb);
/// 小一号的电池图标（阅读页顶上用），(x, y) 是左上角，占 TR_BATTERY_SMALL_W × TR_BATTERY_SMALL_H。不算状态栏，不影响
/// tr_status_charging()。/ The battery icon one size down (the top of the reader), (x, y) its top left,
/// TR_BATTERY_SMALL_W x TR_BATTERY_SMALL_H. Not a status bar: tr_status_charging() is unaffected.
#define TR_BATTERY_SMALL_H TR_S(18)
#define TR_BATTERY_SMALL_W (TR_S(44) + TR_S(4))
void tr_battery_small(uint8_t* fb, int x, int y, int pct, bool charging);
/// 屏上的状态栏画的是不是充电：1 是，0 不是，-1 这一屏没画状态栏。主循环整页重画前先 tr_status_forget()，充电状态变了
/// 而屏上还是旧的就重画。/ Whether the status bar on screen shows charging: 1 yes, 0 no, -1 no status bar on this screen. The
/// loop calls tr_status_forget() before repainting a page, and repaints when the charge state has changed since.
int tr_status_charging(void);
void tr_status_forget(void);
/// 页标题（大号粗体）。/ Page title (large bold).
void tr_title(uint8_t* fb, const char* title);
/// 同 tr_title，但到 right 放不下时缩小字号（最小 30）。/ Like tr_title, but shrinks (down to 30) when it does not
/// fit before right.
void tr_title_fit(uint8_t* fb, const char* title, int right);
/// 标题下的分隔：左边一段短黑线接一条细灰线，y 是短黑线的上沿。tr_title、tr_title_fit 和 tr_band 会自己画。/ The rule
/// under a title: a short black bar on a thin gray line, y is the bar's top. tr_title, tr_title_fit and tr_band draw it.
void tr_title_rule(uint8_t* fb, int y);
/// n 个等高列表项的细灰分隔线，含最上和最下两条。/ Thin gray rules around n equal list items, including both ends.
void tr_item_rules(uint8_t* fb, int top, int h, int n);
/// 单选圆点：选中是实心点外加一圈。/ Radio button: a ring, with a solid dot when selected.
void tr_radio(uint8_t* fb, int cx, int cy, bool on);

/* ---- Metro 风格 / Metro style ---- */

/// Metro 页头：上面一行小号粗体灰字写所在位置（前面带 ‹），下面一行超大细体标题。
/// Metro header: a small bold gray line naming where the page sits (led by ‹), then a huge light title.
/// 标题字号只跟显示大小长一半（64 已经够大，全跟着长会挤掉内容）。/ The title grows only half as much as the display
/// size (64 is already large; growing fully would push content out).
#define TR_HEAD_CRUMB_Y TR_S(84)
#define TR_HEAD_TITLE_PX ((54 + TR_S(56)) / 2)
#define TR_HEAD_TITLE_Y (TR_HEAD_CRUMB_Y + TR_S(30))
/// 页头下面内容开始的位置。/ Where content starts under the header.
#define TR_HEAD_BOTTOM (TR_HEAD_TITLE_Y + TR_HEAD_TITLE_PX + TR_S(28))
/// Metro 列表项：名字 38，下面一行灰色的值 26；没有值时名字竖直居中。/ Metro list item: a 38 px name with the gray
/// value on the line below; without a value the name is centered.
#define TR_ITEM_H TR_S(104)
#define TR_ITEM_PX TR_S(38)
#define TR_ITEM_SUB_PX TR_S(26)
/// 没选中的选项文字的灰度。/ Gray for options that are not selected.
#define TR_GRAY_UNSELECTED 0x88
/// 细体字重。/ Light weight.
#define TR_LIGHT_WEIGHT 300
/// 页头大标题的字重（K 版用半粗）。/ Header title weight (semi-bold in the K style).
#define TR_HEAD_WEIGHT 620
/// 圆角：选中和按下的描边、弹框用 TR_RADIUS，按钮用 TR_RADIUS_BUTTON；灰底信息区是直角。/ Corner radii: TR_RADIUS for
/// selected and pressed outlines and popups, TR_RADIUS_BUTTON for buttons; gray information areas have square corners.
#define TR_RADIUS TR_S(8)
#define TR_RADIUS_BUTTON TR_S(20)
/// Metro 按钮的高度和描边宽度。/ Metro button height and frame width.
#define TR_BUTTON_H TR_S(84)
#define TR_BUTTON_PX TR_S(30)
/// 底部按钮的上沿：有标签栏时在它上方，没有时贴屏幕底。/ Top of the bottom buttons: above the tab bar, or near the
/// screen bottom without one.
#define TR_BOTTOM_BUTTON_Y(tabs) ((tabs) ? TR_TABS_Y - TR_S(32) - TR_BUTTON_H : TR_H - TR_S(40) - TR_BUTTON_H)

/// 细体字。/ Light-weight text.
void tr_text_light(uint8_t* fb, int x, int y_top, int px, const char* text, enum EpdFontFlags align);
/// 画 Metro 页头；crumb 为空时只画标题。标题放不下时缩小字号。/ Draw the Metro header; with no crumb only the title.
/// A title that does not fit shrinks.
void tr_header(uint8_t* fb, const char* crumb, const char* title);
/// 点在页头范围内（返回上一层的热区）。/ Whether a touch falls in the header (the back zone).
bool tr_header_hit(uint16_t x, uint16_t y);
/// 列表项，y 是上沿、h 是高度；value 可空；right 是名字和值能用到的右边界。dim 时名字变灰（没选中的单选项）。
/// A list item with its top at y and height h; value may be empty; right bounds the name and value. dim grays the name
/// (an unselected choice).
void tr_item(uint8_t* fb, int y, int h, const char* label, const char* value, int right, bool bold, bool dim);
/// 从 top 到 bottom 排 n 项时每项的高度：放得下用 TR_ITEM_H，放不下就压矮（矮到放不下第二行时值挪到名字右边）。
/// Item height for n items between top and bottom: TR_ITEM_H when they fit, else shorter (too short for the second
/// line, the value moves to the right of the name).
int tr_items_h(int top, int bottom, int n);
/// 方形开关，右边缘在 right，竖直中线在 cy。/ Square switch with its right edge at right and its middle at cy.
void tr_switch(uint8_t* fb, int right, int cy, bool on);
/// 开关的宽度（排右侧文字时让出位置）。/ Switch width (to keep text clear of it).
int tr_switch_width(void);
/// 浅灰圆角方块键，中心 (cx, cy)，半边长 r；label 非空时写在中间，按下时整块变黑、字变白。松开后要用灰阶刷新，DU 会把
/// 灰底刷成白的。/ A light gray rounded square key centered at (cx, cy), r is half its side; label, if any, sits inside;
/// pressed, it fills black with white text. Releasing needs a gray refresh: DU would leave the gray white.
void tr_key(uint8_t* fb, int cx, int cy, int r, const char* label, bool pressed);
/// 从顶上落下的整条确认框：白底，底边一条粗黑线，返回内容开始的 y。h 是整条的高度。
/// A confirmation band dropping from the top: white with a thick black bottom edge; h is the band height. Returns
/// where content starts.
int tr_band(uint8_t* fb, int h);
/// K 版圆角细框（2 像素黑线，半径 TR_RADIUS）。/ The K rounded hairline frame (2 px black, TR_RADIUS corners).
void tr_frame_round(uint8_t* fb, EpdRect r);
/// 输入框：同样的细框，圆角同按钮。/ A text field: the same hairline frame with button corners.
void tr_field(uint8_t* fb, EpdRect r);
/// 浅灰直角信息区，左边一条黑竖线，只在整页刷新的地方用。/ A light gray square information area with a black bar down its
/// left edge, only where the page refreshes whole.
void tr_surface(uint8_t* fb, EpdRect r);
/// 斜线箭头（翻页器、章节键用）：dir 1 朝右、-1 朝左，size 是半高。/ A slanted arrow (pager, chapter keys): dir 1 points
/// right, -1 left; size is the half height.
void tr_chevron(uint8_t* fb, int cx, int cy, int size, int dir);
/// 列表右侧的细箭头 ›，颜色 c。/ The fine › arrow at the right of list rows, in color c.
void tr_chevron_small(uint8_t* fb, int cx, int cy, int size, uint8_t c);
/// 屏幕底部一排等宽按钮（Metro 方框，filled 的是黑底）。/ A row of equal-width Metro buttons at y; filled ones are black.
void tr_buttons(uint8_t* fb, int y, const char* const* labels, const bool* filled, int n);
/// 一排等宽按钮里命中的那个，未命中 -1。/ Hit button in such a row, or -1.
int tr_buttons_hit(int y, int n, uint16_t x, uint16_t y_touch);

/// 功能名和图标。/ Feature label and icon.
const char* tr_tab_label(tr_tab_t tab);
tr_icon_t tr_tab_icon(tr_tab_t tab);
/// 底部标签栏：阅读、书库、漫画、设置。/ Bottom bar: reading, library, comics, settings.
void tr_tab_bar(uint8_t* fb, tr_tab_t active);
/// 命中的格子（功能号），未命中返回 -1。/ Hit cell (a feature id), or -1.
int tr_tab_hit(uint16_t x, uint16_t y);
/// 标签栏区域。/ Tab bar area.
EpdRect tr_tab_area(void);

void tr_icon(uint8_t* fb, tr_icon_t icon, int cx, int cy, bool white);
/// 指定大小的图标：base 是 100% 时的格子边长（标准图标是 40，跟文字齐高的小图标用 24~28），随显示大小放大。
/// An icon of a given size: base is the grid side at 100% (40 for standard icons, 24 to 28 for small ones level with
/// text); it scales with the display size.
void tr_icon_sized(uint8_t* fb, tr_icon_t icon, int cx, int cy, int base, uint8_t ink, uint8_t bg);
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
/// 按钮（名字沿用）：K 版圆角，filled 为黑底白字，否则 2 像素黑色细框。/ Button (the name stays): K rounded corners;
/// filled = black with white text, else a 2 px black hairline frame.
void tr_pill(uint8_t* fb, EpdRect r, const char* label, bool filled, int px);
/// Metro 选项排：每段一个字，选中的粗黑加下划线，其余灰色；热区和以前的分段按钮一样等分。/ Metro option row: one label
/// per cell, the active one bold black and underlined, the rest gray; hit cells split evenly as before.
void tr_segment(uint8_t* fb, EpdRect r, const char* const* labels, int n, int active);
/// 二选一的选项排：选中的前面一个小勾、粗黑字，没选的灰字；热区和 tr_segment 一样。/ A two-way option row: the active
/// one has a small check and bold black text, the other gray; hit cells as tr_segment.
void tr_segment_check(uint8_t* fb, EpdRect r, const char* const* labels, int n, int active);
/// 命中的段，未命中返回 -1。/ Hit segment, or -1.
int tr_segment_hit(EpdRect r, int n, uint16_t x, uint16_t y);
/// 分页指示：两侧斜线箭头（无框），中间“1 / 5”。/ Pager: frameless slanted arrows either side of "1 / 5".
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
