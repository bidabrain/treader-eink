/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：按扩展名认书：书库收哪些文件、封面和列表上写什么格式名。只看名字，不读文件。
 * English: Tells books apart by extension: which files the library takes and which format name covers and lists
 * show. Names only; files are never read.
 *
 * 冻结：书库收 TXT、EPUB、MOBI、AZW3、AZW、PRC；漫画 CBZ 不在这里。
 * Frozen: the library takes TXT, EPUB, MOBI, AZW3, AZW and PRC; CBZ comics are not handled here.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <strings.h>

/// 是不是书库认的书。/ Whether the library takes this file.
static inline bool book_format_is_book(const char* name) {
    const char* dot = name ? strrchr(name, '.') : NULL;
    if (!dot) return false;
    static const char* const exts[] = {".txt", ".epub", ".mobi", ".azw3", ".azw", ".prc"};
    for (size_t i = 0; i < sizeof(exts) / sizeof(exts[0]); ++i)
        if (!strcasecmp(dot, exts[i])) return true;
    return false;
}

/// 格式名：EPUB、AZW3、MOBI（含 AZW、PRC），其他是 TXT。/ Format name: EPUB, AZW3, MOBI (including AZW and PRC),
/// otherwise TXT.
static inline const char* book_format_label(const char* name) {
    const char* dot = name ? strrchr(name, '.') : NULL;
    if (!dot) return "TXT";
    if (!strcasecmp(dot, ".epub")) return "EPUB";
    if (!strcasecmp(dot, ".azw3")) return "AZW3";
    if (!strcasecmp(dot, ".mobi") || !strcasecmp(dot, ".azw") || !strcasecmp(dot, ".prc")) return "MOBI";
    return "TXT";
}
