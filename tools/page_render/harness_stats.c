/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 中文：阅读统计详情页的渲染测试：有一年的记录、刚开始用、没卡。/ English: Render bench for the reading statistics
 * page: a year of records, just started, and no card.
 * 冻结：只在电脑上跑。/ Frozen: host-only.
 */
#include "app_tr_stats.c"   // 按 -I 找：当前源码或 SRC_ROOT / Found via -I: current sources or SRC_ROOT
#include "page_render.h"

const char* hr_page = "stats";

static void shot(const char* name) {
    app_ctx_t ctx = {.fb = hr_fb};
    hr_no_bar_check();
    render(&ctx, hr_fb);
    hr_shot(name);
}

static void top(int i, const char* path, reading_kind_t kind, uint32_t secs, bool done) {
    s_top[i] = (reading_book_stat_t){path, kind, secs, done};
}

void hr_scenes(void) {
    hr_allow_fit();
    s_ok = s_days_ok = true;
    s_sum = (reading_summary_t){
        .total_book_s = 182 * 3600 + 20 * 60, .total_comic_s = 31 * 3600 + 5 * 60, .total_done = 27,
        .days_read = 241, .best_streak = 38, .today_wday = 5, .dated = true,
    };
    s_pad = 1;
    // 伪随机的一年：周末读得多，有几段没读。/ A pseudo-random year: more at weekends, a few gaps.
    uint32_t seed = 7;
    for (int i = 0; i < DAYS - s_pad; i++) {
        seed = seed * 1103515245u + 12345u;
        const int r = (seed >> 16) % 100, wd = i % 7;
        s_days[i] = (i / 7) % 11 == 3 ? 0 : r < 25 ? 0 : (uint32_t)(r * (wd >= 5 ? 50 : 25));
    }
    top(0, "/sdcard/books/白夜行.epub", READING_BOOK, 14 * 3600 + 12 * 60, true);
    top(1, "/sdcard/comics/海贼王/第一卷.cbz", READING_COMIC, 9 * 3600 + 40 * 60, false);
    top(2, "/sdcard/books/挪威的森林.epub", READING_BOOK, 8 * 3600 + 3 * 60, true);
    top(3, "/sdcard/books/The Old Man and the Sea.epub", READING_BOOK, 3 * 3600 + 51 * 60, true);
    top(4, "/sdcard/books/局外人.txt", READING_BOOK, 2 * 3600, false);
    top(5, "/sdcard/books/第七天.epub", READING_BOOK, 47 * 60, false);
    s_top_n = 6;
    shot("year");
    memset(s_days, 0, sizeof(s_days));
    s_days[DAYS - s_pad - 1] = 20 * 60;
    s_sum = (reading_summary_t){.total_book_s = 20 * 60, .days_read = 1, .best_streak = 1, .dated = true};
    s_top_n = 1;
    s_top[0].secs = 20 * 60;
    s_top[0].done = false;
    shot("first_day");
    s_ok = s_days_ok = false;
    s_sum = (reading_summary_t){0};
    s_top_n = 0;
    shot("no_card");
}
