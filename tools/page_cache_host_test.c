/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：分页缓存的主机测试：存取、同章替换、别的钥匙、别的书、坏文件、文件太大时丢最早的、删书。
 * English: Host tests for the page cache: round trip, replacing a chapter, other keys, other books, broken files,
 * dropping the oldest when the file grows too large, and forgetting a book.
 *
 * 冻结：只在电脑上跑。/ Frozen: host-only.
 */
#include "page_cache.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static uint32_t pages[4096];

static size_t load(const char* book, size_t chapter, uint64_t key, uint32_t first_after_zero) {
    uint32_t* starts;
    size_t n;
    if (!page_cache_load(book, chapter, key, &starts, &n)) return 0;
    assert(starts[0] == 0 && (n < 2 || starts[1] == first_after_zero));
    free(starts);
    return n;
}

int main(void) {
    char dir[] = "/tmp/page-cache-XXXXXX";
    assert(mkdtemp(dir));
    page_cache_set_root(dir);
    const char* book = "/sdcard/books/三体.epub";
    for (uint32_t i = 0; i < 4096; ++i) pages[i] = i * 100;
    // 没有文件；存了能取回；钥匙或章不对取不到。/ No file; a saved chapter comes back; another key or chapter does not.
    assert(!load(book, 0, 7, 0));
    pages[1] = 111;
    assert(page_cache_save(book, 0, 7, pages, 5));
    assert(load(book, 0, 7, 111) == 5 && !load(book, 0, 8, 0) && !load(book, 1, 7, 0));
    // 同一章再存替换旧的，别的章留着。/ Saving the same chapter replaces it; other chapters stay.
    pages[1] = 222;
    assert(page_cache_save(book, 1, 9, pages, 3));
    pages[1] = 333;
    assert(page_cache_save(book, 0, 8, pages, 4));
    assert(load(book, 0, 8, 333) == 4 && !load(book, 0, 7, 0) && load(book, 1, 9, 222) == 3);
    // 别的书各自一个文件，不串。/ Other books get their own file and never mix.
    assert(!load("/sdcard/books/活着.txt", 0, 8, 0));
    // 不收的输入。/ Rejected input.
    uint32_t* starts;
    size_t n;
    assert(!page_cache_save(book, 0, 0, pages, 3) && !page_cache_save(book, 0, 1, pages, 0) &&
           !page_cache_save(book, 0, 1, pages, 4097) && !page_cache_save("", 0, 1, pages, 3));
    assert(!page_cache_load(book, 0, 0, &starts, &n) && !starts && !n);
    // 文件太大时丢最早的章：每章 4096 页约 16 KB，存 70 章后最早的没了，最近的都在。/ A file too large drops the
    // oldest chapters: 4096 pages are about 16 KB each; after 70 chapters the first are gone and the latest remain.
    pages[1] = 100;
    for (size_t c = 10; c < 80; ++c) assert(page_cache_save(book, c, 1000 + c, pages, 4096));
    assert(!load(book, 10, 1010, 0) && load(book, 79, 1079, 100) == 4096 && load(book, 70, 1070, 100) == 4096);
    // 坏文件当没有，再存一次就好了。/ A broken file counts as absent and the next save repairs it.
    char path[256];
    uint32_t x = 2166136261u;
    for (const char* p = book; *p; ++p) { x ^= (uint8_t)*p; x *= 16777619u; }
    snprintf(path, sizeof(path), "%s/pages/%08x.bin", dir, (unsigned)x);
    FILE* f = fopen(path, "r+b");
    assert(f && fwrite("XXXX", 1, 4, f) == 4 && fclose(f) == 0);
    assert(!load(book, 79, 1079, 0));
    assert(page_cache_save(book, 2, 5, pages, 2) && load(book, 2, 5, 100) == 2 && !load(book, 79, 1079, 0));
    // 删书。/ Forgetting a book.
    page_cache_forget(book);
    assert(!load(book, 2, 5, 0) && access(path, F_OK) != 0);
    char cmd[300];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
    assert(system(cmd) == 0);
    printf("page cache host tests passed\n");
    return 0;
}
