/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Treader 界面原语实现。坐标都是竖屏逻辑像素（684×1216）。
 * Treader UI primitive implementation. Coordinates are portrait logical pixels (684x1216).
 */

#include "tr_ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "book_cover.h"
#include "tr_board.h"
#include "tr_wifi.h"
#include "ttf_font.h"
#include "ui_kit.h"
#include "tr_i18n.h"

uint8_t tr_gray_secondary = 0x33;
static int s_bold = 750;   // 粗体字重，随文字深浅 / Bold weight, following Text darkness

void tr_text_depth_apply(uint8_t level) {
    // 内置字体字重轴最高 800，更深档的粗体到顶。/ The built-in font's weight axis tops out at 800, so the darkest bold
    // sits at the top.
    static const int BODY[TR_TEXT_DEPTHS] = {500, 600, 700};
    static const int BOLD[TR_TEXT_DEPTHS] = {750, 800, 800};
    static const uint8_t GRAY[TR_TEXT_DEPTHS] = {0x33, 0x11, 0x00};
    if (level >= TR_TEXT_DEPTHS) level = 0;
    s_bold = BOLD[level];
    tr_gray_secondary = GRAY[level];
    ttf_set_base_weight(BODY[level]);
}


#define TAB_ICON_Y (TR_TABS_Y + TR_S(38))
#define TAB_LABEL_Y (TR_TABS_Y + TR_S(72))

/* ---- 文字 / Text ---- */

static void text_with_weight(uint8_t* fb, int x, int y, int px, const char* text,
                             enum EpdFontFlags align, bool bold, bool inverted) {
    int old = ttf_get_weight();
    if (bold) ttf_set_weight(s_bold);
    ui_text(fb, x, y, px, text, align, inverted);
    if (bold) ttf_set_weight(old);
}

int tr_bold_weight(void) { return s_bold; }

void tr_text(uint8_t* fb, int x, int y_top, int px, const char* text, enum EpdFontFlags align, bool bold) {
    if (text && text[0]) text_with_weight(fb, x, y_top, px, text, align, bold, false);
}

void tr_text_inv(uint8_t* fb, int x, int y_top, int px, const char* text, enum EpdFontFlags align, bool bold) {
    if (text && text[0]) text_with_weight(fb, x, y_top, px, text, align, bold, true);
}

void tr_text_dim(uint8_t* fb, int x, int y_top, int px, const char* text, enum EpdFontFlags align) {
    tr_text_on(fb, x, y_top, px, text, align, false, TR_GRAY_SECONDARY, UI_GRAY_WHITE);
}

void tr_text_on(uint8_t* fb, int x, int y_top, int px, const char* text, enum EpdFontFlags align, bool bold,
                uint8_t fg, uint8_t bg) {
    if (!text || !text[0]) return;
    int old = ttf_get_weight();
    if (bold) ttf_set_weight(s_bold);
    ttf_draw_text_px(fb, x, y_top + ttf_ascender_px(px), px, text, align, fg >> 4, bg >> 4);
    if (bold) ttf_set_weight(old);
}

static size_t u8_len(const char* s) {
    unsigned char c = (unsigned char)*s;
    size_t n = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : 4;
    for (size_t i = 1; i < n; i++) if (!s[i]) return i;
    return n;
}

// 一个字符的宽度。字形宽度逐字相加，没有字距调整，所以逐字累加和整段测量结果一样，但只要 O(n)。
// Width of one character. Advances add up per glyph with no kerning, so a running sum equals measuring the
// whole prefix, in O(n) instead of O(n^2).
static int char_width(int px, const char* s, size_t n) {
    char ch[5];
    memcpy(ch, s, n);
    ch[n] = 0;
    return ttf_text_width_px(px, ch);
}

// 截断到 max_w 并加省略号。省略号只写进原字符串已占的字节里，绝不越过原来的结尾。
// Fit into max_w with an ellipsis. The ellipsis only overwrites bytes the string already occupies, never past its end.
static void fit_impl(char* text, int px, int max_w, bool force) {
    if (!force && ttf_text_width_px(px, text) <= max_w) return;
    static const char dots[] = "…";
    const size_t len = strlen(text);
    const int dots_w = ttf_text_width_px(px, dots);
    size_t end = 0, keep = 0;
    int width = 0;
    while (text[end]) {
        size_t n = u8_len(text + end);
        width += char_width(px, text + end, n);
        if (width + dots_w > max_w) break;
        end += n;
        keep = end;
    }
    // 省略号 3 字节：保证写完不超出原字符串。/ The ellipsis is 3 bytes; make sure it stays within the original string.
    while (keep && keep + sizeof(dots) > len + 1) {
        keep--;
        while (keep && ((unsigned char)text[keep] & 0xC0) == 0x80) keep--;
    }
    if (keep + sizeof(dots) <= len + 1) memcpy(text + keep, dots, sizeof(dots));
    else text[keep] = 0;
}

void tr_fit(char* text, int px, int max_w) { fit_impl(text, px, max_w, false); }

int tr_fit_shrink(char* text, int px, int max_w) {
    int p = px;
    while (p > px * 4 / 5 && ttf_text_width_px(p, text) > max_w) p--;
    fit_impl(text, p, max_w, false);
    return p;
}

// 能放下多少字节。/ How many bytes fit within w.
static size_t fit_bytes(const char* p, int px, int w, bool stop_at_newline) {
    size_t len = 0;
    int width = 0;
    while (p[len] && !(stop_at_newline && p[len] == '\n')) {
        size_t n = u8_len(p + len);
        width += char_width(px, p + len, n);
        if (width > w) break;
        len += n;
    }
    return len;
}

int tr_message(uint8_t* fb, int x, int y_one, int y_two, int w, int px, const char* text,
               enum EpdFontFlags align, bool bold) {
    if (!text || !text[0]) return 0;
    if (ttf_text_width_px(px, text) <= w) {
        tr_text(fb, x, y_one, px, text, align, bold);
        return 1;
    }
    const int small = px - 4, lh = small + 4;
    char line[192];
    const char* p = text;
    int lines = 0;
    while (*p && lines < 2) {
        size_t take = fit_bytes(p, small, w, true);
        if (!take && *p != '\n') take = u8_len(p);
        if (take >= sizeof(line) - 4) take = sizeof(line) - 4;
        while (take && ((unsigned char)p[take] & 0xC0) == 0x80) take--;
        memcpy(line, p, take);
        line[take] = 0;
        p += take;
        if (*p == '\n') p++;
        if (lines == 1 && *p) {
            // 两行还放不下：第二行末尾加省略号。/ Still too long for two lines: end the second with an ellipsis.
            size_t n = strlen(line);
            if (n + 4 <= sizeof(line)) memcpy(line + n, "  ", 3);
            fit_impl(line, small, w, true);
        }
        tr_text(fb, x, y_two + lines * lh, small, line, align, bold);
        lines++;
    }
    return lines;
}

size_t tr_line_bytes(const char* text, int px, int w) {
    size_t take = fit_bytes(text, px, w, true);
    // 一个字都放不下时至少放一个，免得排版卡死。/ Take at least one character so layout always advances.
    if (!take && *text && *text != '\n') take = u8_len(text);
    return take;
}

const char* tr_tail_fit(const char* text, int px, int w) {
    // 从末尾往前累加，找到能放下的最长尾巴。/ Walk back from the end to find the longest tail that fits.
    size_t len = strlen(text);
    size_t start = len;
    int width = 0;
    while (start) {
        size_t prev = start - 1;
        while (prev && ((unsigned char)text[prev] & 0xC0) == 0x80) prev--;
        width += char_width(px, text + prev, start - prev);
        if (width > w) break;
        start = prev;
    }
    return text + start;
}

static bool word_byte(char c) { return c > ' ' && c < 0x7f; }

// 不能放在行首的全角标点（都是 3 字节 UTF-8）。/ Full-width marks that must not start a line (all 3-byte UTF-8).
static bool closing_punct(const char* p) {
    static const char* const MARKS[] = {"，", "。", "、", "；", "：", "！", "？", "）", "」", "』", "”", "’", "》", "…"};
    for (size_t i = 0; i < sizeof(MARKS) / sizeof(MARKS[0]); ++i)
        if (!strncmp(p, MARKS[i], 3)) return true;
    return false;
}

static int wrap_impl(uint8_t* fb, int x, int y_top, int w, int px, int line_h, const char* text, int max_lines,
                     const char** rest) {
    char line[256];
    int lines = 0;
    const char* p = text;
    while (*p && lines < max_lines) {
        size_t take = fit_bytes(p, px, w, true);
        if (!take && *p != '\n') take = u8_len(p);
        if (take >= sizeof(line) - 4) take = sizeof(line) - 4;
        while (take && ((unsigned char)p[take] & 0xC0) == 0x80) take--;
        // 英文、数字连成的词不从中间断：退到词前面（整行就是一个词时照旧硬断）。/ Never break inside a run of ASCII
        // letters, digits and marks: back up to its start (a word filling the whole line still breaks hard).
        if (take && word_byte(p[take - 1]) && word_byte(p[take])) {
            size_t k = take;
            while (k && word_byte(p[k - 1])) k--;
            if (k) take = k;
        }
        // 句末标点不放行首：挂在这一行末尾（略出边一点）。/ Closing punctuation never starts a line: it hangs at the end
        // of this one (slightly past the edge).
        if (take && closing_punct(p + take)) take += 3;
        memcpy(line, p, take);
        line[take] = 0;
        p += take;
        if (*p == '\n') p++;
        // 折到下一行的空格不画在行首。/ Spaces carried to the next line are not drawn at its start.
        else while (*p == ' ') p++;
        if (!rest && lines == max_lines - 1 && *p) {
            // 最后一行还没放完：截断并强制加省略号。/ Last line overflows: truncate and force an ellipsis.
            size_t n = strlen(line);
            if (n + 4 <= sizeof(line)) { memcpy(line + n, "  ", 3); }
            fit_impl(line, px, w, true);
        }
        if (fb) tr_text(fb, x, y_top + lines * line_h, px, line, EPD_DRAW_ALIGN_LEFT, false);
        lines++;
    }
    if (rest) *rest = p;
    return lines;
}
int tr_wrap(uint8_t* fb, int x, int y_top, int w, int px, int line_h, const char* text, int max_lines) {
    return wrap_impl(fb, x, y_top, w, px, line_h, text, max_lines, NULL);
}
const char* tr_wrap_page(uint8_t* fb, int x, int y_top, int w, int px, int line_h, const char* text, int max_lines) {
    const char* rest = text;
    wrap_impl(fb, x, y_top, w, px, line_h, text, max_lines, &rest);
    return rest;
}

/* ---- 线与栏 / Lines and bars ---- */

/* ---- Logo ---- */

// tools/brand/gen_logo.py 生成：4 字节宽高，然后每像素一字节（高 4 位灰度、低 4 位不透明度）。
// Made by tools/brand/gen_logo.py: a 4-byte width and height, then a byte a pixel (gray high nibble, opacity low).
extern const uint8_t logo_v_bin_start[] asm("_binary_logo_v_bin_start");
extern const uint8_t logo_h_bin_start[] asm("_binary_logo_h_bin_start");

static const uint8_t* logo_data(bool horizontal) { return horizontal ? logo_h_bin_start : logo_v_bin_start; }

void tr_logo_size(bool horizontal, int* w, int* h) {
    const uint8_t* d = logo_data(horizontal);
    *w = d[0] | d[1] << 8;
    *h = d[2] | d[3] << 8;
}

void tr_logo(uint8_t* fb, bool horizontal, int x0, int y0) {
    const uint8_t* d = logo_data(horizontal);
    int w, h;
    tr_logo_size(horizontal, &w, &h);
    const uint8_t* px = d + 4;
    const bool inv = epd_get_rotation() == EPD_ROT_INVERTED_PORTRAIT;
    const int pw = epd_width(), ph = epd_height();
    for (int x = 0; x < w; x++) {
        const int ux = x0 + x;
        if (ux < 0 || ux >= (inv ? ph : TR_W)) continue;
        uint8_t* row = inv ? fb + (size_t)(ph - 1 - ux) * (size_t)(pw / 2) : NULL;
        for (int y = 0; y < h; y++) {
            const uint8_t v = px[(size_t)y * w + x];
            const int a = v & 0x0F;
            if (!a) continue;
            const int uy = y0 + y;
            if (uy < 0) continue;
            if (inv) {
                // 倒置竖屏直接读写帧缓冲，和底色混合。/ Inverted portrait reads and writes the frame to blend.
                if (uy >= pw) break;
                uint8_t* b = row + uy / 2;
                const int bg = (uy & 1) ? *b >> 4 : *b & 0x0F;
                const int g = ((v >> 4) * a + bg * (15 - a) + 7) / 15;
                *b = (uy & 1) ? (uint8_t)((*b & 0x0F) | (g << 4)) : (uint8_t)((*b & 0xF0) | g);
            } else {
                // 其他方向当白底混合。/ Other rotations blend as if on white.
                const int g = ((v >> 4) * a + 15 * (15 - a) + 7) / 15;
                epd_draw_pixel(ux, uy, (uint8_t)(g * 17), fb);
            }
        }
    }
}

// 缩一半后 (x, y) 处的墨量 0..15（2×2 取平均，按白底混合后反过来）。/ Ink amount 0..15 at (x, y) after halving
// (the 2×2 average blended on white, inverted).
// 缩小后 (x, y) 处的墨量 0..15：对应原图那一块按白底混合后取平均再反过来。/ Ink amount 0..15 at (x, y) after
// shrinking: the matching block of the original blended on white, averaged and inverted.
static int logo_ink(const uint8_t* px, int w, int h, int ow, int oh, int x, int y) {
    const int sx0 = x * w / ow, sx1 = (x + 1) * w / ow > sx0 ? (x + 1) * w / ow : sx0 + 1;
    const int sy0 = y * h / oh, sy1 = (y + 1) * h / oh > sy0 ? (y + 1) * h / oh : sy0 + 1;
    int sum = 0, n = 0;
    for (int sy = sy0; sy < sy1 && sy < h; sy++)
        for (int sx = sx0; sx < sx1 && sx < w; sx++) {
            const uint8_t v = px[(size_t)sy * w + sx];
            const int a = v & 0x0F;
            sum += ((v >> 4) * a + 15 * (15 - a) + 7) / 15;
            n++;
        }
    return n ? 15 - (sum + n / 2) / n : 0;
}

int tr_logo_lock(uint8_t* fb, int x0, int y0, bool floating, uint8_t ink, uint8_t halo) {
    int w, h;
    tr_logo_size(true, &w, &h);
    return tr_logo_small(fb, x0, y0, h / 2, floating, ink, halo);
}

int tr_logo_small(uint8_t* fb, int x0, int y0, int oh, bool floating, uint8_t ink, uint8_t halo) {
    const uint8_t* d = logo_data(true);
    int w, h;
    tr_logo_size(true, &w, &h);
    const uint8_t* px = d + 4;
    if (oh < 1 || oh > h) oh = h;
    const int ow = w * oh / h, r = 2;
    // 悬浮时先画描边：有墨的点四周 r 像素铺 halo 色（和锁屏悬浮文字的描边一样宽）。/ Floating draws the outline
    // first: halo color within r pixels of every inked point (as wide as the floating text's outline).
    if (floating) {
        for (int y = 0; y < oh; y++)
            for (int x = 0; x < ow; x++)
                if (logo_ink(px, w, h, ow, oh, x, y) >= 6)
                    epd_fill_rect((EpdRect){x0 + x - r, y0 + y - r, 2 * r + 1, 2 * r + 1}, halo, fb);
    }
    // 再按墨量在 halo 和 ink 之间混色；没墨的点不画。悬浮时原图的灰字也算满墨，整个 logo 一种颜色，只留边上的
    // 抗锯齿。/ Then mix between halo and ink by the ink amount; blank points are left alone. Floating counts the
    // original's gray letters as full ink, so the whole logo is one color with only edge antialiasing.
    for (int y = 0; y < oh; y++) {
        for (int x = 0; x < ow; x++) {
            int k = logo_ink(px, w, h, ow, oh, x, y);
            if (!k) continue;
            if (floating) k = k * 3 > 15 ? 15 : k * 3;
            const int g = (halo * (15 - k) + ink * k + 7) / 15;
            epd_draw_pixel(x0 + x, y0 + y, (uint8_t)g, fb);
        }
    }
    return ow;
}

void tr_hline(uint8_t* fb, int y, int x, int w, bool soft) {
    epd_fill_rect((EpdRect){x, y, w, 2}, soft ? TR_GRAY_LINE : UI_GRAY_BLACK, fb);
}

/* ---- Metro 风格 / Metro style ---- */

// K 版圆角细框：两圈相差 1 像素的圆角描边，只用黑色，DU 局部刷新也画得对。/ The K rounded hairline frame: two rounded
// outlines 1 px apart, black only, so DU area updates draw it right.
static void round_outline(uint8_t* fb, EpdRect r, int radius, uint8_t c) {
    ui_draw_round_rect(fb, r, radius, c);
    ui_draw_round_rect(fb, ui_inset_rect(r, 1), radius > 1 ? radius - 1 : 1, c);
}

void tr_frame_round(uint8_t* fb, EpdRect r) { round_outline(fb, r, TR_RADIUS, UI_GRAY_BLACK); }
void tr_field(uint8_t* fb, EpdRect r) { round_outline(fb, r, TR_RADIUS_BUTTON, UI_GRAY_BLACK); }

void tr_surface(uint8_t* fb, EpdRect r) {
    epd_fill_rect(r, TR_GRAY_SURFACE, fb);
    epd_fill_rect((EpdRect){r.x, r.y, TR_S(4), r.height}, UI_GRAY_BLACK, fb);
}

void tr_title_rule(uint8_t* fb, int y) {
    epd_fill_rect((EpdRect){TR_MARGIN, y + TR_S(1), TR_W - 2 * TR_MARGIN, 1}, TR_GRAY_LINE, fb);
    epd_fill_rect((EpdRect){TR_MARGIN, y, TR_S(42), TR_S(4)}, UI_GRAY_BLACK, fb);
}

void tr_item_rules(uint8_t* fb, int top, int h, int n) {
    for (int i = 0; i <= n; i++) {
        const int y = top + i * h;
        // 最后一条贴着标签栏的黑线就不画。/ Skip the last one when it would sit right on the tab bar's rule.
        if (i == n && y > TR_TABS_Y - TR_S(24) && y <= TR_TABS_Y) break;
        epd_fill_rect((EpdRect){TR_MARGIN, y, TR_W - 2 * TR_MARGIN, 1}, TR_GRAY_LINE, fb);
    }
}

void tr_text_light(uint8_t* fb, int x, int y_top, int px, const char* text, enum EpdFontFlags align) {
    if (!text || !text[0]) return;
    const int old = ttf_get_weight();
    // 没有字重轴的字体画不出细体，就用常规字重。/ A font without a weight axis cannot go light; it stays regular.
    if (ttf_font_has_weight()) ttf_set_weight(TR_LIGHT_WEIGHT);
    ui_text(fb, x, y_top, px, text, align, false);
    ttf_set_weight(old);
}

void tr_header(uint8_t* fb, const char* crumb, const char* title) {
    if (crumb && crumb[0]) {
        char line[96];
        snprintf(line, sizeof(line), "‹ %s", crumb);
        tr_text(fb, TR_MARGIN, TR_HEAD_CRUMB_Y, TR_S(24), line, EPD_DRAW_ALIGN_LEFT, true);
    }
    if (!title || !title[0]) return;
    // 放不下就缩小，按大标题的底线对齐。/ Shrink when it does not fit, keeping the large title's baseline.
    int px = TR_HEAD_TITLE_PX;
    const int old = ttf_get_weight();
    if (ttf_font_has_weight()) ttf_set_weight(TR_HEAD_WEIGHT);
    while (px > TR_S(36) && ttf_text_width_px(px, title) > TR_W - 2 * TR_MARGIN) px -= 2;
    char fit[160];
    snprintf(fit, sizeof(fit), "%s", title);
    if (px <= TR_S(36)) tr_fit(fit, px, TR_W - 2 * TR_MARGIN);
    ui_text(fb, TR_MARGIN - TR_S(2), TR_HEAD_TITLE_Y + (TR_HEAD_TITLE_PX - px), px, fit, EPD_DRAW_ALIGN_LEFT, false);
    ttf_set_weight(old);
}

bool tr_header_hit(uint16_t x, uint16_t y) {
    (void)x;
    return y >= TR_S(70) && y < TR_HEAD_BOTTOM - TR_S(10);
}

void tr_item(uint8_t* fb, int y, int h, const char* label, const char* value, int right, bool bold, bool dim) {
    const int w = right - TR_MARGIN;
    char name[160];
    snprintf(name, sizeof(name), "%s", label ? label : "");
    tr_fit(name, TR_ITEM_PX, w);
    const uint8_t ink = dim ? TR_GRAY_UNSELECTED : UI_GRAY_BLACK;
    if (value && value[0] && h >= TR_ITEM_PX + TR_ITEM_SUB_PX + TR_S(30)) {
        const int top = y + (h - TR_ITEM_PX - TR_ITEM_SUB_PX - TR_S(10)) / 2 - TR_S(2);
        tr_text_on(fb, TR_MARGIN, top, TR_ITEM_PX, name, EPD_DRAW_ALIGN_LEFT, bold, ink, UI_GRAY_WHITE);
        char sub[200];
        snprintf(sub, sizeof(sub), "%s", value);
        tr_fit(sub, TR_ITEM_SUB_PX, w);
        tr_text_dim(fb, TR_MARGIN, top + TR_ITEM_PX + TR_S(10), TR_ITEM_SUB_PX, sub, EPD_DRAW_ALIGN_LEFT);
    } else if (value && value[0]) {
        // 行太矮放不下第二行（大显示档的长列表）：值挪到名字右边，灰色右对齐。/ A row too short for the second line
        // (long lists at large display sizes): the value moves right of the name, gray and right-aligned.
        // 名字最多占六成，剩下给值。/ The name takes at most three fifths; the rest is the value's.
        tr_fit(name, TR_ITEM_PX, w * 3 / 5);
        const int nw = ttf_text_width_px(TR_ITEM_PX, name) + TR_S(24);
        tr_text_on(fb, TR_MARGIN, y + (h - TR_ITEM_PX) / 2 - TR_S(4), TR_ITEM_PX, name, EPD_DRAW_ALIGN_LEFT, bold, ink,
                   UI_GRAY_WHITE);
        char sub[200];
        snprintf(sub, sizeof(sub), "%s", value);
        tr_fit(sub, TR_ITEM_SUB_PX, right - TR_MARGIN - nw);
        tr_text_dim(fb, right, y + (h - TR_ITEM_SUB_PX) / 2 - TR_S(2), TR_ITEM_SUB_PX, sub, EPD_DRAW_ALIGN_RIGHT);
    } else {
        tr_text_on(fb, TR_MARGIN, y + (h - TR_ITEM_PX) / 2 - TR_S(4), TR_ITEM_PX, name, EPD_DRAW_ALIGN_LEFT, bold, ink,
                   UI_GRAY_WHITE);
    }
}

int tr_items_h(int top, int bottom, int n) {
    if (n <= 0) return TR_ITEM_H;
    const int h = (bottom - top) / n;
    return h < TR_ITEM_H ? h : TR_ITEM_H;
}

int tr_switch_width(void) { return TR_S(104); }

void tr_switch(uint8_t* fb, int right, int cy, bool on) {
    // K 版开关：靠右的圆头轨道，比原来的方框窄一些。开是黑底、白圆钮在右；关是细框、黑圆钮在左。只用黑白，DU 也画得对。
    // The K switch: a round-ended track at the right, narrower than the old box. On is black with a white knob on the
    // right; off is a hairline frame with a black knob on the left. Black and white only, so DU draws it right.
    const int w = TR_S(76), h = TR_S(40), knob = h / 2 - TR_S(5);
    const EpdRect r = {right - w, cy - h / 2, w, h};
    if (on) {
        ui_fill_round_rect(fb, r, h / 2, UI_GRAY_BLACK);
        epd_fill_circle(right - h / 2, cy, knob, UI_GRAY_WHITE, fb);
    } else {
        round_outline(fb, r, h / 2, UI_GRAY_BLACK);
        epd_fill_circle(r.x + h / 2, cy, knob, UI_GRAY_BLACK, fb);
    }
}

void tr_key(uint8_t* fb, int cx, int cy, int r, const char* label, bool pressed) {
    const EpdRect box = {cx - r, cy - r, 2 * r, 2 * r};
    ui_fill_round_rect(fb, box, TR_S(10), pressed ? UI_GRAY_BLACK : TR_GRAY_SURFACE);
    if (label && label[0])
        tr_text_on(fb, cx, cy - r / 2 - TR_S(2), r, label, EPD_DRAW_ALIGN_CENTER, false,
                   pressed ? UI_GRAY_WHITE : UI_GRAY_BLACK, pressed ? UI_GRAY_BLACK : TR_GRAY_SURFACE);
}

int tr_band(uint8_t* fb, int h) {
    epd_fill_rect((EpdRect){0, 0, TR_W, h}, UI_GRAY_WHITE, fb);
    epd_fill_rect((EpdRect){0, h - 2, TR_W, 2}, UI_GRAY_BLACK, fb);
    tr_title_rule(fb, TR_S(145));
    return TR_S(96);
}

static int buttons_w(int n) { return (TR_W - 2 * TR_MARGIN - TR_S(20) * (n - 1)) / n; }

void tr_buttons(uint8_t* fb, int y, const char* const* labels, const bool* filled, int n) {
    if (n <= 0) return;
    const int w = buttons_w(n);
    for (int i = 0; i < n; i++) {
        int px = TR_BUTTON_PX;
        while (px > 18 && ttf_text_width_px(px, labels[i]) > w - TR_S(16)) px--;
        tr_pill(fb, (EpdRect){TR_MARGIN + i * (w + TR_S(20)), y, w, TR_BUTTON_H}, labels[i], filled && filled[i], px);
    }
}

int tr_buttons_hit(int y, int n, uint16_t x, uint16_t y_touch) {
    if (n <= 0 || y_touch < y - TR_S(8) || y_touch >= y + TR_BUTTON_H + TR_S(8)) return -1;
    if (x < TR_MARGIN || x >= TR_W - TR_MARGIN) return -1;
    const int w = buttons_w(n), i = (x - TR_MARGIN) / (w + TR_S(20));
    return i < n ? i : n - 1;
}

// 充电闪电，画在 (cx, cy) 居中、高 h 的框里，边缘抗锯齿：ink 是闪电色，bg 是底色。顶点按设计图量出，宽 61、高 69。
// The charging bolt centered at (cx, cy), h tall, with anti-aliased edges: ink is the bolt and bg what lies under it.
// Vertices measured from the design, 61 wide and 69 high.
static void draw_bolt(uint8_t* fb, int cx, int cy, int h, uint8_t ink, uint8_t bg) {
    static const uint8_t P[6][2] = {{44, 0}, {0, 39}, {21, 42}, {14, 69}, {61, 26}, {38, 23}};
    const int w = (h * 61 + 68) / 69, x0 = cx - w / 2, y0 = cy - h / 2;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int hit = 0;
            for (int s = 0; s < 16; s++) {
                const float px = (x + (s % 4 + 0.5f) / 4) * 69 / h, py = (y + (s / 4 + 0.5f) / 4) * 69 / h;
                bool in = false;
                for (int i = 0, j = 5; i < 6; j = i++)
                    if ((P[i][1] > py) != (P[j][1] > py) &&
                        px < (P[j][0] - P[i][0]) * (py - P[i][1]) / (P[j][1] - P[i][1]) + P[i][0]) in = !in;
                hit += in;
            }
            if (hit) epd_draw_pixel(x0 + x, y0 + y, (uint8_t)(bg + ((int)ink - bg) * hit / 16), fb);
        }
    }
}

// 抗锯齿的实心圆角矩形，左右两边的圆角可以不同；角上的像素按盖住多少从 bg 过渡到 ink。/ A filled rounded rectangle with
// anti-aliased corners, left and right radii set apart; corner pixels blend from bg to ink by coverage.
static void soft_rect(uint8_t* fb, EpdRect r, int left, int right, uint8_t ink, uint8_t bg) {
    epd_fill_rect(r, ink, fb);
    for (int side = 0; side < 2; side++) {
        const int rad = side ? right : left;
        for (int y = 0; y < rad; y++) {
            for (int x = 0; x < rad; x++) {
                int hit = 0;
                for (int s = 0; s < 16; s++) {
                    const float dx = rad - x - (s % 4 + 0.5f) / 4, dy = rad - y - (s / 4 + 0.5f) / 4;
                    hit += dx * dx + dy * dy <= (float)(rad * rad);
                }
                if (hit == 16) continue;
                const uint8_t c = (uint8_t)(bg + ((int)ink - bg) * hit / 16);
                const int px = side ? r.x + r.width - 1 - x : r.x + x;
                epd_draw_pixel(px, r.y + y, c, fb);
                epd_draw_pixel(px, r.y + r.height - 1 - y, c, fb);
            }
        }
    }
}

// 电池：圆角外框、右边的正极帽、按电量变宽的黑色填充，充电时加闪电；(x, y) 是外框左上角。电量低到填充里放不下闪电时，
// 黑色闪电画在右边空的地方。
// The battery: a rounded outline, the terminal on its right and a black fill as wide as the level, with a bolt while
// charging; (x, y) is the outline's top left. When the fill is too narrow for the bolt, a black one goes in the empty
// part on the right.
#define BATTERY_W TR_S(64)
#define BATTERY_H TR_S(24)
#define BATTERY_CAP_W TR_S(5)
static void draw_battery_sized(uint8_t* fb, int x, int y, int w, int h, int pct, bool charging) {
    const bool small = h < BATTERY_H;
    const int cap_h = TR_S(small ? 8 : 11), line = small ? (TR_S(3) + 1) / 2 : TR_S(2), pad = 2 * line, bolt = h - 2 * pad - 2;
    const int radius = TR_S(small ? 4 : 5), cap_w = small ? TR_S(4) : BATTERY_CAP_W;
    soft_rect(fb, (EpdRect){x, y, w, h}, radius, radius, UI_GRAY_BLACK, UI_GRAY_WHITE);
    soft_rect(fb, ui_inset_rect((EpdRect){x, y, w, h}, line), radius - line, radius - line, UI_GRAY_WHITE, UI_GRAY_BLACK);
    soft_rect(fb, (EpdRect){x + w, y + (h - cap_h) / 2, cap_w, cap_h}, 0, TR_S(2), UI_GRAY_BLACK, UI_GRAY_WHITE);
    const int room = w - 2 * pad, fill = pct >= 100 ? room : pct > 0 && room * pct / 100 < 2 ? 2 : room * pct / 100;
    // 填充左边圆、右边直，充满时两边都圆。/ The fill is rounded on the left and straight on the right, rounded on both when full.
    if (fill > 0)
        soft_rect(fb, (EpdRect){x + pad, y + pad, fill, h - 2 * pad}, fill > 4 ? 2 : 0, fill == room ? 2 : 0, UI_GRAY_BLACK,
                  UI_GRAY_WHITE);
    if (!charging) return;
    if (fill >= bolt + TR_S(6)) draw_bolt(fb, x + pad + fill / 2, y + h / 2, bolt, UI_GRAY_WHITE, UI_GRAY_BLACK);
    else draw_bolt(fb, x + pad + fill + (room - fill) / 2, y + h / 2, bolt, UI_GRAY_BLACK, UI_GRAY_WHITE);
}

static void draw_battery(uint8_t* fb, int x, int y, int pct, bool charging) {
    draw_battery_sized(fb, x, y, BATTERY_W, BATTERY_H, pct, charging);
}
void tr_battery_small(uint8_t* fb, int x, int y, int pct, bool charging) {
    draw_battery_sized(fb, x, y, TR_S(44), TR_BATTERY_SMALL_H, pct, charging);
}

static int s_status_charging = -1;
void tr_status_forget(void) { s_status_charging = -1; }
int tr_status_charging(void) { return s_status_charging; }

void tr_status_bar(uint8_t* fb) {
    time_t now = time(NULL);
    if (now > 1735689600) {
        struct tm tm;
        localtime_r(&now, &tm);
        char clock[8];
        snprintf(clock, sizeof(clock), "%02d:%02d", tm.tm_hour, tm.tm_min);
        tr_text(fb, TR_MARGIN, TR_STATUS_Y, TR_S(28), clock, EPD_DRAW_ALIGN_LEFT, false);
    }
    int right = TR_W - TR_MARGIN;
    // 电量按电池静置电压查表（和 TreaderOS 同一张），不用芯片的百分比。/ The level comes from the rest-voltage table
    // (the same as TreaderOS), not the chip's percentage.
    int pct = -1;
    bool charging = false;
    if (!tr_board_battery(&pct, &charging)) pct = -1;
    s_status_charging = pct >= 0 && charging;
    if (pct >= 0) {
        const int bx = TR_W - TR_MARGIN - BATTERY_CAP_W - BATTERY_W;
        draw_battery(fb, bx, TR_STATUS_Y + TR_S(5), pct, charging);
        char label[16];
        snprintf(label, sizeof(label), "%d%%", pct);
        tr_text(fb, bx - TR_S(8), TR_STATUS_Y, TR_S(28), label, EPD_DRAW_ALIGN_RIGHT, false);
        right = bx - TR_S(8) - ttf_text_width_px(TR_S(28), label);
    }
    // 电量左边写当前要连的 Wi-Fi 名（设备平时不连网，只是告诉用户会连哪个）。/ Left of the battery, the Wi-Fi network
    // that will be used (the device is normally offline; this only says which network it will join).
    char wifi[40];
    snprintf(wifi, sizeof(wifi), "%s", tr_wifi_current_name());
    if (wifi[0]) {
        tr_fit(wifi, TR_S(24), TR_S(260));
        tr_text_dim(fb, right - TR_S(20), TR_STATUS_Y + TR_S(3), TR_S(24), wifi, EPD_DRAW_ALIGN_RIGHT);
    }
}

void tr_title(uint8_t* fb, const char* title) {
    tr_text(fb, TR_MARGIN, TR_TITLE_Y, TR_S(52), title, EPD_DRAW_ALIGN_LEFT, true);
    tr_title_rule(fb, TR_S(145));
}

void tr_title_fit(uint8_t* fb, const char* title, int right) {
    int px = TR_S(52);
    while (px > TR_S(30) && ttf_text_width_px(px, title) > right - TR_MARGIN) px -= 2;
    // 缩小后按大标题的中线对齐。/ A smaller title stays centered on the large title's middle.
    tr_text(fb, TR_MARGIN, TR_TITLE_Y + (TR_S(52) - px) / 2, px, title, EPD_DRAW_ALIGN_LEFT, true);
    tr_title_rule(fb, TR_S(145));
}

/* ---- 图标 / Icons ---- */

// 线宽 3 像素，特大档 4 像素。/ Strokes are 3 px wide, 4 px at the largest size.
static int stroke_hi(void) { return ui_scale_pct >= 130 ? 2 : 1; }

void tr_radio(uint8_t* fb, int cx, int cy, bool on) {
    for (int d = -1; d <= stroke_hi(); d++) epd_draw_circle(cx, cy, TR_S(16) + d, UI_GRAY_BLACK, fb);
    if (on) epd_fill_circle(cx, cy, TR_S(9), UI_GRAY_BLACK, fb);
}

static void thick_line(uint8_t* fb, int x0, int y0, int x1, int y1, uint8_t c) {
    const int hi = stroke_hi();
    for (int dx = -1; dx <= hi; dx++)
        for (int dy = -1; dy <= hi; dy++)
            if (!dx || !dy) epd_draw_line(x0 + dx, y0 + dy, x1 + dx, y1 + dy, c, fb);
}

static void thick_circle(uint8_t* fb, int cx, int cy, int r, uint8_t c) {
    for (int d = -1; d <= stroke_hi(); d++) epd_draw_circle(cx, cy, r + d, c, fb);
}

// 与线条同粗的圆角框。/ A rounded frame as thick as the strokes.
static void thick_frame(uint8_t* fb, int x, int y, int w, int h, int radius, uint8_t c) {
    for (int d = 0; d < 2 + stroke_hi(); d++)
        ui_draw_round_rect(fb, (EpdRect){x + d, y + d, w - 2 * d, h - 2 * d}, radius > d ? radius - d : 0, c);
}

// 顶上左右各约 42 度的一段弧，用短线连成。/ An arc of about 42 degrees either side of the top, joined from short lines.
static void thick_arc_top(uint8_t* fb, int cx, int cy, int r, uint8_t c) {
    int px = 0, py = 0;
    for (int k = -8; k <= 8; k++) {
        const float a = (float)k * 0.73f / 8.0f;
        const int nx = cx + (int)lroundf(sinf(a) * r), ny = cy - (int)lroundf(cosf(a) * r);
        if (k > -8) thick_line(fb, px, py, nx, ny, c);
        px = nx;
        py = ny;
    }
}

// 图标画在 40×40 的格子里，随显示大小放大：P() 换算格子上的长度。
// Icons are drawn on a 40x40 grid and scale with the display size; P() maps lengths on that grid.
// s_icon_px 是图标格子的基准边长（默认 40）；tr_icon_sized 临时改小，画成跟文字一样高的小图标。/ s_icon_px is the icon
// grid's base side (40 by default); tr_icon_sized lowers it for small icons as tall as the text.
static int s_icon_px = 40;
#define P(v) TR_S((v) * s_icon_px / 40)
void tr_icon_sized(uint8_t* fb, tr_icon_t icon, int cx, int cy, int base, uint8_t ink, uint8_t bg) {
    const int old = s_icon_px;
    s_icon_px = base;
    tr_icon_on(fb, icon, cx, cy, ink, bg);
    s_icon_px = old;
}

void tr_icon(uint8_t* fb, tr_icon_t icon, int cx, int cy, bool white) {
    tr_icon_on(fb, icon, cx, cy, white ? UI_GRAY_WHITE : UI_GRAY_BLACK, white ? UI_GRAY_BLACK : UI_GRAY_WHITE);
}

void tr_icon_on(uint8_t* fb, tr_icon_t icon, int cx, int cy, uint8_t c, uint8_t bg) {
    const int x = cx - P(20), y = cy - P(20);   // 40×40 网格 / 40x40 grid
    switch (icon) {
    case TR_ICON_HOME:
        thick_line(fb, x + P(6), y + P(19), x + P(20), y + P(7), c);
        thick_line(fb, x + P(20), y + P(7), x + P(34), y + P(19), c);
        thick_line(fb, x + P(10), y + P(16), x + P(10), y + P(33), c);
        thick_line(fb, x + P(30), y + P(16), x + P(30), y + P(33), c);
        thick_line(fb, x + P(10), y + P(33), x + P(30), y + P(33), c);
        thick_line(fb, x + P(17), y + P(33), x + P(17), y + P(24), c);
        thick_line(fb, x + P(23), y + P(33), x + P(23), y + P(24), c);
        thick_line(fb, x + P(17), y + P(24), x + P(23), y + P(24), c);
        break;
    case TR_ICON_READ:
        // 翻开的书：两页顶边和底边微微弯向中缝。/ An open book: the page tops and bottoms bend slightly to the spine.
        for (int k = -1; k <= 1; k += 2) {
            thick_line(fb, cx + k * P(15), y + P(8), cx + k * P(8), y + P(7), c);
            thick_line(fb, cx + k * P(8), y + P(7), cx, y + P(11), c);
            thick_line(fb, cx + k * P(15), y + P(31), cx + k * P(8), y + P(30), c);
            thick_line(fb, cx + k * P(8), y + P(30), cx, y + P(34), c);
            thick_line(fb, cx + k * P(15), y + P(8), cx + k * P(15), y + P(31), c);
        }
        thick_line(fb, cx, y + P(11), cx, y + P(34), c);
        break;
    case TR_ICON_BOOKS:
        // 书架：一本厚书、一本薄书和一本斜靠的，下面一块隔板。/ Shelf: a thick book, a thin one and one leaning, on a board.
        thick_line(fb, x + P(7), y + P(6), x + P(15), y + P(6), c);
        thick_line(fb, x + P(7), y + P(6), x + P(7), y + P(33), c);
        thick_line(fb, x + P(15), y + P(6), x + P(15), y + P(33), c);
        thick_line(fb, x + P(7), y + P(12), x + P(15), y + P(12), c);
        thick_line(fb, x + P(20), y + P(6), x + P(20), y + P(33), c);
        thick_line(fb, x + P(25), y + P(8), x + P(31), y + P(7), c);
        thick_line(fb, x + P(25), y + P(8), x + P(30), y + P(33), c);
        thick_line(fb, x + P(31), y + P(7), x + P(36), y + P(32), c);
        thick_line(fb, x + P(4), y + P(34), x + P(37), y + P(34), c);
        break;
    case TR_ICON_SETTINGS:
        // 三根滑杆，各一个圆钮。/ Three sliders, each with a round knob.
        for (int k = 0; k < 3; k++) {
            const int ky = y + P(9 + 11 * k), kx = x + P(k == 1 ? 14 : 27);
            thick_line(fb, x + P(5), ky, x + P(35), ky, c);
            epd_fill_circle(kx, ky, P(5), bg, fb);
            thick_circle(fb, kx, ky, P(4), c);
        }
        break;
    case TR_ICON_SEARCH:
        thick_circle(fb, x + P(17), y + P(17), P(11), c);
        thick_line(fb, x + P(25), y + P(25), x + P(34), y + P(34), c);
        break;
    case TR_ICON_SYNC:
        // 上下两支方向相反的半边箭头。/ Two half arrows pointing opposite ways.
        thick_line(fb, x + P(6), y + P(15), x + P(34), y + P(15), c);
        thick_line(fb, x + P(27), y + P(8), x + P(34), y + P(15), c);
        thick_line(fb, x + P(6), y + P(26), x + P(34), y + P(26), c);
        thick_line(fb, x + P(6), y + P(26), x + P(13), y + P(33), c);
        break;
    case TR_ICON_TOC:
        for (int i = 0; i < 3; i++) {
            epd_fill_circle(x + P(8), y + P(10) + P(i * 10), P(2), c, fb);
            thick_line(fb, x + P(15), y + P(10) + P(i * 10), x + P(34), y + P(10) + P(i * 10), c);
        }
        break;
    case TR_ICON_MENU:
        for (int i = 0; i < 4; i++)
            thick_frame(fb, x + P(5) + P((i % 2) * 17), y + P(5) + P((i / 2) * 17), P(13), P(13), P(2), c);
        break;
    case TR_ICON_REFRESH:
        epd_draw_rect((EpdRect){x + P(7), y + P(7), P(26), P(26)}, c, fb);
        epd_draw_rect((EpdRect){x + P(7) + 1, y + P(7) + 1, P(26) - 2, P(26) - 2}, c, fb);
        thick_line(fb, x + P(14), y + P(20), x + P(26), y + P(20), c);
        thick_line(fb, x + P(20), y + P(14), x + P(20), y + P(26), c);
        break;
    case TR_ICON_COMIC:
        // 一页分格漫画：上面一整格，下面两格。/ A manga page: one wide panel over two.
        thick_frame(fb, x + P(5), y + P(5), P(30), P(30), P(4), c);
        thick_line(fb, x + P(6), y + P(17), x + P(33), y + P(17), c);
        thick_line(fb, x + P(23), y + P(17), x + P(23), y + P(33), c);
        break;
    case TR_ICON_FONT:
        // “Aa”：大 A 和小 a 的笔画。/ "Aa": strokes of a large and a small A.
        thick_line(fb, x + P(5), y + P(32), x + P(13), y + P(10), c);
        thick_line(fb, x + P(13), y + P(10), x + P(21), y + P(32), c);
        thick_line(fb, x + P(8), y + P(25), x + P(18), y + P(25), c);
        thick_line(fb, x + P(24), y + P(32), x + P(29), y + P(19), c);
        thick_line(fb, x + P(29), y + P(19), x + P(34), y + P(32), c);
        thick_line(fb, x + P(26), y + P(28), x + P(32), y + P(28), c);
        break;
    case TR_ICON_WIFI:
        for (int k = 0; k < 3; k++) thick_arc_top(fb, cx, y + P(31), P(10 + 7 * k), c);
        epd_fill_circle(cx, y + P(31), P(3), c, fb);
        break;
    case TR_ICON_SOURCE:
        // 两层服务器，左边各一个指示灯。/ A two-unit server with a light on the left of each.
        for (int k = 0; k < 2; k++) {
            thick_frame(fb, x + P(4), y + P(6) + P(k * 16), P(32), P(12), P(3), c);
            epd_fill_circle(x + P(12), y + P(12) + P(k * 16), P(2), c, fb);
        }
        break;
    case TR_ICON_USB:
        // USB 标志：竖杆、顶上箭头、左右分叉（左圆右方）、底下圆点。/ USB mark: shaft, arrow, forks, base dot.
        thick_line(fb, cx, y + P(4), cx, y + P(30), c);
        thick_line(fb, cx - P(5), y + P(9), cx, y + P(4), c);
        thick_line(fb, cx + P(5), y + P(9), cx, y + P(4), c);
        thick_line(fb, cx, y + P(22), x + P(12), y + P(17), c);
        thick_line(fb, x + P(12), y + P(17), x + P(12), y + P(13), c);
        thick_line(fb, cx, y + P(26), x + P(28), y + P(21), c);
        thick_line(fb, x + P(28), y + P(21), x + P(28), y + P(17), c);
        epd_fill_circle(x + P(12), y + P(11), P(3), c, fb);
        epd_fill_rect((EpdRect){x + P(25), y + P(13), P(6), P(5)}, c, fb);
        epd_fill_circle(cx, y + P(33), P(4), c, fb);
        break;
    case TR_ICON_POWER:
        // 电源键：开口的圆和一竖。/ Power symbol: an open circle and a bar.
        thick_circle(fb, cx, y + P(21), P(12), c);
        epd_fill_rect((EpdRect){cx - P(6), y + P(4), P(12), P(12)}, bg, fb);
        thick_line(fb, cx, y + P(5), cx, y + P(19), c);
        break;
    case TR_ICON_PROXY:
        // 代理：三个圆点两两相连。/ Proxy: three nodes joined to each other.
        thick_line(fb, x + P(20), y + P(9), x + P(7), y + P(31), c);
        thick_line(fb, x + P(20), y + P(9), x + P(33), y + P(31), c);
        thick_line(fb, x + P(7), y + P(31), x + P(33), y + P(31), c);
        for (int k = 0; k < 3; k++) {
            const int nx = x + P(k == 0 ? 20 : k == 1 ? 7 : 33), ny = y + P(k ? 31 : 9);
            epd_fill_circle(nx, ny, P(4), bg, fb);
            thick_circle(fb, nx, ny, P(4), c);
        }
        break;
    case TR_ICON_GLOBE:
        // 地球：圆、竖着的椭圆经线和赤道。/ Globe: a circle, an upright ellipse meridian and the equator.
        thick_circle(fb, cx, cy, P(14), c);
        for (int k = 0; k < 240; k++) {
            const float t = (float)k * 6.28318f / 240.0f;
            const int ex = cx + (int)lroundf(cosf(t) * P(6)), ey = cy + (int)lroundf(sinf(t) * P(14));
            for (int d = -1; d <= stroke_hi(); d++) epd_draw_pixel(ex + d, ey, c, fb);
        }
        thick_line(fb, cx - P(14), cy, cx + P(14), cy, c);
        break;
    case TR_ICON_IMAGE:
        // 图片：圆角框里一道山脊线和一个太阳。/ Picture: a ridge line and a sun in a rounded frame.
        thick_frame(fb, x + P(4), y + P(6), P(32), P(28), P(3), c);
        thick_line(fb, x + P(6), y + P(29), x + P(16), y + P(18), c);
        thick_line(fb, x + P(16), y + P(18), x + P(23), y + P(26), c);
        thick_line(fb, x + P(23), y + P(26), x + P(26), y + P(22), c);
        thick_line(fb, x + P(26), y + P(22), x + P(34), y + P(30), c);
        epd_fill_circle(x + P(28), y + P(14), P(3), c, fb);
        break;
    case TR_ICON_CLOUD:
        // 圆圈里一个向上箭头。/ An up arrow in a circle.
        thick_circle(fb, cx, cy, P(15), c);
        thick_line(fb, x + P(20), y + P(12), x + P(20), y + P(28), c);
        thick_line(fb, x + P(20), y + P(12), x + P(13), y + P(19), c);
        thick_line(fb, x + P(20), y + P(12), x + P(27), y + P(19), c);
        break;
    case TR_ICON_FILTER:
        // 漏斗。/ A funnel.
        thick_line(fb, x + P(7), y + P(9), x + P(33), y + P(9), c);
        thick_line(fb, x + P(7), y + P(9), x + P(17), y + P(21), c);
        thick_line(fb, x + P(33), y + P(9), x + P(23), y + P(21), c);
        thick_line(fb, x + P(17), y + P(21), x + P(17), y + P(32), c);
        thick_line(fb, x + P(23), y + P(21), x + P(23), y + P(29), c);
        thick_line(fb, x + P(17), y + P(32), x + P(23), y + P(29), c);
        break;
    case TR_ICON_SORT:
        // 三条递减的横线。/ Three lines getting shorter.
        thick_line(fb, x + P(7), y + P(11), x + P(33), y + P(11), c);
        thick_line(fb, x + P(7), y + P(20), x + P(26), y + P(20), c);
        thick_line(fb, x + P(7), y + P(29), x + P(19), y + P(29), c);
        break;
    case TR_ICON_CHECKBOX:
        // 圆角方框里一个勾。/ A check in a rounded box.
        ui_draw_round_rect(fb, (EpdRect){x + P(7), y + P(7), P(26), P(26)}, P(4), c);
        ui_draw_round_rect(fb, (EpdRect){x + P(7) + 1, y + P(7) + 1, P(26) - 2, P(26) - 2}, P(4) - 1, c);
        thick_line(fb, x + P(13), y + P(20), x + P(18), y + P(25), c);
        thick_line(fb, x + P(18), y + P(25), x + P(28), y + P(14), c);
        break;
    case TR_ICON_FOLDER:
        // 文件夹：带耳朵的圆角框。/ A folder: a rounded box with a tab.
        ui_draw_round_rect(fb, (EpdRect){x + P(5), y + P(12), P(30), P(21)}, P(3), c);
        ui_draw_round_rect(fb, (EpdRect){x + P(5) + 1, y + P(12) + 1, P(30) - 2, P(21) - 2}, P(3) - 1, c);
        thick_line(fb, x + P(5), y + P(12), x + P(5), y + P(8), c);
        thick_line(fb, x + P(5), y + P(8), x + P(15), y + P(8), c);
        thick_line(fb, x + P(15), y + P(8), x + P(18), y + P(12), c);
        break;
    case TR_ICON_BOOK:
        // 一本合上的书：封面框、书脊和封面上一道短线。/ A closed book: the cover frame, its spine and a short title line.
        ui_draw_round_rect(fb, (EpdRect){x + P(8), y + P(5), P(25), P(30)}, P(3), c);
        ui_draw_round_rect(fb, (EpdRect){x + P(8) + 1, y + P(5) + 1, P(25) - 2, P(30) - 2}, P(3) - 1, c);
        thick_line(fb, x + P(14), y + P(6), x + P(14), y + P(34), c);
        thick_line(fb, x + P(19), y + P(13), x + P(28), y + P(13), c);
        break;
    case TR_ICON_FILE:
        // 普通文件：右上角折起的纸，里面两行字。/ A plain file: a sheet with the top-right corner folded and two lines.
        thick_line(fb, x + P(9), y + P(5), x + P(23), y + P(5), c);
        thick_line(fb, x + P(23), y + P(5), x + P(31), y + P(13), c);
        thick_line(fb, x + P(31), y + P(13), x + P(31), y + P(35), c);
        thick_line(fb, x + P(31), y + P(35), x + P(9), y + P(35), c);
        thick_line(fb, x + P(9), y + P(35), x + P(9), y + P(5), c);
        thick_line(fb, x + P(23), y + P(5), x + P(23), y + P(13), c);
        thick_line(fb, x + P(23), y + P(13), x + P(31), y + P(13), c);
        thick_line(fb, x + P(14), y + P(21), x + P(26), y + P(21), c);
        thick_line(fb, x + P(14), y + P(28), x + P(26), y + P(28), c);
        break;
    case TR_ICON_CARD:
        // TF 卡：右上角切掉的卡片，顶上三道触点。/ A TF card: an outline with the top-right corner cut and three contacts.
        thick_line(fb, x + P(9), y + P(5), x + P(24), y + P(5), c);
        thick_line(fb, x + P(24), y + P(5), x + P(31), y + P(12), c);
        thick_line(fb, x + P(31), y + P(12), x + P(31), y + P(35), c);
        thick_line(fb, x + P(31), y + P(35), x + P(9), y + P(35), c);
        thick_line(fb, x + P(9), y + P(35), x + P(9), y + P(5), c);
        for (int k = 0; k < 3; k++) epd_fill_rect((EpdRect){x + P(14 + 5 * k), y + P(11), 2, P(7)}, c, fb);
        break;
    case TR_ICON_MONITOR:
        // 显示器：屏幕框和底座。/ A monitor: the screen frame and its stand.
        ui_draw_round_rect(fb, (EpdRect){x + P(4), y + P(7), P(32), P(21)}, P(2), c);
        ui_draw_round_rect(fb, (EpdRect){x + P(4) + 1, y + P(7) + 1, P(32) - 2, P(21) - 2}, P(2), c);
        thick_line(fb, cx, y + P(28), cx, y + P(33), c);
        thick_line(fb, x + P(13), y + P(33), x + P(27), y + P(33), c);
        break;
    case TR_ICON_IMPORT:
        thick_line(fb, x + P(20), y + P(6), x + P(20), y + P(26), c);
        thick_line(fb, x + P(12), y + P(18), x + P(20), y + P(26), c);
        thick_line(fb, x + P(28), y + P(18), x + P(20), y + P(26), c);
        thick_line(fb, x + P(7), y + P(28), x + P(7), y + P(33), c);
        thick_line(fb, x + P(33), y + P(28), x + P(33), y + P(33), c);
        thick_line(fb, x + P(7), y + P(33), x + P(33), y + P(33), c);
        break;
    }
}
#undef P

/* ---- 标签栏 / Tab bar ---- */

EpdRect tr_tab_area(void) { return (EpdRect){0, TR_TABS_Y, TR_W, TR_H - TR_TABS_Y}; }

static const char* const TAB_LABELS[TR_TAB_MAX] = {N_("阅读"), N_("书库"), N_("漫画"), N_("设置")};
static const tr_icon_t TAB_ICONS[TR_TAB_MAX] = {TR_ICON_READ, TR_ICON_BOOKS, TR_ICON_COMIC, TR_ICON_SETTINGS};

const char* tr_tab_label(tr_tab_t tab) { return tab < TR_TAB_MAX ? T(TAB_LABELS[tab]) : ""; }
tr_icon_t tr_tab_icon(tr_tab_t tab) { return tab < TR_TAB_MAX ? TAB_ICONS[tab] : TR_ICON_MENU; }

void tr_tab_bar(uint8_t* fb, tr_tab_t active) {
    // 白底，顶上一道黑线；四格等分，图标在上、名字在下。选中的图标反白在黑胶囊里，名字加粗；其余深灰。
    // White under a black rule; four equal cells with the icon above its label. The active icon is white in a black
    // capsule with a bold label; the others are dark gray.
    const EpdRect area = tr_tab_area();
    epd_fill_rect(area, UI_GRAY_WHITE, fb);
    epd_fill_rect((EpdRect){0, area.y, TR_W, 2}, UI_GRAY_BLACK, fb);
    const int n = TR_TAB_MAX, cell = TR_W / n, cap_w = TR_S(68), cap_h = TR_S(48);
    for (int i = 0; i < n; i++) {
        const int cx = i * cell + cell / 2;
        const bool on = i == (int)active;
        const uint8_t ink = on ? UI_GRAY_BLACK : TR_GRAY_SECONDARY;
        if (on)
            ui_fill_round_rect(fb, (EpdRect){cx - cap_w / 2, TAB_ICON_Y - cap_h / 2, cap_w, cap_h}, cap_h / 2,
                               UI_GRAY_BLACK);
        tr_icon_on(fb, tr_tab_icon((tr_tab_t)i), cx, TAB_ICON_Y, on ? UI_GRAY_WHITE : ink,
                   on ? UI_GRAY_BLACK : UI_GRAY_WHITE);
        char label[48];
        snprintf(label, sizeof(label), "%s", tr_tab_label((tr_tab_t)i));
        const int px = tr_fit_shrink(label, TR_S(28), cell - TR_S(8));
        tr_text_on(fb, cx, TAB_LABEL_Y + (TR_S(28) - px) / 2, px, label, EPD_DRAW_ALIGN_CENTER, on, ink, UI_GRAY_WHITE);
    }
}

int tr_tab_hit(uint16_t x, uint16_t y) {
    if (y < TR_TABS_Y || y >= TR_H || x >= TR_W) return -1;
    return x * TR_TAB_MAX / TR_W;
}

/* ---- 封面 / Covers ---- */

// 书名分成最多 3 行，每行不超过 w 像素；放不下时第 3 行末尾加省略号。
// Split a title into at most 3 lines of width w; if it does not fit, end line 3 with an ellipsis.
static int split_title(const char* title, int px, int w, char lines[3][64]) {
    int n = 0;
    const char* p = title;
    while (*p && n < 3) {
        size_t len = fit_bytes(p, px, w, false);
        if (!len) len = u8_len(p);
        if (len > 60) len = 60;
        while (len && ((unsigned char)p[len] & 0xC0) == 0x80) len--;
        memcpy(lines[n], p, len);
        lines[n][len] = 0;
        p += len;
        n++;
    }
    if (*p && n == 3) {
        size_t m = strlen(lines[2]);
        if (m + 4 <= 64) memcpy(lines[2] + m, "  ", 3);   // 留出空间再截断 / Make room, then truncate
        fit_impl(lines[2], px, w - 4, true);
    }
    return n;
}

void tr_cover(uint8_t* fb, EpdRect r, const char* title, const char* author, const char* format, bool dark) {
    const uint8_t ink = dark ? UI_GRAY_WHITE : UI_GRAY_BLACK;
    epd_fill_rect(r, dark ? UI_GRAY_BLACK : UI_GRAY_WHITE, fb);
    epd_draw_rect(r, UI_GRAY_BLACK, fb);
    epd_draw_rect((EpdRect){r.x + 1, r.y + 1, r.width - 2, r.height - 2}, UI_GRAY_BLACK, fb);
    EpdRect in = {r.x + 8, r.y + 8, r.width - 16, r.height - 16};
    epd_draw_rect(in, ink, fb);
    epd_draw_rect((EpdRect){in.x + 1, in.y + 1, in.width - 2, in.height - 2}, ink, fb);
    // 字号随封面高度缩放。/ Font sizes scale with the cover height.
    // 文字封面当图片看：字号只跟封面高度走，不另外随显示大小放大（封面本身放大了字就跟着大）。
    // A text cover acts like an image: sizes follow the cover height only, not the display size (a scaled cover gets
    // larger text by itself).
    const int title_px = r.height >= 280 ? 44 : r.height >= 200 ? 32 : 24;
    const int small_px = r.height >= 280 ? 26 : r.height >= 200 ? 22 : 16;
    const int cx = r.x + r.width / 2;
    char au[64];
    snprintf(au, sizeof(au), "%s", author ? author : "");
    tr_fit(au, small_px, in.width - 12);
    void (*draw)(uint8_t*, int, int, int, const char*, enum EpdFontFlags, bool) = dark ? tr_text_inv : tr_text;
    draw(fb, cx, in.y + small_px / 2 + 6, small_px, au, EPD_DRAW_ALIGN_CENTER, false);
    char lines[3][64];
    int n = split_title(title ? title : "", title_px, in.width - 16, lines);
    int line_h = title_px + title_px / 4;
    int top = in.y + (in.height - n * line_h) / 2;
    for (int i = 0; i < n; i++) draw(fb, cx, top + i * line_h, title_px, lines[i], EPD_DRAW_ALIGN_CENTER, true);
    draw(fb, cx, in.y + in.height - small_px - 10, small_px, format, EPD_DRAW_ALIGN_CENTER, false);
}

void tr_mini_cover(uint8_t* fb, EpdRect r, const char* title, bool dark) {
    epd_fill_rect(r, dark ? UI_GRAY_BLACK : UI_GRAY_WHITE, fb);
    epd_draw_rect(r, UI_GRAY_BLACK, fb);
    epd_draw_rect((EpdRect){r.x + 1, r.y + 1, r.width - 2, r.height - 2}, UI_GRAY_BLACK, fb);
    // 小封面同样只跟自己的尺寸走。/ Small covers likewise follow their own size only.
    const int px = 20, step = 22;
    int max_chars = (r.height - 12) / step;
    int y = r.y + (r.height - max_chars * step) / 2;
    const char* p = title ? title : "";
    char ch[5];
    for (int i = 0; i < max_chars && *p; i++) {
        size_t n = u8_len(p);
        memcpy(ch, p, n);
        ch[n] = 0;
        p += n;
        if (dark) tr_text_inv(fb, r.x + r.width / 2, y + i * step, px, ch, EPD_DRAW_ALIGN_CENTER, true);
        else tr_text(fb, r.x + r.width / 2, y + i * step, px, ch, EPD_DRAW_ALIGN_CENTER, true);
    }
}

/* ---- 控件 / Controls ---- */

void tr_progress(uint8_t* fb, int x, int y, int w, int pct) {
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    int done = w * pct / 100;
    // 轨道是 2 像素深灰细线，DU 下按黑画也不难看；已读部分是圆头黑条。
    // The track is a 2 px dark gray line that still reads under DU; the read part is a round-capped black bar.
    const int h = TR_S(8);
    if (done < w) epd_fill_rect((EpdRect){x + done, y + h / 2 - 1, w - done, 2}, TR_GRAY_OUTLINE, fb);
    if (done >= h) ui_fill_round_rect(fb, (EpdRect){x, y, done, h}, h / 2, UI_GRAY_BLACK);
    else if (done > 0) epd_fill_rect((EpdRect){x, y, done, h}, UI_GRAY_BLACK, fb);
}

int tr_badge(uint8_t* fb, int right, int y, const char* label, bool filled, int px) {
    if (!label || !label[0]) return 0;
    const int w = ttf_text_width_px(px, label) + TR_S(20), h = px + TR_S(14);
    const EpdRect r = {right - w, y, w, h};
    // K 版：小圆角。描边不用灰底：DU 局部刷新会把灰底刷成白。/ K style: small rounded corners. Outline rather than a
    // gray fill, which a DU area update would turn white.
    if (filled) {
        ui_fill_round_rect(fb, r, TR_S(5), UI_GRAY_BLACK);
        tr_text_inv(fb, r.x + w / 2, y + TR_S(5), px, label, EPD_DRAW_ALIGN_CENTER, true);
    } else {
        round_outline(fb, r, TR_S(5), UI_GRAY_BLACK);
        tr_text(fb, r.x + w / 2, y + TR_S(5), px, label, EPD_DRAW_ALIGN_CENTER, true);
    }
    return w;
}

void tr_pill(uint8_t* fb, EpdRect r, const char* label, bool filled, int px) {
    // 窄键（Wi-Fi 密码的字母键）用小圆角，不然成了药丸。/ Narrow keys (the Wi-Fi password letters) take small corners, or
    // they would turn into capsules.
    const int radius = r.width < TR_S(64) ? TR_RADIUS : TR_RADIUS_BUTTON;
    // K 版按钮：圆角 TR_RADIUS_BUTTON；主要操作黑底白字，其余白底 2 像素黑色细框黑字。/ K button: TR_RADIUS_BUTTON corners; the main
    // action is black with white text, others white with a 2 px black hairline frame and black text.
    if (filled) {
        ui_fill_round_rect(fb, r, radius, UI_GRAY_BLACK);
        tr_text_inv(fb, r.x + r.width / 2, r.y + (r.height - px) / 2 - 2, px, label, EPD_DRAW_ALIGN_CENTER, true);
    } else {
        // 里面铺白：放在灰底信息区上也是白底按钮，字边不发灰。/ White inside, so on a gray area it is still a white button
        // and the text edges stay clean.
        ui_fill_round_rect(fb, r, radius, UI_GRAY_WHITE);
        round_outline(fb, r, radius, UI_GRAY_BLACK);
        tr_text(fb, r.x + r.width / 2, r.y + (r.height - px) / 2 - 2, px, label, EPD_DRAW_ALIGN_CENTER, false);
    }
}

// 选中段的勾。/ The check mark on the active segment.
static void check_mark(uint8_t* fb, int x, int cy, uint8_t c) {
    thick_line(fb, x, cy, x + TR_S(7), cy + TR_S(7), c);
    thick_line(fb, x + TR_S(7), cy + TR_S(7), x + TR_S(20), cy - TR_S(7), c);
}

void tr_segment(uint8_t* fb, EpdRect r, const char* const* labels, int n, int active) {
    const int w = r.width / n;
    const int px = TR_S(34);
    for (int i = 0; i < n; i++) {
        EpdRect cell = {r.x + i * w, r.y, i == n - 1 ? r.width - i * w : w, r.height};
        const int mid = cell.x + cell.width / 2;
        // 放大后放不下就逐级缩小这一段的字，不截字。/ A label that no longer fits after scaling steps its font down
        // instead of being cut.
        int lpx = px;
        while (lpx > 18 && ttf_text_width_px(lpx, labels[i]) > cell.width - TR_S(12)) lpx--;
        const int lty = r.y + (r.height - lpx) / 2 - TR_S(6);
        if (i == active) {
            tr_text(fb, mid, lty, lpx, labels[i], EPD_DRAW_ALIGN_CENTER, true);
            // 下划线比粗体字两边各宽一点，但不出格子（两端留 TR_S(6)）。/ The underline runs a little past the bold label
            // on each side but stays inside the cell (TR_S(6) clear at both ends).
            const int old = ttf_get_weight();
            ttf_set_weight(s_bold);
            int tw = ttf_text_width_px(lpx, labels[i]) + TR_S(24);
            ttf_set_weight(old);
            if (tw > cell.width - 2 * TR_S(6)) tw = cell.width - 2 * TR_S(6);
            epd_fill_rect((EpdRect){mid - tw / 2, lty + lpx + TR_S(10), tw, TR_S(4)}, UI_GRAY_BLACK, fb);
        } else {
            tr_text_on(fb, mid, lty, lpx, labels[i], EPD_DRAW_ALIGN_CENTER, false, TR_GRAY_UNSELECTED, UI_GRAY_WHITE);
        }
    }
}

void tr_segment_check(uint8_t* fb, EpdRect r, const char* const* labels, int n, int active) {
    const int w = r.width / n;
    for (int i = 0; i < n; i++) {
        EpdRect cell = {r.x + i * w, r.y, i == n - 1 ? r.width - i * w : w, r.height};
        const int mid = cell.x + cell.width / 2, mark = TR_S(26);
        int lpx = TR_S(30);
        while (lpx > 18 && ttf_text_width_px(lpx, labels[i]) + mark > cell.width - TR_S(12)) lpx--;
        const int lty = r.y + (r.height - lpx) / 2 - TR_S(4);
        // 勾和字一起居中；没选的不画勾，字变灰。/ Check and label centered together; unselected ones get no check and gray
        // text.
        const int tw = ttf_text_width_px(lpx, labels[i]) + mark, left = mid - tw / 2;
        if (i == active) {
            check_mark(fb, left, r.y + r.height / 2 - TR_S(2), UI_GRAY_BLACK);
            tr_text(fb, left + mark, lty, lpx, labels[i], EPD_DRAW_ALIGN_LEFT, true);
        } else {
            tr_text_on(fb, mid, lty, lpx, labels[i], EPD_DRAW_ALIGN_CENTER, false, TR_GRAY_UNSELECTED, UI_GRAY_WHITE);
        }
    }
}

// 下面是改 Metro 之前的分段按钮，留着给还没改的地方对照，不再调用。/ The pre-Metro segmented button, kept only for
// reference while pages move over; no longer called.
static void __attribute__((unused)) segment_m3(uint8_t* fb, EpdRect r, const char* const* labels, int n, int active) {
    const int radius = r.height / 2, w = r.width / n;
    const int px = TR_S(30);
    // 先铺选中段的灰底（两头的段跟着外框的圆角），再画外框和分隔线。
    // Fill the active segment first (end segments follow the outer rounding), then the frame and dividers.
    if (active >= 0 && active < n) {
        EpdRect cell = {r.x + active * w, r.y, active == n - 1 ? r.width - active * w : w, r.height};
        if (n == 1) {
            ui_fill_round_rect(fb, r, radius, TR_GRAY_SELECTED);
        } else if (active == 0) {
            ui_fill_round_rect(fb, (EpdRect){cell.x, cell.y, cell.width + radius, cell.height}, radius,
                               TR_GRAY_SELECTED);
            epd_fill_rect((EpdRect){cell.x + cell.width, cell.y, radius + 1, cell.height}, UI_GRAY_WHITE, fb);
        } else if (active == n - 1) {
            ui_fill_round_rect(fb, (EpdRect){cell.x - radius, cell.y, cell.width + radius, cell.height}, radius,
                               TR_GRAY_SELECTED);
            epd_fill_rect((EpdRect){cell.x - radius - 1, cell.y, radius + 1, cell.height}, UI_GRAY_WHITE, fb);
        } else {
            epd_fill_rect(cell, TR_GRAY_SELECTED, fb);
        }
    }
    ui_draw_round_rect(fb, r, radius, TR_GRAY_OUTLINE);
    ui_draw_round_rect(fb, ui_inset_rect(r, 1), radius - 1, TR_GRAY_OUTLINE);
    for (int i = 1; i < n; i++) epd_fill_rect((EpdRect){r.x + i * w - 1, r.y, 2, r.height}, TR_GRAY_OUTLINE, fb);
    for (int i = 0; i < n; i++) {
        EpdRect cell = {r.x + i * w, r.y, i == n - 1 ? r.width - i * w : w, r.height};
        const int mid = cell.x + cell.width / 2;
        // 放大后放不下（比如“评论 123.4万”）就逐级缩小这一段的字，不截字。/ When a label no longer fits after scaling
        // (e.g. "评论 123.4万"), step this segment's font down instead of cutting it.
        int lpx = px;
        while (lpx > 18 && ttf_text_width_px(lpx, labels[i]) + (i == active ? lpx : 0) > cell.width - TR_S(16)) lpx--;
        const int lty = r.y + (r.height - lpx) / 2 - 2;
        if (i == active) {
            // 勾在字左边，两者一起居中。/ The check sits left of the label; together they are centered.
            const int tw = ttf_text_width_px(lpx, labels[i]) + lpx;
            const int left = mid - tw / 2;
            check_mark(fb, left, r.y + r.height / 2, UI_GRAY_BLACK);
            tr_text_on(fb, left + lpx, lty, lpx, labels[i], EPD_DRAW_ALIGN_LEFT, true, UI_GRAY_BLACK, TR_GRAY_SELECTED);
        } else {
            tr_text(fb, mid, lty, lpx, labels[i], EPD_DRAW_ALIGN_CENTER, false);
        }
    }
}

int tr_segment_hit(EpdRect r, int n, uint16_t x, uint16_t y) {
    if (!ui_rect_hit(r, x, y) || n <= 0) return -1;
    int i = (x - r.x) / (r.width / n);
    return i < n ? i : n - 1;
}

static void pager(uint8_t* fb, int y, const char* label);

void tr_pager(uint8_t* fb, int y, int page, int pages) {
    if (pages <= 1) return;
    char label[32];
    snprintf(label, sizeof(label), "%d / %d", page + 1, pages);
    pager(fb, y, label);
}

void tr_pager_more(uint8_t* fb, int y, int page, int pages) {
    char label[32];
    snprintf(label, sizeof(label), "%d / %d+", page + 1, pages);
    pager(fb, y, label);
}

static void pager(uint8_t* fb, int y, const char* label) {
    tr_text(fb, TR_W / 2, y, TR_S(30), label, EPD_DRAW_ALIGN_CENTER, true);
    // K 版无框翻页：只画两侧斜线箭头，位置和以前的圆圈中心一样，热区不变。/ The K frameless pager: only the slanted
    // arrows either side, centered where the circles were; the hit zones are unchanged.
    const int cy = y + TR_S(17);
    for (int k = -1; k <= 1; k += 2) tr_chevron(fb, TR_W / 2 + k * TR_S(120), cy, TR_S(13), k);
}

int tr_pager_hit(int y, uint16_t x, uint16_t y_touch) {
    if (y_touch < y - TR_S(30) || y_touch > y + TR_S(70)) return 0;
    if (x < TR_W / 2 - TR_S(40)) return -1;
    if (x > TR_W / 2 + TR_S(40)) return 1;
    return 0;
}

void tr_chevron(uint8_t* fb, int cx, int cy, int size, int dir) {
    const int dx = size / 2;
    thick_line(fb, cx - dx * dir, cy - size, cx + dx * dir, cy, UI_GRAY_BLACK);
    thick_line(fb, cx + dx * dir, cy, cx - dx * dir, cy + size, UI_GRAY_BLACK);
}

void tr_chevron_small(uint8_t* fb, int cx, int cy, int size, uint8_t c) {
    // 1 像素宽的两道斜线再错开 1 像素，比 thick_line 细。/ Two 1 px slants doubled 1 px apart, finer than thick_line.
    for (int d = 0; d < 2; d++) {
        epd_draw_line(cx - size / 2 + d, cy - size, cx + size / 2 + d, cy, c, fb);
        epd_draw_line(cx + size / 2 + d, cy, cx - size / 2 + d, cy + size, c, fb);
    }
}

void tr_title_from_path(const char* path, char* out, size_t cap) {
    const char* base = strrchr(path, '/');
    base = base ? base + 1 : path;
    snprintf(out, cap, "%s", base);
    char* dot = strrchr(out, '.');
    if (dot && dot != out) *dot = 0;
}

/* ---- 图片封面 / Image covers ---- */

// 读完的书在封面底部压一条黑带写“读完”。/ Finished books get a black band reading "读完" at the bottom.
static void done_band(uint8_t* fb, EpdRect r, int px) {
    const int band = px + 12;
    epd_fill_rect((EpdRect){r.x, r.y + r.height - band, r.width, band}, UI_GRAY_BLACK, fb);
    tr_text_inv(fb, r.x + r.width / 2, r.y + r.height - band + 4, px, T("读完"), EPD_DRAW_ALIGN_CENTER, true);
}

void tr_book_cover(uint8_t* fb, EpdRect r, const char* path, const char* title, const char* author,
                   const char* format, bool done) {
    if (!path || !book_cover_draw(fb, r, path)) { tr_cover(fb, r, title, author, format, done); return; }
    if (done) done_band(fb, r, r.height >= 280 ? 30 : r.height >= 200 ? 26 : 20);
}

void tr_book_mini_cover(uint8_t* fb, EpdRect r, const char* path, const char* title, bool done) {
    if (!path || !book_cover_draw(fb, r, path)) { tr_mini_cover(fb, r, title, done); return; }
    if (done) done_band(fb, r, 16);
}
