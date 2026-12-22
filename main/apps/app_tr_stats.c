/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：阅读统计详情页，从阅读首页的统计卡片进来。最上面一行是今天、连续天数、本月时长和本月读完；
 * 下面是累计（总时长、看书和看漫画各多少、读过几天、读完几本、
 * 最长连续），中间是这一年的热力图（一列一周，越黑读得越久），下面按时长列读得最久的书和漫画。Metro 页头（上一层
 * “阅读”），点页头返回；各段用灰色小标题分开，不画分隔线。
 *
 * English: The reading statistics details page, opened from the statistics card on the reading home. The first row
 * has today, the day streak, this month's time and books finished this month; then the totals (all time, books and comics apart, days read, books finished, the longest streak); in the middle a heatmap
 * of the year (one column a week, darker for longer reading); below, the books and comics read longest. Metro header
 * (crumb "reading"); a tap on it goes back. Sections carry small gray captions and no dividers.
 *
 * 冻结：只读统计，不写卡。/ Frozen: read the statistics only; never write the card.
 */
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "app.h"
#include "reading_stats.h"
#include "tr_i18n.h"
#include "tr_time.h"
#include "tr_ui.h"
#include "ttf_font.h"
#include "ui_kit.h"
#include "ui_menu.h"

#define WEEKS 53
#define DAYS (WEEKS * 7)
#define TOP_MAX 8

static reading_summary_t s_sum;
static bool s_ok;
static uint32_t s_days[DAYS];
static bool s_days_ok;
static int s_pad;   // 热力图最后一列里今天之后还剩几天 / Days after today in the heatmap's last column
static reading_book_stat_t s_top[TOP_MAX];
static int s_top_n;

static void on_enter(app_ctx_t* ctx) {
    (void)ctx;
    const time_t wall = reading_stats_wall();
    s_ok = reading_stats_summary(wall, &s_sum);
    // 最后一列从周一开始到今天，前面补满 WEEKS 列。/ The last column runs Monday to today; earlier columns fill WEEKS.
    s_pad = s_ok && s_sum.dated ? 6 - s_sum.today_wday : 0;
    s_days_ok = s_ok && s_sum.dated && reading_stats_days(wall, s_days, DAYS - s_pad);
    s_top_n = s_ok ? reading_stats_top(s_top, TOP_MAX) : 0;
}

// 秒数写成“3 小时 20 分”或“12 分钟”。/ Seconds as "3 h 20 min" or "12 min".
static void fmt_time(char* out, size_t cap, uint32_t secs) {
    const unsigned m = secs / 60, h = m / 60;
    if (h) snprintf(out, cap, T("%u 小时 %u 分"), h, m % 60);
    else snprintf(out, cap, T("%u 分钟"), m);
}

// 一个数字加下面的说明；bg 是底色（当期那一排铺浅灰）。/ A figure with its caption below; bg is the fill underneath (the
// current-period row sits on light gray).
static void draw_total_on(uint8_t* fb, int x, int y, int w, const char* value, const char* caption, uint8_t bg) {
    char v[32];
    snprintf(v, sizeof(v), "%s", value);
    // 量宽按常规字重，粗体更宽，留一成余量，时长变长也不和右边一列叠字。/ Widths are measured at the regular weight
    // and bold runs wider; keep a tenth spare so longer durations never run into the next column.
    const int vpx = tr_fit_shrink(v, TR_S(34), (w - TR_S(8)) * 9 / 10);
    tr_text_on(fb, x, y + (TR_S(34) - vpx) / 2, vpx, v, EPD_DRAW_ALIGN_LEFT, true, UI_GRAY_BLACK, bg);
    char cap[64];
    snprintf(cap, sizeof(cap), "%s", caption);
    const int px = tr_fit_shrink(cap, TR_S(20), w - TR_S(8));
    tr_text_on(fb, x, y + TR_S(44) + (TR_S(20) - px) / 2, px, cap, EPD_DRAW_ALIGN_LEFT, false, TR_GRAY_SECONDARY, bg);
}

static void draw_total(uint8_t* fb, int x, int y, int w, const char* value, const char* caption) {
    draw_total_on(fb, x, y, w, value, caption, UI_GRAY_WHITE);
}

static uint8_t heat_gray(uint32_t secs) {
    if (!secs) return TR_GRAY_SURFACE;
    if (secs < 15 * 60) return 0xB0;
    if (secs < 45 * 60) return 0x70;
    return UI_GRAY_BLACK;
}

// K 版段落小标题：小号粗体黑字。/ K-style section caption: small bold black text.
static void caption(uint8_t* fb, int y, const char* text) {
    tr_text(fb, TR_MARGIN, y, TR_S(24), text, EPD_DRAW_ALIGN_LEFT, true);
}

static int draw_heatmap(uint8_t* fb, int y) {
    caption(fb, y, T("这一年"));
    y += TR_S(42);
    const int w = TR_W - 2 * TR_MARGIN, gap = 2, cell = (w - (WEEKS - 1) * gap) / WEEKS;
    const int x0 = TR_MARGIN + (w - WEEKS * cell - (WEEKS - 1) * gap) / 2;
    if (!s_days_ok) {
        tr_message(fb, TR_MARGIN, y + TR_S(20), y, w, TR_S(24),
                   !s_ok ? T("插上 TF 卡后开始记录阅读时间") : T("时间设好后按天统计"), EPD_DRAW_ALIGN_LEFT, false);
        return y + 7 * (cell + gap) + TR_S(10);
    }
    const int n = DAYS - s_pad;
    for (int i = 0; i < n; i++) {
        const int col = i / 7, row = i % 7;
        const EpdRect r = {x0 + col * (cell + gap), y + row * (cell + gap), cell, cell};
        epd_fill_rect(r, heat_gray(s_days[i]), fb);
        if (i == n - 1) epd_draw_rect(r, UI_GRAY_BLACK, fb);   // 今天描个框 / Outline today
    }
    y += 7 * (cell + gap) + TR_S(10);
    // 图例：少 ■■■■ 多。/ Legend: less ■■■■ more.
    const uint32_t steps[4] = {0, 60, 20 * 60, 60 * 60};
    int lx = TR_W - TR_MARGIN - 4 * (TR_S(18) + 4) - ttf_text_width_px(TR_S(20), T("多")) - TR_S(8);
    tr_text_dim(fb, lx - TR_S(8), y, TR_S(20), T("少"), EPD_DRAW_ALIGN_RIGHT);
    for (int i = 0; i < 4; i++) {
        epd_fill_rect((EpdRect){lx, y + TR_S(6), TR_S(18), TR_S(18)}, heat_gray(steps[i]), fb);
        lx += TR_S(18) + 4;
    }
    tr_text_dim(fb, lx + TR_S(4), y, TR_S(20), T("多"), EPD_DRAW_ALIGN_LEFT);
    char line[64];
    snprintf(line, sizeof(line), T("读过 %u 天"), (unsigned)s_sum.days_read);
    tr_text_dim(fb, TR_MARGIN, y, TR_S(20), line, EPD_DRAW_ALIGN_LEFT);
    return y + TR_S(36);
}

static void draw_books(uint8_t* fb, int y) {
    caption(fb, y, T("读得最久"));
    y += TR_S(46);
    if (!s_top_n) {
        tr_text_dim(fb, TR_MARGIN, y, TR_S(22), T("还没有阅读记录"), EPD_DRAW_ALIGN_LEFT);
        return;
    }
    const int row = TR_S(62);
    for (int i = 0; i < s_top_n && y + row <= TR_H - TR_S(20); i++) {
        char title[128], time_s[40];
        tr_title_from_path(s_top[i].path, title, sizeof(title));
        // 漫画的一话前面带上系列（所在文件夹）名。/ A comic episode gets its series (folder) name in front.
        const char* slash = strrchr(s_top[i].path, '/');
        if (s_top[i].kind == READING_COMIC && slash && slash > s_top[i].path) {
            const char* p = slash - 1;
            while (p > s_top[i].path && *p != '/') p--;
            char series[96];
            snprintf(series, sizeof(series), "%.*s", (int)(slash - p - 1), p + 1);
            if (strcmp(series, "comics") != 0) {
                char ep[128];
                snprintf(ep, sizeof(ep), "%s", title);
                snprintf(title, sizeof(title), "%.60s · %.60s", series, ep);
            }
        }
        fmt_time(time_s, sizeof(time_s), s_top[i].secs);
        int right = TR_W - TR_MARGIN;
        tr_text(fb, right, y + TR_S(6), TR_S(24), time_s, EPD_DRAW_ALIGN_RIGHT, false);
        right -= ttf_text_width_px(TR_S(24), time_s) + TR_S(16);
        if (s_top[i].done) right -= tr_badge(fb, right, y + TR_S(4), T("读完"), true, TR_S(18)) + TR_S(8);
        if (s_top[i].kind == READING_COMIC)
            right -= tr_badge(fb, right, y + TR_S(4), T("漫画"), false, TR_S(18)) + TR_S(8);
        tr_fit(title, TR_S(26), right - TR_MARGIN);
        tr_text(fb, TR_MARGIN, y + TR_S(4), TR_S(26), title, EPD_DRAW_ALIGN_LEFT, false);
        y += row;
    }
}

static void render(app_ctx_t* ctx, uint8_t* fb) {
    (void)ctx;
    ui_clear_page(fb);
    tr_status_bar(fb);
    tr_header(fb, T("阅读"), T("阅读统计"));
    int y = TR_HEAD_BOTTOM;
    // 最近：今天、连续天数、本月时长、本月读完（首页卡片只画柱子，数字在这里）。
    // Recent: today, the day streak, this month's time and books finished this month (the home card only draws bars;
    // the figures are here).
    if (s_ok && s_sum.dated) {
        const int q = (TR_W - 2 * TR_MARGIN) / 4;
        char today[24], streak[24], month[24], mdone[24], streak_cap[48];
        snprintf(today, sizeof(today), T("%u 分钟"), (unsigned)(s_sum.today_s / 60));
        snprintf(streak, sizeof(streak), T("%u 天"), (unsigned)s_sum.streak);
        const unsigned tenths = (s_sum.month_s + 180) / 360;
        if (tenths >= 100) snprintf(month, sizeof(month), "%u %s", tenths / 10, T("小时"));
        else snprintf(month, sizeof(month), "%u.%u %s", tenths / 10, tenths % 10, T("小时"));
        snprintf(mdone, sizeof(mdone), T("%u 本"), (unsigned)s_sum.month_done);
        snprintf(streak_cap, sizeof(streak_cap), T("连续 · 最长 %u"), (unsigned)s_sum.best_streak);
        // 当期四项同一条浅灰底，和下面的累计分开。/ The four current-period figures share one light gray strip, apart
        // from the totals below.
        tr_surface(fb, (EpdRect){TR_MARGIN - TR_S(16), y - TR_S(16), TR_W - 2 * TR_MARGIN + 2 * TR_S(16), TR_S(100)});
        draw_total_on(fb, TR_MARGIN, y, q, today, T("今天"), TR_GRAY_SURFACE);
        draw_total_on(fb, TR_MARGIN + q, y, q, streak, streak_cap, TR_GRAY_SURFACE);
        draw_total_on(fb, TR_MARGIN + 2 * q, y, q, month, T("本月"), TR_GRAY_SURFACE);
        draw_total_on(fb, TR_MARGIN + 3 * q, y, q, mdone, T("本月读完"), TR_GRAY_SURFACE);
        y += TR_S(112);
    }
    const int w = (TR_W - 2 * TR_MARGIN) / 3;
    char all[40], books[40], comics[40], done[24], best[24];
    fmt_time(all, sizeof(all), s_sum.total_book_s + s_sum.total_comic_s);
    fmt_time(books, sizeof(books), s_sum.total_book_s);
    fmt_time(comics, sizeof(comics), s_sum.total_comic_s);
    snprintf(done, sizeof(done), T("%u 本"), (unsigned)s_sum.total_done);
    snprintf(best, sizeof(best), T("%u 天"), (unsigned)s_sum.best_streak);
    draw_total(fb, TR_MARGIN, y, 2 * w, all, T("累计阅读"));
    draw_total(fb, TR_MARGIN + 2 * w, y, w, done, T("读完"));
    y += TR_S(96);
    draw_total(fb, TR_MARGIN, y, w, books, T("看书"));
    draw_total(fb, TR_MARGIN + w, y, w, comics, T("看漫画"));
    draw_total(fb, TR_MARGIN + 2 * w, y, w, best, T("最长连续"));
    y += TR_S(96);
    y = draw_heatmap(fb, y + TR_S(16));
    draw_books(fb, y + TR_S(16));
}

static app_redraw_t on_touch(app_ctx_t* ctx, const tr_touch_t* touch) {
    if (tr_header_hit(touch->x, touch->y)) ctx->request_return = true;
    return APP_REDRAW_NONE;
}

static app_redraw_t on_key(app_ctx_t* ctx, int key) {
    if (key == UI_KEY_1) ctx->request_return = true;
    return APP_REDRAW_NONE;
}

static app_redraw_t on_tick(app_ctx_t* ctx) {
    (void)ctx;
    tr_time_poll();
    return APP_REDRAW_NONE;
}

const app_desc_t app_tr_stats = {
    .title = N_("阅读统计"),
    .detail = N_("累计、这一年和读得最久的书"),
    .enter_full = true,
    .render = render,
    .on_enter = on_enter,
    .on_touch = on_touch,
    .on_key = on_key,
    .on_tick = on_tick,
};
