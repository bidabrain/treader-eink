/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：界面语言和查表，见 tr_i18n.h。/ English: The UI language and the lookup; see tr_i18n.h.
 */
#include "tr_i18n.h"

#include <string.h>

#include "tr_i18n_table.h"

static volatile int s_lang = TR_LANG_ZH;

static const char* const CODES[TR_LANG_COUNT] = {"zh", "en", "ko"};
static const char* const NAMES[TR_LANG_COUNT] = {"中文", "English", "한국어"};

tr_lang_t tr_lang(void) { return (tr_lang_t)s_lang; }

void tr_lang_set(tr_lang_t lang) {
    if ((int)lang >= 0 && lang < TR_LANG_COUNT) s_lang = lang;
}

const char* tr_lang_code(tr_lang_t lang) { return (int)lang >= 0 && lang < TR_LANG_COUNT ? CODES[lang] : "zh"; }

const char* tr_lang_name(tr_lang_t lang) { return (int)lang >= 0 && lang < TR_LANG_COUNT ? NAMES[lang] : NAMES[0]; }

int tr_lang_parse(const char* code) {
    if (!code || !code[0] || !code[1]) return -1;
    const char a = (char)(code[0] | 0x20), b = (char)(code[1] | 0x20);
    for (int i = 0; i < TR_LANG_COUNT; i++) {
        if (a == CODES[i][0] && b == CODES[i][1] && (!code[2] || code[2] == '-' || code[2] == '_')) return i;
    }
    return -1;
}

static const tr_i18n_entry_t* find(const char* zh) {
    int lo = 0, hi = TR_I18N_COUNT - 1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        const int c = strcmp(zh, TR_I18N_TABLE[mid].zh);
        if (!c) return &TR_I18N_TABLE[mid];
        if (c < 0) hi = mid - 1;
        else lo = mid + 1;
    }
    return NULL;
}

const char* tr_tr_exact(const char* zh, tr_lang_t lang) {
    if (!zh) return NULL;
    if (lang == TR_LANG_ZH) return zh;
    if ((int)lang < 0 || lang >= TR_LANG_COUNT) return NULL;
    const tr_i18n_entry_t* e = find(zh);
    const char* s = e ? e->tr[lang - 1] : NULL;
    return s && s[0] ? s : NULL;
}

const char* tr_tr(const char* zh) {
    const tr_lang_t lang = tr_lang();
    if (!zh || lang == TR_LANG_ZH) return zh;
    const char* s = tr_tr_exact(zh, lang);
    if (!s && lang != TR_LANG_EN) s = tr_tr_exact(zh, TR_LANG_EN);
    return s ? s : zh;
}
