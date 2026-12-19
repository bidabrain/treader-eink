/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：界面语言和字符串表。源码里的界面文字照旧写中文，用 T("…") 包起来；当前语言不是中文时按 i18n/ui.tsv 生成
 * 的表（tr_i18n_table.c，tools/i18n/i18n.py gen 生成）换成当前语言，没有译文就用英文，再没有用中文原文。N_("…")
 * 只给工具做记号（静态数组里的文字），用的时候再 T()。语言存在 NVS（settings.c），这里只记一个整数。
 *
 * English: The UI language and the string table. UI text in the sources stays in Chinese, wrapped in T("…"); for
 * another language it is swapped through the table generated from i18n/ui.tsv (tr_i18n_table.c, by
 * tools/i18n/i18n.py gen), falling back to English and then to the Chinese original. N_("…") only marks text for the
 * tool (strings in static arrays), translated with T() where used. The language is stored in NVS (settings.c); this
 * module only holds one integer.
 *
 * 冻结：不碰硬件、不读文件；查表只用 strcmp 二分，线程安全（语言是一个整数）。
 * Frozen: no hardware, no files; the lookup is a strcmp binary search and thread-safe (the language is one integer).
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    TR_LANG_ZH = 0,   ///< 中文 / Chinese
    TR_LANG_EN,       ///< 英文 / English
    TR_LANG_KO,       ///< 韩文 / Korean
    TR_LANG_COUNT
} tr_lang_t;

/// 当前语言。/ The current language.
tr_lang_t tr_lang(void);
/// 改当前语言（只改内存；存 NVS 由设置做）。/ Change the current language (memory only; settings save it to NVS).
void tr_lang_set(tr_lang_t lang);
/// "zh"、"en"、"ko"。/ "zh", "en", "ko".
const char* tr_lang_code(tr_lang_t lang);
/// 语言自己的名字：中文、English、한국어。/ The language's own name: 中文, English, 한국어.
const char* tr_lang_name(tr_lang_t lang);
/// 认 "zh"、"en"、"ko"（也认 "en-US" 这种，只看前两个字母）；不认识的返回 -1。/ Parses "zh", "en", "ko" (also
/// "en-US" and the like, by the first two letters); -1 when unknown.
int tr_lang_parse(const char* code);

/// 把中文界面文字换成当前语言；表里没有就原样返回。格式符由工具核对，编译器照样检查参数。/ Swap Chinese UI text
/// for the current language; unknown text is returned as is. The tool checks format specifiers and the compiler
/// still checks the arguments.
const char* tr_tr(const char* zh) __attribute__((format_arg(1)));
/// 指定语言查表，查不到返回 NULL（不往英文退）。/ Look up one language exactly; NULL when missing (no English
/// fallback).
const char* tr_tr_exact(const char* zh, tr_lang_t lang) __attribute__((format_arg(1)));

#define T(s) tr_tr(s)
#define N_(s) s

#ifdef __cplusplus
}
#endif
