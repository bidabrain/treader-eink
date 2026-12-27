/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：目录主机测试，由 test_book_toc.py 生成书再调用：打印目录每一条的章节、标题和落点的文字，再开一次确认走缓存、
 * 结果一样；scan 参数是第一次打开该不该扫正文。
 * English: Contents host test driven by test_book_toc.py: prints each entry's chapter, title and the text it lands on,
 * then opens again to confirm the cache gives the same result; the scan argument says whether the first opening
 * should scan the text.
 */
#include "book_source.h"
#include "book_epub.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int s_scans;
static void progress(void* ctx, unsigned pct, bool toc) { (void)ctx; assert(pct <= 100); s_scans += toc; }

static char* dump(void) {
    char* out = NULL;
    size_t len = 0;
    FILE* f = open_memstream(&out, &len);
    for (size_t i = 0; i < book_toc_count(); ++i) {
        char title[256];
        html_text_t text;
        const size_t c = book_toc_chapter(i);
        assert(book_toc_title(i, title, sizeof(title)) == ESP_OK);
        assert(book_chapter_load_blocks(c, &text) == ESP_OK);
        const size_t at = book_toc_offset(i);
        assert(at <= text.len);
        size_t n = strcspn(text.utf8 + at, "\n");
        bool brk = false;
        for (size_t b = 0; b < text.count; ++b) if (text.blocks[b].offset == at) brk = text.blocks[b].page_break;
        // 从这一条开头读起，正在读的就是它。/ Reading from an entry's start, that entry is the current one.
        if (book_toc_separate()) assert(book_toc_offset(book_toc_at(c, at + 1)) == at && book_toc_chapter(book_toc_at(c, at + 1)) == c);
        fprintf(f, "%zu\t%s\t%d\t%.*s\n", c, title, brk, (int)n, text.utf8 + at);
        html_text_free(&text);
    }
    fclose(f);
    return out;
}

int main(int argc, char** argv) {
    assert(argc == 4);
    book_epub_set_cache_root(argv[2]);
    book_epub_set_progress(progress, NULL);
    assert(book_open(argv[1]) == ESP_OK);
    assert((s_scans > 0) == (atoi(argv[3]) != 0));
    char* first = dump();
    fputs(first, stdout);
    s_scans = 0;
    assert(book_open(argv[1]) == ESP_OK);
    assert(!s_scans);
    char* second = dump();
    assert(!strcmp(first, second));
    free(first);
    free(second);
    book_close();
    book_epub_forget(argv[1]);
    if (atoi(argv[3])) {
        assert(book_open(argv[1]) == ESP_OK && s_scans > 0);
        book_close();
    }
    return 0;
}
