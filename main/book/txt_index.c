/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：TXT 目录缓存的读写。文件：文件头、书路径、一条条目录（和内存里同样的排列，小端）；先写临时文件再改名。
 * English: TXT index cache I/O. The file is a header, the book path and the entries laid out as in memory
 * (little-endian); written to a temp file, then renamed.
 *
 * 冻结：只是缓存，读不到、对不上、写失败都当没有，不影响阅读；只写 TF 卡，不碰内部 flash，不改书。
 * Frozen: Only a cache: unreadable, mismatched or failed writes count as absent and never affect reading; it writes
 * the TF card only, never internal flash and never the book.
 */
#include "txt_index.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define SAMPLES 8u
#define PATH_CAP 200

typedef struct {
    char magic[4];       ///< "TXIX"
    uint32_t rules;      ///< TXT_INDEX_RULES
    uint64_t mark;       ///< 书的记号 / The book's mark
    uint64_t sum;        ///< 路径和目录的校验 / Checksum of the path and entries
    uint32_t total;      ///< 书的字节数 / Book size
    uint32_t bom;        ///< BOM 字节数 / BOM size
    uint32_t enc;        ///< 编码 / Encoding
    uint32_t count;      ///< 条数 / Entry count
    uint32_t entry_size; ///< 一条多大 / Bytes per entry
    uint32_t path_len;   ///< 路径长度 / Path length
} head_t;

static char s_root[160] = "/sdcard/.treader";

void txt_index_set_root(const char *dir) { snprintf(s_root, sizeof(s_root), "%s", dir ? dir : "/sdcard/.treader"); }

static uint64_t fnv64(uint64_t h, const void *data, size_t len) {
    const uint8_t *p = data;
    while (len--) { h ^= *p++; h *= 1099511628211ull; }
    return h;
}
#define FNV_START 14695981039346656037ull

static bool file_path(const char *book, char *out, size_t cap, const char *suffix) {
    uint32_t h = 2166136261u;
    for (const char *p = book; *p; ++p) { h ^= (uint8_t)*p; h *= 16777619u; }
    return snprintf(out, cap, "%s/txt/%08x.bin%s", s_root, (unsigned)h, suffix) < (int)cap;
}

uint64_t txt_index_mark(const book_txt_t *book, const char *path, void *scratch) {
    struct stat st;
    if (book->total < TXT_INDEX_MIN_BYTES || stat(path, &st) != 0) return 0;
    const int64_t mtime = (int64_t)st.st_mtime;
    uint64_t h = fnv64(FNV_START, &book->total, sizeof(book->total));
    h = fnv64(h, &mtime, sizeof(mtime));
    // 有的卡、有的传书方式不改时间，再抽几段内容核对。/ Some cards and transfers leave the time alone, so sample the
    // content too.
    for (uint32_t i = 0; i < SAMPLES; ++i) {
        const uint32_t at = (uint32_t)((uint64_t)(book->total - TXT_INDEX_SCRATCH) * i / (SAMPLES - 1));
        if (fseek(book->file, (long)at, SEEK_SET) || fread(scratch, 1, TXT_INDEX_SCRATCH, book->file) != TXT_INDEX_SCRATCH) return 0;
        h = fnv64(h, scratch, TXT_INDEX_SCRATCH);
    }
    return h ? h : 1;
}

static uint64_t checksum(const char *path, const book_entry_t *entries, size_t count) {
    return fnv64(fnv64(FNV_START, path, strlen(path)), entries, count * sizeof(*entries));
}

bool txt_index_load(book_txt_t *book, const char *path, uint64_t mark) {
    char file[PATH_CAP];
    if (!mark || !file_path(path, file, sizeof(file), "")) return false;
    FILE *f = fopen(file, "rb");
    if (!f) return false;
    head_t h;
    bool ok = fread(&h, 1, sizeof(h), f) == sizeof(h) && !memcmp(h.magic, "TXIX", 4) && h.rules == TXT_INDEX_RULES &&
              h.mark == mark && h.total == book->total && h.bom < 4 && h.enc <= UINT8_MAX && h.count &&
              h.count <= BOOK_CHAPTER_MAX && h.entry_size == sizeof(book_entry_t) && h.path_len == strlen(path);
    for (size_t at = 0; ok && at < h.path_len;) {
        char part[64];
        const size_t n = h.path_len - at < sizeof(part) ? h.path_len - at : sizeof(part);
        ok = fread(part, 1, n, f) == n && !memcmp(part, path + at, n);
        at += n;
    }
    ok = ok && fread(book->entries, sizeof(book_entry_t), h.count, f) == h.count &&
         checksum(path, book->entries, h.count) == h.sum;
    fclose(f);
    // 位置要递增、不越界，标题要有结尾。/ Offsets must rise within the file and titles must be terminated.
    for (uint32_t i = 0; ok && i < h.count; ++i) {
        const book_entry_t *e = &book->entries[i];
        ok = (i ? e->offset > e[-1].offset : e->offset == 0) && e->offset <= h.total &&
             memchr(e->title, 0, sizeof(e->title)) != NULL;
    }
    if (!ok) return false;
    book->enc = (uint8_t)h.enc;
    book->bom = h.bom;
    book->count = h.count;
    return true;
}

bool txt_index_save(const book_txt_t *book, const char *path, uint64_t mark) {
    char dir[PATH_CAP], file[PATH_CAP], tmp[PATH_CAP];
    if (!mark || !book->count || !file_path(path, file, sizeof(file), "") || !file_path(path, tmp, sizeof(tmp), ".tmp")) return false;
    snprintf(dir, sizeof(dir), "%s/txt", s_root);
    if (mkdir(s_root, 0775) != 0 && errno != EEXIST) return false;
    if (mkdir(dir, 0775) != 0 && errno != EEXIST) return false;
    head_t h = {.magic = {'T', 'X', 'I', 'X'}, .rules = TXT_INDEX_RULES, .mark = mark, .total = book->total,
                .bom = book->bom, .enc = book->enc, .count = (uint32_t)book->count, .entry_size = sizeof(book_entry_t),
                .path_len = (uint32_t)strlen(path), .sum = checksum(path, book->entries, book->count)};
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    bool ok = fwrite(&h, 1, sizeof(h), f) == sizeof(h) && fwrite(path, 1, h.path_len, f) == h.path_len &&
              fwrite(book->entries, sizeof(book_entry_t), book->count, f) == book->count;
    ok = fclose(f) == 0 && ok;
    if (ok) {
        remove(file);
        ok = rename(tmp, file) == 0;
    }
    if (!ok) remove(tmp);
    return ok;
}

void txt_index_forget(const char *path) {
    char file[PATH_CAP];
    if (path && *path && file_path(path, file, sizeof(file), "")) remove(file);
}
