/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 屏幕键盘：26 键全拼、韩文两步式、英文、数字符号四种布局，带候选条。占屏幕下半部分（TR_KBD_TOP 以下）。
 * 输入框由页面自己画；键盘只管按键、编码串和候选。韩文正在组的音节直接放在 text 末尾，页面照常画 text 就能看到。
 * 有哪些输入法跟界面语言走：英文界面只有英文，中文界面是全拼和英文，韩文界面是韩文和英文，语言键在两者间切换。
 *
 * On-screen keyboard: full pinyin, Korean two-set, English and symbol layouts with a candidate bar, occupying the
 * lower screen from TR_KBD_TOP. The page draws its own field; the keyboard owns keys, composition and candidates. The
 * Korean syllable being composed sits at the end of text, so a page drawing text shows it as usual. The input
 * methods follow the UI language: English only for the English UI, pinyin and English for Chinese, Korean and English
 * for Korean, with the language key switching between the two.
 *
 * 冻结：没有九键，也没有单独的“输入语言”设置（用户要求，2026-12-20）。
 * Frozen: no T9 and no separate input-language setting (user request, 2026-12-20).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "epdiy.h"
#include "hangul_ime.h"
#include "pinyin_ime.h"
#include "ui_scale.h"

#ifdef __cplusplus
extern "C" {
#endif

/// 键盘的长度换算：跟显示大小放大，但最多到 130%。145% 时键盘要占七成屏幕，上面放不下输入框和提示。
/// Keyboard lengths: they follow the display size but stop at 130%. At 145% the keyboard would take 70% of the
/// screen and leave no room for the field and hint above it.
static inline int tr_kbd_s(int v) {
    const int pct = ui_scale_pct > 130 ? 130 : ui_scale_pct;
    if (pct == 100) return v;
    return (v * pct + (v < 0 ? -50 : 50)) / 100;
}

/// 键盘顶边：按键随显示大小变高，键盘往上长；底下 60 像素留白不放大（100% 时 580）。
/// Keyboard top edge: keys grow taller with the display size, so the keyboard grows upward; the 60 px bottom margin
/// does not scale (580 at 100%).
static inline int tr_kbd_top(void) { return 1216 - 60 - tr_kbd_s(576); }
#define TR_KBD_TOP tr_kbd_top()
#define TR_KBD_TEXT_MAX 128
#define TR_KBD_CANDS 24

typedef enum { TR_KBD_PINYIN = 0, TR_KBD_ENGLISH, TR_KBD_HANGUL, TR_KBD_SYMBOL } tr_kbd_mode_t;

typedef enum {
    TR_KBD_NONE = 0,  ///< 没点中 / Nothing hit
    TR_KBD_CHANGED,   ///< 内容变了，重画键盘和输入框 / Content changed; redraw keyboard and field
    TR_KBD_SUBMIT,    ///< 按了确认键 / Go key pressed
} tr_kbd_result_t;

typedef struct {
    char text[TR_KBD_TEXT_MAX];            ///< 已上屏的文字 / Committed text
    char comp[PINYIN_IME_MAX_INPUT + 8];   ///< 拼音编码串 / Pinyin composition
    tr_kbd_mode_t mode;
    tr_kbd_mode_t letters;                 ///< 从数字符号切回时用的布局 / Layout to return to from symbols
    bool ime_ok;                           ///< 拼音词库可用 / Pinyin lexicon loaded
    bool want_ime;                         ///< 用过全拼（没词库时提示）/ Pinyin was wanted (hint when no lexicon)
    tr_kbd_mode_t native;                  ///< 界面语言的输入法；英文界面是英文 / The UI language's method; English for English
    hangul_ime_t hangul;                   ///< 韩文组字状态 / Korean composition state
    size_t pre_len;                        ///< text 末尾正在组的韩文字节数 / Bytes of composing Korean at the end of text
    bool shift;                            ///< 韩文 Shift（双辅音、ㅒㅖ），按一个字母后松开 / Korean shift, one letter
    pinyin_ime_cand_t cands[TR_KBD_CANDS];
    int cand_count;
    int cand_first;                        ///< 候选条第一个显示的下标 / First visible candidate
    const char* go_label;                  ///< 确认键文字 / Go key label
} tr_kbd_t;

/// 打开键盘；native 为真时先用界面语言的输入法（中文要载入拼音词库，失败退到英文），否则先用英文。
/// Open the keyboard; with native, start in the UI language's input method (Chinese loads the pinyin lexicon and
/// falls back to English), otherwise in English.
void tr_kbd_open(tr_kbd_t* kbd, const char* initial, bool native, const char* go_label);
/// 收起键盘：清掉打的字，放掉拼音词库（1 MB 多，下次用拼音再从 TF 卡读）。/ Close the keyboard: wipe the typed text and drop
/// the pinyin lexicon (over 1 MB, read from the card again when pinyin is next used).
void tr_kbd_close(tr_kbd_t* kbd);
void tr_kbd_draw(uint8_t* fb, const tr_kbd_t* kbd);
tr_kbd_result_t tr_kbd_touch(tr_kbd_t* kbd, uint16_t x, uint16_t y);
/// 键盘区域（局部刷新用）。/ Keyboard area for partial refresh.
EpdRect tr_kbd_area(void);

#ifdef __cplusplus
}
#endif
