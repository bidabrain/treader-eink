/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 * 卡上进度表测试：保存、序号、两个根目录同名、写失败不改表、遗忘重试、没卡、换卡、断电临时文件、截断、上限挤掉、
 * 最近阅读、改大小、导入，以及从 NVS rp_books 搬过来。
 * Card progress table tests: save, sequence, same names under two roots, failed writes leave the table, forget
 * retries, no card, card swap, power-cut temp file, truncation, limit eviction, recent, resize, import, and moving
 * from NVS rp_books.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "book_progress.h"
#include "book_store.h"
#include "nvs.h"
#include "read_pico_sd.h"

/* ---- 替身 / Stand-ins ---- */

static uint32_t s_gen = 1;
uint32_t read_pico_sd_generation(void) { return s_gen; }

typedef struct { char key[16]; unsigned char data[512]; size_t len; } nvs_rec_t;
static nvs_rec_t nvs_recs[8];
static char nvs_last[BOOK_STORE_PATH_MAX];
static bool nvs_has_last, nvs_has_seq, nvs_exists;
static uint32_t nvs_seq;
static int nvs_erased;

esp_err_t nvs_open(const char* ns, int mode, nvs_handle_t* h) {
    (void)mode; assert(!strcmp(ns, "rp_books"));
    if (!nvs_exists) return ESP_ERR_NVS_NOT_FOUND;
    *h = 1; return ESP_OK;
}
void nvs_close(nvs_handle_t h) { (void)h; }
esp_err_t nvs_get_blob(nvs_handle_t h, const char* key, void* out, size_t* len) {
    (void)h;
    for (int i = 0; i < 8; ++i) if (nvs_recs[i].len && !strcmp(nvs_recs[i].key, key)) {
        if (*len < nvs_recs[i].len) return ESP_ERR_NVS_INVALID_LENGTH;
        memcpy(out, nvs_recs[i].data, nvs_recs[i].len); *len = nvs_recs[i].len; return ESP_OK;
    }
    return ESP_ERR_NVS_NOT_FOUND;
}
esp_err_t nvs_set_blob(nvs_handle_t h, const char* k, const void* d, size_t n) { (void)h; (void)k; (void)d; (void)n; abort(); }
esp_err_t nvs_get_str(nvs_handle_t h, const char* key, char* out, size_t* len) {
    (void)h; assert(!strcmp(key, "last")); if (!nvs_has_last) return ESP_ERR_NVS_NOT_FOUND;
    if (*len < strlen(nvs_last) + 1) return ESP_ERR_NVS_INVALID_LENGTH;
    strcpy(out, nvs_last); *len = strlen(nvs_last) + 1; return ESP_OK;
}
esp_err_t nvs_set_str(nvs_handle_t h, const char* k, const char* v) { (void)h; (void)k; (void)v; abort(); }
esp_err_t nvs_get_u32(nvs_handle_t h, const char* key, uint32_t* v) {
    (void)h; assert(!strcmp(key, "seq")); if (!nvs_has_seq) return ESP_ERR_NVS_NOT_FOUND; *v = nvs_seq; return ESP_OK;
}
esp_err_t nvs_set_u32(nvs_handle_t h, const char* k, uint32_t v) { (void)h; (void)k; (void)v; abort(); }
esp_err_t nvs_erase_key(nvs_handle_t h, const char* k) { (void)h; (void)k; abort(); }
esp_err_t nvs_erase_all(nvs_handle_t h) {
    (void)h; memset(nvs_recs, 0, sizeof(nvs_recs)); nvs_has_last = nvs_has_seq = false; ++nvs_erased; return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t h) { (void)h; return ESP_OK; }
struct nvs_host_iter { int i; };
static esp_err_t iter_seek(nvs_iterator_t it) {
    for (; it->i < 8; ++it->i) if (nvs_recs[it->i].len) return ESP_OK;
    return ESP_ERR_NVS_NOT_FOUND;
}
esp_err_t nvs_entry_find_in_handle(nvs_handle_t h, nvs_type_t type, nvs_iterator_t* out) {
    (void)h; (void)type; *out = calloc(1, sizeof(**out)); assert(*out);
    if (iter_seek(*out) != ESP_OK) { free(*out); *out = NULL; return ESP_ERR_NVS_NOT_FOUND; }
    return ESP_OK;
}
esp_err_t nvs_entry_next(nvs_iterator_t* it) {
    ++(*it)->i; if (iter_seek(*it) != ESP_OK) { free(*it); *it = NULL; return ESP_ERR_NVS_NOT_FOUND; } return ESP_OK;
}
esp_err_t nvs_entry_info(nvs_iterator_t it, nvs_entry_info_t* info) {
    memset(info, 0, sizeof(*info)); strcpy(info->key, nvs_recs[it->i].key); info->type = NVS_TYPE_BLOB; return ESP_OK;
}
void nvs_release_iterator(nvs_iterator_t it) { free(it); }

/* ---- 工具 / Helpers ---- */

static char root[256], dir[300], file[340], aside[340];

// 把进度目录换成同名普通文件，之后写盘都会失败；restore 换回来。/ Swap the folder for a plain file so writes fail;
// restore swaps it back.
static void break_card(void) {
    assert(rename(dir, aside) == 0);
    FILE* f = fopen(dir, "w"); assert(f); fclose(f);
}
static void restore_card(void) { assert(remove(dir) == 0); assert(rename(aside, dir) == 0); }
static void reload(void) { book_progress_set_dir(dir, 0); }

// 旧版 NVS 记录（v1 或 v2）。/ An old NVS record (v1 or v2).
static void nvs_put(int slot, const char* key, int version, const char* path, uint32_t size, uint32_t seq) {
    nvs_rec_t* r = &nvs_recs[slot];
    memset(r, 0, sizeof(*r)); strcpy(r->key, key);
    memcpy(r->data, "RPB", 3); r->data[3] = (unsigned char)version;
    r->data[4] = (unsigned char)size; r->data[5] = (unsigned char)(size >> 8);
    r->data[8] = 3; r->data[10] = 77; r->data[14] = 44; r->data[15] = 40;
    if (version == 2) r->data[16] = (unsigned char)seq, r->data[17] = (unsigned char)(seq >> 8);
    const size_t n = strlen(path) + 1;
    r->data[22] = (unsigned char)n; memcpy(r->data + 24, path, n); r->len = 24 + n;
}

int main(void) {
    snprintf(root, sizeof(root), "/tmp/book-progress-%d", (int)getpid());
    mkdir(root, 0775);
    snprintf(dir, sizeof(dir), "%s/.treader", root);
    snprintf(file, sizeof(file), "%s/progress.bin", dir);
    snprintf(aside, sizeof(aside), "%s/aside", root);
    reload();

    const char *sd = "/sdcard/books/同名.txt", *flash = "/flash/books/同名.txt";
    book_progress_t p = {.file_size = 123456, .chapter = 2047, .byte_off = 9876, .px = 48, .pct = 83, .last_open_s = UINT32_MAX}, q = {.file_size = 999};

    // 第一次保存建目录和文件；序号从 1 开始、忽略传入值。/ The first save creates the folder and file; sequences
    // start at 1 and ignore the input.
    assert(!book_progress_load(sd, p.file_size, &q) && q.file_size == 999);
    assert(book_progress_save(sd, &p) == ESP_OK);
    struct stat st; assert(stat(file, &st) == 0);
    assert(book_progress_load(sd, p.file_size, &q) && q.last_open_s == 1);
    assert(q.chapter == 2047 && q.byte_off == 9876 && q.px == 48 && q.pct == 83);
    assert(!book_progress_load(sd, p.file_size + 1, &q) && q.last_open_s == 1);
    assert(book_progress_save(sd, &p) == ESP_OK && book_progress_load(sd, p.file_size, &q) && q.last_open_s == 2);
    assert(book_progress_save(flash, &p) == ESP_OK && book_progress_load(flash, p.file_size, &q) && q.last_open_s == 3);
    assert(book_progress_load(sd, p.file_size, &q) && q.last_open_s == 2);

    // 重读文件内容一样。/ A reload reads the same content.
    assert(book_progress_set_last_path(sd) == ESP_OK);
    reload();
    char out[BOOK_STORE_PATH_MAX];
    assert(book_progress_last_path(out, sizeof(out)) && !strcmp(out, sd));
    assert(book_progress_load(flash, p.file_size, &q) && q.last_open_s == 3);
    assert(book_progress_save(sd, &p) == ESP_OK && book_progress_load(sd, p.file_size, &q) && q.last_open_s == 4);

    // 写失败：返回错误，内存表不变，修好后接着用。/ A failed write returns the error, leaves the table and recovers.
    break_card();
    assert(book_progress_save(sd, &p) == ESP_FAIL);
    assert(book_progress_load(sd, p.file_size, &q) && q.last_open_s == 4);
    assert(book_progress_save("/sdcard/books/new.txt", &p) == ESP_FAIL && !book_progress_load("/sdcard/books/new.txt", p.file_size, &q));
    book_progress_watch_t* watch_a = book_progress_watch_create(sd);
    book_progress_watch_t* watch_b = book_progress_watch_create(flash);
    assert(watch_a && watch_b && !book_progress_watch_invalidated(watch_a));
    assert(book_progress_forget(flash) == ESP_FAIL);
    assert(!book_progress_watch_invalidated(watch_a) && book_progress_watch_invalidated(watch_b));
    assert(book_progress_load(flash, p.file_size, &q));
    assert(book_progress_forget(sd) == ESP_FAIL && book_progress_watch_invalidated(watch_a));
    assert(book_progress_last_path(out, sizeof(out)) && !strcmp(out, sd) && book_progress_load(sd, p.file_size, &q));
    assert(book_progress_set_last_path(flash) == ESP_FAIL && book_progress_last_path(out, sizeof(out)) && !strcmp(out, sd));
    assert(book_progress_resize(sd, p.file_size, p.file_size + 10) == ESP_FAIL && book_progress_load(sd, p.file_size, &q));
    book_progress_watch_destroy(watch_b); book_progress_watch_destroy(watch_a);
    restore_card();
    assert(book_progress_save(sd, &p) == ESP_OK && book_progress_load(sd, p.file_size, &q) && q.last_open_s == 5);

    // 遗忘：只清这一本和匹配的 last，可重复。/ Forget clears only this book and a matching last, repeatably.
    assert(book_progress_forget(flash) == ESP_OK && !book_progress_load(flash, p.file_size, &q));
    assert(book_progress_last_path(out, sizeof(out)) && !strcmp(out, sd));
    assert(book_progress_forget(sd) == ESP_OK && !book_progress_last_path(out, sizeof(out)) && !out[0]);
    assert(book_progress_forget(sd) == ESP_OK && book_progress_clear(sd) == ESP_OK);
    reload();
    assert(!book_progress_load(sd, p.file_size, &q) && !book_progress_load(flash, p.file_size, &q));
    assert(book_progress_save(sd, &p) == ESP_OK && book_progress_load(sd, p.file_size, &q) && q.last_open_s == 6);
    assert(book_progress_set_last_path(sd) == ESP_OK && book_progress_clear(sd) == ESP_OK);
    assert(!book_progress_load(sd, p.file_size, &q) && book_progress_last_path(out, sizeof(out)));
    assert(book_progress_set_last_path("") == ESP_OK && !book_progress_last_path(out, sizeof(out)) && !out[0]);

    // 路径长度和参数校验。/ Path length and argument checks.
    char long_path[BOOK_STORE_PATH_MAX + 1]; memset(long_path, 'x', sizeof(long_path)); long_path[BOOK_STORE_PATH_MAX] = 0;
    assert(book_progress_save(long_path, &p) == ESP_ERR_INVALID_ARG); long_path[BOOK_STORE_PATH_MAX - 1] = 0;
    assert(book_progress_save(long_path, &p) == ESP_OK && book_progress_load(long_path, p.file_size, &q));
    assert(book_progress_set_last_path(long_path) == ESP_OK);
    assert(book_progress_last_path(out, sizeof(out)) && !strcmp(out, long_path) && !book_progress_last_path(out, 2) && !out[0]);
    reload();
    assert(book_progress_load(long_path, p.file_size, &q));
    assert(book_progress_forget(long_path) == ESP_OK && !book_progress_last_path(out, sizeof(out)));
    p.px = 37; assert(book_progress_save(sd, &p) == ESP_ERR_INVALID_ARG);
    p.px = 48; p.pct = 101; assert(book_progress_save(sd, &p) == ESP_ERR_INVALID_ARG); p.pct = 83;

    // 断电留下的临时文件能接上；截断的尾巴丢掉，前面的照用；坏文件当空表。/ A power-cut temp file is picked up; a
    // truncated tail is dropped while earlier records stay; a corrupt file is an empty table.
    assert(book_progress_save(sd, &p) == ESP_OK && book_progress_save(flash, &p) == ESP_OK);
    char tmp[360]; snprintf(tmp, sizeof(tmp), "%s.tmp", file);
    assert(rename(file, tmp) == 0); reload();
    assert(book_progress_load(sd, p.file_size, &q) && book_progress_load(flash, p.file_size, &q) && stat(file, &st) == 0);
    assert(truncate(file, st.st_size - 3) == 0); reload();
    assert(book_progress_load(sd, p.file_size, &q) && !book_progress_load(flash, p.file_size, &q));
    FILE* f = fopen(file, "r+b"); assert(f); fputc('X', f); fclose(f); reload();
    assert(!book_progress_load(sd, p.file_size, &q));
    assert(book_progress_save(sd, &p) == ESP_OK && book_progress_load(sd, p.file_size, &q) && q.last_open_s == 1);

    // 没卡：读不到也不写，不建文件。/ No card: nothing loads or saves, and no file is created.
    char nocard[400]; snprintf(nocard, sizeof(nocard), "%s/progress.bin/x", dir);
    book_progress_set_dir(nocard, 0);
    assert(!book_progress_load(sd, p.file_size, &q) && book_progress_save(sd, &p) == ESP_ERR_INVALID_STATE);
    assert(book_progress_forget(sd) == ESP_ERR_INVALID_STATE && book_progress_recent((book_progress_recent_t[1]){0}, 1) == 0);
    reload();
    assert(book_progress_load(sd, p.file_size, &q));

    // 换卡：挂载代数变了就重读。/ Card swap: a new mount generation reloads.
    assert(remove(file) == 0);
    assert(book_progress_load(sd, p.file_size, &q));
    ++s_gen;
    assert(!book_progress_load(sd, p.file_size, &q));

    // 上限：满了挤掉序号最小的；最近阅读按序号排。/ Limit: when full the lowest sequence goes; recent sorts by sequence.
    book_progress_set_dir(dir, 3);
    const char* books[] = {"/sdcard/books/a.txt", "/sdcard/books/b.txt", "/sdcard/books/c.txt", "/sdcard/books/d.txt"};
    for (int i = 0; i < 3; ++i) assert(book_progress_save(books[i], &p) == ESP_OK);
    assert(book_progress_save(books[0], &p) == ESP_OK);   // a 变成最新 / a becomes the newest
    assert(book_progress_save(books[3], &p) == ESP_OK);   // 挤掉 b / evicts b
    assert(!book_progress_load(books[1], p.file_size, &q) && book_progress_load(books[2], p.file_size, &q));
    book_progress_recent_t recent[5];
    assert(book_progress_recent(recent, 5) == 3);
    assert(!strcmp(recent[0].path, books[3]) && !strcmp(recent[1].path, books[0]) && !strcmp(recent[2].path, books[2]));
    assert(book_progress_recent(recent, 1) == 1 && !strcmp(recent[0].path, books[3]) && recent[0].pct == 83);
    book_progress_set_dir(dir, 3);
    assert(book_progress_recent(recent, 5) == 3);

    // 改大小：序号不变，百分比按比例缩小、最多 99%；大小不符不改。/ Resize keeps the sequence and scales the
    // percentage to 99% at most; a size mismatch changes nothing.
    book_progress_t full = p; full.pct = 100;
    assert(book_progress_import(books[2], &full) == ESP_OK);
    assert(book_progress_load(books[2], p.file_size, &q) && q.last_open_s == 3 && q.pct == 100);
    assert(book_progress_resize(books[2], p.file_size, p.file_size + 1) == ESP_OK);
    assert(book_progress_load(books[2], p.file_size + 1, &q) && q.pct == 99 && q.last_open_s == 3 && q.byte_off == p.byte_off);
    assert(book_progress_resize(books[2], p.file_size, p.file_size * 2) == ESP_ERR_INVALID_STATE);
    assert(book_progress_resize(books[2], p.file_size + 1, p.file_size * 2 + 2) == ESP_OK);
    assert(book_progress_load(books[2], p.file_size * 2 + 2, &q) && q.pct == 49);
    assert(book_progress_resize(books[1], 1, 2) == ESP_OK);
    // 导入：新书序号 0、排最后，排在最后。/ Import: a new book gets sequence 0 and sorts last.
    book_progress_set_dir(dir, 10);
    assert(book_progress_import(books[1], &p) == ESP_OK && book_progress_load(books[1], p.file_size, &q) && q.last_open_s == 0);
    assert(book_progress_recent(recent, 5) == 4 && !strcmp(recent[3].path, books[1]));
    assert(book_progress_save(books[1], &p) == ESP_OK && book_progress_load(books[1], p.file_size, &q) && q.last_open_s == 6);

    // 从 NVS 搬：没卡时不动 NVS；卡上已有的书不被盖；v1 能续读、不进最近；序号接着走；搬完清空 rp_books。
    // Moving from NVS: without a card NVS stays; books already on the card win; v1 resumes but stays out of recent;
    // the sequence continues; rp_books is cleared afterwards.
    nvs_exists = true;
    nvs_put(0, "b_00000001", 2, "/sdcard/books/old.txt", 500, 40);
    nvs_put(1, "b_00000002", 1, "/sdcard/books/v1.txt", 600, 0);
    nvs_put(2, "b_00000003", 2, books[1], 999, 41);
    nvs_put(3, "b_00000004", 2, "/sdcard/books/bad.txt", 700, 42); nvs_recs[3].data[22] = 99;
    nvs_has_seq = true; nvs_seq = 50; nvs_has_last = true; strcpy(nvs_last, "/sdcard/books/old.txt");
    book_progress_set_dir(nocard, 0);
    assert(!book_progress_load("/sdcard/books/old.txt", 500, &q) && nvs_erased == 0 && nvs_recs[0].len);
    reload();
    assert(book_progress_load("/sdcard/books/old.txt", 500, &q) && q.last_open_s == 40 && q.chapter == 3 && q.byte_off == 77 && q.px == 44 && q.pct == 40);
    assert(nvs_erased == 1 && !nvs_recs[0].len && !nvs_has_seq);
    assert(book_progress_load("/sdcard/books/v1.txt", 600, &q) && q.last_open_s == 0);
    assert(!book_progress_load("/sdcard/books/bad.txt", 700, &q));
    assert(book_progress_load(books[1], p.file_size, &q) && q.last_open_s == 6);
    assert(book_progress_last_path(out, sizeof(out)) && !strcmp(out, "/sdcard/books/old.txt"));
    assert(book_progress_recent(recent, 5) == 5 && !strcmp(recent[0].path, "/sdcard/books/old.txt"));
    assert(book_progress_save(sd, &p) == ESP_OK && book_progress_load(sd, p.file_size, &q) && q.last_open_s == 51);
    reload();
    assert(nvs_erased == 1 && book_progress_load("/sdcard/books/v1.txt", 600, &q) && book_progress_load(sd, p.file_size, &q) && q.last_open_s == 51);

    // 序号用尽就拒绝保存。/ An exhausted sequence refuses saves.
    nvs_has_seq = true; nvs_seq = UINT32_MAX; reload();
    assert(book_progress_save(sd, &p) == ESP_ERR_INVALID_STATE);
    assert(book_progress_load(sd, p.file_size, &q) && q.last_open_s == 51);

    char cmd[600]; snprintf(cmd, sizeof(cmd), "rm -rf '%s'", root); assert(system(cmd) == 0);
    puts("book progress: card table, sequence, two roots, failed writes, forget retry, no card, card swap, temp file, truncation, limit, recent, resize, import, NVS migration passed");
}
