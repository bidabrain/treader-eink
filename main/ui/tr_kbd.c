/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 屏幕键盘实现。按键几何在绘制和命中之间共用，避免两边对不上。
 * 语言键在界面语言的输入法和英文之间切换（英文界面没有语言键）；“123”切到数字符号再切回。
 *
 * Keyboard implementation. Key geometry is shared by drawing and hit testing so they never disagree.
 * The language key switches between the UI language's input method and English (the English UI has no language
 * key); "123" toggles symbols and back.
 */

#include "tr_kbd.h"

#include <stdio.h>
#include <string.h>

#include "tr_ui.h"
#include "ttf_font.h"
#include "ui_kit.h"
#include "tr_i18n.h"

// 键盘里的长度最多按 130% 放大，见 tr_kbd_s。/ Keyboard lengths scale up to 130% at most; see tr_kbd_s.
#undef TR_S
#define TR_S(v) tr_kbd_s(v)

// 高度和字号随显示大小放大；横向受屏宽限制，见 key_w() 和 layout()。/ Heights and font sizes scale with the
// display size; widths are capped by the screen, see key_w() and layout().
#define COMP_Y (TR_KBD_TOP + TR_S(18))
#define CAND_Y (TR_KBD_TOP + TR_S(66))
#define CAND_H TR_S(70)
#define CAND_PX TR_S(36)
#define KEYS_Y (TR_KBD_TOP + TR_S(172))
#define KEY_H TR_S(92)
#define KEY_GAP TR_S(6)
#define ROW_GAP TR_S(12)
#define FN_GAP TR_S(12)   // 字母行两侧功能键和字母之间 / Between the side function keys and the letters
#define KB_EDGE 24        // 键盘左右边距，不放大 / Keyboard side margin; does not scale
#define KEY_GRAY 0xE0

enum {
    // 功能键编号从 256 起，不能和字符键（ASCII）撞上：原来从 100 起，正好是字母 d～j。
    // Function key ids start at 256 so they never collide with character keys; 100 used to equal letters d..j.
    K_FN_LEFT = 256, K_BACK, K_MODE, K_LANG, K_SPACE, K_GO,
};

static const char* const ROWS_LETTERS[3] = {"qwertyuiop", "asdfghjkl", "zxcvbnm"};
// 数字符号布局；每个按键一个 ASCII 字符。/ Symbol layout; one ASCII character per key.
static const char* const ROWS_SYMBOLS[3] = {"1234567890", "-/:;()@&\"", ".,?!'_="};

typedef struct {
    EpdRect r;
    int id;        // 字符键为字符本身，功能键为 K_* / Character keys use the char, function keys K_*
} kb_key_t;

EpdRect tr_kbd_area(void) { return (EpdRect){0, TR_KBD_TOP, TR_W, TR_H - TR_KBD_TOP}; }

static int row_y(int row) { return KEYS_Y + row * (KEY_H + ROW_GAP); }

// 字母键宽：放大后一行十个键放不下，就按屏宽均分（100% 时是 56）。
// Letter key width: when ten scaled keys no longer fit, share the screen width instead (56 at 100%).
static int key_w(void) {
    const int fit = (TR_W - 16 - 9 * KEY_GAP) / 10;
    return TR_S(56) < fit ? TR_S(56) : fit;
}

static bool composing_mode(const tr_kbd_t* kbd) { return kbd->mode == TR_KBD_PINYIN; }
// 有没有语言键：界面语言的输入法不是英文才有。/ Whether there is a language key: only when the UI language's method
// is not English.
static bool has_lang_key(const tr_kbd_t* kbd) { return kbd->native != TR_KBD_ENGLISH; }

// 生成当前布局的全部按键。/ Build every key for the current layout.
static int layout(const tr_kbd_t* kbd, kb_key_t* keys) {
    int n = 0;
    {
        const char* const* rows = kbd->mode == TR_KBD_SYMBOL ? ROWS_SYMBOLS : ROWS_LETTERS;
        const int kw = key_w();
        int x3 = 0;   // 第三行第一个字母键的 x / x of the third row's first letter key
        for (int r = 0; r < 3; r++) {
            int count = (int)strlen(rows[r]);
            int total = count * kw + (count - 1) * KEY_GAP;
            int x0 = (TR_W - total) / 2;
            if (r == 2) x3 = x0;
            for (int i = 0; i < count; i++) {
                int id = rows[r][i];
                // 韩文 Shift：字母键换成大写，组字按大写出双辅音。/ Korean shift: letter keys become upper case.
                if (kbd->mode == TR_KBD_HANGUL && kbd->shift && id >= 'a' && id <= 'z') id -= 'a' - 'A';
                keys[n++] = (kb_key_t){{x0 + i * (kw + KEY_GAP), row_y(r), kw, KEY_H}, id};
            }
        }
        // 两侧功能键占满字母行留下的空（100% 时 92 宽）。/ The side keys fill what the letter row leaves (92 at 100%).
        const int fw = x3 - FN_GAP - KB_EDGE;
        keys[n++] = (kb_key_t){{KB_EDGE, row_y(2), fw, KEY_H}, K_FN_LEFT};
        keys[n++] = (kb_key_t){{TR_W - KB_EDGE - fw, row_y(2), fw, KEY_H}, K_BACK};
    }
    // 底行四个键按 120 : 120 : 200 : 160 分屏宽，间隙放大（100% 时正好是原来的宽度）；没有语言键时空格占它的位置。
    // The bottom row splits the width 120 : 120 : 200 : 160 with scaled gaps (exactly the old widths at 100%); without
    // a language key the space bar takes its place.
    const int gap = TR_S(12), avail = TR_W - 2 * KB_EDGE - 3 * gap;
    const int mode_w = avail * 120 / 600, go_w = avail * 160 / 600, space_w = avail - 2 * mode_w - go_w;
    const int x_lang = KB_EDGE + mode_w + gap, x_space = x_lang + mode_w + gap, x_go = x_space + space_w + gap;
    keys[n++] = (kb_key_t){{KB_EDGE, row_y(3), mode_w, KEY_H}, K_MODE};
    if (has_lang_key(kbd)) {
        keys[n++] = (kb_key_t){{x_lang, row_y(3), mode_w, KEY_H}, K_LANG};
        keys[n++] = (kb_key_t){{x_space, row_y(3), space_w, KEY_H}, K_SPACE};
    } else {
        keys[n++] = (kb_key_t){{x_lang, row_y(3), x_go - gap - x_lang, KEY_H}, K_SPACE};
    }
    keys[n++] = (kb_key_t){{x_go, row_y(3), TR_W - KB_EDGE - x_go, KEY_H}, K_GO};
    return n;
}

// 输入法的名字（键上用）：韩文用它自己的文字写。/ An input method's name for keys; Korean in its own script.
static const char* mode_name(tr_kbd_mode_t m) {
    return m == TR_KBD_PINYIN ? T("全拼") : m == TR_KBD_HANGUL ? "한글" : T("英文");
}

static const char* key_label(const tr_kbd_t* kbd, int id, char buf[4]) {
    switch (id) {
    case K_FN_LEFT: return composing_mode(kbd) ? T("分词") : kbd->mode == TR_KBD_HANGUL ? "" : ".";
    case K_BACK: return T("删除");
    case K_MODE:
        if (kbd->mode != TR_KBD_SYMBOL) return "123";
        return kbd->letters == TR_KBD_ENGLISH ? "abc" : kbd->letters == TR_KBD_HANGUL ? "한글" : T("拼音");
    case K_LANG:
        // 数字符号下显示切回后的语言。/ In symbol mode, show the language it returns to.
        return mode_name(kbd->mode == TR_KBD_SYMBOL ? kbd->letters : kbd->mode);
    case K_SPACE: return T("空格");
    case K_GO: return kbd->go_label ? kbd->go_label : T("确定");
    default:
        if (kbd->mode == TR_KBD_HANGUL) {
            const char* jamo = hangul_ime_key_label((char)id);
            if (jamo) return jamo;
        }
        buf[0] = (char)id;
        buf[1] = 0;
        return buf;
    }
}

/* ---- 候选 / Candidates ---- */

static void refresh_cands(tr_kbd_t* kbd) {
    kbd->cand_count = 0;
    kbd->cand_first = 0;
    if (composing_mode(kbd) && kbd->ime_ok && kbd->comp[0]) {
        // 内存紧张时词库可能被 mem_reclaim 放掉了，用时再读回来。/ mem_reclaim may have dropped the lexicon when
        // memory ran short; read it back when needed.
        if (!pinyin_ime_ready()) pinyin_ime_load(NULL);
        kbd->cand_count = pinyin_ime_query(kbd->comp, PINYIN_IME_QWERTY, kbd->cands, TR_KBD_CANDS);
    }
}

// 从 cand_first 开始能放下几个；more 表示前后还有。/ How many fit from cand_first; more if others exist.
static int cand_visible(const tr_kbd_t* kbd, int xs[], int ws[], bool* more) {
    int x = TR_MARGIN, n = 0;
    const int limit = TR_W - TR_MARGIN - TR_S(60);
    for (int i = kbd->cand_first; i < kbd->cand_count; i++) {
        int w = ttf_text_width_px(CAND_PX, kbd->cands[i].text) + TR_S(48);
        if (x + w > limit && n) break;
        if (x + w > limit) w = limit - x;   // 一个就太宽：截到可用宽度 / A single over-wide one is clipped
        xs[n] = x;
        ws[n] = w;
        x += w;
        n++;
    }
    *more = kbd->cand_first + n < kbd->cand_count || kbd->cand_first > 0;
    return n;
}

static bool append_text(tr_kbd_t* kbd, const char* s) {
    size_t have = strlen(kbd->text), add = strlen(s);
    if (have + add >= sizeof(kbd->text)) return false;
    memcpy(kbd->text + have, s, add + 1);
    return true;
}

// 输入框满了就不消耗编码串，免得字丢掉。/ When the field is full, keep the composition so nothing is lost.
static void pick(tr_kbd_t* kbd, int index) {
    if (index < 0 || index >= kbd->cand_count) return;
    if (!append_text(kbd, kbd->cands[index].text)) return;
    size_t len = strlen(kbd->comp), used = kbd->cands[index].consumed;
    if (used > len) used = len;
    memmove(kbd->comp, kbd->comp + used, len - used + 1);
    refresh_cands(kbd);
}

/* ---- 韩文 / Korean ---- */

// 正在组的韩文已经在 text 末尾，结束组字只要清掉状态。/ The composing Korean is already at the end of text, so
// ending the composition only clears the state.
static void hangul_end(tr_kbd_t* kbd) {
    hangul_ime_reset(&kbd->hangul);
    kbd->pre_len = 0;
}

// 把 text 末尾的预编辑换成 commit 加新的预编辑；放不下返回 false，什么也不改。
// Replace the preedit at the end of text with commit plus the new preedit; false (and no change) when it won't fit.
static bool hangul_sync(tr_kbd_t* kbd, const char* commit) {
    char pre[16];
    hangul_ime_preedit(&kbd->hangul, pre, sizeof(pre));
    const size_t keep = strlen(kbd->text) - kbd->pre_len, add = strlen(commit), pl = strlen(pre);
    if (keep + add + pl >= sizeof(kbd->text)) return false;
    memcpy(kbd->text + keep, commit, add);
    memcpy(kbd->text + keep + add, pre, pl + 1);
    kbd->pre_len = pl;
    return true;
}

static void hangul_key(tr_kbd_t* kbd, char key) {
    const hangul_ime_t before = kbd->hangul;
    char commit[16];
    if (!hangul_ime_key(&kbd->hangul, key, commit, sizeof(commit))) return;
    if (!hangul_sync(kbd, commit)) kbd->hangul = before;   // 输入框满了 / Field is full
    kbd->shift = false;
}

// 有编码串时按空格或确认：选第一个候选；没有候选就把字母原样上屏。韩文结束组字。
// Space or Go with a composition: take the first candidate, or commit the letters when there is none. Korean ends
// its composition.
static void commit_comp(tr_kbd_t* kbd) {
    hangul_end(kbd);
    // 一个候选可能只吃掉一部分编码，连续选到用完。/ One candidate may consume only part; keep picking until done.
    for (int guard = 0; kbd->comp[0] && kbd->cand_count && guard < PINYIN_IME_MAX_INPUT; guard++) {
        size_t before = strlen(kbd->comp);
        pick(kbd, 0);
        if (strlen(kbd->comp) == before) break;   // 输入框满了 / Field is full
    }
    if (!kbd->comp[0]) return;
    if (kbd->mode == TR_KBD_PINYIN) {
        for (char* p = kbd->comp; *p; p++) if (*p != '\'') { char c[2] = {*p, 0}; append_text(kbd, c); }
    }
    kbd->comp[0] = 0;
}

static void backspace_text(tr_kbd_t* kbd) {
    size_t n = strlen(kbd->text);
    while (n && ((unsigned char)kbd->text[n - 1] & 0xC0) == 0x80) n--;
    if (n) n--;
    kbd->text[n] = 0;
}

void tr_kbd_open(tr_kbd_t* kbd, const char* initial, bool native, const char* go_label) {
    memset(kbd, 0, sizeof(*kbd));
    snprintf(kbd->text, sizeof(kbd->text), "%s", initial ? initial : "");
    kbd->go_label = go_label;
    const tr_lang_t lang = tr_lang();
    kbd->native = lang == TR_LANG_ZH ? TR_KBD_PINYIN : lang == TR_LANG_KO ? TR_KBD_HANGUL : TR_KBD_ENGLISH;
    kbd->mode = native ? kbd->native : TR_KBD_ENGLISH;
    if (kbd->mode == TR_KBD_PINYIN) {
        kbd->want_ime = true;
        kbd->ime_ok = pinyin_ime_load(NULL);
        if (!kbd->ime_ok) kbd->mode = TR_KBD_ENGLISH;
    }
    kbd->letters = kbd->mode;
}

void tr_kbd_close(tr_kbd_t* kbd) {
    // 打的可能是密码，用 volatile 清，免得被优化掉。/ The text may be a password; wipe through volatile so it is not optimized out.
    volatile uint8_t* p = (volatile uint8_t*)kbd;
    for (size_t i = 0; i < sizeof(*kbd); i++) p[i] = 0;
    pinyin_ime_unload();
}

/* ---- 绘制 / Drawing ---- */

// 键宽受屏宽限制：放大后字比键宽就缩一点字号，不截断（100% 时都放得下，不变）。
// Key widths are capped by the screen: a scaled label wider than its key steps its size down instead of being cut
// (everything fits at 100%, so nothing changes there).
static int label_px(const char* label, int px, int key_w) {
    while (px > 20 && ttf_text_width_px(px, label) > key_w - TR_S(8)) px -= 2;
    return px;
}

void tr_kbd_draw(uint8_t* fb, const tr_kbd_t* kbd) {
    epd_fill_rect(tr_kbd_area(), UI_GRAY_WHITE, fb);
    // 上沿和标题下的分隔一样：短黑线接细灰线。/ The top edge matches the rule under a title: a short black bar on a thin
    // gray line.
    epd_fill_rect((EpdRect){0, TR_KBD_TOP + TR_S(1), TR_W, 1}, TR_GRAY_LINE, fb);
    tr_title_rule(fb, TR_KBD_TOP);
    if (composing_mode(kbd)) {
        tr_text(fb, TR_MARGIN, COMP_Y, TR_S(30), kbd->comp, EPD_DRAW_ALIGN_LEFT, true);
        int xs[TR_KBD_CANDS], ws[TR_KBD_CANDS];
        bool more = false;
        int n = cand_visible(kbd, xs, ws, &more);
        for (int i = 0; i < n; i++) {
            const pinyin_ime_cand_t* c = &kbd->cands[kbd->cand_first + i];
            if (i) epd_fill_rect((EpdRect){xs[i], CAND_Y + TR_S(16), 2, CAND_H - TR_S(32)}, TR_GRAY_LINE, fb);
            char shown[PINYIN_IME_CAND_TEXT];
            memcpy(shown, c->text, sizeof(shown));
            tr_fit(shown, CAND_PX, ws[i] - TR_S(24));
            tr_text(fb, xs[i] + ws[i] / 2, CAND_Y + (CAND_H - CAND_PX) / 2 - TR_S(2), CAND_PX, shown,
                    EPD_DRAW_ALIGN_CENTER, i == 0 && kbd->cand_first == 0);
        }
        if (more) tr_text(fb, TR_W - TR_MARGIN, CAND_Y + TR_S(14), CAND_PX, "›", EPD_DRAW_ALIGN_RIGHT, false);
        if (!kbd->comp[0]) {
            tr_text(fb, TR_MARGIN, CAND_Y + TR_S(18), TR_S(28),
                    T("输入拼音，点候选上屏"), EPD_DRAW_ALIGN_LEFT, false);
        }
    } else if (kbd->want_ime && !kbd->ime_ok && kbd->mode == TR_KBD_ENGLISH) {
        // 放大后一行放不下就分两行，仍在候选条里。/ When too wide once scaled it takes two lines, still in the bar.
        tr_message(fb, TR_MARGIN, CAND_Y + TR_S(18), CAND_Y + TR_S(6), TR_W - 2 * TR_MARGIN, TR_S(26),
                   T("没有拼音词库：把 ime/pinyin-v1.bin 放进 TF 卡"), EPD_DRAW_ALIGN_LEFT, false);
    }
    tr_hline(fb, CAND_Y + CAND_H + TR_S(10), TR_MARGIN, TR_W - 2 * TR_MARGIN, true);

    kb_key_t keys[48];
    int n = layout(kbd, keys);
    char buf[4];
    for (int i = 0; i < n; i++) {
        const kb_key_t* k = &keys[i];
        const char* label = key_label(kbd, k->id, buf);
        const int cx = k->r.x + k->r.width / 2;
        if (k->id == K_FN_LEFT && kbd->mode == TR_KBD_HANGUL) {
            // 韩文 Shift：向上的箭头，按下后整块变黑。/ Korean shift: an up arrow, the whole key black while on.
            if (kbd->shift) ui_fill_round_rect(fb, k->r, TR_RADIUS, UI_GRAY_BLACK);
            else {
                ui_draw_round_rect(fb, k->r, TR_RADIUS, UI_GRAY_BLACK);
                ui_draw_round_rect(fb, ui_inset_rect(k->r, 1), TR_RADIUS - 1, UI_GRAY_BLACK);
            }
            const uint8_t ink = kbd->shift ? UI_GRAY_WHITE : UI_GRAY_BLACK;
            const int cy = k->r.y + k->r.height / 2, half = TR_S(14);
            for (int d = 0; d < half; d++)
                epd_fill_rect((EpdRect){cx - d, cy - half + d, 2 * d + 1, 1}, ink, fb);
            epd_fill_rect((EpdRect){cx - TR_S(6), cy, TR_S(12) + 1, TR_S(14)}, ink, fb);
        } else if (k->id == K_GO) {
            ui_fill_round_rect(fb, k->r, TR_RADIUS_BUTTON, UI_GRAY_BLACK);
            const int px = label_px(label, TR_S(30), k->r.width);
            tr_text_inv(fb, cx, k->r.y + (k->r.height - px) / 2 - TR_S(2), px, label, EPD_DRAW_ALIGN_CENTER, true);
        } else if (k->id >= K_FN_LEFT && k->id != K_SPACE) {
            ui_draw_round_rect(fb, k->r, TR_RADIUS, UI_GRAY_BLACK);
            ui_draw_round_rect(fb, ui_inset_rect(k->r, 1), TR_RADIUS - 1, UI_GRAY_BLACK);
            const int px = label_px(label, TR_S(28), k->r.width);
            tr_text(fb, cx, k->r.y + (k->r.height - px) / 2 - TR_S(2), px, label, EPD_DRAW_ALIGN_CENTER, false);
        } else {
            ui_fill_round_rect(fb, k->r, TR_S(10), KEY_GRAY);
            const int px = label_px(label, k->id == K_SPACE ? TR_S(30) : TR_S(36), k->r.width);
            tr_text_on(fb, cx, k->r.y + (k->r.height - px) / 2 - TR_S(2), px, label, EPD_DRAW_ALIGN_CENTER, false,
                       UI_GRAY_BLACK, KEY_GRAY);
        }
    }
}

/* ---- 触摸 / Touch ---- */

// 在界面语言的输入法和英文之间切换。/ Switch between the UI language's input method and English.
static void next_language(tr_kbd_t* kbd) {
    commit_comp(kbd);
    kbd->comp[0] = 0;
    kbd->shift = false;
    if (kbd->mode != TR_KBD_ENGLISH) {
        kbd->mode = TR_KBD_ENGLISH;
    } else if (kbd->native == TR_KBD_PINYIN) {
        // 用到拼音才加载词库（书库搜索默认英文）。/ Load the lexicon only when pinyin is needed (search starts in English).
        kbd->want_ime = true;
        if (!kbd->ime_ok) kbd->ime_ok = pinyin_ime_load(NULL);
        if (kbd->ime_ok) kbd->mode = TR_KBD_PINYIN;
    } else {
        kbd->mode = kbd->native;
    }
    kbd->letters = kbd->mode;
    refresh_cands(kbd);
}

tr_kbd_result_t tr_kbd_touch(tr_kbd_t* kbd, uint16_t x, uint16_t y) {
    if (y < TR_KBD_TOP) return TR_KBD_NONE;
    // 候选条。/ Candidate bar.
    if (y >= CAND_Y && y < CAND_Y + CAND_H && composing_mode(kbd) && kbd->cand_count) {
        int xs[TR_KBD_CANDS], ws[TR_KBD_CANDS];
        bool more = false;
        int n = cand_visible(kbd, xs, ws, &more);
        if (more && x >= TR_W - TR_MARGIN - TR_S(60)) {
            kbd->cand_first += n;
            if (kbd->cand_first >= kbd->cand_count) kbd->cand_first = 0;
            return TR_KBD_CHANGED;
        }
        for (int i = 0; i < n; i++) {
            if (x >= xs[i] && x < xs[i] + ws[i]) { pick(kbd, kbd->cand_first + i); return TR_KBD_CHANGED; }
        }
        return TR_KBD_NONE;
    }
    kb_key_t keys[48];
    int n = layout(kbd, keys);
    // 键之间的缝隙按最近的键算，手指偏一点也能按中。/ Gaps snap to the nearest key so a slight miss still lands.
    int best = -1, best_d = 1 << 30;
    for (int i = 0; i < n; i++) {
        const EpdRect* r = &keys[i].r;
        int dx = x < r->x ? r->x - x : x >= r->x + r->width ? x - (r->x + r->width) + 1 : 0;
        int dy = y < r->y ? r->y - y : y >= r->y + r->height ? y - (r->y + r->height) + 1 : 0;
        int d = dx * dx + dy * dy;
        if (d < best_d) { best_d = d; best = i; }
    }
    if (best < 0 || best_d > TR_S(12) * TR_S(12)) return TR_KBD_NONE;
    int id = keys[best].id;
    // 韩文：字母、Shift、退格以外的键先结束组字，后面追加的字不会被当成预编辑。/ Korean: any key other than a
    // letter, shift or backspace ends the composition first, so text appended after it is never taken as preedit.
    if (kbd->mode == TR_KBD_HANGUL && id != K_BACK && id != K_FN_LEFT && !(id < K_FN_LEFT && hangul_ime_is_key((char)id)))
        hangul_end(kbd);
    switch (id) {
    case K_FN_LEFT:
        if (kbd->mode == TR_KBD_HANGUL) {
            kbd->shift = !kbd->shift;
        } else if (composing_mode(kbd)) {
            size_t len = strlen(kbd->comp);
            if (len && kbd->comp[len - 1] != '\'' && len + 1 < sizeof(kbd->comp)) { kbd->comp[len] = '\''; kbd->comp[len + 1] = 0; }
            refresh_cands(kbd);
        } else {
            append_text(kbd, ".");
        }
        break;
    case K_BACK:
        if (kbd->mode == TR_KBD_HANGUL && hangul_ime_backspace(&kbd->hangul)) {
            hangul_sync(kbd, "");
        } else if (composing_mode(kbd) && kbd->comp[0]) {
            kbd->comp[strlen(kbd->comp) - 1] = 0;
            refresh_cands(kbd);
        } else {
            backspace_text(kbd);
        }
        break;
    case K_MODE:
        commit_comp(kbd);
        kbd->comp[0] = 0;
        kbd->mode = kbd->mode == TR_KBD_SYMBOL ? kbd->letters : TR_KBD_SYMBOL;
        refresh_cands(kbd);
        break;
    case K_LANG:
        if (kbd->mode == TR_KBD_SYMBOL) kbd->mode = kbd->letters;
        next_language(kbd);
        break;
    case K_SPACE:
        if (composing_mode(kbd) && kbd->comp[0]) commit_comp(kbd);
        else append_text(kbd, " ");
        break;
    case K_GO:
        commit_comp(kbd);
        return TR_KBD_SUBMIT;
    default:
        if (kbd->mode == TR_KBD_HANGUL && hangul_ime_is_key((char)id)) {
            hangul_key(kbd, (char)id);
        } else if (composing_mode(kbd)) {
            // 只数字母，分词符不占名额。/ Count letters only; separators don't use up the limit.
            size_t len = strlen(kbd->comp), letters = 0;
            for (size_t i = 0; i < len; i++) letters += kbd->comp[i] != '\'';
            if (letters < PINYIN_IME_MAX_INPUT && len + 1 < sizeof(kbd->comp)) { kbd->comp[len] = (char)id; kbd->comp[len + 1] = 0; }
            refresh_cands(kbd);
        } else {
            char c[2] = {(char)id, 0};
            append_text(kbd, c);
        }
        break;
    }
    return TR_KBD_CHANGED;
}
