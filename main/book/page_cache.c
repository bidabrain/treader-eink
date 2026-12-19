/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：分页缓存的文件格式和读写。文件头 "RPPC"、版本 1、书路径长度和书路径；后面一条条记录：章号、钥匙、页数、
 * 各页起点，全是小端。整个文件读进来改完写临时文件再改名，最大 1 MB。
 * English: The page cache file format and I/O. A header of "RPPC", version 1, the book path length and the path;
 * then records of chapter, key, page count and page starts, all little-endian. The whole file is read, changed and
 * written to a temp file then renamed; at most 1 MB.
 *
 * 冻结：只是缓存，读不到、对不上、写失败都当没有，不影响阅读；只写 TF 卡，不碰内部 flash。
 * Frozen: Only a cache: unreadable, mismatched or failed writes count as absent and never affect reading; it writes
 * the TF card only, never internal flash.
 */
#include "page_cache.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define FILE_MAX (1024u * 1024u)
#define PAGES_MAX 4096u
#define HEAD 10u   // 魔数 4、版本 2、路径长度 4 / magic 4, version 2, path length 4
#define REC_HEAD 16u   // 章 4、钥匙 8、页数 4 / chapter 4, key 8, count 4

static char s_root[160] = "/sdcard/.treader";

void page_cache_set_root(const char* dir) {
    snprintf(s_root, sizeof(s_root), "%s", dir ? dir : "/sdcard/.treader");
}

static uint32_t get32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static void put32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static uint64_t get64(const uint8_t* p) { return get32(p) | (uint64_t)get32(p + 4) << 32; }
static void put64(uint8_t* p, uint64_t v) { put32(p, (uint32_t)v); put32(p + 4, (uint32_t)(v >> 32)); }

static bool file_path(const char* book, char* out, size_t cap, const char* suffix) {
    uint32_t h = 2166136261u;
    for (const char* p = book; *p; ++p) { h ^= (uint8_t)*p; h *= 16777619u; }
    return snprintf(out, cap, "%s/pages/%08x.bin%s", s_root, (unsigned)h, suffix) < (int)cap;
}

// 整个文件读进来，检查文件头属于这本书；不是就当没有。/ Read the whole file and check the header names this book;
// otherwise it counts as absent.
static uint8_t* read_file(const char* book, size_t* len) {
    char path[sizeof(s_root) + 32];
    *len = 0;
    if (!file_path(book, path, sizeof(path), "")) return NULL;
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    uint8_t* data = NULL;
    long size = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    const size_t name = strlen(book);
    if (size >= (long)(HEAD + name) && size <= (long)FILE_MAX && fseek(f, 0, SEEK_SET) == 0) {
        data = malloc((size_t)size);
        if (data && fread(data, 1, (size_t)size, f) == (size_t)size && !memcmp(data, "RPPC", 4) && data[4] == 1 &&
            data[5] == 0 && get32(data + 6) == name && !memcmp(data + HEAD, book, name)) {
            *len = (size_t)size;
        } else {
            free(data);
            data = NULL;
        }
    }
    fclose(f);
    return data;
}

// 下一条记录；越界或坏了返回 false。/ The next record; false past the end or when broken.
static bool next_record(const uint8_t* data, size_t len, size_t* at, uint32_t* chapter, uint64_t* key, uint32_t* count) {
    if (*at + REC_HEAD > len) return false;
    *chapter = get32(data + *at);
    *key = get64(data + *at + 4);
    *count = get32(data + *at + 12);
    if (!*count || *count > PAGES_MAX || *count > (len - *at - REC_HEAD) / 4) return false;
    return true;
}

bool page_cache_load(const char* book, size_t chapter, uint64_t key, uint32_t** starts, size_t* count) {
    if (!starts || !count) return false;
    *starts = NULL;
    *count = 0;
    if (!book || !*book || !key) return false;
    size_t len;
    uint8_t* data = read_file(book, &len);
    if (!data) return false;
    bool found = false;
    uint32_t ch, n;
    uint64_t k;
    for (size_t at = HEAD + strlen(book); next_record(data, len, &at, &ch, &k, &n); at += REC_HEAD + (size_t)n * 4) {
        if (ch != chapter || k != key) continue;
        uint32_t* out = malloc((size_t)n * sizeof(*out));
        if (out) {
            for (uint32_t i = 0; i < n; ++i) out[i] = get32(data + at + REC_HEAD + i * 4);
            *starts = out;
            *count = n;
            found = true;
        }
        break;
    }
    free(data);
    return found;
}

bool page_cache_save(const char* book, size_t chapter, uint64_t key, const uint32_t* starts, size_t count) {
    if (!book || !*book || !key || !starts || !count || count > PAGES_MAX || chapter > UINT32_MAX) return false;
    const size_t name = strlen(book), rec = REC_HEAD + count * 4;
    if (HEAD + name + rec > FILE_MAX) return false;
    size_t old_len;
    uint8_t* old = read_file(book, &old_len);
    // 留下别的章的记录，太大时从最早的丢起。/ Keep the other chapters' records, dropping the oldest when too large.
    size_t keep_from = HEAD + name, keep_bytes = 0;
    if (old) {
        size_t total = 0;
        uint32_t ch, n;
        uint64_t k;
        for (size_t at = HEAD + name; next_record(old, old_len, &at, &ch, &k, &n); at += REC_HEAD + (size_t)n * 4)
            if (ch != chapter) total += REC_HEAD + (size_t)n * 4;
        keep_bytes = total;
        for (size_t at = HEAD + name; keep_bytes && HEAD + name + keep_bytes + rec > FILE_MAX &&
                                      next_record(old, old_len, &at, &ch, &k, &n); at += REC_HEAD + (size_t)n * 4) {
            if (ch != chapter) keep_bytes -= REC_HEAD + (size_t)n * 4;
            keep_from = at + REC_HEAD + (size_t)n * 4;
        }
    }
    char dir[sizeof(s_root) + 8], path[sizeof(s_root) + 32], tmp[sizeof(s_root) + 32];
    snprintf(dir, sizeof(dir), "%s/pages", s_root);
    if (mkdir(s_root, 0775) != 0 && errno != EEXIST) { free(old); return false; }
    if (mkdir(dir, 0775) != 0 && errno != EEXIST) { free(old); return false; }
    if (!file_path(book, path, sizeof(path), "") || !file_path(book, tmp, sizeof(tmp), ".tmp")) { free(old); return false; }
    FILE* f = fopen(tmp, "wb");
    if (!f) { free(old); return false; }
    uint8_t head[HEAD] = {'R', 'P', 'P', 'C', 1, 0};
    put32(head + 6, (uint32_t)name);
    bool ok = fwrite(head, 1, HEAD, f) == HEAD && fwrite(book, 1, name, f) == name;
    if (old) {
        uint32_t ch, n;
        uint64_t k;
        for (size_t at = keep_from; ok && next_record(old, old_len, &at, &ch, &k, &n); at += REC_HEAD + (size_t)n * 4)
            if (ch != chapter) ok = fwrite(old + at, 1, REC_HEAD + (size_t)n * 4, f) == REC_HEAD + (size_t)n * 4;
    }
    free(old);
    uint8_t rh[REC_HEAD];
    put32(rh, (uint32_t)chapter);
    put64(rh + 4, key);
    put32(rh + 12, (uint32_t)count);
    ok = ok && fwrite(rh, 1, REC_HEAD, f) == REC_HEAD;
    for (size_t i = 0; ok && i < count; ++i) {
        uint8_t b[4];
        put32(b, starts[i]);
        ok = fwrite(b, 1, 4, f) == 4;
    }
    ok = fclose(f) == 0 && ok;
    if (ok) {
        remove(path);
        ok = rename(tmp, path) == 0;
    }
    if (!ok) remove(tmp);
    return ok;
}

void page_cache_forget(const char* book) {
    char path[sizeof(s_root) + 32];
    if (book && *book && file_path(book, path, sizeof(path), "")) remove(path);
}
