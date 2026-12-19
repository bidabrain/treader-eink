/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：分页缓存。每本书一个文件 <根>/pages/<书路径散列>.bin，按章记着排版钥匙和各页起点；钥匙对上就不用重排。
 * English: The page cache. One file per book, <root>/pages/<book path hash>.bin, holding each chapter's layout key and
 * page starts; a matching key skips pagination.
 *
 * 冻结：只是缓存，读不到、对不上、写失败都当没有，不影响阅读；只写 TF 卡，不碰内部 flash。
 * Frozen: Only a cache: unreadable, mismatched or failed writes count as absent and never affect reading; it writes
 * the TF card only, never internal flash.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/// 换缓存根目录（测试用），默认 /sdcard/.treader。/ Change the cache root (for tests); defaults to /sdcard/.treader.
void page_cache_set_root(const char* dir);
/// 找这本书这一章钥匙相同的分页；成功时 *starts 由调用方 free。/ Find this chapter's pages under the same key; on
/// success the caller frees *starts.
bool page_cache_load(const char* book, size_t chapter, uint64_t key, uint32_t** starts, size_t* count);
/// 记下这一章的分页，替换同一章的旧记录；文件太大时丢掉最早的记录。/ Record this chapter's pages, replacing the
/// chapter's old record; drops the oldest records when the file grows too large.
bool page_cache_save(const char* book, size_t chapter, uint64_t key, const uint32_t* starts, size_t count);
/// 删掉这本书的缓存（删书时用）。/ Delete this book's cache (when the book is deleted).
void page_cache_forget(const char* book);
