/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：书和漫画合在一起的最近阅读顺序（阅读首页用）。只记打开的先后，存在 TF 卡 .treader/recent.txt，
 * 最新的在前；进度仍由书库和漫画各自记。
 *
 * English: One most-recent-first order for books and comics together (for the reading home). It only records which
 * was opened when, in .treader/recent.txt on the TF card; progress stays with the library and the comics.
 *
 * 冻结：只在最前面那项变了时写卡，翻页不写。
 * Frozen: write the card only when the first entry changes, never on page turns.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#define RECENT_READS_MAX 12
#define RECENT_READS_PATH_MAX 288

/// 一项：书或漫画的一话（CBZ）。/ One entry: a book or a comic episode (CBZ).
typedef struct {
    char path[RECENT_READS_PATH_MAX];   ///< 完整路径 / Full path
    bool comic;                         ///< 是漫画 / Is a comic
} recent_read_t;

/// 刚打开了 path：挪到最前面（已经在最前面就不写卡）。/ path was just opened: move it to the front (no card write
/// when it is already first).
void recent_reads_touch(const char* path, bool comic);
/// 按最近打开的顺序列出至多 max 项，返回条数；没卡或没记录返回 0。/ List up to max entries, most recent first;
/// 0 without a card or records.
int recent_reads_list(recent_read_t* out, int max);
