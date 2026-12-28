/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：TXT 目录缓存。每本书一个文件 <根>/txt/<书路径散列>.bin，记着编码和各章位置、标题；书没变就不用再从头扫一遍。
 * English: The TXT index cache. One file per book, <root>/txt/<book path hash>.bin, holding the encoding and each
 * chapter's offset and title; an unchanged book is not scanned from the start again.
 *
 * 冻结：只是缓存，读不到、对不上、写失败都当没有，不影响阅读；只写 TF 卡，不碰内部 flash，不改书。
 * Frozen: Only a cache: unreadable, mismatched or failed writes count as absent and never affect reading; it writes
 * the TF card only, never internal flash and never the book.
 */
#pragma once
#include "book_source_internal.h"

/// 认章节标题、分段的规则变了就加一，旧缓存自动作废。/ Bump when the heading or splitting rules change; old caches
/// then expire.
#define TXT_INDEX_RULES 1u
/// 小于这么大的书扫得很快，不存。/ Smaller books scan quickly and are not cached.
#define TXT_INDEX_MIN_BYTES (256u * 1024u)
/// txt_index_mark 要的暂存区。/ Scratch space txt_index_mark needs.
#define TXT_INDEX_SCRATCH 4096u

/// 书的记号：大小、修改时间和均匀抽取的 8 段内容；算不出来返回 0（这次不用缓存）。会移动文件位置。
/// The book's mark: size, modification time and eight evenly spaced samples; 0 when it cannot be computed (no cache
/// this time). Moves the file position.
uint64_t txt_index_mark(const book_txt_t *book, const char *path, void *scratch);
/// 记号对上就填好 enc、bom、count 和 entries（已分配 BOOK_CHAPTER_MAX 条）。/ Fill enc, bom, count and entries
/// (already allocated for BOOK_CHAPTER_MAX) when the mark matches.
bool txt_index_load(book_txt_t *book, const char *path, uint64_t mark);
/// 存下目录。/ Save the index.
bool txt_index_save(const book_txt_t *book, const char *path, uint64_t mark);
/// 删掉这本书的缓存（删书、改名时用）。/ Delete this book's cache (when it is deleted or renamed).
void txt_index_forget(const char *path);
/// 换缓存根目录（测试用），默认 /sdcard/.treader。/ Change the cache root (for tests); defaults to /sdcard/.treader.
void txt_index_set_root(const char *dir);
