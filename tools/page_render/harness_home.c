/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 中文：阅读首页的渲染测试：正常（书和漫画混排）、没书没卡、时钟没设好、只有一本书。/ English: Render bench for the reading home:
 * normal (books and a comic mixed), no books and no card, clock unset, and a single book.
 * 冻结：只在电脑上跑。/ Frozen: host-only.
 */
#include "app_tr_home.c"   // 按 -I 找：当前源码或 SRC_ROOT / Found via -I: current sources or SRC_ROOT
#include "page_render.h"

const char* hr_page = "home";

static bool s_mock_time = true;
bool tr_time_valid(void) { return s_mock_time; }

static void set_book(int i, const char* path, int pct) {
    snprintf(s_recent[i].path, sizeof(s_recent[i].path), "%s", path);
    s_recent[i].pct = (uint8_t)pct;
}

static void shot(const char* name) {
    app_ctx_t ctx = {.fb = hr_fb};
    render(&ctx, hr_fb);
    hr_shot(name);
}

void hr_scenes(void) {
    hr_allow_fit();
    set_book(0, "/sdcard/books/白夜行.epub", 68);
    set_book(1, "/sdcard/books/挪威的森林.epub", 100);
    set_book(2, "/sdcard/comics/海边的小镇/第03话.cbz", 40);   // 漫画和书混排 / A comic mixed in with books
    s_recent[2].comic = true;
    set_book(3, "/sdcard/books/第七天.epub", 12);
    set_book(4, "/sdcard/books/text:活着.txt", 90);
    s_recent_n = 5;
    s_has_stats = true;
    s_sum = (reading_summary_t){
        .today_s = 42 * 60, .week_s = {18 * 60, 33 * 60, 11 * 60, 43 * 60, 24 * 60, 42 * 60, 0},
        .today_wday = 5, .month_s = 9 * 3600 + 1800, .month_done = 3, .streak = 6, .best_streak = 14,
        .dated = true,
    };
    shot("normal");
    s_recent_n = 2;
    shot("two_books");
    s_recent_n = 0;
    s_has_stats = false;
    shot("empty");
    s_mock_time = false;
    s_recent_n = 1;
    s_has_stats = true;
    s_sum.dated = false;
    shot("no_clock");
    s_mock_time = true;
}
