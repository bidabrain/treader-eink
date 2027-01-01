/* SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 * 中文：书源编码和章节解析，不依赖界面。
 * English: Source encoding and chapter parsing without UI dependencies.
 * 冻结：保留原文件偏移，无效编码替换，不改书。解析结果可以缓存到 TF 卡（txt_index、book_epub 自己的缓存目录），缓存没有或
 * 写不了都不影响打开。原来是完全不写文件，大 TXT 每次打开要从头扫几秒，所以放开。
 * Frozen: Preserve original byte offsets, replace invalid encoding, never change the book. Parse results may be cached on
 * the TF card (txt_index and book_epub's own cache folders); a missing or failed cache never affects opening. It used to
 * write no files at all, which cost several seconds of scanning on every open of a large TXT.
 */
#pragma once
#include "book_source.h"
#include <stdbool.h>
#include <stdio.h>
#define BOOK_CHAPTER_MAX 2048
/// 一行字是不是“第 12 章”“Chapter 12”这样开头的章节标题；s 去掉行首空白、以零结尾。
/// Whether a line opens like a chapter title ("第 12 章", "Chapter 12"); s has no leading blanks and ends with a NUL.
bool book_txt_is_title(const char *s);
#define BOOK_CHAPTER_BYTES_MAX (96 * 1024)
typedef struct {
    uint32_t offset; ///< 原文件偏移 / Original file offset
    char title[41]; ///< UTF-8 标题 / UTF-8 title
} book_entry_t;
typedef struct {
    FILE *file; ///< 文件句柄 / File handle
    book_entry_t *entries; ///< PSRAM 目录 / PSRAM index
    size_t count; ///< 目录条数 / Entry count
    uint32_t total; ///< 文件长度 / File length
    uint8_t enc; ///< 编码 text_enc_t / Encoding, a text_enc_t
    uint32_t bom; ///< BOM 字节数 / BOM size
} book_txt_t;
/// 建立 TXT 目录。/ Build the TXT index.
esp_err_t book_txt_open(book_txt_t *book, const char *path);
/// 大书没有能用的目录缓存、要从头扫时先调 notice（显示提示用）；NULL 取消。/ notice is called before a large book
/// without a usable cached index is scanned from the start (to show a message); NULL removes it.
void book_txt_set_scan_notice(void (*notice)(void *ctx), void *ctx);
/// 加载一章并转为 UTF-8。/ Load a chapter as UTF-8.
esp_err_t book_txt_load(book_txt_t *book, size_t i, char **utf8, size_t *len);
