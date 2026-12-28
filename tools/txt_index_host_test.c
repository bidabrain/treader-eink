/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：TXT 目录缓存测试：第二次打开用缓存且目录一样；书变了、缓存坏了就重新扫。
 * English: TXT index cache test: the second open uses the cache with the same index; a changed book or a broken cache is
 * scanned again.
 *
 * 冻结：仅供主机验证，只写参数给的临时文件夹。/ Frozen: host validation only, writing the given temporary folder alone.
 */
#include "txt_index.h"

#include <assert.h>
#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>

static char s_book[256], s_cache[600], s_root[256];
static unsigned char s_scratch[TXT_INDEX_SCRATCH];

static void make(int chapters, bool heads) {
    FILE *f = fopen(s_book, "wb");
    assert(f);
    for (int i = 1; i <= chapters; ++i) {
        if (heads) fprintf(f, "第%d章 起风了\n", i);
        for (int k = 0; k < 60; ++k) fprintf(f, "  这是第几段都差不多的一行正文，写到第%d行。\n", k);
    }
    fclose(f);
}
static void stamp(long t) { struct utimbuf u = {t, t}; assert(!utime(s_book, &u)); }
static void close_book(book_txt_t *b) { fclose(b->file); free(b->entries); memset(b, 0, sizeof(*b)); }

// 缓存现在能不能用。/ Whether the cache is usable now.
static bool hit(void) {
    book_txt_t b = {0};
    b.file = fopen(s_book, "rb");
    assert(b.file && !fseek(b.file, 0, SEEK_END));
    b.total = (uint32_t)ftell(b.file);
    b.entries = malloc(sizeof(book_entry_t) * BOOK_CHAPTER_MAX);
    const bool ok = txt_index_load(&b, s_book, txt_index_mark(&b, s_book, s_scratch));
    close_book(&b);
    return ok;
}
static void find_cache(void) {
    char dir[300];
    snprintf(dir, sizeof(dir), "%s/txt", s_root);
    DIR *d = opendir(dir);
    assert(d);
    int n = 0;
    for (struct dirent *e; (e = readdir(d));)
        if (e->d_name[0] != '.') { snprintf(s_cache, sizeof(s_cache), "%s/%s", dir, e->d_name); ++n; }
    closedir(d);
    assert(n == 1);   // 没有留下 .tmp / No .tmp left behind
}
static void flip(const char *path, long at) {
    FILE *f = fopen(path, "r+b");
    assert(f && !fseek(f, at, at < 0 ? SEEK_END : SEEK_SET));
    const int c = fgetc(f);
    assert(c != EOF && !fseek(f, -1, SEEK_CUR));
    fputc(c ^ 1, f);
    fclose(f);
}
// 重新打开两次（扫描、用缓存），目录和正文都要一样。/ Open twice (scan, then cache): same index and text.
static size_t same_twice(void) {
    book_txt_t a = {0}, b = {0};
    txt_index_forget(s_book);
    assert(!hit() && book_txt_open(&a, s_book) == ESP_OK && hit() && book_txt_open(&b, s_book) == ESP_OK);
    assert(a.count == b.count && a.enc == b.enc && a.bom == b.bom && a.total == b.total);
    for (size_t i = 0; i < a.count; ++i) {
        assert(a.entries[i].offset == b.entries[i].offset && !strcmp(a.entries[i].title, b.entries[i].title));
        char *x, *y;
        size_t n, m;
        assert(book_txt_load(&a, i, &x, &n) == ESP_OK && book_txt_load(&b, i, &y, &m) == ESP_OK);
        assert(n == m && !memcmp(x, y, n));
        free(x);
        free(y);
    }
    const size_t count = a.count;
    close_book(&a);
    close_book(&b);
    return count;
}

static int s_scans;
static void scanned(void *ctx) { assert(ctx == s_root); ++s_scans; }

int main(int argc, char **argv) {
    assert(argc == 2);
    snprintf(s_root, sizeof(s_root), "%s/cache", argv[1]);
    snprintf(s_book, sizeof(s_book), "%s/书.txt", argv[1]);
    txt_index_set_root(s_root);

    make(300, true);
    stamp(1000000);
    // 只在要从头扫时提示：两次打开提示一次。/ The notice comes only for a scan: once in two opens.
    book_txt_set_scan_notice(scanned, s_root);
    assert(same_twice() == 300 && s_scans == 1);
    book_txt_set_scan_notice(NULL, NULL);
    find_cache();
    struct stat st;
    assert(!stat(s_book, &st));

    // 改了时间、改了内容（大小和时间不变）都要重扫。/ A new time, or new content under the same size and time, rescans.
    stamp(2000000);
    assert(!hit());
    stamp(1000000);
    assert(hit());
    flip(s_book, 10);
    stamp(1000000);
    assert(!hit());
    flip(s_book, 10);
    stamp(1000000);
    assert(hit());

    // 缓存坏了、断了：当没有，重新扫出来的一样。/ A damaged or cut cache counts as absent and the rescan is the same.
    flip(s_cache, -2);
    assert(!hit());
    assert(same_twice() == 300);
    assert(!stat(s_cache, &st) && !truncate(s_cache, st.st_size / 2));
    assert(!hit());
    assert(same_twice() == 300);
    assert(!truncate(s_cache, 0) && !hit());

    // 没有章节标题：按大小分段的目录同样能存。/ Without headings the size-split index is cached too.
    make(300, false);
    stamp(1000000);
    assert(same_twice() > 1);
    txt_index_forget(s_book);
    assert(stat(s_cache, &st) != 0);

    // 小书不存。/ Small books are not cached.
    make(3, true);
    book_txt_t b = {0};
    assert(book_txt_open(&b, s_book) == ESP_OK && b.count == 3 && !hit() && stat(s_cache, &st) != 0);
    close_book(&b);
    // 缓存写不了也照常打开。/ Opening still works when the cache cannot be written.
    make(300, true);
    txt_index_set_root("/nonexistent/dir");
    assert(book_txt_open(&b, s_book) == ESP_OK && b.count == 300);
    close_book(&b);
    puts("txt index: ok");
    return 0;
}
