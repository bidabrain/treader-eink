/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：阅读统计，见 reading_stats.h。文件 .treader/stats.bin（小端）：32 字节头（"RPST"、版本 1、看书和看漫画总
 * 秒数、最长连续天数、天数、书数、书的序号），然后每天 12 字节（日子、次数、看书秒数、看漫画秒数，日子是 2020-01-01
 * 起的天数，从小到大），再是每本书（种类、读完、读完的日子、最后读的日子、路径长度、秒数、序号、路径）。
 *
 * English: Reading statistics, see reading_stats.h. The file .treader/stats.bin (little-endian): a 32-byte header
 * ("RPST", version 1, total book and comic seconds, longest streak, day count, book count, book sequence), then 12
 * bytes a day (day, sessions, book seconds, comic seconds; the day counts from 2020-01-01, ascending), then each book
 * (kind, finished, finishing day, last day, path length, seconds, sequence, path).
 *
 * 冻结：卡不在时不当空表，绝不用空表盖掉卡上的统计；写失败卡上旧文件不变。
 * Frozen: a missing card is not an empty table, so an empty table never overwrites the card's statistics; a failed
 * write leaves the old file on the card.
 */
#include "reading_stats.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "read_pico_sd.h"
#ifdef ESP_PLATFORM
#include "tr_time.h"
#endif

#define PATH_CAP 288
#define HEAD_SIZE 32
#define DAY_SIZE 12
#define BOOK_HEAD 18
// 2020-01-01 是 1970-01-01 起的第 18262 天。/ 2020-01-01 is day 18262 since 1970-01-01.
#define EPOCH_2020 18262
// 没写进卡的阅读攒到这么多秒就写一次。/ Write once this many unsaved seconds have built up.
#define FLUSH_EVERY_S 600
#define PSRAM_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)

static const char* TAG = "reading_stats";

typedef struct {
    uint16_t day, sessions;
    uint32_t book_s, comic_s;
} day_t;

typedef struct {
    uint8_t kind, done;
    uint16_t done_day, last_day;
    uint32_t secs, order;
    char path[PATH_CAP];
} book_t;

static char s_dir[160] = "/sdcard/.treader";
static day_t* s_days;
static book_t* s_books;
static int s_nd, s_nb;
static uint32_t s_total[2], s_order;
static uint16_t s_best;
static bool s_loaded, s_dirty;
static uint32_t s_gen;

// 正在计时的那一次。/ The session being timed.
static bool s_active;
static reading_kind_t s_kind;
static char s_cur[PATH_CAP];
static int64_t s_last_ms;
static uint32_t s_rem_ms, s_unsaved_s;

/* ---- 日子 / Days ---- */

// 公历日期到 1970-01-01 起的天数（Howard Hinnant 的算法）。/ Civil date to days since 1970-01-01 (Howard Hinnant).
static long days_from_civil(int y, int m, int d) {
    y -= m <= 2;
    const long era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153 * (unsigned)(m + (m > 2 ? -3 : 9)) + 2) / 5 + (unsigned)d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (long)doe - 719468;
}

// 当地日期的 2020 起天数；没有时间或早于 2020 返回 -1。/ Local date as days since 2020; -1 without a time or
// before 2020.
static int day_of(time_t wall, struct tm* tm_out) {
    if (wall <= 0) return -1;
    struct tm tm;
    if (!localtime_r(&wall, &tm)) return -1;
    if (tm_out) *tm_out = tm;
    const long d = days_from_civil(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday) - EPOCH_2020;
    return d >= 0 && d < 65535 ? (int)d : -1;
}

// 2020 起天数是周几：0 周一 … 6 周日（2020-01-01 是周三）。/ Weekday of a 2020-based day: 0 Monday … 6 Sunday
// (2020-01-01 was a Wednesday).
static int weekday(int day) { return (day + 2) % 7; }

static int day_find(int day) {
    int lo = 0, hi = s_nd - 1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        if (s_days[mid].day == day) return mid;
        if (s_days[mid].day < day) lo = mid + 1;
        else hi = mid - 1;
    }
    return -lo - 1;
}

static uint32_t day_secs(int day) {
    const int i = day >= 0 ? day_find(day) : -1;
    return i >= 0 ? s_days[i].book_s + s_days[i].comic_s : 0;
}

// 找到或插入这一天；满了挤掉最早的，比最早的还早就不记。/ Find or insert the day; when full drop the oldest, and
// a day older than the oldest is not kept.
static day_t* day_slot(int day) {
    int i = day_find(day);
    if (i >= 0) return &s_days[i];
    i = -i - 1;
    if (s_nd == READING_STATS_DAYS) {
        if (i == 0) return NULL;
        memmove(&s_days[0], &s_days[1], sizeof(day_t) * (size_t)(READING_STATS_DAYS - 1));
        --s_nd;
        --i;
    }
    memmove(&s_days[i + 1], &s_days[i], sizeof(day_t) * (size_t)(s_nd - i));
    s_days[i] = (day_t){.day = (uint16_t)day};
    ++s_nd;
    return &s_days[i];
}

/* ---- 书 / Books ---- */

static book_t* book_find(const char* path) {
    for (int i = 0; i < s_nb; ++i)
        if (!strcmp(s_books[i].path, path)) return &s_books[i];
    return NULL;
}

// 找到或加上这本；满了挤掉序号最小（最久没读）的。/ Find or add the book; when full evict the lowest sequence
// (read longest ago).
static book_t* book_slot(const char* path, reading_kind_t kind) {
    if (!path || !path[0] || strlen(path) >= PATH_CAP) return NULL;
    book_t* b = book_find(path);
    if (b) return b;
    if (s_nb == READING_STATS_BOOKS) {
        int old = 0;
        for (int i = 1; i < s_nb; ++i)
            if (s_books[i].order < s_books[old].order) old = i;
        b = &s_books[old];
    } else {
        b = &s_books[s_nb++];
    }
    memset(b, 0, sizeof(*b));
    b->kind = (uint8_t)kind;
    snprintf(b->path, sizeof(b->path), "%s", path);
    return b;
}

/* ---- 文件 / File ---- */

static uint16_t get16(const uint8_t* p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t get32(const uint8_t* p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void put16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = (uint8_t)(v >> (8 * i)); }

static void file_name(char* out, size_t cap, const char* suffix) { snprintf(out, cap, "%s/stats.bin%s", s_dir, suffix); }

static void table_clear(void) {
    s_nd = s_nb = 0;
    s_total[0] = s_total[1] = s_order = 0;
    s_best = 0;
    s_dirty = false;
}

static bool table_alloc(void) {
    if (!s_days) s_days = heap_caps_calloc(READING_STATS_DAYS, sizeof(day_t), PSRAM_CAPS);
    if (!s_books) s_books = heap_caps_calloc(READING_STATS_BOOKS, sizeof(book_t), PSRAM_CAPS);
    return s_days && s_books;
}

// 读文件；坏了或截断的部分不要，读到的留下。/ Read the file; drop a corrupt or truncated part and keep the rest.
static void parse_file(FILE* f) {
    uint8_t head[HEAD_SIZE];
    if (fread(head, 1, sizeof(head), f) != sizeof(head) || memcmp(head, "RPST\x01", 5) != 0) return;
    s_total[READING_BOOK] = get32(head + 8);
    s_total[READING_COMIC] = get32(head + 12);
    s_best = get16(head + 16);
    const int nd = get16(head + 18), nb = get16(head + 20);
    s_order = get32(head + 24);
    uint8_t rec[DAY_SIZE];
    for (int i = 0; i < nd && fread(rec, 1, DAY_SIZE, f) == DAY_SIZE; ++i) {
        const int day = get16(rec);
        if (s_nd && day <= s_days[s_nd - 1].day) continue;   // 必须从小到大 / Must ascend
        if (s_nd == READING_STATS_DAYS) break;
        s_days[s_nd++] = (day_t){(uint16_t)day, get16(rec + 2), get32(rec + 4), get32(rec + 8)};
    }
    uint8_t bh[BOOK_HEAD];
    for (int i = 0; i < nb && s_nb < READING_STATS_BOOKS && fread(bh, 1, BOOK_HEAD, f) == BOOK_HEAD; ++i) {
        const size_t len = get16(bh + 6);
        if (!len || len >= PATH_CAP) break;
        book_t* b = &s_books[s_nb];
        memset(b, 0, sizeof(*b));
        if (fread(b->path, 1, len, f) != len) break;
        b->path[len] = 0;
        b->kind = bh[0] ? READING_COMIC : READING_BOOK;
        b->done = bh[1] != 0;
        b->done_day = get16(bh + 2);
        b->last_day = get16(bh + 4);
        b->secs = get32(bh + 8);
        b->order = get32(bh + 12);
        if (b->order > s_order) s_order = b->order;
        if (!book_find(b->path)) ++s_nb;
    }
}

static bool ensure_dir(void) {
    if (mkdir(s_dir, 0775) == 0 || errno == EEXIST) return true;
    struct stat st;
    return stat(s_dir, &st) == 0 && S_ISDIR(st.st_mode);
}

static bool ensure_loaded(void) {
    const uint32_t gen = read_pico_sd_generation();
    if (s_loaded && gen == s_gen) return true;
    s_active = false;
    s_loaded = false;
    s_gen = gen;
    table_clear();
    if (!table_alloc()) return false;
    char path[sizeof(s_dir) + 24], tmp[sizeof(s_dir) + 24];
    file_name(path, sizeof(path), "");
    file_name(tmp, sizeof(tmp), ".tmp");
    FILE* f = fopen(path, "rb");
    // 上次写到一半断电：主文件没了、临时文件还在。/ Power cut mid-write: the main file is gone, the temp survived.
    if (!f && rename(tmp, path) == 0) f = fopen(path, "rb");
    if (f) {
        parse_file(f);
        fclose(f);
    } else if (errno != ENOENT || !ensure_dir()) {
        // 卡不在：不当空表。/ No card: not an empty table.
        return false;
    }
    s_loaded = true;
    return true;
}

static bool write_file(void) {
    if (!ensure_dir()) return false;
    char path[sizeof(s_dir) + 24], tmp[sizeof(s_dir) + 24];
    file_name(path, sizeof(path), "");
    file_name(tmp, sizeof(tmp), ".tmp");
    FILE* f = fopen(tmp, "wb");
    if (!f) return false;
    uint8_t head[HEAD_SIZE] = {'R', 'P', 'S', 'T', 1};
    put32(head + 8, s_total[READING_BOOK]);
    put32(head + 12, s_total[READING_COMIC]);
    put16(head + 16, s_best);
    put16(head + 18, (uint16_t)s_nd);
    put16(head + 20, (uint16_t)s_nb);
    put32(head + 24, s_order);
    bool ok = fwrite(head, 1, sizeof(head), f) == sizeof(head);
    for (int i = 0; ok && i < s_nd; ++i) {
        uint8_t rec[DAY_SIZE];
        put16(rec, s_days[i].day);
        put16(rec + 2, s_days[i].sessions);
        put32(rec + 4, s_days[i].book_s);
        put32(rec + 8, s_days[i].comic_s);
        ok = fwrite(rec, 1, DAY_SIZE, f) == DAY_SIZE;
    }
    for (int i = 0; ok && i < s_nb; ++i) {
        const book_t* b = &s_books[i];
        const size_t len = strlen(b->path);
        uint8_t bh[BOOK_HEAD] = {b->kind, b->done};
        put16(bh + 2, b->done_day);
        put16(bh + 4, b->last_day);
        put16(bh + 6, (uint16_t)len);
        put32(bh + 8, b->secs);
        put32(bh + 12, b->order);
        ok = fwrite(bh, 1, BOOK_HEAD, f) == BOOK_HEAD && fwrite(b->path, 1, len, f) == len;
    }
    ok = fclose(f) == 0 && ok;
    if (ok) {
        remove(path);
        ok = rename(tmp, path) == 0;
    }
    if (!ok) remove(tmp);
    return ok;
}

/* ---- 计时 / Timing ---- */

static void add_time(uint32_t ms, time_t wall) {
    s_rem_ms += ms;
    const uint32_t secs = s_rem_ms / 1000;
    s_rem_ms %= 1000;
    if (!secs) return;
    s_total[s_kind] += secs;
    book_t* b = book_slot(s_cur, s_kind);
    const int day = day_of(wall, NULL);
    if (b) {
        b->secs += secs;
        b->order = ++s_order;
        if (day >= 0) b->last_day = (uint16_t)day;
    }
    day_t* d = day >= 0 ? day_slot(day) : NULL;
    if (d) {
        if (s_kind == READING_COMIC) d->comic_s += secs;
        else d->book_s += secs;
    }
    s_unsaved_s += secs;
    s_dirty = true;
}

void reading_stats_activity(reading_kind_t kind, const char* path, int64_t now_ms, time_t wall) {
    if (!path || !path[0] || !ensure_loaded()) { s_active = false; return; }
    const int64_t gap = now_ms - s_last_ms;
    const bool going = s_active && gap >= 0 && gap < READING_STATS_IDLE_MS;
    if (going) add_time((uint32_t)gap, wall);
    else s_rem_ms = 0;
    if (!going) {
        const int day = day_of(wall, NULL);
        day_t* d = day >= 0 ? day_slot(day) : NULL;
        if (d) { ++d->sessions; s_dirty = true; }
    }
    s_kind = kind;
    snprintf(s_cur, sizeof(s_cur), "%s", path);
    s_active = true;
    s_last_ms = now_ms;
    if (s_unsaved_s >= FLUSH_EVERY_S) reading_stats_flush();
}

void reading_stats_pause(int64_t now_ms, time_t wall) {
    if (!s_active) return;
    s_active = false;
    const int64_t gap = now_ms - s_last_ms;
    if (s_loaded && gap >= 0 && gap < READING_STATS_IDLE_MS) add_time((uint32_t)gap, wall);
    s_rem_ms = 0;
    reading_stats_flush();
}

void reading_stats_book_done(const char* path, time_t wall) {
    if (!ensure_loaded()) return;
    book_t* b = book_slot(path, READING_BOOK);
    if (!b || b->done) return;
    b->done = 1;
    const int day = day_of(wall, NULL);
    b->done_day = day >= 0 ? (uint16_t)day : 0;
    if (!b->order) b->order = ++s_order;
    s_dirty = true;
    reading_stats_flush();
}

esp_err_t reading_stats_flush(void) {
    if (!s_dirty) return ESP_OK;
    if (!s_loaded || read_pico_sd_generation() != s_gen) return ESP_ERR_INVALID_STATE;
    if (!write_file()) {
        ESP_LOGW(TAG, "write %s/stats.bin failed", s_dir);
        return ESP_FAIL;
    }
    s_dirty = false;
    s_unsaved_s = 0;
    return ESP_OK;
}

/* ---- 汇总 / Summaries ---- */

// 记录里最长的连续天数。/ The longest run of read days on record.
static uint16_t longest_run(void) {
    uint16_t best = 0, run = 0;
    int prev = -2;
    for (int i = 0; i < s_nd; ++i) {
        if (s_days[i].book_s + s_days[i].comic_s < READING_STATS_DAY_MIN_S) { run = 0; prev = -2; continue; }
        run = s_days[i].day == prev + 1 ? run + 1 : 1;
        prev = s_days[i].day;
        if (run > best) best = run;
    }
    return best;
}

bool reading_stats_summary(time_t wall, reading_summary_t* out) {
    memset(out, 0, sizeof(*out));
    if (!ensure_loaded()) return false;
    out->total_book_s = s_total[READING_BOOK];
    out->total_comic_s = s_total[READING_COMIC];
    for (int i = 0; i < s_nb; ++i) out->total_done += s_books[i].done;
    for (int i = 0; i < s_nd; ++i) out->days_read += s_days[i].book_s + s_days[i].comic_s >= READING_STATS_DAY_MIN_S;
    const uint16_t run = longest_run();
    if (run > s_best) { s_best = run; s_dirty = true; }
    out->best_streak = s_best;
    struct tm tm;
    const int today = day_of(wall, &tm);
    if (today < 0) return true;
    out->dated = true;
    out->today_s = day_secs(today);
    out->today_wday = weekday(today);
    const int monday = today - out->today_wday;
    for (int i = 0; i < 7; ++i) out->week_s[i] = monday + i <= today ? day_secs(monday + i) : 0;
    const int first = (int)(days_from_civil(tm.tm_year + 1900, tm.tm_mon + 1, 1) - EPOCH_2020);
    for (int i = 0; i < s_nd; ++i)
        if (s_days[i].day >= first && s_days[i].day <= today) out->month_s += s_days[i].book_s + s_days[i].comic_s;
    for (int i = 0; i < s_nb; ++i)
        if (s_books[i].done && s_books[i].done_day >= first && s_books[i].done_day <= today) ++out->month_done;
    int d = day_secs(today) >= READING_STATS_DAY_MIN_S ? today : today - 1;
    while (d >= 0 && day_secs(d) >= READING_STATS_DAY_MIN_S) { ++out->streak; --d; }
    if (out->streak > out->best_streak) out->best_streak = out->streak;
    return true;
}

bool reading_stats_days(time_t wall, uint32_t* secs, int n) {
    memset(secs, 0, sizeof(*secs) * (size_t)n);
    const int today = day_of(wall, NULL);
    if (today < 0 || !ensure_loaded()) return false;
    for (int i = 0; i < n; ++i) secs[i] = day_secs(today - (n - 1 - i));
    return true;
}

int reading_stats_top(reading_book_stat_t* out, int max) {
    if (!ensure_loaded()) return 0;
    int n = 0;
    for (int i = 0; i < s_nb; ++i) {
        const book_t* b = &s_books[i];
        if (!b->secs) continue;
        int at = n < max ? n++ : max;
        while (at > 0 && out[at - 1].secs < b->secs) {
            if (at < max) out[at] = out[at - 1];
            --at;
        }
        if (at < max) out[at] = (reading_book_stat_t){b->path, (reading_kind_t)b->kind, b->secs, b->done != 0};
    }
    return n;
}

time_t reading_stats_wall(void) {
#ifdef ESP_PLATFORM
    return tr_time_valid() ? time(NULL) : 0;
#else
    return time(NULL);
#endif
}

void reading_stats_drop(void) {
    s_active = false;
    s_loaded = false;
    table_clear();
}

void reading_stats_set_dir(const char* dir) {
    snprintf(s_dir, sizeof(s_dir), "%s", dir);
    reading_stats_drop();
}
