/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：韩文两步式（두벌식）组字。输入是 QWERTY 键位的 ASCII 字母（大写是 Shift：Q W E R T 出双辅音，O P 出
 * ㅒ ㅖ），输出 UTF-8：已经组完的音节和正在组的那一个（预编辑）。会合成复合元音和复合收音，收音后面跟元音时把
 * 收音（复合收音的后一半）移到下一个音节，退格按字母一个个退。纯 C，不碰屏幕和文件。
 *
 * English: Korean two-set (두벌식) composition. Input is ASCII letters at their QWERTY positions (upper case is Shift:
 * Q W E R T give the double consonants, O P give ㅒ ㅖ); output is UTF-8: syllables already finished and the one being
 * composed (the preedit). Compound vowels and compound final consonants combine, a final consonant (the second half
 * of a compound one) moves to the next syllable when a vowel follows, and backspace removes one letter at a time.
 * Plain C, no screen or file access.
 *
 * 冻结：只做两步式；천지인、세벌식不在这里。/ Frozen: two-set only; 천지인 and 세벌식 do not belong here.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/// 一个音节最多要几下字母（初声、两个元音、两个收音），加一个已开始的下一音节。/ Most letters one syllable takes
/// (initial, two vowels, two finals) plus one starting the next syllable.
#define HANGUL_IME_SEQ_MAX 8

typedef struct {
    unsigned short seq[HANGUL_IME_SEQ_MAX];   ///< 正在组的字母（兼容字母码位）/ Letters being composed (compatibility jamo)
    int n;                                    ///< 字母个数 / Letter count
} hangul_ime_t;

/// 清空正在组的音节（已经上屏的不管）。/ Drop the syllable being composed (committed text is untouched).
void hangul_ime_reset(hangul_ime_t* h);
/// 这个 ASCII 键是不是韩文字母键。/ Whether this ASCII key is a Korean letter key.
bool hangul_ime_is_key(char key);
/// 按一个字母键：组完的音节写进 commit（可能为空），返回 false 表示不是字母键（什么也没改）。
/// Press a letter key: finished syllables go to commit (possibly empty); false means not a letter key (nothing changed).
bool hangul_ime_key(hangul_ime_t* h, char key, char* commit, size_t cap);
/// 退一个字母；没有正在组的返回 false（调用方去删已上屏的字）。/ Remove one letter; false when nothing is being
/// composed (the caller deletes committed text instead).
bool hangul_ime_backspace(hangul_ime_t* h);
/// 正在组的音节（UTF-8，可能为空）。/ The syllable being composed (UTF-8, possibly empty).
void hangul_ime_preedit(const hangul_ime_t* h, char* out, size_t cap);
/// 键上显示的字母（UTF-8）；不是字母键返回 NULL。/ The letter shown on a key (UTF-8); NULL for other keys.
const char* hangul_ime_key_label(char key);

#ifdef __cplusplus
}
#endif
