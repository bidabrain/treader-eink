/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：阅读首页（底栏第一格“阅读”，开机、中键回到这里）。从上到下：大号时钟和这一周的星期、继续阅读卡片、阅读
 * 统计（今天、连续天数、本月时长、本月读完，加这周七天的柱子）、最近读过的几本封面。继续阅读和最近阅读里书和漫画
 * 按打开的先后混排（recent_reads），漫画封面是第一张图。点继续阅读或封面打开那本书或那一话，点统计进统计详情页。
 * 时钟每分钟只刷时钟那一块；统计在进页和换天时重算。
 *
 * English: The reading home (the first tab, "Reading"; boot and the home key come here). Top to bottom: a large
 * clock with this week's weekdays, the continue-reading card, reading statistics (today, the day streak, this month's
 * time, books finished this month, and bars for the seven days of this week), and covers of a few recent books.
 * Continue reading and the recent covers mix books and comics in the order they were opened (recent_reads); a comic's
 * cover is its first image. Tapping the continue card or a cover opens that book or episode; tapping the statistics opens the details page. The clock
 * updates only its own area each minute; the statistics are recomputed on entry and when the day changes.
 *
 * 冻结：页面只读进度和统计，不写卡；时钟不显示秒（墨水屏每秒刷会闪也费电）。
 * Frozen: the page only reads progress and statistics and never writes the card; the clock shows no seconds (a
 * per-second e-ink refresh flickers and costs power).
 */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

#include "app.h"
#include "esp_heap_caps.h"
#include "book_cover.h"
#include "book_format.h"
#include "book_progress.h"
#include "comic_store.h"
#include "recent_reads.h"
#include "reading_stats.h"
#include "tr_i18n.h"
#include "tr_nav.h"
#include "tr_time.h"
#include "tr_ui.h"
#include "ttf_font.h"
#include "ui_kit.h"

extern const app_desc_t app_tr_stats;

#define RECENT_MAX 4
#define HEAD_Y TR_S(66)
#define RULE_Y (HEAD_Y + TR_S(40))
#define CLOCK_Y (RULE_Y + TR_S(8))
#define WEEK_ROW TR_S(28)
#define WEEK_PX TR_S(21)
#define CARD_RADIUS TR_S(28)

static const char* const WEEKDAYS[7] = {N_("周一"), N_("周二"), N_("周三"), N_("周四"), N_("周五"), N_("周六"), N_("周日")};

// 首页上的一项：书或漫画的一话。/ One item on the home page: a book or a comic episode.
typedef struct {
    char path[RECENT_READS_PATH_MAX];
    uint8_t pct;
    bool comic;
} home_item_t;

static home_item_t s_recent[RECENT_MAX + 1];
static int s_recent_n;
static reading_summary_t s_sum;
static bool s_has_stats;
static int s_shown_min = -1, s_shown_day = -1;

// 这次排版算出来的各块位置，点按和局部刷新共用。/ Block positions from this layout, shared by taps and area updates.
static EpdRect s_clock_rect, s_cont_rect, s_stats_rect, s_all_rect;
static EpdRect s_cover_rect[RECENT_MAX];
static int s_cover_n;

/* ---- 数据 / Data ---- */

static bool local_now(struct tm* tm) {
    if (!tr_time_valid()) return false;
    const time_t now = time(NULL);
    return localtime_r(&now, tm) != NULL;
}

static bool item_listed(const char* path) {
    for (int i = 0; i < s_recent_n; i++)
        if (!strcmp(s_recent[i].path, path)) return true;
    return false;
}

// 书的进度百分比从书库的最近列表里取。/ A book's percentage comes from the library's recent list.
static uint8_t book_pct(const book_progress_recent_t* books, int n, const char* path) {
    for (int i = 0; i < n; i++)
        if (!strcmp(books[i].path, path)) return books[i].pct;
    return 0;
}

static uint8_t comic_pct(const char* path) {
    comic_progress_t p;
    if (!comic_progress_get(path, &p)) return 0;
    if (p.done) return 100;
    return p.pages ? (uint8_t)((p.page + 1u) * 100u / p.pages) : 0;
}

// 先按 recent_reads 的先后放书和漫画，再补上书库里更早读过、还没记进来的书。文件已经不在的（删了、换了卡）不显示。
// Books and comics in recent_reads order first, then books read earlier that are not recorded there yet. Items whose
// file is gone (deleted, another card) are skipped.
static void load_items(void) {
    static book_progress_recent_t books[RECENT_READS_MAX];
    const int nb = book_progress_recent(books, RECENT_READS_MAX);
    recent_read_t* list = heap_caps_malloc(sizeof(recent_read_t) * RECENT_READS_MAX, MALLOC_CAP_SPIRAM);
    const int nl = list ? recent_reads_list(list, RECENT_READS_MAX) : 0;
    bool comics = false;
    s_recent_n = 0;
    struct stat st;
    for (int i = 0; i < nl && s_recent_n < RECENT_MAX + 1; i++) {
        if (stat(list[i].path, &st) != 0 || item_listed(list[i].path)) continue;
        home_item_t* it = &s_recent[s_recent_n++];
        snprintf(it->path, sizeof(it->path), "%s", list[i].path);
        it->comic = list[i].comic;
        comics |= it->comic;
        it->pct = it->comic ? comic_pct(it->path) : book_pct(books, nb, it->path);
    }
    heap_caps_free(list);
    for (int i = 0; i < nb && s_recent_n < RECENT_MAX + 1; i++) {
        if (stat(books[i].path, &st) != 0 || item_listed(books[i].path)) continue;
        home_item_t* it = &s_recent[s_recent_n++];
        snprintf(it->path, sizeof(it->path), "%s", books[i].path);
        it->comic = false;
        it->pct = books[i].pct;
    }
    // 漫画进度表约 600 KB，查完就放掉。/ The comic progress table is about 600 KB; free it once looked up.
    if (comics) comic_progress_release();
}

// 显示名：系列里的一话用系列文件夹名，其余用文件名。/ Display name: an episode in a series uses the series folder
// name, anything else its file name.
static void item_title(const home_item_t* it, char* out, size_t cap) {
    if (it->comic) {
        const char* slash = strrchr(it->path, '/');
        const size_t root = strlen(COMIC_ROOT);
        if (slash && (size_t)(slash - it->path) > root && !strncmp(it->path, COMIC_ROOT "/", root + 1)) {
            const char* start = it->path + root + 1;
            const size_t n = (size_t)(slash - start) < cap - 1 ? (size_t)(slash - start) : cap - 1;
            memcpy(out, start, n);
            out[n] = 0;
            return;
        }
    }
    tr_title_from_path(it->path, out, cap);
}

static const char* item_label(const home_item_t* it) {
    return it->comic ? "CBZ" : book_format_label(it->path);
}

static void open_item(app_ctx_t* ctx, const home_item_t* it) {
    if (it->comic) tr_nav_open_comic(ctx, it->path);
    else tr_nav_open_book(ctx, it->path);
}

static void load_data(void) {
    s_has_stats = reading_stats_summary(reading_stats_wall(), &s_sum);
    load_items();
    book_cover_drop_pending();
    for (int i = 0; i < s_recent_n; i++) book_cover_load(s_recent[i].path);
}

/* ---- 绘制 / Drawing ---- */

static int week_col_w(void) {
    int w = 0;
    for (int i = 0; i < 7; i++) {
        const int t = ttf_text_width_px(WEEK_PX, T(WEEKDAYS[i]));
        if (t > w) w = t;
    }
    return w + TR_S(30);   // 竖线、空隙、今天的小三角 / Divider, gap and today's marker
}

// 时钟和星期列；先刷白整块，每分钟局部刷新复用它。/ The clock and weekday column; clears its block first so the
// per-minute area update can reuse it.
static void draw_clock(uint8_t* fb) {
    epd_fill_rect(s_clock_rect, UI_GRAY_WHITE, fb);
    struct tm tm;
    const bool ok = local_now(&tm);
    char clock[32] = "--:--";
    if (ok) snprintf(clock, sizeof(clock), "%d:%02d", tm.tm_hour, tm.tm_min);
    const int col_w = week_col_w(), col_x = TR_W - TR_MARGIN - col_w;
    const int room = col_x - TR_MARGIN - TR_S(16);
    // 数字尽量大，放不下就缩。/ Digits as large as fit.
    int px = TR_S(200);
    while (px > TR_S(80) && ttf_text_width_px(px, clock) > room) px -= TR_S(6);
    // 行框上面有一段留白，往上提一点让数字顶到线下。/ The line box has headroom; lift it so the digits sit under the rule.
    const int y = s_clock_rect.y - px * 14 / 100;
    tr_text(fb, TR_MARGIN - TR_S(4), y, px, clock, EPD_DRAW_ALIGN_LEFT, true);
    const int col_h = 7 * WEEK_ROW;
    epd_fill_rect((EpdRect){col_x, s_clock_rect.y + TR_S(10), 1, col_h - TR_S(6)}, UI_GRAY_BLACK, fb);
    const int today = ok ? (tm.tm_wday + 6) % 7 : -1;
    for (int i = 0; i < 7; i++) {
        const int ty = s_clock_rect.y + TR_S(8) + i * WEEK_ROW;
        const bool on = i == today;
        tr_text_on(fb, col_x + TR_S(12), ty, WEEK_PX, T(WEEKDAYS[i]), EPD_DRAW_ALIGN_LEFT, on,
                   on ? UI_GRAY_BLACK : TR_GRAY_SECONDARY, UI_GRAY_WHITE);
        if (on) {
            // 今天右边一个朝左的小三角。/ A small left-pointing triangle right of today.
            const int tx = TR_W - TR_MARGIN - TR_S(4), cy = ty + WEEK_PX * 3 / 5;
            for (int k = 0; k < TR_S(8); k++) epd_fill_rect((EpdRect){tx - k, cy - k / 2, 1, k + 1}, UI_GRAY_BLACK, fb);
        }
    }
}

static void draw_header(uint8_t* fb) {
    tr_text(fb, TR_MARGIN, HEAD_Y, TR_S(26), T("阅读."), EPD_DRAW_ALIGN_LEFT, false);
    struct tm tm;
    char date[48];
    if (local_now(&tm)) snprintf(date, sizeof(date), "%04d/%02d/%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
    else snprintf(date, sizeof(date), "%s", T("时间未设置"));
    tr_text(fb, TR_W - TR_MARGIN, HEAD_Y - TR_S(4), TR_S(30), date, EPD_DRAW_ALIGN_RIGHT, true);
    epd_fill_rect((EpdRect){TR_MARGIN, RULE_Y, TR_W - 2 * TR_MARGIN, 1}, UI_GRAY_BLACK, fb);
}

static void draw_round_button(uint8_t* fb, int cx, int cy) {
    const int r = TR_S(26);
    ui_fill_round_rect(fb, (EpdRect){cx - r, cy - r, 2 * r, 2 * r}, r, UI_GRAY_BLACK);
    tr_text_on(fb, cx + TR_S(2), cy - TR_S(24), TR_S(36), "›", EPD_DRAW_ALIGN_CENTER, false, UI_GRAY_WHITE,
               UI_GRAY_BLACK);
}

static void draw_continue(uint8_t* fb, int y) {
    const int h = TR_S(156);
    s_cont_rect = (EpdRect){TR_MARGIN, y, TR_W - 2 * TR_MARGIN, h};
    ui_fill_round_rect(fb, s_cont_rect, CARD_RADIUS, TR_GRAY_SURFACE);
    const int pad = TR_S(20), cw = TR_S(92), ch = h - 2 * pad;
    const int tx = TR_MARGIN + pad + cw + TR_S(20), right = TR_W - TR_MARGIN - pad - TR_S(64);
    if (!s_recent_n) {
        tr_text_on(fb, TR_MARGIN + pad, y + TR_S(34), TR_S(32), T("还没有在读的书"), EPD_DRAW_ALIGN_LEFT, true,
                   UI_GRAY_BLACK, TR_GRAY_SURFACE);
        tr_text_on(fb, TR_MARGIN + pad, y + TR_S(84), TR_S(24), T("去书库挑一本开始读"), EPD_DRAW_ALIGN_LEFT, false,
                   TR_GRAY_SECONDARY, TR_GRAY_SURFACE);
        draw_round_button(fb, TR_W - TR_MARGIN - pad - TR_S(26), y + h / 2);
        return;
    }
    const home_item_t* b = &s_recent[0];
    char title[128];
    item_title(b, title, sizeof(title));
    const char* fmt = item_label(b);
    tr_book_cover(fb, (EpdRect){TR_MARGIN + pad, y + pad, cw, ch}, b->path, title, "", fmt, false);
    tr_text_on(fb, tx, y + TR_S(18), TR_S(22), T("继续阅读"), EPD_DRAW_ALIGN_LEFT, false, TR_GRAY_SECONDARY,
               TR_GRAY_SURFACE);
    tr_fit(title, TR_S(32), right - tx);
    tr_text_on(fb, tx, y + TR_S(46), TR_S(32), title, EPD_DRAW_ALIGN_LEFT, true, UI_GRAY_BLACK, TR_GRAY_SURFACE);
    tr_text_on(fb, tx, y + TR_S(88), TR_S(22), fmt, EPD_DRAW_ALIGN_LEFT, false, TR_GRAY_SECONDARY, TR_GRAY_SURFACE);
    char pct[8];
    snprintf(pct, sizeof(pct), "%u%%", (unsigned)b->pct);
    const int pw = ttf_text_width_px(TR_S(22), pct);
    tr_progress(fb, tx, y + TR_S(126), right - tx - pw - TR_S(12), b->pct);
    tr_text_on(fb, right, y + TR_S(114), TR_S(22), pct, EPD_DRAW_ALIGN_RIGHT, true, UI_GRAY_BLACK, TR_GRAY_SURFACE);
    draw_round_button(fb, TR_W - TR_MARGIN - pad - TR_S(26), y + h / 2);
}

// 一格数字：大号数字加小单位，下面一行说明。/ One figure: a large number with a small unit, a caption below.
static void draw_figure(uint8_t* fb, int x, int y, const char* value, const char* unit, const char* caption, int w) {
    tr_text(fb, x, y, TR_S(42), value, EPD_DRAW_ALIGN_LEFT, true);
    const int vw = ttf_text_width_px(TR_S(42), value);
    tr_text_dim(fb, x + vw + TR_S(4), y + TR_S(18), TR_S(20), unit, EPD_DRAW_ALIGN_LEFT);
    char cap[64];
    snprintf(cap, sizeof(cap), "%s", caption);
    tr_fit(cap, TR_S(20), w - TR_S(6));
    tr_text_dim(fb, x, y + TR_S(52), TR_S(20), cap, EPD_DRAW_ALIGN_LEFT);
}

// 统计卡片；max_h 是到底栏前还剩的高度，柱子按剩下的高度缩，太矮就不画柱子。
// The statistics card; max_h is the room left above the tab bar, the bars shrink to fit and are left out when too
// short.
#define STATS_FIXED_H TR_S(216)
#define STATS_BARS_MIN TR_S(36)
static int draw_stats(uint8_t* fb, int y, int max_h) {
    const int x0 = TR_MARGIN, w = TR_W - 2 * TR_MARGIN, pad = TR_S(22);
    int bh = max_h - STATS_FIXED_H;
    if (bh > TR_S(84)) bh = TR_S(84);
    const bool bars = bh >= STATS_BARS_MIN;
    const int h = !s_has_stats ? TR_S(150) : bars ? STATS_FIXED_H + bh : TR_S(160);
    s_stats_rect = (EpdRect){x0, y, w, h};
    ui_draw_round_rect(fb, s_stats_rect, CARD_RADIUS, TR_GRAY_LINE);
    tr_text(fb, x0 + pad, y + TR_S(16), TR_S(28), T("阅读统计"), EPD_DRAW_ALIGN_LEFT, true);
    tr_text_dim(fb, x0 + w - pad, y + TR_S(20), TR_S(22), T("详情 ›"), EPD_DRAW_ALIGN_RIGHT);
    const int fy = y + TR_S(62), inner = w - 2 * pad;
    if (!s_has_stats) {
        tr_message(fb, x0 + pad, fy + TR_S(20), fy + TR_S(4), inner, TR_S(24), T("插上 TF 卡后开始记录阅读时间"),
                   EPD_DRAW_ALIGN_LEFT, false);
        return y + h;
    }
    const int cell = inner / 4;
    char v[4][16], streak_cap[48];
    const bool dated = s_sum.dated;
    if (dated) {
        snprintf(v[0], sizeof(v[0]), "%u", (unsigned)(s_sum.today_s / 60));
        snprintf(v[1], sizeof(v[1]), "%u", (unsigned)s_sum.streak);
        const unsigned tenths = (s_sum.month_s + 180) / 360;
        if (tenths >= 100) snprintf(v[2], sizeof(v[2]), "%u", tenths / 10);
        else snprintf(v[2], sizeof(v[2]), "%u.%u", tenths / 10, tenths % 10);
        snprintf(v[3], sizeof(v[3]), "%u", (unsigned)s_sum.month_done);
    } else {
        for (int i = 0; i < 4; i++) snprintf(v[i], sizeof(v[i]), "-");
    }
    snprintf(streak_cap, sizeof(streak_cap), T("连续 · 最长 %u"), (unsigned)s_sum.best_streak);
    draw_figure(fb, x0 + pad, fy, v[0], T("分钟"), T("今天"), cell);
    draw_figure(fb, x0 + pad + cell + TR_S(10), fy, v[1], T("天"), streak_cap, cell - TR_S(10));
    draw_figure(fb, x0 + pad + 2 * cell + TR_S(10), fy, v[2], T("小时"), T("本月"), cell - TR_S(10));
    draw_figure(fb, x0 + pad + 3 * cell + TR_S(10), fy, v[3], T("本"), T("本月读完"), cell - TR_S(10));
    for (int i = 1; i < 4; i++)
        epd_fill_rect((EpdRect){x0 + pad + i * cell, fy + TR_S(6), 1, TR_S(70)}, TR_GRAY_LINE, fb);
    // 这周七天的柱子：最高的顶满，至少按半小时算满，读得少的柱子不会一下顶满。
    // Bars for this week: the tallest fills the height, with at least half an hour as full so a little reading
    // does not fill a bar.
    if (!bars) return y + h;
    const int by = fy + TR_S(100), base = by + bh;
    if (!dated) {
        tr_message(fb, x0 + pad, by + TR_S(40), by + TR_S(24), inner, TR_S(22), T("时间设好后按天统计"),
                   EPD_DRAW_ALIGN_LEFT, false);
        return y + h;
    }
    uint32_t top = 1800;
    for (int i = 0; i < 7; i++)
        if (s_sum.week_s[i] > top) top = s_sum.week_s[i];
    const int gap = TR_S(18), bw = (inner - TR_S(8) - 6 * gap) / 7;
    for (int i = 0; i < 7; i++) {
        const int bx = x0 + pad + TR_S(4) + i * (bw + gap);
        const bool today = i == s_sum.today_wday;
        int hh = (int)((uint64_t)s_sum.week_s[i] * (uint32_t)bh / top);
        if (s_sum.week_s[i] && hh < TR_S(4)) hh = TR_S(4);
        if (hh) epd_fill_rect((EpdRect){bx, base - hh, bw, hh}, today ? UI_GRAY_BLACK : 0xA0, fb);
        char lab[16];
        snprintf(lab, sizeof(lab), "%s", T(WEEKDAYS[i]));
        tr_fit(lab, TR_S(18), bw + gap);
        tr_text_on(fb, bx + bw / 2, base + TR_S(8), TR_S(18), lab, EPD_DRAW_ALIGN_CENTER, today,
                   today ? UI_GRAY_BLACK : TR_GRAY_SECONDARY, UI_GRAY_WHITE);
    }
    epd_fill_rect((EpdRect){x0 + pad, base, inner, 1}, TR_GRAY_LINE, fb);
    return y + h;
}

static void draw_recent(uint8_t* fb, int y) {
    s_cover_n = 0;
    s_all_rect = (EpdRect){0};
    const int cap_h = TR_S(30), cover_h = TR_S(128), title_h = TR_S(30);
    if (y + cap_h + TR_S(10) + cover_h + title_h > TR_TABS_Y - TR_S(8)) return;   // 放不下就不画 / Skip when it does not fit
    tr_text(fb, TR_MARGIN, y, TR_S(28), T("最近阅读"), EPD_DRAW_ALIGN_LEFT, true);
    tr_text_dim(fb, TR_W - TR_MARGIN, y + TR_S(4), TR_S(22), T("全部 ›"), EPD_DRAW_ALIGN_RIGHT);
    s_all_rect = (EpdRect){TR_W / 2, y - TR_S(10), TR_W / 2, cap_h + TR_S(20)};
    const int cy = y + cap_h + TR_S(12), gap = TR_S(20), w = (TR_W - 2 * TR_MARGIN - 3 * gap) / 4;
    if (s_recent_n <= 1) {
        tr_text_dim(fb, TR_MARGIN, cy + TR_S(20), TR_S(22), T("读过的书会出现在这里"), EPD_DRAW_ALIGN_LEFT);
        return;
    }
    for (int i = 1; i < s_recent_n && s_cover_n < RECENT_MAX; i++) {
        const int x = TR_MARGIN + s_cover_n * (w + gap);
        char title[96];
        item_title(&s_recent[i], title, sizeof(title));
        const EpdRect r = {x, cy, w, cover_h};
        tr_book_mini_cover(fb, r, s_recent[i].path, title, s_recent[i].pct >= 100);
        tr_fit(title, TR_S(20), w);
        tr_text(fb, x, cy + cover_h + TR_S(6), TR_S(20), title, EPD_DRAW_ALIGN_LEFT, false);
        s_cover_rect[s_cover_n++] = (EpdRect){x, cy, w, cover_h + title_h};
    }
}

static void render(app_ctx_t* ctx, uint8_t* fb) {
    (void)ctx;
    ui_clear_page(fb);
    tr_status_bar(fb);
    draw_header(fb);
    const int col_h = 7 * WEEK_ROW + TR_S(8);
    s_clock_rect = (EpdRect){0, CLOCK_Y, TR_W, col_h};
    tr_hill_arcs(fb, CLOCK_Y + col_h + TR_S(10));
    draw_clock(fb);
    int y = CLOCK_Y + col_h + TR_S(6);
    // 一句话只在放得下完整统计卡片时画。/ The tagline only when the full statistics card still fits.
    const int bottom = TR_TABS_Y - TR_S(20);
    const bool tagline = y + TR_S(44) + TR_S(176) + STATS_FIXED_H + TR_S(84) <= bottom;
    if (tagline) {
        tr_text_dim(fb, TR_MARGIN, y, TR_S(22), T("在书中，遇见更大的世界"), EPD_DRAW_ALIGN_LEFT);
        y += TR_S(44);
    } else {
        y += TR_S(14);
    }
    draw_continue(fb, y);
    y += TR_S(156) + TR_S(20);
    y = draw_stats(fb, y, bottom - y) + TR_S(26);
    draw_recent(fb, y);
    tr_tab_bar(fb, TR_TAB_HOME);
}

/* ---- 事件 / Events ---- */

static void mark_shown(void) {
    struct tm tm;
    if (local_now(&tm)) {
        s_shown_min = tm.tm_hour * 60 + tm.tm_min;
        s_shown_day = tm.tm_yday;
    } else {
        s_shown_min = s_shown_day = -1;
    }
}

static void on_enter(app_ctx_t* ctx) {
    (void)ctx;
    load_data();
    mark_shown();
}

static app_redraw_t on_touch(app_ctx_t* ctx, const cst836u_touch_t* touch) {
    const uint16_t x = touch->x, y = touch->y;
    if (tr_nav_touch(ctx, x, y, TR_TAB_HOME)) return APP_REDRAW_NONE;
    if (ui_rect_hit(s_cont_rect, x, y)) {
        if (s_recent_n) open_item(ctx, &s_recent[0]);
        else ctx->request_app = tr_nav_tab_app(TR_TAB_LIBRARY);
        return APP_REDRAW_NONE;
    }
    if (ui_rect_hit(s_stats_rect, x, y)) {
        ctx->request_app = &app_tr_stats;
        return APP_REDRAW_NONE;
    }
    if (s_all_rect.width && ui_rect_hit(s_all_rect, x, y)) {
        ctx->request_app = tr_nav_tab_app(TR_TAB_LIBRARY);
        return APP_REDRAW_NONE;
    }
    for (int i = 0; i < s_cover_n; i++) {
        if (!ui_rect_hit(s_cover_rect[i], x, y)) continue;
        open_item(ctx, &s_recent[i + 1]);
        return APP_REDRAW_NONE;
    }
    return APP_REDRAW_NONE;
}

static app_redraw_t on_tick(app_ctx_t* ctx) {
    tr_time_poll();
    if (ctx->touch && ctx->touch->touched) return APP_REDRAW_NONE;
    if (book_cover_tick()) return APP_REDRAW_PAGE;
    struct tm tm;
    const bool ok = local_now(&tm);
    const int day = ok ? tm.tm_yday : -1, min = ok ? tm.tm_hour * 60 + tm.tm_min : -1;
    if (day != s_shown_day) {
        // 换天（或时钟刚设好）：统计、日期、星期都变了，整页重画。/ A new day (or the clock just set): statistics,
        // date and weekday all change, so redraw the page.
        s_has_stats = reading_stats_summary(reading_stats_wall(), &s_sum);
        mark_shown();
        return APP_REDRAW_PAGE;
    }
    if (min != s_shown_min) {
        s_shown_min = min;
        draw_clock(ctx->fb);
        return APP_REDRAW_AREA;
    }
    return APP_REDRAW_NONE;
}

static EpdRect area_hint(app_ctx_t* ctx) {
    (void)ctx;
    return s_clock_rect;
}

const app_desc_t app_tr_home = {
    .title = N_("阅读"),
    .detail = N_("时钟、继续阅读与阅读统计"),
    .enter_full = true,
    .tab_nav = true,
    .render = render,
    .on_enter = on_enter,
    .on_touch = on_touch,
    .on_tick = on_tick,
    .area_hint = area_hint,
};
