/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：字符串表的格式（表本身由 tools/i18n/i18n.py gen 生成到 tr_i18n_table.c）。
 *
 * English: The string table's layout (the table itself is generated into tr_i18n_table.c by tools/i18n/i18n.py gen).
 */
#pragma once

typedef struct {
    const char* zh;      ///< 中文原文（表按 strcmp 排序）/ Chinese original (the table is sorted by strcmp)
    const char* tr[2];   ///< 英、韩，NULL 没翻 / English, Korean; NULL when untranslated
} tr_i18n_entry_t;

extern const tr_i18n_entry_t TR_I18N_TABLE[];
extern const int TR_I18N_COUNT;
