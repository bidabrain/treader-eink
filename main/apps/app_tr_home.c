/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：阅读首页（底栏第一格“阅读”，开机、中键回到这里）。从上到下：大号时钟和这一周的星期、继续阅读卡片、阅读
 * 统计（这周七天的扁柱子，具体数字在详情页）、最近读过的几本封面。继续阅读和最近阅读里书和漫画
 * 按打开的先后混排（recent_reads），漫画封面是第一张图。点继续阅读或封面打开那本书或那一话，点统计进统计详情页。
 * 时钟每分钟只刷时钟那一块；统计在进页和换天时重算。
 *
 * English: The reading home (the first tab, "Reading"; boot and the home key come here). Top to bottom: a large
 * clock with this week's weekdays, the continue-reading card, reading statistics (flat bars for the seven days of
 * this week; the figures are on the details page), and covers of a few recent books.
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
// 时钟和星期按 100% 画，不随显示大小放大：数字已经够大，省下的高度留给下面的统计和最近阅读。
// The clock and weekdays draw at 100% and do not follow the display size: the digits are large enough, and the
// height saved goes to the statistics and recent books below.
#define WEEK_ROW 36
#define WEEK_PX 21
#define CLOCK_H (4 * WEEK_ROW + 8)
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
        strlcpy(it->path, list[i].path, sizeof(it->path));
        it->comic = list[i].comic;
        comics |= it->comic;
        it->pct = it->comic ? comic_pct(it->path) : book_pct(books, nb, it->path);
    }
    heap_caps_free(list);
    for (int i = 0; i < nb && s_recent_n < RECENT_MAX + 1; i++) {
        if (stat(books[i].path, &st) != 0 || item_listed(books[i].path)) continue;
        home_item_t* it = &s_recent[s_recent_n++];
        strlcpy(it->path, books[i].path, sizeof(it->path));
        it->comic = false;
        it->pct = books[i].pct;
    }
    // 漫画进度表查完就放掉。/ Free the comic progress table once looked up.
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

// 星期分两列（周一到周四、周五到周日），每列宽度按最宽的星期名算。
// Weekdays in two columns (Monday to Thursday, Friday to Sunday); each column is as wide as the widest name.
static int week_name_w(void) {
    int w = 0;
    for (int i = 0; i < 7; i++) {
        const int t = ttf_text_width_px(WEEK_PX, T(WEEKDAYS[i]));
        if (t > w) w = t;
    }
    return w + 18;   // 名字、空隙、今天的小三角 / Name, gap and today's marker
}

// 状态栏那一行（时间和电量），在页头 logo 上面。/ The status bar row (time and battery), above the header logo.
static EpdRect status_rect(void) { return (EpdRect){0, TR_STATUS_Y - TR_S(6), TR_W, TR_S(40)}; }

static void draw_clock(uint8_t* fb) {
    epd_fill_rect(s_clock_rect, UI_GRAY_WHITE, fb);
    struct tm tm;
    const bool ok = local_now(&tm);
    char clock[32] = "--:--";
    if (ok) snprintf(clock, sizeof(clock), "%d:%02d", tm.tm_hour, tm.tm_min);
    const int name_w = week_name_w(), col_x = TR_W - TR_MARGIN - 12 - 2 * name_w;
    const int room = col_x - TR_MARGIN - 16;
    // 数字尽量大，放不下就缩。/ Digits as large as fit.
    int px = 200;
    while (px > 80 && ttf_text_width_px(px, clock) > room) px -= 6;
    // 行框上面有一段留白，往上提一点让数字顶到线下。/ The line box has headroom; lift it so the digits sit under the rule.
    const int y = s_clock_rect.y - px * 14 / 100;
    tr_text(fb, TR_MARGIN - 4, y, px, clock, EPD_DRAW_ALIGN_LEFT, true);
    epd_fill_rect((EpdRect){col_x, s_clock_rect.y + 10, 1, CLOCK_H - 16}, UI_GRAY_BLACK, fb);
    const int today = ok ? (tm.tm_wday + 6) % 7 : -1;
    for (int i = 0; i < 7; i++) {
        const int tx = col_x + 12 + (i / 4) * name_w, ty = s_clock_rect.y + 8 + (i % 4) * WEEK_ROW;
        const bool on = i == today;
        tr_text_on(fb, tx, ty, WEEK_PX, T(WEEKDAYS[i]), EPD_DRAW_ALIGN_LEFT, on,
                   on ? UI_GRAY_BLACK : TR_GRAY_SECONDARY, UI_GRAY_WHITE);
        if (on) {
            // 今天右边一个朝左的小三角。/ A small left-pointing triangle right of today.
            const int mx = tx + ttf_text_width_px(WEEK_PX, T(WEEKDAYS[i])) + 12, cy = ty + WEEK_PX * 3 / 5;
            for (int k = 0; k < 8; k++) epd_fill_rect((EpdRect){mx - 8 + k, cy - k / 2, 1, k + 1}, UI_GRAY_BLACK, fb);
        }
    }
}

static void draw_header(uint8_t* fb) {
    // 左上角是小号横版 logo，和右边日期一样高。/ The small horizontal logo top-left, as tall as the date on the right.
    tr_logo_small(fb, TR_MARGIN - 4, HEAD_Y - TR_S(4), TR_S(32), false, UI_GRAY_BLACK, UI_GRAY_WHITE);
    struct tm tm;
    char date[48];
    if (local_now(&tm))
        snprintf(date, sizeof(date), "%04d/%02d/%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
    else snprintf(date, sizeof(date), "%s", T("时间未设置"));
    tr_text(fb, TR_W - TR_MARGIN, HEAD_Y - TR_S(4), TR_S(30), date, EPD_DRAW_ALIGN_RIGHT, true);
    epd_fill_rect((EpdRect){TR_MARGIN, RULE_Y, TR_W - 2 * TR_MARGIN, 1}, UI_GRAY_BLACK, fb);
}

// 继续阅读卡片右边整条竖直的黑条，箭头在条中间；左边浅灰，接缝是直的，外侧圆角跟卡片一样。整张卡都能点。
// The continue card's full-height black strip on the right with the arrow in its middle; the left part is light gray,
// the join is straight and the outer corners round like the card. The whole card is tappable.
#define CONT_STRIP_W TR_S(64)

static void draw_card_strip(uint8_t* fb, EpdRect r) {
    const int sx = r.x + r.width - CONT_STRIP_W;
    ui_fill_round_rect(fb, r, CARD_RADIUS, UI_GRAY_BLACK);
    ui_fill_round_rect(fb, (EpdRect){r.x, r.y, r.width - CONT_STRIP_W + CARD_RADIUS, r.height}, CARD_RADIUS,
                       TR_GRAY_SURFACE);
    epd_fill_rect((EpdRect){sx, r.y, CARD_RADIUS, r.height}, UI_GRAY_BLACK, fb);
    // 箭头用粗线画（字形里的 › 太小）。/ The arrow is drawn with thick lines (the › glyph is too small).
    const int a = TR_S(14), t = TR_S(6), cx = sx + CONT_STRIP_W / 2 + a / 2 - t / 2, cy = r.y + r.height / 2;
    for (int i = 0; i < t; i++) {
        epd_draw_line(cx - a + i - t / 2, cy - a, cx + i - t / 2, cy, UI_GRAY_WHITE, fb);
        epd_draw_line(cx + i - t / 2, cy, cx - a + i - t / 2, cy + a, UI_GRAY_WHITE, fb);
    }
}

// 紧凑排布：显示大小调大后最近阅读放不下时，继续阅读卡片变矮（不写格式），最近阅读的封面下面不写书名。
// The tight layout: at larger display sizes, when the recent books do not fit, the continue card gets shorter (no
// format line) and the recent covers drop their titles.
static bool s_tight;
#define CONT_H (s_tight ? TR_S(112) : TR_S(156))

static void draw_continue(uint8_t* fb, int y) {
    const int h = CONT_H;
    s_cont_rect = (EpdRect){TR_MARGIN, y, TR_W - 2 * TR_MARGIN, h};
    draw_card_strip(fb, s_cont_rect);
    const int pad = s_tight ? TR_S(14) : TR_S(20), ch = h - 2 * pad, cw = s_tight ? ch * 2 / 3 : TR_S(92);
    const int tx = TR_MARGIN + pad + cw + TR_S(20), right = TR_W - TR_MARGIN - CONT_STRIP_W - pad;
    if (!s_recent_n) {
        const int dy = s_tight ? TR_S(22) : 0;
        tr_text_on(fb, TR_MARGIN + pad, y + TR_S(34) - dy, TR_S(32), T("还没有在读的书"), EPD_DRAW_ALIGN_LEFT, true,
                   UI_GRAY_BLACK, TR_GRAY_SURFACE);
        tr_text_on(fb, TR_MARGIN + pad, y + TR_S(84) - dy, TR_S(24), T("去书库挑一本开始读"), EPD_DRAW_ALIGN_LEFT, false,
                   TR_GRAY_SECONDARY, TR_GRAY_SURFACE);
        return;
    }
    const home_item_t* b = &s_recent[0];
    char title[128];
    item_title(b, title, sizeof(title));
    const char* fmt = item_label(b);
    tr_book_cover(fb, (EpdRect){TR_MARGIN + pad, y + pad, cw, ch}, b->path, title, "", fmt, false);
    const int ly = s_tight ? TR_S(10) : TR_S(18), tty = s_tight ? TR_S(36) : TR_S(46);
    const int py = s_tight ? TR_S(86) : TR_S(126);
    tr_text_on(fb, tx, y + ly, TR_S(22), T("继续阅读"), EPD_DRAW_ALIGN_LEFT, false, TR_GRAY_SECONDARY,
               TR_GRAY_SURFACE);
    tr_fit(title, TR_S(32), right - tx);
    // 书名右边、进度条上面的留白里铺一片山影，不碰文字和进度。/ Hills in the space right of the title and above the
    // progress bar, clear of the text and the bar.
    const int rx = tx + ttf_text_width_px(TR_S(32), title) + TR_S(40);
    const int ridge_x = rx > tx + (right - tx) / 3 ? rx : tx + (right - tx) / 3;
    if (right - ridge_x > TR_S(80))
        tr_ridge(fb, (EpdRect){ridge_x, y + pad, right + pad - ridge_x, py - TR_S(16) - pad}, TR_GRAY_SURFACE);
    tr_text_on(fb, tx, y + tty, TR_S(32), title, EPD_DRAW_ALIGN_LEFT, true, UI_GRAY_BLACK, TR_GRAY_SURFACE);
    if (!s_tight)
        tr_text_on(fb, tx, y + TR_S(88), TR_S(22), fmt, EPD_DRAW_ALIGN_LEFT, false, TR_GRAY_SECONDARY,
                   TR_GRAY_SURFACE);
    char pct[8];
    snprintf(pct, sizeof(pct), "%u%%", (unsigned)b->pct);
    const int pw = ttf_text_width_px(TR_S(22), pct);
    tr_progress(fb, tx, y + py, right - tx - pw - TR_S(12), b->pct);
    tr_text_on(fb, right, y + py - TR_S(12), TR_S(22), pct, EPD_DRAW_ALIGN_RIGHT, true, UI_GRAY_BLACK, TR_GRAY_SURFACE);
}

// 统计卡片：标题和这周七天的扁柱子，具体数字在“详情”里的阅读统计页。
// The statistics card: the title and this week's flat bars; the figures are on the statistics page behind "Details".
// 柱子至少这么高；下面还有空就再高一点。/ The bars are at least this tall, taller when there is room below.
#define STATS_BARS_H TR_S(56)
#define STATS_BARS_MAX TR_S(84)
static int s_bars_h;
#define STATS_H (TR_S(62) + s_bars_h + TR_S(44))

static int stats_h(void) {
    return s_has_stats ? STATS_H : TR_S(130);
}

static int draw_stats(uint8_t* fb, int y) {
    const int x0 = TR_MARGIN, w = TR_W - 2 * TR_MARGIN, pad = TR_S(22), h = stats_h();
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
    if (!s_sum.dated) {
        tr_message(fb, x0 + pad, fy + TR_S(20), fy + TR_S(4), inner, TR_S(22), T("时间设好后按天统计"),
                   EPD_DRAW_ALIGN_LEFT, false);
        return y + h;
    }
    // 最高的顶满，至少按半小时算满，读得少的柱子不会一下顶满。/ The tallest fills the height, with at least half an
    // hour as full so a little reading does not fill a bar.
    uint32_t top = 1800;
    for (int i = 0; i < 7; i++)
        if (s_sum.week_s[i] > top) top = s_sum.week_s[i];
    const int gap = TR_S(18), bw = (inner - TR_S(8) - 6 * gap) / 7, base = fy + s_bars_h;
    for (int i = 0; i < 7; i++) {
        const int bx = x0 + pad + TR_S(4) + i * (bw + gap);
        const bool today = i == s_sum.today_wday;
        int hh = (int)((uint64_t)s_sum.week_s[i] * (uint32_t)s_bars_h / top);
        if (s_sum.week_s[i] && hh < TR_S(4)) hh = TR_S(4);
        if (hh) epd_fill_rect((EpdRect){bx, base - hh, bw, hh}, today ? UI_GRAY_BLACK : 0xA0, fb);
        char lab[16];
        snprintf(lab, sizeof(lab), "%s", T(WEEKDAYS[i]));
        const int lpx = tr_fit_shrink(lab, TR_S(18), bw + gap);
        tr_text_on(fb, bx + bw / 2, base + TR_S(8), lpx, lab, EPD_DRAW_ALIGN_CENTER, today,
                   today ? UI_GRAY_BLACK : TR_GRAY_SECONDARY, UI_GRAY_WHITE);
    }
    epd_fill_rect((EpdRect){x0 + pad, base, inner, 1}, TR_GRAY_LINE, fb);
    return y + h;
}

static void draw_recent(uint8_t* fb, int y) {
    s_cover_n = 0;
    s_all_rect = (EpdRect){0};
    const int cap_h = TR_S(30), title_h = s_tight ? 0 : TR_S(30);
    // 紧凑时封面按剩下的高度缩，最矮 96。/ When tight the covers shrink to the room left, down to 96.
    int cover_h = TR_S(128);
    if (s_tight) {
        const int room = TR_TABS_Y - TR_S(8) - (y + cap_h + TR_S(12));
        if (room < cover_h) cover_h = room;
    }
    if (cover_h < TR_S(96) || y + cap_h + TR_S(10) + cover_h + title_h > TR_TABS_Y - TR_S(8)) return;   // 放不下就不画 / Skip when it does not fit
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
        if (title_h) {
            tr_fit(title, TR_S(20), w);
            tr_text(fb, x, cy + cover_h + TR_S(6), TR_S(20), title, EPD_DRAW_ALIGN_LEFT, false);
        }
        s_cover_rect[s_cover_n++] = (EpdRect){x, cy, w, cover_h + title_h};
    }
}

static void render(app_ctx_t* ctx, uint8_t* fb) {
    (void)ctx;
    ui_clear_page(fb);
    tr_status_bar(fb);
    draw_header(fb);
    s_clock_rect = (EpdRect){0, CLOCK_Y, TR_W, CLOCK_H};
    draw_clock(fb);
    int y = CLOCK_Y + CLOCK_H + TR_S(6);
    // 一句话只在不挤掉最近阅读时画；去掉一句话还放不下就用紧凑排布。/ The tagline only when it does not push out
    // the recent books; when they still do not fit without it, use the tight layout.
    s_bars_h = STATS_BARS_H;
    const int limit = TR_TABS_Y - TR_S(8);
    s_tight = false;
    int recent_h = TR_S(30) + TR_S(10) + TR_S(128) + TR_S(30);
    if (y + TR_S(14) + CONT_H + TR_S(20) + stats_h() + TR_S(26) + recent_h > limit) {
        s_tight = true;
        recent_h = TR_S(30) + TR_S(12) + TR_S(96);
    }
    const int rest = CONT_H + TR_S(20) + stats_h() + TR_S(26) + recent_h;
    const bool tagline = y + TR_S(44) + rest <= limit;
    const int spare = limit - (y + (tagline ? TR_S(44) : TR_S(14)) + rest);
    if (!s_tight && spare > 0) s_bars_h += spare < STATS_BARS_MAX - STATS_BARS_H ? spare : STATS_BARS_MAX - STATS_BARS_H;
    if (tagline) {
        tr_text_dim(fb, TR_MARGIN, y, TR_S(22), T("在书中，遇见更大的世界"), EPD_DRAW_ALIGN_LEFT);
        // 标语右边一片淡山影，压在时钟区下面（时钟每分钟局刷只擦自己那块，碰不到这里）。/ Faint hills right of the
        // tagline, below the clock area (the per-minute clock update clears only its own block and never reaches here).
        const int rx = TR_MARGIN + ttf_text_width_px(TR_S(22), T("在书中，遇见更大的世界")) + TR_S(24);
        if (TR_W - rx > TR_S(160)) tr_ridge(fb, (EpdRect){rx, y - TR_S(6), TR_W - rx, TR_S(46)}, UI_GRAY_WHITE);
        y += TR_S(44);
    } else {
        y += TR_S(14);
    }
    draw_continue(fb, y);
    y += CONT_H + TR_S(20);
    y = draw_stats(fb, y) + TR_S(26);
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

static app_redraw_t on_touch(app_ctx_t* ctx, const tr_touch_t* touch) {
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
        // 状态栏的小时钟和大时钟同一次局部刷新换分钟，两处不会对不上。/ The status bar's small clock changes minute in
        // the same partial refresh as the big clock, so the two never disagree.
        epd_fill_rect(status_rect(), UI_GRAY_WHITE, ctx->fb);
        tr_status_bar(ctx->fb);
        draw_clock(ctx->fb);
        return APP_REDRAW_AREA;
    }
    return APP_REDRAW_NONE;
}

static EpdRect area_hint(app_ctx_t* ctx) {
    (void)ctx;
    // 从状态栏到大时钟底边。/ From the status bar down to the big clock's bottom.
    const EpdRect st = status_rect();
    return (EpdRect){0, st.y, TR_W, s_clock_rect.y + s_clock_rect.height - st.y};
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
