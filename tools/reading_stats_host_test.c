/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 阅读统计测试：计时与停顿、新的一次、换书、漫画分开、时钟没设好、写卡再读、本周本月和连续天数、读完、没卡、
 * 换卡、断电留下的临时文件、截断文件、按书排序、天数上限。
 * Reading statistics tests: timing and gaps, new sessions, switching books, comics apart, an unset clock, write and
 * reread, week, month and streaks, finishing, no card, card swap, a temp file left by a power cut, a truncated file,
 * per-book ranking and the day limit.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "reading_stats.h"

static uint32_t s_gen = 1;
uint32_t read_pico_sd_generation(void) { return s_gen; }

static char s_dir[64];

// 2026-12-20（周日）中午，UTC。/ 2026-12-20 (a Sunday) at noon, UTC.
#define NOON ((time_t)1797768000)
#define DAY_S 86400
#define MIN_MS (60 * 1000)

static void fresh(void) {
    char cmd[300];
    snprintf(cmd, sizeof(cmd), "rm -rf %s && mkdir -p %s", s_dir, s_dir);
    assert(system(cmd) == 0);
    reading_stats_set_dir(s_dir);
}

// 在 wall 那天读 minutes 分钟：每分钟翻一页，最后离开。/ Read for minutes on wall's day: a turn each minute, then
// leave.
static void read_for(reading_kind_t kind, const char* path, time_t wall, int minutes) {
    static int64_t clock_ms = 1000000;
    clock_ms += 10 * MIN_MS;
    for (int i = 0; i <= minutes; ++i) reading_stats_activity(kind, path, clock_ms + (int64_t)i * MIN_MS, wall);
    reading_stats_pause(clock_ms + (int64_t)minutes * MIN_MS, wall);
    clock_ms += (int64_t)minutes * MIN_MS;
}

static void test_timing(void) {
    fresh();
    reading_summary_t s;
    reading_stats_activity(READING_BOOK, "/sdcard/books/a.txt", 0, NOON);
    reading_stats_activity(READING_BOOK, "/sdcard/books/a.txt", MIN_MS, NOON);
    reading_stats_pause(2 * MIN_MS + 500, NOON);
    assert(reading_stats_summary(NOON, &s));
    assert(s.today_s == 120 && s.total_book_s == 120 && s.total_comic_s == 0);
    // 隔了超过 3 分钟：中间不算，算新的一次。/ Over 3 minutes apart: the gap does not count and a new session starts.
    reading_stats_activity(READING_BOOK, "/sdcard/books/a.txt", 10 * MIN_MS, NOON);
    reading_stats_activity(READING_BOOK, "/sdcard/books/a.txt", 14 * MIN_MS, NOON);
    reading_stats_pause(15 * MIN_MS, NOON);
    assert(reading_stats_summary(NOON, &s) && s.today_s == 180);
    // 停了以后再离开不重复算。/ Leaving again after a stop adds nothing.
    reading_stats_pause(16 * MIN_MS, NOON);
    assert(reading_stats_summary(NOON, &s) && s.today_s == 180);
    // 停太久才离开：最后一段不算。/ Leaving after too long: the last stretch does not count.
    reading_stats_activity(READING_BOOK, "/sdcard/books/a.txt", 20 * MIN_MS, NOON);
    reading_stats_pause(30 * MIN_MS, NOON);
    assert(reading_stats_summary(NOON, &s) && s.today_s == 180);
}

static void test_switch_and_comics(void) {
    fresh();
    // 换书时前一段算给前一本。/ On a switch the stretch before goes to the previous book.
    reading_stats_activity(READING_BOOK, "/sdcard/books/a.txt", 0, NOON);
    reading_stats_activity(READING_BOOK, "/sdcard/books/b.epub", 2 * MIN_MS, NOON);
    reading_stats_activity(READING_COMIC, "/sdcard/comics/c.cbz", 3 * MIN_MS, NOON);
    reading_stats_pause(5 * MIN_MS, NOON);
    reading_summary_t s;
    assert(reading_stats_summary(NOON, &s));
    assert(s.total_book_s == 180 && s.total_comic_s == 120 && s.today_s == 300);
    reading_book_stat_t top[4];
    const int n = reading_stats_top(top, 4);
    assert(n == 3);
    assert(!strcmp(top[0].path, "/sdcard/books/a.txt") && top[0].secs == 120);
    assert(top[1].secs == 120 && top[2].secs == 60 && !strcmp(top[2].path, "/sdcard/books/b.epub"));
    assert(top[1].kind == READING_COMIC);
    // 只要前两本。/ Only the first two.
    assert(reading_stats_top(top, 2) == 2 && top[0].secs == 120 && top[1].secs == 120);
}

static void test_undated(void) {
    fresh();
    read_for(READING_BOOK, "/sdcard/books/a.txt", 0, 5);
    reading_summary_t s;
    assert(reading_stats_summary(0, &s) && !s.dated && s.total_book_s == 300 && s.today_s == 0);
    assert(reading_stats_summary(NOON, &s) && s.dated && s.today_s == 0 && s.days_read == 0);
}

static void test_persist_and_summary(void) {
    fresh();
    // 周一到周六各读一些，周三只读 30 秒（不算读过），今天（周日）读 20 分钟。
    // Monday to Saturday some reading, Wednesday only 30 seconds (not a read day), today (Sunday) 20 minutes.
    const int mins[7] = {10, 5, 0, 15, 8, 12, 20};
    for (int i = 0; i < 7; ++i) {
        const time_t wall = NOON - (time_t)(6 - i) * DAY_S;
        if (mins[i]) read_for(READING_BOOK, "/sdcard/books/a.txt", wall, mins[i]);
    }
    reading_stats_activity(READING_BOOK, "/sdcard/books/a.txt", 900000000, NOON - 4 * DAY_S);
    reading_stats_activity(READING_BOOK, "/sdcard/books/a.txt", 900030000, NOON - 4 * DAY_S);
    reading_stats_pause(900030000, NOON - 4 * DAY_S);
    reading_stats_book_done("/sdcard/books/a.txt", NOON);
    reading_stats_book_done("/sdcard/books/a.txt", NOON);   // 第二次不重复算 / Not counted twice
    reading_stats_book_done("/sdcard/books/old.txt", NOON - 40 * DAY_S);   // 上个月 / Last month
    // 重新从卡上读。/ Reread from the card.
    reading_stats_drop();
    reading_summary_t s;
    assert(reading_stats_summary(NOON, &s));
    assert(s.today_wday == 6 && s.today_s == 1200);
    assert(s.week_s[0] == 600 && s.week_s[2] == 30 && s.week_s[6] == 1200);
    assert(s.streak == 4 && s.best_streak == 4 && s.days_read == 6);
    assert(s.month_done == 1 && s.total_done == 2);
    assert(s.month_s == (10 + 5 + 15 + 8 + 12 + 20) * 60 + 30);
    // 今天还没读够：连续天数从昨天数。/ Today still short: the streak counts from yesterday.
    assert(reading_stats_summary(NOON + DAY_S, &s) && s.streak == 4 && s.today_s == 0);
    assert(reading_stats_summary(NOON + 2 * DAY_S, &s) && s.streak == 0 && s.best_streak == 4);
    uint32_t days[7];
    assert(reading_stats_days(NOON, days, 7));
    assert(days[6] == 1200 && days[0] == 600 && days[2] == 30);
}

static void test_no_card_and_swap(void) {
    fresh();
    read_for(READING_BOOK, "/sdcard/books/a.txt", NOON, 3);
    // 卡不在：读不到也不写。/ No card: nothing loads or saves.
    char gone[300];
    snprintf(gone, sizeof(gone), "%s/missing/dir", s_dir);
    reading_stats_set_dir(gone);
    reading_summary_t s;
    assert(!reading_stats_summary(NOON, &s));
    read_for(READING_BOOK, "/sdcard/books/a.txt", NOON, 3);
    struct stat st;
    assert(stat(gone, &st) != 0);
    // 回到原来的卡：数字还在。/ Back to the first card: the figures remain.
    reading_stats_set_dir(s_dir);
    assert(reading_stats_summary(NOON, &s) && s.today_s == 180);
    // 换卡（挂载代数变了）：重读卡上的文件。/ Card swapped (new mount generation): the card's file is reread.
    char path[300];
    snprintf(path, sizeof(path), "%s/stats.bin", s_dir);
    assert(remove(path) == 0);
    ++s_gen;
    assert(reading_stats_summary(NOON, &s) && s.today_s == 0);
}

static void test_temp_and_truncation(void) {
    fresh();
    read_for(READING_BOOK, "/sdcard/books/a.txt", NOON, 3);
    read_for(READING_BOOK, "/sdcard/books/b.txt", NOON, 2);
    char path[300], tmp[300];
    snprintf(path, sizeof(path), "%s/stats.bin", s_dir);
    snprintf(tmp, sizeof(tmp), "%s/stats.bin.tmp", s_dir);
    // 断电：主文件没了，临时文件还在。/ Power cut: the main file gone, the temp left.
    assert(rename(path, tmp) == 0);
    reading_stats_drop();
    reading_summary_t s;
    assert(reading_stats_summary(NOON, &s) && s.today_s == 300);
    // 截掉最后一本书的一半：前面的照样读出来。/ Cut the last book in half: the rest still loads.
    struct stat st;
    assert(stat(path, &st) == 0);
    assert(truncate(path, st.st_size - 5) == 0);
    reading_stats_drop();
    reading_book_stat_t top[4];
    assert(reading_stats_summary(NOON, &s) && s.today_s == 300 && s.total_book_s == 300);
    assert(reading_stats_top(top, 4) == 1);
    // 坏文件头：当空表，下次写会盖掉。/ A bad header loads as empty and the next write replaces it.
    FILE* f = fopen(path, "wb");
    fputs("garbage", f);
    fclose(f);
    reading_stats_drop();
    assert(reading_stats_summary(NOON, &s) && s.total_book_s == 0);
}

static void test_day_limit(void) {
    fresh();
    for (int i = READING_STATS_DAYS + 10; i >= 0; --i) read_for(READING_BOOK, "/sdcard/books/a.txt", NOON - (time_t)i * DAY_S, 1);
    reading_summary_t s;
    reading_stats_drop();
    assert(reading_stats_summary(NOON, &s));
    assert(s.days_read == READING_STATS_DAYS);
    assert(s.total_book_s == (READING_STATS_DAYS + 11) * 60u);
    assert(s.streak == READING_STATS_DAYS && s.best_streak >= READING_STATS_DAYS);
}

int main(void) {
    setenv("TZ", "UTC", 1);
    tzset();
    snprintf(s_dir, sizeof(s_dir), "build/reading-stats-test");
    test_timing();
    test_switch_and_comics();
    test_undated();
    test_persist_and_summary();
    test_no_card_and_swap();
    test_temp_and_truncation();
    test_day_limit();
    printf("reading stats: timing, gaps, switching, comics, unset clock, reread, week, month, streaks, finishing, no card, swap, temp file, truncation, ranking, day limit passed\n");
    return 0;
}
