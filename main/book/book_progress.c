/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 版本化小端进度记录。所有书的进度存在 TF 卡 /sdcard/.treader/progress.bin 一个文件里（和漫画进度一样一张表），
 * 用到时整表读进 PSRAM，每次改动整表写临时文件再改名；换卡（挂载代数变了）就重读。旧版存在 NVS rp_books 里的进度
 * 第一次读到表时并进来，写成功后才清空这个命名空间。
 *
 * Versioned little-endian progress records. Every book's progress lives in one file on the TF card,
 * /sdcard/.treader/progress.bin (one table, like comic progress), read whole into PSRAM on first use and rewritten
 * through a temp file and rename on every change; a new mount generation (card swapped) reloads it. Progress older
 * versions kept in NVS rp_books is merged in the first time the table loads, and the namespace is cleared only after
 * that write succeeded.
 *
 * 冻结（2026-11-29 改）：进度存 TF 卡，不再写 NVS——NVS 只有 20 KB，每本书一条记录、从不清理，读的书多了会把 NVS
 * 写满，连 Wi-Fi、PIN 这些设置也存不进去；表里最多 BOOK_PROGRESS_LIMIT 本，满了挤掉最久没读的。记录按完整路径
 * 匹配，不会因哈希碰撞覆盖别的书；为可靠最近阅读排序 v2 用持久序号，v1 仍可恢复但排序为 0；遗忘只清指定路径，
 * 失败不改内存表、可重试。卡不在时读不到也不写，绝不用空表盖掉卡上的进度。迁移只清 rp_books 自己的键，不擦分区。
 * Frozen (changed 2026-11-29): progress lives on the TF card, no longer in NVS — NVS is only 20 KB, every book added a
 * record that was never pruned, and enough books filled it until even Wi-Fi and PIN settings failed to save; the table
 * keeps at most BOOK_PROGRESS_LIMIT books, evicting the one read longest ago. Records match by full path so a hash
 * collision never overwrites another book; reliable recent ordering uses persistent v2 sequences and v1 resumes with
 * order zero; forget only the given path, leaving the table unchanged on failure so it can retry. Without a card
 * nothing loads or saves, and an empty table never overwrites the card's progress. Migration clears only rp_books keys
 * and never erases the partition.
 */
#include "book_progress.h"
#include "book_store.h"

#include <errno.h>
#include <inttypes.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "nvs.h"
#include "read_pico_sd.h"
#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#endif

#define PATH_CAP BOOK_STORE_PATH_MAX
#define HEADER_SIZE 24
#define RECORD_CAP (HEADER_SIZE + PATH_CAP)
#define PSRAM_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
static const char* TAG = "book_progress";
static const char* NS = "rp_books";

static char s_dir[160] = "/sdcard/.treader";
static int s_limit = BOOK_PROGRESS_LIMIT;

// 列表拓扑仅在 HTTP 停止并 join 后修改；HTTP 只原子标记已有节点。
// Mutate list topology only after HTTP stops and joins; HTTP only atomically marks existing nodes.
struct book_progress_watch {
    char path[PATH_CAP];
    atomic_bool invalidated;
    struct book_progress_watch* next;
};
static book_progress_watch_t* s_watches;

static bool path_valid(const char* path) {
    return path != NULL && path[0] != '\0' && strnlen(path, PATH_CAP) < PATH_CAP;
}

book_progress_watch_t* book_progress_watch_create(const char* path) {
    if (!path_valid(path)) return NULL;
    book_progress_watch_t* watch = malloc(sizeof(*watch));
    if (!watch) return NULL;
    strcpy(watch->path, path);
    atomic_init(&watch->invalidated, false);
    watch->next = s_watches;
    s_watches = watch;
    return watch;
}

bool book_progress_watch_invalidated(const book_progress_watch_t* watch) {
    return watch && atomic_load(&watch->invalidated);
}

void book_progress_watch_destroy(book_progress_watch_t* watch) {
    book_progress_watch_t** p = &s_watches;
    while (*p && *p != watch) p = &(*p)->next;
    if (*p) { *p = watch->next; free(watch); }
}

static uint32_t get32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put32(uint8_t* p, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) p[i] = (uint8_t)(value >> (8 * i));
}

static bool record_valid(const uint8_t* data, size_t len) {
    if (len < HEADER_SIZE + 2 || len > RECORD_CAP || memcmp(data, "RPB", 3) != 0 ||
        (data[3] != 1 && data[3] != 2)) return false;
    size_t path_len = len - HEADER_SIZE;
    if (data[3] == 1 && (path_len > 160 || data[23] != 0)) return false;
    return ((size_t)data[22] | ((size_t)data[23] << 8)) == path_len &&
        strnlen((const char*)data + HEADER_SIZE, path_len) == path_len - 1;
}

static uint32_t record_order(const uint8_t* rec) { return rec[3] == 2 ? get32(rec + 16) : 0; }

static esp_err_t warn_error(esp_err_t err) {
    if (err != ESP_OK) ESP_LOGW(TAG, "progress persistence: %s", esp_err_to_name(err));
    return err;
}

/* ---- 内存表 / In-memory table ---- */

// 一条记录就是原来 NVS 里的那段字节（文件头 + 路径），各自一块 PSRAM。/ Each entry is the bytes NVS used to hold
// (header + path), one PSRAM block each.
typedef struct {
    uint8_t* rec;
    uint16_t len;
} entry_t;

static entry_t* s_tab;
static int s_count, s_cap;
static uint32_t s_seq;
static char s_last[PATH_CAP];
static bool s_loaded;
static uint32_t s_gen;

#ifdef ESP_PLATFORM
static SemaphoreHandle_t s_lock;
static StaticSemaphore_t s_lock_buf;
static void lock(void) {
    if (!s_lock) s_lock = xSemaphoreCreateMutexStatic(&s_lock_buf);
    xSemaphoreTake(s_lock, portMAX_DELAY);
}
static void unlock(void) { xSemaphoreGive(s_lock); }
#else
static void lock(void) {}
static void unlock(void) {}
#endif

static const char* entry_path(const entry_t* e) { return (const char*)e->rec + HEADER_SIZE; }

static void table_clear(void) {
    for (int i = 0; i < s_count; ++i) free(s_tab[i].rec);
    s_count = 0;
    s_seq = 0;
    s_last[0] = 0;
}

static int table_find(const char* path) {
    for (int i = 0; i < s_count; ++i) if (!strcmp(entry_path(&s_tab[i]), path)) return i;
    return -1;
}

// 给这条路径找个位置：已有就用原位，表满就用序号最小那条的位置（*evicted 置位），否则在末尾加一格。
// Pick a slot for this path: its own when present, the lowest sequence's when full (*evicted set), else a new one at
// the end.
static esp_err_t table_slot(const char* path, int* out, bool* evicted) {
    int i = table_find(path);
    *evicted = false;
    if (i < 0 && s_count >= s_limit) {
        i = 0;
        for (int j = 1; j < s_count; ++j) if (record_order(s_tab[j].rec) < record_order(s_tab[i].rec)) i = j;
        *evicted = true;
    }
    if (i < 0) {
        if (s_count >= s_cap) {
            const int cap = s_cap ? s_cap * 2 : 64;
            entry_t* tab = heap_caps_realloc(s_tab, (size_t)cap * sizeof(*tab), PSRAM_CAPS);
            if (!tab) return ESP_ERR_NO_MEM;
            s_tab = tab;
            s_cap = cap;
        }
        i = s_count++;
        s_tab[i] = (entry_t){0};
    }
    *out = i;
    return ESP_OK;
}

static uint8_t* dup_record(const uint8_t* rec, size_t len) {
    uint8_t* copy = heap_caps_malloc(len, PSRAM_CAPS);
    if (copy) memcpy(copy, rec, len);
    return copy;
}

// 只在读表、迁移时用：放进表里，不写盘。/ Load and migration only: put into the table without writing.
static esp_err_t table_put(const uint8_t* rec, size_t len) {
    uint8_t* copy = dup_record(rec, len);
    if (!copy) return ESP_ERR_NO_MEM;
    int i;
    bool evicted;
    if (table_slot((const char*)rec + HEADER_SIZE, &i, &evicted) != ESP_OK) { free(copy); return ESP_ERR_NO_MEM; }
    free(s_tab[i].rec);
    s_tab[i] = (entry_t){.rec = copy, .len = (uint16_t)len};
    return ESP_OK;
}

/* ---- 文件 / File ---- */

// 文件格式：“RPBF” 1，u8 保留，u32 序号，u16 last 长度和 last，然后每条 u16 长度加记录。
// File format: "RPBF" 1, a reserved u8, u32 sequence, u16 last length and last, then a u16 length and record each.
#define FILE_HEAD 12

static void file_name(char* out, size_t cap, const char* suffix) {
    snprintf(out, cap, "%s/progress.bin%s", s_dir, suffix);
}

static bool read_exact(FILE* f, void* out, size_t n) { return fread(out, 1, n, f) == n; }

static esp_err_t parse_file(FILE* f) {
    uint8_t head[FILE_HEAD];
    if (!read_exact(f, head, sizeof(head)) || memcmp(head, "RPBF\x01", 5) != 0) return ESP_ERR_INVALID_STATE;
    s_seq = get32(head + 6);
    const size_t last_len = (size_t)head[10] | ((size_t)head[11] << 8);
    if (last_len >= PATH_CAP || !read_exact(f, s_last, last_len)) return ESP_ERR_INVALID_STATE;
    s_last[last_len] = 0;
    uint8_t rec[RECORD_CAP], lb[2];
    while (read_exact(f, lb, 2)) {
        const size_t len = (size_t)lb[0] | ((size_t)lb[1] << 8);
        if (len > RECORD_CAP || !read_exact(f, rec, len)) break;   // 截断的尾巴 / Truncated tail
        if (!record_valid(rec, len)) continue;
        if (record_order(rec) > s_seq) s_seq = record_order(rec);
        if (table_put(rec, len) != ESP_OK) return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

static esp_err_t ensure_dir(void) {
    if (mkdir(s_dir, 0775) == 0 || errno == EEXIST) return ESP_OK;
    struct stat st;
    return stat(s_dir, &st) == 0 && S_ISDIR(st.st_mode) ? ESP_OK : ESP_ERR_INVALID_STATE;
}

// 整表写临时文件再改名；失败卡上旧文件不变。/ Write the table to a temp file then rename; on failure the old file
// stays.
static esp_err_t write_table(uint32_t seq, const char* last) {
    esp_err_t err = ensure_dir();
    if (err != ESP_OK) return err;
    char path[sizeof(s_dir) + 24], tmp[sizeof(s_dir) + 24];
    file_name(path, sizeof(path), "");
    file_name(tmp, sizeof(tmp), ".tmp");
    FILE* f = fopen(tmp, "wb");
    if (!f) return ESP_FAIL;
    uint8_t head[FILE_HEAD] = {'R', 'P', 'B', 'F', 1, 0};
    put32(head + 6, seq);
    const size_t last_len = strlen(last);
    head[10] = (uint8_t)last_len;
    head[11] = (uint8_t)(last_len >> 8);
    bool ok = fwrite(head, 1, sizeof(head), f) == sizeof(head) && fwrite(last, 1, last_len, f) == last_len;
    for (int i = 0; ok && i < s_count; ++i) {
        const uint8_t lb[2] = {(uint8_t)s_tab[i].len, (uint8_t)(s_tab[i].len >> 8)};
        ok = fwrite(lb, 1, 2, f) == 2 && fwrite(s_tab[i].rec, 1, s_tab[i].len, f) == s_tab[i].len;
    }
    ok = fclose(f) == 0 && ok;
    if (ok) {
        remove(path);
        ok = rename(tmp, path) == 0;
    }
    if (!ok) {
        remove(tmp);
        return ESP_FAIL;
    }
    return ESP_OK;
}

// 旧版的进度在 NVS rp_books 里：卡上表里没有的书并进来，序号取较大的，last 表里没有才用。写成功才清空 rp_books。
// Older versions kept progress in NVS rp_books: books missing from the card table are merged in, the sequence takes
// the larger, and last is used only when the table has none. rp_books is cleared only after the write succeeded.
static void migrate(void) {
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) return;
    int moved = 0;
    bool ok = true;
    nvs_iterator_t it = NULL;
    esp_err_t res = nvs_entry_find_in_handle(h, NVS_TYPE_BLOB, &it);
    while (res == ESP_OK) {
        nvs_entry_info_t info;
        nvs_entry_info(it, &info);
        uint8_t data[RECORD_CAP];
        size_t len = sizeof(data);
        if (!strncmp(info.key, "b_", 2) && nvs_get_blob(h, info.key, data, &len) == ESP_OK && record_valid(data, len) &&
            table_find((const char*)data + HEADER_SIZE) < 0) {
            if (table_put(data, len) != ESP_OK) ok = false;
            else ++moved;
        }
        res = nvs_entry_next(&it);
    }
    nvs_release_iterator(it);
    uint32_t seq = 0;
    if (nvs_get_u32(h, "seq", &seq) == ESP_OK && seq > s_seq) s_seq = seq;
    for (int i = 0; i < s_count; ++i) if (record_order(s_tab[i].rec) > s_seq) s_seq = record_order(s_tab[i].rec);
    char last[PATH_CAP];
    size_t len = sizeof(last);
    if (!s_last[0] && nvs_get_str(h, "last", last, &len) == ESP_OK && path_valid(last)) strcpy(s_last, last);
    nvs_close(h);
    if (!ok || write_table(s_seq, s_last) != ESP_OK) {
        // 下次读表再搬。/ Retry on the next load.
        ESP_LOGW(TAG, "moving progress from NVS to the card failed; will retry");
        table_clear();
        s_loaded = false;
        return;
    }
    // 只清 rp_books 自己的键，把 NVS 空间还回去。/ Clear only rp_books keys to give the NVS space back.
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_erase_all(h);
        if (err == ESP_OK) err = nvs_commit(h);
        nvs_close(h);
    }
    if (err != ESP_OK) ESP_LOGW(TAG, "progress moved but NVS not cleared: %s", esp_err_to_name(err));
    else ESP_LOGI(TAG, "moved %d progress records from NVS to the card", moved);
}

// 用到前确保表是这张卡的；卡不在就读不到，返回 false。/ Make sure the table belongs to the mounted card; false
// without a card.
static bool ensure_loaded(void) {
    const uint32_t gen = read_pico_sd_generation();
    if (s_loaded && gen == s_gen) return true;
    table_clear();
    s_loaded = false;
    s_gen = gen;
    char path[sizeof(s_dir) + 24];
    file_name(path, sizeof(path), "");
    FILE* f = fopen(path, "rb");
    if (!f) {
        // 上次写到一半断电：主文件已删、临时文件还在，就用临时文件。/ Power cut mid-write: the main file is gone but
        // the temp survived, so use it.
        char tmp[sizeof(s_dir) + 24];
        file_name(tmp, sizeof(tmp), ".tmp");
        if (rename(tmp, path) == 0) f = fopen(path, "rb");
    }
    if (f) {
        const esp_err_t err = parse_file(f);
        fclose(f);
        if (err == ESP_ERR_NO_MEM) { table_clear(); return false; }
        // 坏文件当空表：下一次保存会重写它。/ A corrupt file loads as an empty table; the next save rewrites it.
        if (err != ESP_OK) table_clear();
    } else if (errno != ENOENT || ensure_dir() != ESP_OK) {
        // 卡不在：不当空表，免得之后的保存盖掉卡上的进度。/ No card: not an empty table, so a later save cannot
        // overwrite the card's progress.
        return false;
    }
    s_loaded = true;
    migrate();
    return s_loaded;
}

/* ---- 对外接口 / API ---- */

void book_progress_set_dir(const char* dir, int limit) {
    lock();
    snprintf(s_dir, sizeof(s_dir), "%s", dir);
    s_limit = limit > 0 ? limit : BOOK_PROGRESS_LIMIT;
    table_clear();
    s_loaded = false;
    unlock();
}

bool book_progress_load(const char* path, uint32_t size, book_progress_t* out) {
    if (!path_valid(path) || out == NULL) return false;
    lock();
    bool ok = false;
    const int i = ensure_loaded() ? table_find(path) : -1;
    if (i >= 0) {
        const uint8_t* data = s_tab[i].rec;
        ok = get32(data + 4) == size && data[14] >= 36 && data[14] <= 72 && (data[14] - 36) % 4 == 0 && data[15] <= 100;
        if (ok) {
            *out = (book_progress_t){
                .file_size = get32(data + 4), .chapter = (uint16_t)(data[8] | (data[9] << 8)),
                .byte_off = get32(data + 10), .px = data[14], .pct = data[15], .last_open_s = record_order(data),
            };
        }
    }
    unlock();
    return ok;
}

static size_t encode(uint8_t* data, const char* path, const book_progress_t* progress, uint32_t sequence) {
    memset(data, 0, HEADER_SIZE);
    memcpy(data, "RPB\x02", 4);
    put32(data + 4, progress->file_size);
    data[8] = (uint8_t)progress->chapter;
    data[9] = (uint8_t)(progress->chapter >> 8);
    put32(data + 10, progress->byte_off);
    data[14] = progress->px;
    data[15] = progress->pct;
    put32(data + 16, sequence);
    const size_t path_len = strlen(path) + 1;
    data[22] = (uint8_t)path_len;
    data[23] = (uint8_t)(path_len >> 8);
    memcpy(data + HEADER_SIZE, path, path_len);
    return HEADER_SIZE + path_len;
}

static bool progress_valid(const book_progress_t* p) {
    return p != NULL && p->px >= 36 && p->px <= 72 && (p->px - 36) % 4 == 0 && p->pct <= 100;
}

// 放进一条记录并写盘；写失败把表退回原样（被挤掉的那条也放回）。/ Put one record and write; on failure the table goes
// back as it was, evicted entry included.
static esp_err_t commit_record(const uint8_t* rec, size_t len, uint32_t seq) {
    uint8_t* copy = dup_record(rec, len);
    if (!copy) return ESP_ERR_NO_MEM;
    const int count = s_count;
    int i;
    bool evicted;
    esp_err_t err = table_slot((const char*)rec + HEADER_SIZE, &i, &evicted);
    if (err != ESP_OK) { free(copy); return err; }
    const entry_t old = s_tab[i];
    s_tab[i] = (entry_t){.rec = copy, .len = (uint16_t)len};
    err = write_table(seq, s_last);
    if (err != ESP_OK) {
        free(copy);
        s_tab[i] = old;
        s_count = count;
        return err;
    }
    free(old.rec);
    if (evicted) ESP_LOGI(TAG, "over %d books: dropped the oldest progress", s_limit);
    s_seq = seq;
    return ESP_OK;
}

esp_err_t book_progress_save(const char* path, const book_progress_t* progress) {
    if (!path_valid(path) || !progress_valid(progress)) return ESP_ERR_INVALID_ARG;
    lock();
    esp_err_t err = ensure_loaded() ? ESP_OK : ESP_ERR_INVALID_STATE;
    if (err == ESP_OK && s_seq == UINT32_MAX) err = ESP_ERR_INVALID_STATE;
    if (err == ESP_OK) {
        uint8_t data[RECORD_CAP];
        const size_t len = encode(data, path, progress, s_seq + 1);
        err = commit_record(data, len, s_seq + 1);
    }
    unlock();
    return warn_error(err);
}

// 删掉这条路径（with_last 时连匹配的 last 一起），一次写盘，不会只清一半；写失败表不变。
// Remove this path (and a matching last when with_last) in one write, never half; on failure the table is unchanged.
static esp_err_t remove_path(const char* path, bool with_last) {
    if (!ensure_loaded()) return ESP_ERR_INVALID_STATE;
    const int i = table_find(path);
    const bool drop_last = with_last && !strcmp(s_last, path);
    if (i < 0 && !drop_last) return ESP_OK;
    entry_t old = {0};
    if (i >= 0) {
        old = s_tab[i];
        s_tab[i] = s_tab[--s_count];
    }
    const esp_err_t err = write_table(s_seq, drop_last ? "" : s_last);
    if (err != ESP_OK) {
        if (i >= 0) {
            s_tab[s_count++] = s_tab[i];
            s_tab[i] = old;
        }
        return err;
    }
    free(old.rec);
    if (drop_last) s_last[0] = 0;
    return ESP_OK;
}

esp_err_t book_progress_clear(const char* path) {
    if (!path_valid(path)) return ESP_ERR_INVALID_ARG;
    lock();
    const esp_err_t err = remove_path(path, false);
    unlock();
    return warn_error(err);
}

esp_err_t book_progress_forget(const char* path) {
    if (!path_valid(path)) return ESP_ERR_INVALID_ARG;
    for (book_progress_watch_t* watch = s_watches; watch; watch = watch->next)
        if (!strcmp(watch->path, path)) atomic_store(&watch->invalidated, true);
    lock();
    const esp_err_t err = remove_path(path, true);
    unlock();
    return warn_error(err);
}

bool book_progress_last_path(char* out, size_t cap) {
    if (out == NULL || cap == 0) return false;
    out[0] = '\0';
    lock();
    const bool ok = ensure_loaded() && s_last[0] && strlen(s_last) < cap;
    if (ok) strcpy(out, s_last);
    unlock();
    return ok;
}

esp_err_t book_progress_set_last_path(const char* path) {
    if (path == NULL || strnlen(path, PATH_CAP) >= PATH_CAP) return ESP_ERR_INVALID_ARG;
    lock();
    esp_err_t err = ensure_loaded() ? ESP_OK : ESP_ERR_INVALID_STATE;
    if (err == ESP_OK && strcmp(s_last, path)) {
        err = write_table(s_seq, path);
        if (err == ESP_OK) strcpy(s_last, path);
    }
    unlock();
    return warn_error(err);
}

/* ---- Treader 扩展 / Treader extensions ---- */

esp_err_t book_progress_resize(const char* path, uint32_t old_size, uint32_t new_size) {
    if (!path_valid(path)) return ESP_ERR_INVALID_ARG;
    lock();
    esp_err_t err = ensure_loaded() ? ESP_OK : ESP_ERR_INVALID_STATE;
    const int i = err == ESP_OK ? table_find(path) : -1;
    if (i >= 0) {
        uint8_t data[RECORD_CAP];
        const size_t len = s_tab[i].len;
        memcpy(data, s_tab[i].rec, len);
        if (get32(data + 4) != old_size) err = ESP_ERR_INVALID_STATE;
        // 改文件大小，章节和章内偏移照旧；不动序号，更新不算“最近读过”。百分比按位置占全书的比例跟着重算：文件变大
        // 说明后面有新章节，最多 99%，不再显示“读完”。
        // Change the size; chapter and offset stay, and the sequence is untouched so an update is not a "recent read".
        // The percentage is rescaled as the position's share of the book: a larger file means new chapters follow, so
        // it stays at 99% at most and no longer shows "finished".
        if (err == ESP_OK) {
            put32(data + 4, new_size);
            if (new_size > old_size) {
                const uint32_t pct = data[15] > 100 ? 100 : data[15];
                const uint32_t scaled = (uint32_t)((uint64_t)pct * old_size / new_size);
                data[15] = (uint8_t)(scaled > 99 ? 99 : scaled);
            }
            err = commit_record(data, len, s_seq);
        }
    }
    unlock();
    return warn_error(err);
}

static int recent_cmp(const void* a, const void* b) {
    const book_progress_recent_t* x = a;
    const book_progress_recent_t* y = b;
    return x->order == y->order ? 0 : x->order > y->order ? -1 : 1;
}

int book_progress_recent(book_progress_recent_t* out, int max) {
    if (!out || max <= 0) return 0;
    lock();
    int count = 0;
    if (ensure_loaded()) {
        for (int i = 0; i < s_count; ++i) {
            const uint8_t* rec = s_tab[i].rec;
            if (rec[3] != 2) continue;
            book_progress_recent_t item = {
                .order = record_order(rec), .file_size = get32(rec + 4), .pct = rec[15] > 100 ? 100 : rec[15],
            };
            snprintf(item.path, sizeof(item.path), "%s", entry_path(&s_tab[i]));
            // 保留序号最大的 max 条。/ Keep the max entries with the highest sequence.
            if (count < max) out[count++] = item;
            else {
                int low = 0;
                for (int j = 1; j < count; ++j) if (out[j].order < out[low].order) low = j;
                if (item.order > out[low].order) out[low] = item;
            }
        }
    }
    unlock();
    qsort(out, (size_t)count, sizeof(out[0]), recent_cmp);
    return count;
}

esp_err_t book_progress_import(const char* path, const book_progress_t* progress) {
    if (!path_valid(path) || !progress_valid(progress)) return ESP_ERR_INVALID_ARG;
    lock();
    esp_err_t err = ensure_loaded() ? ESP_OK : ESP_ERR_INVALID_STATE;
    if (err == ESP_OK) {
        // 沿用已有记录的序号；没有记录就记 0，排在最近阅读的最后。
        // Keep the existing sequence; with no record use 0 so it sorts last in "recent".
        const int i = table_find(path);
        uint8_t data[RECORD_CAP];
        const size_t len = encode(data, path, progress, i >= 0 ? record_order(s_tab[i].rec) : 0);
        err = commit_record(data, len, s_seq);
    }
    unlock();
    return warn_error(err);
}
