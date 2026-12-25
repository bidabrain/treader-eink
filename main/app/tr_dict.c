/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：查词弹框。标题是查到的词，右边灰字是字典名；下面是发音（当前字体缺字就不显示）和释义，译文粗、说明灰；
 * 底部左边“缩短 / 加长”改选中的范围，右边翻页。没有字典、没有这个方向、没查到时说明原因并给出按钮。
 * English: The lookup popup. The title is the word found with the dictionary's name in gray on the right; below come the
 * pronunciation (hidden when the font lacks its glyphs) and the definition, translations bold and notes gray; at the
 * bottom "shorter / longer" change the selection on the left and the pager sits on the right. Without a dictionary, a
 * direction or a match it says why and offers buttons.
 *
 * 冻结：一种方向没有字典时不自动换成别的方向，只给按钮让读者自己点。弹框状态在 PSRAM 静态区，不另外申请内存；收起时引擎的
 * 工作区整块还掉。
 * Frozen: when a direction has no dictionary, never switch to another by itself; only offer a button. The popup's state
 * is static in PSRAM with no allocations of its own; closing returns the engine's work area whole.
 */
#include "tr_dict.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "esp_attr.h"
#include "esp_timer.h"
#include "mem_reclaim.h"
#include "settings.h"
#include "tr_board.h"
#include "tr_i18n.h"
#include "tr_ui.h"
#include "ttf_font.h"
#include "ui_kit.h"

#define FOLDER "/sdcard/dict"
#define LINES_MAX 480
#define TICK_US 150000

typedef enum { V_RESULT, V_MISS, V_NO_DICT, V_NO_DIR, V_INDEX, V_NO_MEM } view_t;
typedef enum { B_SHORTER, B_LONGER, B_SETTINGS, B_TOC, B_MONO, B_PREV, B_NEXT, B_COUNT } button_t;
typedef enum { L_TEXT, L_PRON, L_HEAD } line_kind_t;
typedef struct { uint16_t at, len; char mark; uint8_t kind; } line_t;

typedef struct {
    bool open, top, changed;   // changed：读者改过范围，只查这一段 / The reader changed the range; look up exactly it
    view_t view;
    const char* text;
    size_t len, off;
    dict_lang_t from, to;
    dict_result_t r;
    line_t lines[LINES_MAX];
    int count, width, px, per_page, page, pct;
    EpdRect panel, buttons[B_COUNT];
} popup_t;
EXT_RAM_BSS_ATTR static popup_t s;
static uint32_t s_gen;
static bool s_scanned;

/* ---- 字典和方向 / Dictionaries and directions ---- */

static bool mounted(void) {
    tr_sd_info_t info = {0};
    return tr_board_sd_get_info(&info) == ESP_OK && info.mounted;
}

bool tr_dict_make_folder(void) {
    if (!mounted()) return false;
    struct stat st;
    if (stat(FOLDER, &st) == 0) return S_ISDIR(st.st_mode);
    return mkdir(FOLDER, 0775) == 0;
}

int tr_dict_sync(bool force) {
    const uint32_t gen = tr_board_sd_generation();
    if (!force && s_scanned && gen == s_gen) return dict_count();
    dict_close();
    s_scanned = false;
    if (!mounted()) return 0;
    s_gen = gen;
    s_scanned = true;
    return dict_scan();
}

dict_lang_t tr_dict_target(dict_lang_t from) {
    if (from == DICT_LANG_NONE) return DICT_LANG_NONE;
    const uint8_t set = app_settings_dict_target(from);
    if (set == APP_DICT_NONE) return DICT_LANG_NONE;
    if (set != APP_DICT_AUTO) return (dict_lang_t)set;
    const dict_lang_t ui = tr_lang() == TR_LANG_KO ? DICT_LANG_KO : tr_lang() == TR_LANG_EN ? DICT_LANG_EN : DICT_LANG_ZH;
    // 先要译成界面语言的，再是英文，再是有什么用什么。/ The UI language first, then English, then whatever there is.
    const dict_lang_t order[] = {ui, DICT_LANG_EN, DICT_LANG_ZH, DICT_LANG_KO};
    for (int i = 0; i < 4; ++i) if (order[i] != from && dict_first(from, order[i]) >= 0) return order[i];
    if (dict_first(from, from) >= 0) return from;
    return ui != from ? ui : from == DICT_LANG_EN ? DICT_LANG_ZH : DICT_LANG_EN;
}

const char* tr_dict_direction(dict_lang_t from, dict_lang_t to) {
    static const char* const NAMES[3][3] = {
        {N_("英英"), N_("英译中"), N_("英译韩")},
        {N_("中译英"), N_("中中"), N_("中译韩")},
        {N_("韩译英"), N_("韩译中"), N_("韩韩")},
    };
    if (from < DICT_LANG_EN || from > DICT_LANG_KO || to < DICT_LANG_EN || to > DICT_LANG_KO) return "";
    return T(NAMES[from - 1][to - 1]);
}

/* ---- 查 / Lookup ---- */

static void look_up(void) {
    s.count = s.page = 0;
    s.width = 0;
    const size_t start = s.r.start, end = s.r.end;
    esp_err_t err = ESP_FAIL;
    for (int again = 0; again < 2; ++again) {
        err = s.changed ? dict_lookup_span(s.from, s.to, s.text, s.len, start, end, &s.r)
                        : dict_lookup_at(s.from, s.to, s.text, s.len, s.off, &s.r);
        if (err != ESP_ERR_NO_MEM || again) break;
        mem_reclaim("dict");
    }
    s.view = err == ESP_OK ? V_RESULT : err == ESP_ERR_NO_MEM ? V_NO_MEM : V_MISS;
}

static bool need_index(void) {
    for (int i = 0; i < dict_count(); ++i) if (dict_item(i)->state == DICT_NEED_INDEX) return true;
    return false;
}

// 建完索引（或本来就不用建）之后：看有没有字典、有没有这个方向，再查。/ Once indexed (or when nothing needed it): check
// for any dictionary and for the direction, then look up.
static void start(void) {
    int ready = 0;
    for (int i = 0; i < dict_count(); ++i) ready += dict_item(i)->state == DICT_READY;
    s.to = tr_dict_target(s.from);
    if (need_index()) s.view = V_NO_MEM;   // 没内存建索引 / No memory to build the index
    else if (!ready) s.view = V_NO_DICT;
    else if (dict_first(s.from, s.to) < 0) s.view = V_NO_DIR;
    else look_up();
}

bool tr_dict_open(const char* text, size_t len, size_t off) {
    const dict_lang_t from = dict_lang_at(text, len, off);
    if (from == DICT_LANG_NONE || app_settings_dict_target(from) == APP_DICT_NONE) return false;
    tr_dict_sync(false);
    memset(&s, 0, sizeof(s));
    s.open = true;
    s.text = text;
    s.len = len;
    s.off = off;
    s.from = from;
    s.r.start = s.r.end = off;
    // 有没建索引的就先建，建好接着查。/ Build missing indexes first, then go on with the lookup.
    if (need_index()) s.view = V_INDEX;
    else start();
    return true;
}

bool tr_dict_is_open(void) { return s.open; }
void tr_dict_range(size_t* start, size_t* end) { *start = s.r.start; *end = s.r.end; }
void tr_dict_place(bool top) { s.top = top; }

bool tr_dict_tick(void) {
    if (!s.open || s.view != V_INDEX) return false;
    const int64_t until = esp_timer_get_time() + TICK_US;
    uint32_t done, total;
    do {
        if (dict_index_step(&done, &total)) { start(); return true; }
    } while (esp_timer_get_time() < until);
    const int pct = total ? (int)((uint64_t)done * 100 / total) : 0;
    // 墨水屏上每两成刷一次就够。/ On e-ink a refresh per fifth is enough.
    if (pct / 20 == s.pct / 20) return false;
    s.pct = pct;
    return true;
}

void tr_dict_close(void) {
    memset(&s, 0, sizeof(s));
    dict_release();
}

void tr_dict_shutdown(void) {
    tr_dict_close();
    dict_close();
    s_scanned = false;
}

/* ---- 释义排版 / Definition layout ---- */

static size_t char_len(const char* p) {
    const uint8_t c = (uint8_t)*p;
    size_t n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
    for (size_t i = 1; i < n; ++i) if (((uint8_t)p[i] & 0xC0) != 0x80) return i;
    return n;
}
static uint32_t code(const char* p, size_t n) {
    uint32_t c = n == 1 ? (uint8_t)*p : (uint8_t)*p & (0xFF >> (n + 1));
    for (size_t i = 1; i < n; ++i) c = c << 6 | ((uint8_t)p[i] & 63);
    return c;
}
static bool is_mark(char c) { return c >= DICT_MARK_BOLD && c <= DICT_LINE_HEAD; }
// 汉字、假名和全角符号之间可以换行。/ Lines may break between Han, kana and full-width characters.
static bool wide(uint32_t c) { return c >= 0x2E80 && !(c >= 0xAC00 && c <= 0xD7A3); }
static bool no_start(uint32_t c) {
    return c == 0x3001 || c == 0x3002 || c == 0xFF0C || c == 0xFF1B || c == 0xFF1A || c == 0xFF09 || c == 0x300B ||
           c == 0x201D || c == 0xFF01 || c == 0xFF1F;
}

static int width_of(const char* p, size_t n, bool bold) {
    char b[8];
    memcpy(b, p, n);
    b[n] = 0;
    const int old = ttf_get_weight();
    if (bold) ttf_set_weight(tr_bold_weight());
    const int w = ttf_text_width_px(s.px, b);
    if (bold) ttf_set_weight(old);
    return w;
}

// 发音一行里只要缺一个字就整行不要，免得画方框。/ Drop the whole pronunciation when any glyph is missing, not boxes.
static bool pron_shown(const char* p, const char* end) {
    while (p < end) {
        const size_t n = char_len(p);
        if (!is_mark(*p) && *p != ' ' && !ttf_font_has_glyph(code(p, n))) return false;
        p += n;
    }
    return true;
}

static void add_line(const char* from, const char* to, char mark, line_kind_t kind) {
    if (s.count >= LINES_MAX) return;
    s.lines[s.count++] = (line_t){(uint16_t)(from - s.r.text), (uint16_t)(to - from), mark, (uint8_t)kind};
}

static void lay_out(int width, int px) {
    if (s.count && s.width == width && s.px == px) return;
    s.count = 0;
    s.width = width;
    s.px = px;
    char mark = DICT_MARK_PLAIN;
    for (const char *p = s.r.text, *end = p + s.r.len; p < end;) {
        const char* nl = memchr(p, '\n', (size_t)(end - p));
        const char* stop = nl ? nl : end;
        const line_kind_t kind = *p == DICT_LINE_PRON ? L_PRON : *p == DICT_LINE_HEAD ? L_HEAD : L_TEXT;
        if (kind != L_TEXT) ++p;
        const bool skip = kind == L_PRON && !pron_shown(p, stop);
        const char *line = p, *brk = NULL;
        char start_mark = mark, brk_mark = mark;
        int w = 0;
        while (p < stop) {
            if (is_mark(*p)) { mark = *p++; continue; }
            const size_t n = char_len(p);
            const uint32_t c = code(p, n);
            const int cw = width_of(p, n, mark == DICT_MARK_BOLD || kind == L_HEAD);
            if (p > line && wide(c) && !no_start(c)) { brk = p; brk_mark = mark; }
            if (w + cw > width && p > line && c != ' ' && !no_start(c)) {
                // 退回上一个能断的地方；一个词比整行还长就从这里断。/ Back to the last break; a word longer than the line
                // breaks right here.
                if (!brk || brk <= line) { brk = p; brk_mark = mark; }
                if (!skip) add_line(line, brk, start_mark, kind);
                p = line = brk;
                mark = start_mark = brk_mark;
                brk = NULL;
                w = 0;
                continue;
            }
            w += cw;
            p += n;
            if (c == ' ') { brk = p; brk_mark = mark; }
        }
        if (!skip && stop > line) add_line(line, stop, start_mark, kind);
        p = nl ? nl + 1 : end;
    }
}

static void draw_line(uint8_t* fb, const line_t* l, int x, int y) {
    char mark = l->mark, buf[128];
    size_t n = 0;
    const char *p = s.r.text + l->at, *end = p + l->len;
    for (;;) {
        const size_t k = p < end && !is_mark(*p) ? char_len(p) : 0;
        if (!k || n + k >= sizeof(buf)) {
            buf[n] = 0;
            const bool bold = mark == DICT_MARK_BOLD || l->kind == L_HEAD;
            const uint8_t ink = (mark == DICT_MARK_GRAY || l->kind == L_PRON) && l->kind != L_HEAD ? TR_GRAY_SECONDARY : UI_GRAY_BLACK;
            if (n) {
                tr_text_on(fb, x, y, s.px, buf, EPD_DRAW_ALIGN_LEFT, bold, ink, UI_GRAY_WHITE);
                const int old = ttf_get_weight();
                if (bold) ttf_set_weight(tr_bold_weight());
                x += ttf_text_width_px(s.px, buf);
                if (bold) ttf_set_weight(old);
            }
            n = 0;
            if (p >= end) return;
            if (!k) { mark = *p++; continue; }
        }
        memcpy(buf + n, p, k);
        n += k;
        p += k;
    }
}

/* ---- 面板 / The panel ---- */

static int pages(void) { return s.per_page > 0 && s.count ? (s.count + s.per_page - 1) / s.per_page : 1; }

static void button(uint8_t* fb, button_t b, int x, int y, int w, int h, const char* label, bool filled) {
    s.buttons[b] = (EpdRect){x, y, w, h};
    char fit[64];
    snprintf(fit, sizeof(fit), "%s", label);
    const int px = tr_fit_shrink(fit, TR_S(26), w - TR_S(16));
    tr_pill(fb, s.buttons[b], fit, filled, px);
}

void tr_dict_draw(uint8_t* fb) {
    const int side = 24, pad = TR_S(26), gap = TR_S(14), btn_h = TR_S(60), px = TR_S(28), line_h = TR_S(42);
    const int w = TR_W - 2 * side, inner = w - 2 * pad, title_px = TR_S(38);
    // 不超过半屏，词所在的那半页一直看得见。/ At most half the screen, so the half holding the word stays visible.
    const int max_h = TR_H / 2 - side - TR_S(20);
    memset(s.buttons, 0, sizeof(s.buttons));
    const int title_h = title_px + TR_S(22);
    const int fixed = 2 * pad + title_h + TR_S(16) + btn_h;
    char msg[200] = "", title[160] = "";
    int body_h;
    if (s.view == V_RESULT) {
        lay_out(inner, px);
        s.per_page = (max_h - fixed) / line_h;
        if (s.per_page < 1) s.per_page = 1;
        const int shown = s.count < s.per_page ? s.count : s.per_page;
        body_h = shown * line_h;
        snprintf(title, sizeof(title), "%s", s.r.word);
    } else {
        switch (s.view) {
        case V_MISS:
            snprintf(title, sizeof(title), "%s", s.r.word);
            snprintf(msg, sizeof(msg), "%s", T("没查到。可以改一下选中的范围再查。"));
            break;
        case V_NO_DICT:
            snprintf(title, sizeof(title), "%s", T("还没有字典"));
            snprintf(msg, sizeof(msg), "%s", T("把 StarDict 字典文件夹放进 TF 卡的 dict 文件夹。"));
            break;
        case V_NO_DIR:
            snprintf(title, sizeof(title), T("没有%s字典"), tr_dict_direction(s.from, s.to));
            snprintf(msg, sizeof(msg), "%s", T("放进 TF 卡的 dict 文件夹，或者在字典设置里换一种语言。"));
            break;
        case V_INDEX: {
            const int i = dict_index_current();
            snprintf(title, sizeof(title), "%s", T("正在准备字典"));
            snprintf(msg, sizeof(msg), T("第一次用要建索引，之后不用再等。%s %d%%"), i >= 0 ? dict_item(i)->name : "", s.pct);
            break;
        }
        default:
            snprintf(title, sizeof(title), "%s", T("内存不足"));
            snprintf(msg, sizeof(msg), "%s", T("收起来再试一次。"));
            break;
        }
        body_h = 3 * line_h;
    }
    const int h = fixed + body_h;
    s.panel = (EpdRect){side, s.top ? side : TR_H - side - h, w, h};
    // 外面留一圈白，和正文隔开。/ A white ring keeps the panel apart from the text.
    epd_fill_rect((EpdRect){0, s.panel.y - 12, TR_W, h + 24}, UI_GRAY_WHITE, fb);
    tr_frame_round(fb, s.panel);
    const int x = s.panel.x + pad;
    int y = s.panel.y + pad;
    // 词占左边，字典名缩在右边剩下的地方。/ The word takes the left; the dictionary name fits in what is left.
    const int tp = tr_fit_shrink(title, title_px, s.view == V_RESULT ? inner * 3 / 5 : inner);
    tr_text(fb, x, y + (title_px - tp) / 2, tp, title, EPD_DRAW_ALIGN_LEFT, true);
    if (s.view == V_RESULT) {
        char src[64];
        snprintf(src, sizeof(src), "%s", s.r.source);
        const int old = ttf_get_weight();
        ttf_set_weight(tr_bold_weight());
        const int tw = ttf_text_width_px(tp, title);
        ttf_set_weight(old);
        tr_fit(src, TR_S(22), inner - tw - TR_S(24));
        tr_text_dim(fb, x + inner, y + title_px - TR_S(26), TR_S(22), src, EPD_DRAW_ALIGN_RIGHT);
    }
    y += title_h;
    tr_hline(fb, y - TR_S(8), x, inner, true);
    if (s.view == V_RESULT) {
        const int from = s.page * s.per_page;
        for (int i = from; i < s.count && i < from + s.per_page; ++i) draw_line(fb, &s.lines[i], x, y + (i - from) * line_h);
    } else {
        tr_wrap(fb, x, y + TR_S(4), inner, px, line_h, msg, 3);
    }
    const int by = s.panel.y + h - pad - btn_h;
    if (s.view == V_RESULT || s.view == V_MISS) {
        // 大字号时按钮收窄一点，右边留够翻页的地方。/ At large sizes the buttons narrow so paging keeps its room.
        const int most = inner * 29 / 100, bw = TR_S(118) < most ? TR_S(118) : most;
        button(fb, B_SHORTER, x, by, bw, btn_h, T("缩短"), false);
        button(fb, B_LONGER, x + bw + gap, by, bw, btn_h, T("加长"), false);
        const int n = pages();
        if (s.view == V_RESULT && n > 1) {
            const int cy = by + btn_h / 2, right = x + inner, left = x + 2 * (bw + gap);
            const int pw = right - left < TR_S(220) ? right - left : TR_S(220), mid = right - pw / 2;
            char no[32];
            snprintf(no, sizeof(no), "%d / %d", s.page + 1, n);
            const int np = tr_fit_shrink(no, TR_S(26), pw - TR_S(68));
            tr_text(fb, mid, cy - TR_S(16), np, no, EPD_DRAW_ALIGN_CENTER, false);
            tr_chevron(fb, right - pw + TR_S(16), cy, TR_S(12), -1);
            tr_chevron(fb, right - TR_S(16), cy, TR_S(12), 1);
            s.buttons[B_PREV] = (EpdRect){right - pw, by - TR_S(8), pw / 2, btn_h + TR_S(16)};
            s.buttons[B_NEXT] = (EpdRect){mid, by - TR_S(8), pw / 2 + pad, btn_h + TR_S(16)};
        }
        return;
    }
    if (s.view != V_NO_DICT && s.view != V_NO_DIR) return;
    const bool mono = s.view == V_NO_DIR && s.to != s.from && dict_first(s.from, s.from) >= 0;
    const int n = mono ? 3 : 2, bw = (inner - (n - 1) * gap) / n;
    int bx = x;
    if (mono) {
        char label[64];
        snprintf(label, sizeof(label), T("用%s查"), tr_dict_direction(s.from, s.from));
        button(fb, B_MONO, bx, by, bw, btn_h, label, true);
        bx += bw + gap;
    }
    button(fb, B_SETTINGS, bx, by, bw, btn_h, T("字典设置"), !mono);
    button(fb, B_TOC, bx + bw + gap, by, bw, btn_h, T("打开目录"), false);
}

bool tr_dict_turn(int dir) {
    if (!s.open || s.view != V_RESULT || s.page + dir < 0 || s.page + dir >= pages()) return false;
    s.page += dir;
    return true;
}

tr_dict_action_t tr_dict_touch(int x, int y) {
    if (!ui_rect_hit(s.panel, x, y)) return TR_DICT_CLOSE;
    int hit = -1;
    for (int b = 0; b < B_COUNT; ++b) if (s.buttons[b].width && ui_rect_hit(s.buttons[b], x, y)) hit = b;
    switch (hit) {
    case B_SHORTER: case B_LONGER: {
        const size_t end = dict_span_resize(s.text, s.len, s.r.start, s.r.end, hit == B_LONGER ? 1 : -1);
        if (end == s.r.end) return TR_DICT_IGNORE;
        s.r.end = end;
        s.changed = true;
        look_up();
        return TR_DICT_REDRAW;
    }
    case B_MONO: s.to = s.from; look_up(); return TR_DICT_REDRAW;
    case B_SETTINGS: return TR_DICT_SETTINGS;
    case B_TOC: return TR_DICT_TOC;
    case B_PREV: case B_NEXT: return tr_dict_turn(hit == B_NEXT ? 1 : -1) ? TR_DICT_REDRAW : TR_DICT_IGNORE;
    default: return TR_DICT_IGNORE;
    }
}
