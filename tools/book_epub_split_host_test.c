/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：超大章节切分的主机测试，由 test_book_epub_split.py 生成书再调用：切成几份、起点递增、正文按顺序一字不少、
 * 标题只给第一份、第二次打开用缓存、缺了分片会重切、forget 删掉缓存。
 * English: Host test for splitting oversized chapters, driven by test_book_epub_split.py: the chapter is cut into
 * parts with increasing starts, the text stays complete and in order, only the first part keeps the title, a second
 * opening uses the cache, a missing part is cut again, and forget removes the cache.
 */
#include "book_epub.h"
#include <assert.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static int s_calls;
static void progress(void* ctx, unsigned pct, bool toc) {
    (void)ctx;
    (void)toc;
    assert(pct <= 100);
    ++s_calls;
}

// 把所有章节的块文字连起来。/ Join the block text of every chapter.
static char* all_text(book_epub_t* book, size_t* out_len) {
    size_t cap = 1u << 20, len = 0;
    char* all = malloc(cap);
    assert(all);
    for (size_t c = 0; c < book_epub_chapter_count(book); ++c) {
        html_text_t text;
        assert(book_epub_load(book, c, &text) == ESP_OK);
        for (size_t b = 0; b < text.count; ++b) {
            const blk_t* blk = &text.blocks[b];
            while (len + blk->len + 2 > cap) { cap *= 2; all = realloc(all, cap); assert(all); }
            memcpy(all + len, text.utf8 + blk->offset, blk->len);
            len += blk->len;
            all[len++] = '\n';
        }
        html_text_free(&text);
    }
    all[len] = 0;
    *out_len = len;
    return all;
}

static size_t s_min, s_max;

static void check_book(book_epub_t* book, int paras, const char* big_title) {
    const size_t n = book_epub_chapter_count(book);
    assert(n >= s_min && n <= s_max);
    for (size_t c = 1; c < n; ++c) assert(book_epub_chapter_byte_offset(book, c) > book_epub_chapter_byte_offset(book, c - 1));
    assert(book_epub_chapter_byte_offset(book, n - 1) < book_epub_total_bytes(book));
    char title[256];
    assert(book_epub_chapter_title(book, 1, title, sizeof(title)) == ESP_OK && !strcmp(title, big_title));
    assert(book_epub_chapter_title(book, 2, title, sizeof(title)) == ESP_OK && strcmp(title, big_title));
    assert(book_epub_chapter_title(book, n - 1, title, sizeof(title)) == ESP_OK && !strcmp(title, "End"));
    size_t len;
    char* all = all_text(book, &len);
    // 每段的编号按顺序各出现一次。/ Every paragraph number appears once, in order.
    const char* at = all;
    for (int i = 0; i < paras; ++i) {
        char mark[16];
        snprintf(mark, sizeof(mark), "P%06d", i);
        const char* hit = strstr(at, mark);
        assert(hit);
        at = hit + 7;
    }
    char next[16];
    snprintf(next, sizeof(next), "P%06d", paras);
    assert(!strstr(all, next));
    assert(!strstr(all, "</") && !strstr(all, "<body"));
    free(all);
}

// 找到唯一的切分目录。/ Find the only split directory.
static void split_dir(const char* cache, char* out, size_t cap) {
    char root[512];
    snprintf(root, sizeof(root), "%s/split", cache);
    DIR* d = opendir(root);
    assert(d);
    struct dirent* e;
    out[0] = 0;
    while ((e = readdir(d)))
        if (e->d_name[0] != '.') { assert(!out[0]); snprintf(out, cap, "%s/%s", root, e->d_name); }
    closedir(d);
    assert(out[0]);
}

int main(int argc, char** argv) {
    // 第 5、6 个参数是章数的范围。/ Arguments 5 and 6 bound the chapter count.
    assert(argc == 7);
    s_min = (size_t)atoi(argv[5]);
    s_max = (size_t)atoi(argv[6]);
    const char *path = argv[1], *cache = argv[2], *big_title = argv[4];
    const int paras = atoi(argv[3]);
    book_epub_set_cache_root(cache);
    book_epub_set_progress(progress, NULL);

    book_epub_t* book = NULL;
    assert(book_epub_open(path, &book) == ESP_OK);
    assert(s_calls > 0);
    check_book(book, paras, big_title);
    const size_t parts = book_epub_chapter_count(book);
    book_epub_close(book);

    // 第二次打开直接用缓存。/ A second opening uses the cache.
    s_calls = 0;
    assert(book_epub_open(path, &book) == ESP_OK);
    assert(!s_calls && book_epub_chapter_count(book) == parts);
    book_epub_close(book);

    // 少了一份就重切（只切出一份的也有 -0）。/ A missing part is cut again (a single part has -0 too).
    char dir[640], file[1024];
    split_dir(cache, dir, sizeof(dir));
    DIR* d = opendir(dir);
    assert(d);
    struct dirent* e;
    file[0] = 0;
    while ((e = readdir(d)))
        if (strstr(e->d_name, "-0.htm")) snprintf(file, sizeof(file), "%s/%s", dir, e->d_name);
    closedir(d);
    assert(file[0] && !remove(file));
    s_calls = 0;
    assert(book_epub_open(path, &book) == ESP_OK);
    assert(s_calls > 0);
    check_book(book, paras, big_title);
    book_epub_close(book);

    book_epub_forget(path);
    struct stat st;
    assert(stat(dir, &st) != 0);
    book_epub_set_progress(NULL, NULL);
    printf("epub split: %zu chapters, %d paragraphs in order, cache reuse, re-split and forget passed\n", parts, paras);
    return 0;
}
