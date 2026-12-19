/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：阅读统计。看书、看漫画页面开着且有动作（翻页、点屏幕）时计时，两次动作隔太久不算；按天记看书和看漫画的
 * 秒数与阅读次数，按书记总时长和读完的日子。全部存在 TF 卡 .treader/stats.bin 一个文件里，整表在 PSRAM，写临时
 * 文件再改名；没卡不记不写，换卡重读。首页和统计详情页只读汇总。
 *
 * English: Reading statistics. Time counts while the book or comic reader is open and active (page turns, taps);
 * long gaps between actions do not count. Per day it keeps book and comic seconds and the number of sessions; per
 * book the total time and the day it was finished. Everything lives in one file on the TF card, .treader/stats.bin,
 * held whole in PSRAM and rewritten through a temp file and rename; without a card nothing is recorded or written,
 * and a swapped card is reread. The home and statistics pages only read the summaries.
 *
 * 冻结：只写 TF 卡，不写 NVS 和内部 flash；日期跟设备时钟，时钟没设好时只加总时长和每本书，不记到哪一天。
 * Frozen: write only the TF card, never NVS or internal flash; dates follow the device clock, and while the clock is
 * unset only the totals and per-book time grow, never a day.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "esp_err.h"

/// 两次动作隔这么久以上就算停了，中间不计时。/ A gap this long or longer between actions counts as a stop.
#define READING_STATS_IDLE_MS (3 * 60 * 1000)
/// 按天最多留这么多天（够画一年的热力图）。/ Days kept (enough for a year's heatmap).
#define READING_STATS_DAYS 400
/// 按书最多记这么多本，满了挤掉最久没读的。/ Books kept; when full the one read longest ago goes.
#define READING_STATS_BOOKS 300
/// 一天读够这么多秒才算“读过”（连续天数用）。/ Seconds that make a day count as read (for streaks).
#define READING_STATS_DAY_MIN_S 60

typedef enum {
    READING_BOOK = 0,   ///< 看书 / Books
    READING_COMIC,      ///< 看漫画 / Comics
} reading_kind_t;

/// 首页用的汇总。/ The summary the home page shows.
typedef struct {
    uint32_t today_s;        ///< 今天的阅读秒数（书加漫画）/ Seconds read today (books and comics)
    uint32_t week_s[7];      ///< 这周一到周日每天的秒数 / Seconds for each day Monday to Sunday of this week
    int today_wday;          ///< 今天是周几：0 周一 … 6 周日 / Today: 0 Monday … 6 Sunday
    uint32_t month_s;        ///< 本月秒数 / Seconds this month
    uint16_t month_done;     ///< 本月读完几本书 / Books finished this month
    uint16_t streak;         ///< 连续阅读天数（今天没读到 1 分钟就从昨天数）/ Day streak (from yesterday if today is short)
    uint16_t best_streak;    ///< 最长连续天数 / Longest streak
    uint32_t total_book_s;   ///< 看书总秒数 / Total book seconds
    uint32_t total_comic_s;  ///< 看漫画总秒数 / Total comic seconds
    uint16_t total_done;     ///< 一共读完几本 / Books finished in all
    uint16_t days_read;      ///< 记录里读过的天数 / Days with reading on record
    bool dated;              ///< 时钟有效，按天的数字可信 / The clock is set, so the daily figures hold
} reading_summary_t;

/// 详情页按书列的一行。/ A per-book line for the details page.
typedef struct {
    const char* path;        ///< 完整路径（表里的，别存起来）/ Full path (owned by the table; do not keep)
    reading_kind_t kind;     ///< 书还是漫画 / Book or comic
    uint32_t secs;           ///< 总秒数 / Total seconds
    bool done;               ///< 读完了 / Finished
} reading_book_stat_t;

/// 看书或看漫画页上有了动作：接着上次计时，或者开始新的一次。wall 是当前时间（时钟没设好传 0）。
/// An action in the book or comic reader: continue timing or start a new session. wall is the current time (0 when
/// the clock is unset).
void reading_stats_activity(reading_kind_t kind, const char* path, int64_t now_ms, time_t wall);
/// 离开阅读、锁屏：把到这一刻的时间算上（隔太久不算），停止计时并写卡。/ Leaving the reader or locking: count the
/// time up to now (unless the gap is too long), stop timing and write the card.
void reading_stats_pause(int64_t now_ms, time_t wall);
/// 这本书读到了 100%：第一次时记下读完的日子。/ The book reached 100%: record the finishing day the first time.
void reading_stats_book_done(const char* path, time_t wall);
/// 有没写的改动就写卡。/ Write the card if there are unsaved changes.
esp_err_t reading_stats_flush(void);
/// 现在算一次汇总；卡上没有统计（没卡、读不了）返回 false，out 清零。/ Compute the summary now; false (out cleared)
/// when no statistics are available (no card, unreadable).
bool reading_stats_summary(time_t wall, reading_summary_t* out);
/// 从 first_day 天前到今天，每天的秒数写进 secs[0..n)（secs[n-1] 是今天）。/ Seconds per day from n-1 days ago to
/// today into secs[0..n) (secs[n-1] is today).
bool reading_stats_days(time_t wall, uint32_t* secs, int n);
/// 读得最久的几本，按秒数从多到少，返回条数。/ The books read longest, most seconds first; returns the count.
int reading_stats_top(reading_book_stat_t* out, int max);
/// 当前时间：时钟设好了给 time()，没设好给 0。/ The current time: time() when the clock is set, 0 otherwise.
time_t reading_stats_wall(void);
/// 卡被拔：丢掉内存表，下次用到再读。/ The card went away: drop the table and reread on next use.
void reading_stats_drop(void);

/// 主机测试用：换存放目录并丢掉内存表。/ Host tests: change the folder and drop the table.
void reading_stats_set_dir(const char* dir);
