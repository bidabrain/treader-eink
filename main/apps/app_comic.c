/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 漫画：书架（封面网格，系列和单本）、系列的话列表、一屏一页的 CBZ 阅读和工具条、详情（清进度、删除）。
 * 和书库分开管理，只看 TF 卡 comics/。
 *
 * Comics: a shelf (cover grid of series and singles), a series' episode list, one-page-per-screen CBZ reading with a
 * toolbar, and a detail page (clear progress, delete). Managed apart from the library; only reads comics/ on the TF
 * card.
 *
 * 冻结：只解 JPEG / PNG（网页上传时已统一转成灰度 JPEG）；页面按整页缩放，不做滚动；解码一次一页，在后台任务里做
 * （2026-12-20 改：真机实测一页解码加缩放、抖动约 1.2 秒，放在主循环里时翻页按键排队超过 1.5 秒被整笔丢掉，所以挪到
 * 另一个核上；主循环只记要翻到哪一页，那一页好了再刷）。
 * Frozen: decode JPEG / PNG only (web uploads are converted to grayscale JPEG); pages fit the screen, no scrolling;
 * one page is decoded at a time, in a background task (changed 2026-12-20: measured on the device, decoding, scaling
 * and dithering a page takes about 1.2 s, and on the main loop turn presses queued past 1.5 s and were dropped, so it
 * moved to the other core; the main loop only records which page to show and presents it once it is ready).
 * 冻结：只读本地漫画，不接漫画服务器（没有发现、来源筛选、检查更新和订阅）。Treader 2.0 去掉了联网内容，联网漫画交给
 * TreaderOS。
 * Frozen: local comics only, no comic server (no store, source filter, update check or subscriptions). Treader 2.0
 * removed online content; TreaderOS covers online comics.
 *
 * Treader 2.0 修订（2026-12-20，用户选定 Metro 风格统一全部页面）：书架的排序胶囊改成文字选项，继续看卡片去掉灰底；话列表和
 * 详情用 Metro 页头（小号灰字写上一层，下面细体大标题），列表不画分隔线；删除先落下确认条（“确认删除”黑底在左、“取消”在右），
 * 代替原来的“再点一次确认删除”；工具条的工具改成细线圆圈，自动翻页用圆圈加减键，面板上沿是一条粗黑线。功能和刷新方式不变。
 * Treader 2.0 revision (2026-12-20, the user chose the Metro style for every page): the shelf's sort pill becomes a
 * text option and the continue card loses its gray fill; the episode list and details use the Metro header (the
 * parent in small gray type over a large light title) and lists drop their dividers; deleting first drops a
 * confirmation band ("确认删除" black on the left, "取消" on the right) instead of "tap again to delete"; toolbar
 * tools become thin circles, auto turn uses circle steppers and the panel's top edge is a thick black line.
 * Functions and refresh modes are unchanged.
 * Treader 2.0 修订（2026-12-26，纸页版界面）：继续看卡片铺直角浅灰底加左侧黑竖线，工具条的圆圈键改成浅灰方块，热区不变。
 * Treader 2.0 revision (2026-12-26, the paper look): the continue card is a square light gray area with a black bar on
 * its left and the toolbar circles become light gray squares; hit areas are unchanged.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_attr.h"
#include "app.h"
#include "perf_diag.h"
#include "app_registry.h"
#include "auto_turn.h"
#include "book_cover.h"
#include "recent_reads.h"
#include "book_image.h"
#include "comic_store.h"
#include "display.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "mem_pool.h"
#include "mem_reclaim.h"
#include "settings.h"
#include "tr_nav.h"
#include "tr_time.h"
#include "tr_ui.h"
#include "ttf_font.h"
#include "ui_gesture.h"
#include "ui_kit.h"
#include "ui_menu.h"
#include "reading_stats.h"
#include "zip_reader.h"
#include "tr_i18n.h"

#define TAG "comic"
#define PSRAM_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)

/* ---- 版式 / Layout ---- */

// 漫画页是图片，不随显示大小放大；文字、按钮、行高和间距都放大。书架封面在 115% 缩小到一页仍排两行 6 本，在 130%
// 一页一行 3 本、封面放大填满；话列表一页少几行，工具条从屏幕底往上排。
// Comic pages are images and do not scale; text, buttons, row heights and gaps do. Shelf covers shrink at 115% so a
// page still holds two rows of six, and at 130% a page holds one row of three with larger covers filling the space;
// the episode list shows fewer rows and the toolbar stacks up from the screen bottom.
#define BIG (ui_scale_pct > 100)
#define CELL_W 150
#define COVER_H 200
#define MINI_W 70
#define MINI_H 96
#define PER_PAGE (3 * shelf_geo().rows)
#define PAGER_Y (TR_TABS_Y - TR_S(54))
#define CARD (EpdRect){TR_MARGIN, TR_S(284), TR_W - 2 * TR_MARGIN, TR_S(136)}
#define SORT_PILL (EpdRect){TR_MARGIN, TR_S(212), TR_S(150), TR_S(54)}
#define IMPORT_X 592
#define GRID_TOP (TR_S(284) + TR_S(136) + TR_S(34))
#define CELL_TEXT_H (TR_S(74) + (BIG ? TR_S(28) : 0))   // 放大后状态行可折成两行 / The status may fold to 2 lines
#define ROWS_TOP series_rows_top()
#define ROW_H TR_S(66)
#define ROWS_PER series_rows()
#define SERIES_PAGER_Y (TR_TABS_Y - TR_S(64))
#define CONTINUE_PILL continue_pill()
#define AREA_W TR_W
#define AREA_H 1160
#define LABEL_Y (TR_H - TR_S(46) > AREA_H ? TR_H - TR_S(46) : AREA_H)   // 页脚不压图 / The footer stays off the image
#define STEP_Y (TR_H - TR_S(140))
#define AUTO_Y (STEP_Y - TR_S(36) - TR_S(18) - AUTO_TURN_ROW_H)
#define TOOL_Y (AUTO_Y - TR_S(122))
#define SEEK_Y (TOOL_Y - TR_S(54))
#define BAR_TOP (SEEK_Y - TR_S(86))
#define FULL_EVERY 8
#define FLUSH_EVERY 10
#define COVER_SLOTS 12
#define PAGE_INPUT_MAX (8u * 1024u * 1024u)

static const int CELL_X[3] = {40, 267, 494};

// 书架格子：一页几行、封面多大、格子左边和文字宽度。/ Shelf grid: rows per page, cover size, cell left and text width.
typedef struct {
    int rows, w, h, pitch, text_w;
    int x[3];
} shelf_geo_t;

// 100% 用原来的固定格子；放大后封面按翻页条上面剩下的高度缩放（3:4），115% 两行，130% 一行。
// 100% keeps the original fixed cells; scaled up, covers (3:4) are sized from the height above the pager, two rows at
// 115% and one at 130%.
static shelf_geo_t shelf_geo(void) {
    shelf_geo_t g = {2, CELL_W, COVER_H, COVER_H + TR_S(94), CELL_W, {CELL_X[0], CELL_X[1], CELL_X[2]}};
    if (!BIG) return g;
    g.rows = ui_scale_pct > 115 ? 1 : 2;
    // 一行时状态可折成两行。/ With one row the status may fold to two lines.
    const int text = TR_S(94) + (g.rows == 1 ? TR_S(28) : 0);
    const int col = (TR_W - 2 * TR_MARGIN) / 3;
    g.text_w = col - TR_S(16);
    g.h = (PAGER_Y - TR_S(16) - GRID_TOP + TR_S(26)) / g.rows - text;
    g.w = g.h * 3 / 4;
    if (g.w > g.text_w) { g.w = g.text_w; g.h = g.w * 4 / 3; }
    g.pitch = g.h + text;
    for (int k = 0; k < 3; k++) g.x[k] = TR_MARGIN + k * col + (col - g.text_w) / 2;
    return g;
}

// 还没看过漫画时没有“继续看”，网格上移到它的位置，不留空。/ With nothing read yet there is no "继续看" section, so
// the grid moves up into its place instead of leaving a gap.
static char s_last[COMIC_PATH_MAX];
static int cell_y(const shelf_geo_t* g, int k) { return (s_last[0] ? GRID_TOP : CARD.y) + (k / 3) * g->pitch; }

// 画一行字；放不下且带“ · ”时从那里折成两行（不截短固定文字）。strong 为加粗黑字，否则深灰。返回行数。
// Draw one line; when it does not fit and has " · ", fold it there into two lines (fixed text is never cut). strong
// draws bold black, otherwise dark gray. Returns the line count.
static int split_lines(const char* text, int px, int w) {
    return ttf_text_width_px(px, text) > w && strstr(text, " · ") ? 2 : 1;
}

static int draw_split(uint8_t* fb, int x, int y, int px, int pitch, int w, const char* text, bool strong) {
    char a[128], b[128];
    const char* dot = strstr(text, " · ");
    const int lines = split_lines(text, px, w);
    if (lines == 1) snprintf(a, sizeof(a), "%s", text);
    else snprintf(a, sizeof(a), "%.*s", (int)(dot - text), text);
    if (lines == 2) snprintf(b, sizeof(b), "%s", dot + strlen(" · "));
    for (int i = 0; i < lines; i++) {
        const char* s = i ? b : a;
        if (strong) tr_text(fb, x, y + i * pitch, px, s, EPD_DRAW_ALIGN_LEFT, true);
        else tr_text_dim(fb, x, y + i * pitch, px, s, EPD_DRAW_ALIGN_LEFT);
    }
    return lines;
}

typedef enum { V_SHELF, V_SERIES, V_READ, V_DETAIL } view_t;

/* ---- Metro 小件 / Metro pieces ---- */

// 面板上沿、顶栏底边的线宽（K 版 2 像素）。/ Line width of panel tops and top-bar bottoms (2 px in the K style).
static int metro_t(void) { return 2; }

// 面板上沿或顶栏底边的粗黑线。/ The thick black line on a panel's top edge or under the top bar.
static void thick_rule(uint8_t* fb, int y) { epd_fill_rect((EpdRect){0, y, TR_W, metro_t()}, UI_GRAY_BLACK, fb); }

// 文字选项（Metro）：在格子左边写字，active 的粗黑加下划线，其余常规黑字。/ A Metro text option: the label at the
// cell's left; active is bold black and underlined, the rest regular black.
// K 版前面带书库那样的小排序图标；放不下先去图标。/ In the K style a small sort icon leads, as in the library; it goes
// first when there is no room.
static void text_option(uint8_t* fb, EpdRect r, const char* label, bool active) {
    int px = TR_S(30);
    const int iw = TR_S(28), gap = TR_S(8);
    const bool icon = iw + gap + ttf_text_width_px(px, label) <= r.width - TR_S(12);
    const int x = r.x + (icon ? iw + gap : 0);
    while (px > 18 && ttf_text_width_px(px, label) > r.x + r.width - TR_S(12) - x) px -= 2;
    const int y = r.y + (r.height - px) / 2 - TR_S(6);
    if (icon) tr_icon_sized(fb, TR_ICON_SORT, r.x + iw / 2, y + px / 2 + TR_S(3), 28, UI_GRAY_BLACK, UI_GRAY_WHITE);
    tr_text(fb, x, y, px, label, EPD_DRAW_ALIGN_LEFT, active);
    if (active) epd_fill_rect((EpdRect){x, y + px + TR_S(8), ttf_text_width_px(px, label), TR_S(3)}, UI_GRAY_BLACK, fb);
}

// 自动翻页一行（Metro）：“自动翻页”在左，− / + 是浅灰方块键，落在 auto_turn_row_hit 的两个热区正中，档位写在中间。
// The Metro auto-turn row: "自动翻页" on the left, − / + as light gray square keys centered on auto_turn_row_hit's two hit
// areas, the level between them.
#define AUTO_MINUS_X 300   // auto_turn.c 的 − 键左边 / Left of auto_turn.c's minus key
#define AUTO_PLUS_X (TR_W - TR_MARGIN - AUTO_TURN_BTN_W)
static void draw_auto_row(uint8_t* fb, int y, int level) {
    const int cy = y + AUTO_TURN_ROW_H / 2, r = AUTO_TURN_ROW_H / 2, w = AUTO_TURN_BTN_W;
    tr_text(fb, TR_MARGIN, cy - TR_S(14) - TR_S(2), TR_S(28), T("自动翻页"), EPD_DRAW_ALIGN_LEFT, false);
    tr_key(fb, AUTO_MINUS_X + w / 2, cy, r, "−", false);
    tr_key(fb, AUTO_PLUS_X + w / 2, cy, r, "+", false);
    char label[16];
    if (level > 0) snprintf(label, sizeof(label), T("%d 秒"), level * AUTO_TURN_STEP_S);
    else snprintf(label, sizeof(label), T("关"));
    tr_text(fb, (AUTO_MINUS_X + w + AUTO_PLUS_X) / 2, cy - TR_S(17) - TR_S(2), TR_S(34), label, EPD_DRAW_ALIGN_CENTER,
            level > 0);
}

/* ---- 状态 / State ---- */

static view_t s_view;
static comic_entry_t* s_shelf;
static int s_count;
static bool s_sort_name;
static int s_page;
static char s_message[96];

// 继续看：最近那一话。/ Continue: the most recent episode.
static char s_last[COMIC_PATH_MAX];
static char s_last_title[200];
static char s_last_owner[COMIC_PATH_MAX];   // 所属系列或单本路径 / Owning series or single path
static uint16_t s_last_page, s_last_pages;

// 系列视图。/ Series view.
static int s_series = -1;
static char s_series_path[COMIC_PATH_MAX];   // 重扫后按路径找回系列 / Relocate the series by path after a rescan
static char (*s_vols)[COMIC_NAME_MAX];
static int s_vol_count;
static int s_vol_page;
// 系列页的统计，进系列和进度变了时算好，render 只画。/ Series stats, computed on entry and after progress changes so
// render only draws.
static int s_ser_done, s_ser_resume, s_ser_dir;
static uint16_t s_ser_page;

// 阅读器。/ Reader.

static zip_reader_t* s_zip;
static int* s_pages;
static int s_page_count;
static int s_cur;
static char s_book[COMIC_PATH_MAX];
static char s_owner[COMIC_PATH_MAX];   // 方向按系列或单本记 / Direction is kept per series or single
static char s_book_title[160];
static bool s_rtl;
static int s_vol_index = -1;           // 在系列里第几话，单本为 -1 / Episode index in the series, -1 for a single
static bool s_toolbar;
static int s_turns;
// 后台解好的页：已经画成整屏帧（缩放、抖动、屏幕格式都做完），显示时只拷一次内存。两格：一格是屏幕上这一页，另一格
// 是要翻到的页或预读的下一页。/ Pages decoded in the background, already drawn as whole frames (scaled, dithered, in
// the panel format), so showing one is a memory copy. Two slots: the page on screen, and the page being turned to or
// the prefetched next one.
typedef struct {
    int idx;
    uint8_t* frame;
    bool failed;
} slot_t;
static slot_t s_slot[2] = {{.idx = -1}, {.idx = -1}};
// 要显示的页；和 s_cur 不同时表示正在等它解好。/ The page to show; differing from s_cur means it is being waited for.
static int s_target = -1;
static bool s_target_retried;          // 要显示的页解失败后已经放缓存重试过 / A failed target was retried after reclaiming
// 自动翻页：档位、计时起点、到最后一页停下。/ Auto turn: level, countdown start, stopped at the very end.
static int s_auto_level;
static int64_t s_auto_ms;
static bool s_auto_done;
static bool s_auto_was_on;
static int64_t s_auto_tick;
static bool s_mark_done;   // 这一话翻到过最后一页 / This episode reached its last page

// 详情。/ Detail.
static char s_detail_path[COMIC_PATH_MAX];
static char s_detail_name[COMIC_NAME_MAX];
static bool s_detail_series;
static view_t s_detail_back;
static bool s_confirm_delete;
static char s_detail_info[2][96];

/* ---- 小工具 / Helpers ---- */

static void base_title(const char* path, char* out, size_t cap) { tr_title_from_path(path, out, cap); }

static bool parent_dir(const char* path, char* out, size_t cap) {
    const char* slash = strrchr(path, '/');
    if (!slash) return false;
    snprintf(out, cap, "%.*s", (int)(slash - path), path);
    return true;
}

static bool is_image_name(const char* name) {
    const char* base = strrchr(name, '/');
    base = base ? base + 1 : name;
    if (!*base || base[0] == '.' || strstr(name, "__MACOSX")) return false;
    const char* ext = strrchr(base, '.');
    return ext && (!strcasecmp(ext, ".jpg") || !strcasecmp(ext, ".jpeg") || !strcasecmp(ext, ".png"));
}

// 追加 src，放不下就在字符边界截断。/ Append src, cutting on a character boundary when it does not fit.
static void utf8_append(char* out, size_t cap, const char* src) {
    size_t len = strlen(out), n = strlen(src);
    if (len + 1 >= cap) return;
    if (n > cap - 1 - len) {
        n = cap - 1 - len;
        while (n && ((unsigned char)src[n] & 0xc0) == 0x80) n--;
    }
    memcpy(out + len, src, n);
    out[len + n] = 0;
}

static uint32_t fnv(const char* s) {
    uint32_t h = 2166136261u;
    while (*s) h = (h ^ (uint8_t)*s++) * 16777619u;
    return h;
}

/* ---- 封面缓存 / Cover cache ---- */

typedef struct {
    char key[COMIC_PATH_MAX];
    uint8_t* px;     // CELL_W × COVER_H
    uint8_t* mini;   // MINI_W × MINI_H
    bool failed;
    uint32_t use;
} cover_t;

EXT_RAM_BSS_ATTR static cover_t s_covers[COVER_SLOTS];
// 放大档书架封面的缩放暂存，最大一格。/ Scratch for scaled shelf covers at larger sizes, one cell at most.
#define SCALED_MAX (TR_W / 3 * TR_W / 3 * 4 / 3)
static uint8_t* s_cover_scaled;
static uint32_t s_cover_clock;
static bool s_cover_built;

static void cover_free(cover_t* c) {
    heap_caps_free(c->px);
    heap_caps_free(c->mini);
    memset(c, 0, sizeof(*c));
}

static void covers_release(void) {
    for (int i = 0; i < COVER_SLOTS; i++) cover_free(&s_covers[i]);
    heap_caps_free(s_cover_scaled);
    s_cover_scaled = NULL;
}


/* ---- 后台解码 / Background decoding ---- */

static StaticSemaphore_t s_dec_lock_mem;
static SemaphoreHandle_t s_dec_lock;
static TaskHandle_t s_dec_task;
static volatile bool s_dec_busy;       // 后台正在解一页 / The task is decoding a page
// 可以预读下一页了：换页刷屏前清掉，刷完后的下一轮 on_tick 再打开。读卡那一段没有闸门，预读只能在两次刷屏之间开始。
// 要显示的页（目标页）不受它管，因为按键要等刷屏结束才处理，那时不会撞上刷屏。
// Prefetching the next page is allowed: cleared before a page refresh, set again by the next on_tick once it is over.
// The card read has no gate, so a prefetch may only start between refreshes. The page to show (the target) ignores it:
// presses are handled only after a refresh ends, so it never meets one.
static volatile bool s_prefetch_ok;
static int s_dec_gen;                  // 关书时加一，旧书解完的页直接丢 / Bumped on close; pages of the old book are dropped

static void dec_lock(void) {
    if (!s_dec_lock) s_dec_lock = xSemaphoreCreateMutexStatic(&s_dec_lock_mem);
    xSemaphoreTake(s_dec_lock, portMAX_DELAY);
}
static void dec_unlock(void) { xSemaphoreGive(s_dec_lock); }

// 持锁调用：找装着 idx 这一页（解好或解失败）的格。/ With the lock held: the slot holding page idx, done or failed.
static slot_t* slot_of(int idx) {
    for (int i = 0; i < 2; i++)
        if (idx >= 0 && s_slot[i].idx == idx && (s_slot[i].frame || s_slot[i].failed)) return &s_slot[i];
    return NULL;
}

static void slot_clear(slot_t* sl) {
    heap_caps_free(sl->frame);
    *sl = (slot_t){.idx = -1};
}

// 内存紧张时：放掉封面缓存和屏幕以外的那一格（都能重做）。/ When memory runs short: drop the covers and the slot not
// on screen (both rebuild).
static void comic_reclaim(void) {
    covers_release();
    dec_lock();
    for (int i = 0; i < 2; i++)
        if (s_slot[i].idx != s_cur) slot_clear(&s_slot[i]);
    dec_unlock();
}

static bool decode_entry(zip_reader_t* z, int entry, unsigned box_w, unsigned box_h, uint8_t** gray, uint16_t* w,
                         uint16_t* h);

// 后台解图的闸门：刷屏期间停下，让喂行独占 PSRAM（同时跑会欠载，刷屏被打断、像素时钟降档）。只管后台任务自己。
// The background decoder's gate: pause during a refresh so line feeding has PSRAM to itself (running both underruns,
// breaking the refresh and lowering the pixel clock). Applies to the background task only.
static void dec_gate(void) {
    if (xTaskGetCurrentTaskHandle() != s_dec_task) return;
    // 最多等 5 秒，万一没人放行也不会卡死。/ Wait 5 s at most so a missed release cannot hang the task.
    for (int ms = 0; display_refreshing() && ms < 5000; ms += 5) vTaskDelay(pdMS_TO_TICKS(5));
}

// 缩放和抖动一步做：按 16 行一段，先双线性缩到一小段内部内存，再抖动画进整屏帧，每段之间过闸门；不再要一整张
// 缩好的灰度图。/ Scale and dither in one pass: 16 rows at a time, bilinear into a small internal buffer, then dithered
// into the whole frame, passing the gate between bands; no whole scaled gray image anymore.
#define BAND_ROWS 16

static void draw_scaled(uint8_t* frame, const uint8_t* src, int sw, int sh, int dw, int dh) {
    uint8_t* band = heap_caps_malloc((size_t)dw * BAND_ROWS, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!band) band = heap_caps_malloc((size_t)dw * BAND_ROWS, PSRAM_CAPS);
    if (!band) return;
    const int x0 = (AREA_W - dw) / 2, y0 = (AREA_H - dh) / 2;
    // 16.16 定点：目标像素中心对应的源坐标。/ 16.16 fixed point: the source position of each target pixel's centre.
    const int32_t fx = (int32_t)(((int64_t)sw << 16) / dw), fy = (int32_t)(((int64_t)sh << 16) / dh);
    for (int r0 = 0; r0 < dh; r0 += BAND_ROWS) {
        const int rows = dh - r0 < BAND_ROWS ? dh - r0 : BAND_ROWS;
        for (int r = 0; r < rows; r++) {
            int32_t sy = (int32_t)((r0 + r) * fy + fy / 2 - 32768);
            if (sy < 0) sy = 0;
            int y1 = sy >> 16, y2 = y1 + 1 < sh ? y1 + 1 : sh - 1;
            const int wy = (sy >> 8) & 0xFF;
            const uint8_t* a = src + (size_t)y1 * sw;
            const uint8_t* b = src + (size_t)y2 * sw;
            uint8_t* out = band + (size_t)r * dw;
            int32_t sx = fx / 2 - 32768;
            for (int x = 0; x < dw; x++, sx += fx) {
                const int32_t cx = sx < 0 ? 0 : sx;
                const int x1 = cx >> 16, x2 = x1 + 1 < sw ? x1 + 1 : sw - 1;
                const int wx = (cx >> 8) & 0xFF;
                const int top = a[x1] * (256 - wx) + a[x2] * wx;
                const int bot = b[x1] * (256 - wx) + b[x2] * wx;
                out[x] = (uint8_t)((top * (256 - wy) + bot * wy + 32768) >> 16);
            }
        }
        ui_draw_gray(frame, x0, y0 + r0, dw, rows, band, false);
        dec_gate();
    }
    heap_caps_free(band);
}

// 后台：解一页并画成整屏帧，保持比例缩到屏幕里。失败原因都写日志。/ Background: decode one page and draw it into a
// whole frame, fitted to the screen keeping the aspect ratio. Every failure reason is logged.
static uint8_t* render_page(int idx) {
    uint8_t* gray = NULL;
    uint16_t gw = 0, gh = 0;
    if (!s_zip || idx < 0 || idx >= s_page_count || !decode_entry(s_zip, s_pages[idx], AREA_W, AREA_H, &gray, &gw, &gh))
        return NULL;
    int w = gw, h = gh;
    if (!((gw == AREA_W && gh <= AREA_H) || (gh == AREA_H && gw <= AREA_W))) {
        float sc = (float)AREA_W / gw;
        if ((float)AREA_H / gh < sc) sc = (float)AREA_H / gh;
        w = (int)(gw * sc);
        h = (int)(gh * sc);
        if (w < 1) w = 1;
        if (h < 1) h = 1;
    }
    uint8_t* frame = mem_frame_alloc((size_t)epd_width() * epd_height() / 2);
    if (frame) {
        dec_gate();
        ui_clear_page(frame);
        draw_scaled(frame, gray, gw, gh, w, h);
    } else {
        ESP_LOGW(TAG, "page %d: no memory for the frame, largest block %u", idx,
                 (unsigned)heap_caps_get_largest_free_block(PSRAM_CAPS));
    }
    free(gray);
    return frame;
}

// 持锁调用：下一件活，先要显示的页，再它的下一页。/ With the lock held: the next job, the target first, then the page
// after it.
static int dec_pick(void) {
    if (!s_zip || s_target < 0 || s_target >= s_page_count) return -1;
    if (!slot_of(s_target)) {
        // 屏幕以外那一格反正要被目标页换掉，先放掉，新帧好落回帧区。/ The off-screen slot is about to be replaced
        // by the target anyway; drop it first so the new frame lands back in the frame area.
        const int v = s_slot[0].idx == s_cur ? 1 : 0;
        if (s_slot[v].idx != s_cur) slot_clear(&s_slot[v]);
        return s_target;
    }
    // 目标页好了但还没显示：马上要刷屏，先不预读。/ The target is ready but not shown yet: a refresh is coming, so no
    // prefetch now.
    if (s_target != s_cur || !s_prefetch_ok) return -1;
    const int next = s_target + 1;
    if (next >= s_page_count || slot_of(next)) return -1;
    // 预读只用帧区空着的地方，不和要显示的页抢：屏幕以外那一格（上一页）先放掉，让新帧落回帧区；解码要的内存
    // 不够就不预读，等翻到时再解。/ A prefetch only uses spare room and never competes with the page to show: drop
    // the slot off screen (the previous page) so the new frame lands back in the frame area; with too little memory
    // for decoding, skip the prefetch and decode when the page is turned to.
    const int v = s_slot[0].idx == s_cur ? 1 : 0;
    if (s_slot[v].idx != s_cur) slot_clear(&s_slot[v]);
    const size_t frame = (size_t)epd_width() * epd_height() / 2;
    if (!mem_frame_room(frame) && heap_caps_get_largest_free_block(PSRAM_CAPS) < frame + 256 * 1024) {
        PERF_LOG("comic prefetch %d skipped: no frame memory", next);
        return -1;
    }
    if (!mem_decode_room(zip_entry_size(s_zip, s_pages[next]) + 648u * 1000u + 64u * 1024u)) {
        PERF_LOG("comic prefetch %d skipped: no decode memory", next);
        return -1;
    }
    return next;
}

// 持锁调用：放进不是屏幕上这一页的那一格；预读不挤掉还在等的目标页。/ With the lock held: store into the slot that is
// not on screen; a prefetch never evicts a target still being waited for.
static void dec_install(int idx, uint8_t* frame) {
    int v = s_slot[0].idx == s_cur ? 1 : 0;
    if (idx != s_target && s_target != s_cur && slot_of(s_target) == &s_slot[v]) {
        heap_caps_free(frame);
        return;
    }
    slot_clear(&s_slot[v]);
    s_slot[v] = (slot_t){.idx = idx, .frame = frame, .failed = frame == NULL};
}

static void dec_task(void* arg) {
    (void)arg;
    book_image_set_gate(dec_gate);
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        for (;;) {
            dec_lock();
            const int idx = dec_pick();
            const int gen = s_dec_gen;
            s_dec_busy = idx >= 0;
            dec_unlock();
            if (idx < 0) break;
            dec_gate();
            PERF_T0(t_page);
            uint8_t* frame = render_page(idx);
            PERF_LOG("comic background page %d: %ld ms%s", idx, PERF_US(t_page) / 1000, frame ? "" : " FAILED");
            dec_lock();
            if (gen == s_dec_gen) dec_install(idx, frame);
            else heap_caps_free(frame);
            s_dec_busy = false;
            dec_unlock();
        }
    }
}

// 叫后台干活：第一次用时建任务，放在主循环以外的那个核上，优先级低于联网任务。/ Wake the background task, creating
// it on first use on the core away from the main loop, below the network job's priority.
static void dec_kick(void) {
    if (!s_dec_task) {
        dec_lock();
        dec_unlock();
        if (xTaskCreatePinnedToCore(dec_task, "comic_dec", 12288, NULL, 3, &s_dec_task, 1) != pdPASS) {
            s_dec_task = NULL;
            ESP_LOGE(TAG, "comic decode task not started");
            return;
        }
    }
    xTaskNotifyGive(s_dec_task);
}

// 停下后台（关书前）：不再派活，等手上这一页做完。/ Stop the background before closing a book: no new jobs, and wait
// for the page in hand.
static void dec_idle(void) {
    dec_lock();
    s_prefetch_ok = false;
    s_target = -1;
    s_dec_gen++;
    dec_unlock();
    while (s_dec_busy) vTaskDelay(pdMS_TO_TICKS(10));
    dec_lock();
    slot_clear(&s_slot[0]);
    slot_clear(&s_slot[1]);
    dec_unlock();
}

// 要显示的页好了没有（解失败也算好了，画出说明）。/ Whether the target is ready (a failure counts, drawing the note).
static bool target_ready(void) {
    dec_lock();
    const bool ok = slot_of(s_target) != NULL;
    dec_unlock();
    return ok;
}

// 目标页解失败一次：放掉能重建的缓存再解一次（多半是 PSRAM 一时不够）。/ A target that failed once: free rebuildable
// caches and decode again (mostly PSRAM briefly short).
static bool target_retry(void) {
    dec_lock();
    slot_t* sl = slot_of(s_target);
    const bool failed = sl && sl->failed;
    dec_unlock();
    if (!failed || s_target_retried) return false;
    s_target_retried = true;
    ESP_LOGW(TAG, "page %d: retrying after reclaiming", s_target);
    mem_reclaim("comic page");
    dec_lock();
    sl = slot_of(s_target);
    if (sl) slot_clear(sl);
    dec_unlock();
    dec_kick();
    return true;
}

// 设定要显示的页并叫后台。/ Set the page to show and wake the background.
static void want_page(int idx) {
    if (idx != s_target) s_target_retried = false;
    s_target = idx;
    dec_kick();
}

// 开书时等第一页解好（和原来一样阻塞），最多 15 秒。/ On opening, wait for the first page (blocking as before), 15 s
// at most.
static void wait_target(void) {
    for (int ms = 0; ms < 15000; ms += 10) {
        if (target_ready() && !target_retry()) break;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

static cover_t* cover_find(const char* key) {
    for (int i = 0; i < COVER_SLOTS; i++)
        if (s_covers[i].key[0] && !strcmp(s_covers[i].key, key)) {
            s_covers[i].use = ++s_cover_clock;
            return &s_covers[i];
        }
    return NULL;
}

static cover_t* cover_slot(const char* key) {
    cover_t* best = &s_covers[0];
    for (int i = 0; i < COVER_SLOTS; i++) {
        if (!s_covers[i].key[0]) { best = &s_covers[i]; break; }
        if (s_covers[i].use < best->use) best = &s_covers[i];
    }
    cover_free(best);
    snprintf(best->key, sizeof(best->key), "%s", key);
    best->use = ++s_cover_clock;
    return best;
}

static void cover_cache_path(const char* key, char* out, size_t cap) {
    snprintf(out, cap, COMIC_META_DIR "/covers/%08lx.g", (unsigned long)fnv(key));
}

// 第一张图在 zip 里的条目号（按自然顺序最小的那张）。/ The first image entry in natural order.
static int first_image(zip_reader_t* z) {
    int best = -1;
    char best_name[COMIC_PATH_MAX] = "";
    const size_t n = zip_entry_count(z);
    for (size_t i = 0; i < n; i++) {
        const char* name = zip_entry_name(z, (int)i);
        if (!name || !is_image_name(name)) continue;
        if (best < 0 || comic_name_cmp(name, best_name) < 0) {
            best = (int)i;
            snprintf(best_name, sizeof(best_name), "%s", name);
        }
    }
    return best;
}

// 解码 zip 里的一张图到灰度：box_w 为 0 时不超过 648×1000，否则等比装进 box_w×box_h。/ Decode one zip image to
// gray: within 648x1000 when box_w is 0, else fitted inside box_w x box_h.
static bool decode_entry(zip_reader_t* z, int entry, unsigned box_w, unsigned box_h, uint8_t** gray, uint16_t* w,
                         uint16_t* h) {
    const size_t len = zip_entry_size(z, entry);
    // 大于 2 MB 的图要确认 PSRAM 放得下（原文件加解码还要的余量）。/ Images over 2 MB need room for the file plus decoding.
    if (!len || len > PAGE_INPUT_MAX) {
        ESP_LOGW(TAG, "page %d: %u bytes is outside 1..%u", entry, (unsigned)len, (unsigned)PAGE_INPUT_MAX);
        return false;
    }
    if (len > 2u * 1024u * 1024u && heap_caps_get_largest_free_block(PSRAM_CAPS) < len + 2u * 1024u * 1024u) {
        ESP_LOGW(TAG, "page %d: %u bytes needs %u contiguous PSRAM, largest block %u", entry, (unsigned)len,
                 (unsigned)(len + 2u * 1024u * 1024u), (unsigned)heap_caps_get_largest_free_block(PSRAM_CAPS));
        return false;
    }
    uint8_t* data = mem_decode_alloc(len);
    if (!data) { ESP_LOGW(TAG, "page %d: no memory for %u bytes", entry, (unsigned)len); return false; }
    const esp_err_t zerr = zip_extract(z, entry, data, len);
    bool ok = zerr == ESP_OK && (box_w ? book_image_decode_fit(data, len, box_w, box_h, false, gray, w, h)
                                       : book_image_decode(data, len, 648u * 1000u, gray, w, h));
    // 解不了的页记下是哪一步、多大、开头几个字节，真机上好查。/ Log which step failed, the size and the first bytes
    // of an undecodable page to diagnose on the device.
    if (!ok) ESP_LOGW(TAG, "page %d: %s, %u bytes, %02x %02x %02x %02x, psram free %u", entry,
                      zerr != ESP_OK ? esp_err_to_name(zerr) : "decode failed", (unsigned)len, data[0], len > 1 ? data[1] : 0,
                      len > 2 ? data[2] : 0, len > 3 ? data[3] : 0,
                      (unsigned)heap_caps_get_largest_free_block(PSRAM_CAPS));
    heap_caps_free(data);
    return ok;
}

// 封面来源：系列取第一话，单本取自己。/ Cover source: a series uses its first episode, a single itself.
static bool cover_source(const comic_entry_t* e, char* out, size_t cap) {
    if (!e->series) { snprintf(out, cap, "%s", e->path); return true; }
    if (!s_vols) return false;
    char (*names)[COMIC_NAME_MAX] = heap_caps_malloc(COMIC_NAME_MAX * COMIC_VOLUME_MAX, PSRAM_CAPS);
    if (!names) return false;
    const int n = comic_store_volumes(e->path, names, COMIC_VOLUME_MAX);
    if (n > 0) snprintf(out, cap, "%s/%s", e->path, names[0]);
    heap_caps_free(names);
    return n > 0;
}

static void cover_fill(cover_t* c, const uint8_t* gray, int gw, int gh) {
    c->px = heap_caps_malloc(CELL_W * COVER_H, PSRAM_CAPS);
    c->mini = heap_caps_malloc(MINI_W * MINI_H, PSRAM_CAPS);
    if (!c->px || !c->mini) {
        // 只放掉像素，保留 key 并记为失败，免得每轮都重做。/ Free the pixels only and keep the key marked failed so it is
        // not rebuilt every tick.
        heap_caps_free(c->px);
        heap_caps_free(c->mini);
        c->px = c->mini = NULL;
        c->failed = true;
        return;
    }
    book_image_fill(gray, gw, gh, c->px, CELL_W, COVER_H);
    book_image_fill(c->px, CELL_W, COVER_H, c->mini, MINI_W, MINI_H);
}

// 封面来源和缓存文件名；来源没了返回 false。/ The cover's source and cache file; false when the source is gone.
static bool cover_paths(const comic_entry_t* e, char src[COMIC_PATH_MAX + COMIC_NAME_MAX], char cache[96]) {
    struct stat st;
    if (!cover_source(e, src, COMIC_PATH_MAX + COMIC_NAME_MAX) || stat(src, &st) != 0) return false;
    // 缓存名按来源文件和大小算，换了文件就重新生成。/ Name the cache by source and size so a replaced file rebuilds it.
    char key[COMIC_PATH_MAX + COMIC_NAME_MAX + 16];
    snprintf(key, sizeof(key), "%s#%ld", src, (long)st.st_size);
    cover_cache_path(key, cache, 96);
    return true;
}

// 卡上有缓存就读进来，没有返回 false，不占封面位。/ Load the cover cached on the card; false without one, taking no slot.
static bool cover_load(const comic_entry_t* e, const char* cache) {
    FILE* f = fopen(cache, "rb");
    if (!f) return false;
    uint8_t* px = heap_caps_malloc(CELL_W * COVER_H, PSRAM_CAPS);
    const bool ok = px && fread(px, 1, CELL_W * COVER_H, f) == CELL_W * COVER_H;
    fclose(f);
    if (ok) cover_fill(cover_slot(e->path), px, CELL_W, COVER_H);
    heap_caps_free(px);
    return ok;
}

// 读缓存或从 CBZ 生成一张封面。/ Load a cover from the cache or build it from the CBZ.
static void cover_build(const comic_entry_t* e) {
    char src[COMIC_PATH_MAX + COMIC_NAME_MAX], cache[96];
    const bool found = cover_paths(e, src, cache);
    if (found && cover_load(e, cache)) return;
    cover_t* c = cover_slot(e->path);
    if (!found) { c->failed = true; return; }
    zip_reader_t* z = NULL;
    uint8_t* gray = NULL;
    uint16_t gw = 0, gh = 0;
    int entry = -1;
    if (zip_open(src, &z) == ESP_OK) entry = first_image(z);
    const bool ok = entry >= 0 && decode_entry(z, entry, 0, 0, &gray, &gw, &gh);
    zip_close(z);
    if (!ok) { c->failed = true; return; }
    cover_fill(c, gray, gw, gh);
    free(gray);
    if (!c->px) { c->failed = true; return; }
    mkdir(COMIC_META_DIR, 0775);
    mkdir(COMIC_META_DIR "/covers", 0775);
    FILE* f = fopen(cache, "wb");
    if (f) {
        const bool written = fwrite(c->px, 1, CELL_W * COVER_H, f) == CELL_W * COVER_H;
        if (fclose(f) != 0 || !written) remove(cache);
    }
}

static void draw_cover(uint8_t* fb, EpdRect r, const char* key, const char* title, bool mini) {
    const cover_t* c = cover_find(key);
    const uint8_t* px = c ? (mini ? c->mini : c->px) : NULL;
    // 放大档书架格子和缓存大小不同，缩到暂存区再画。/ Larger-size shelf cells differ from the cached size; scale into
    // the scratch buffer first.
    if (px && !mini && (r.width != CELL_W || r.height != COVER_H)) {
        if (!s_cover_scaled) s_cover_scaled = heap_caps_malloc(SCALED_MAX, PSRAM_CAPS);
        if (s_cover_scaled && r.width * r.height <= SCALED_MAX) {
            book_image_fill(px, CELL_W, COVER_H, s_cover_scaled, r.width, r.height);
            px = s_cover_scaled;
        } else {
            px = NULL;
        }
    }
    if (px) ui_draw_gray(fb, r.x, r.y, r.width, r.height, px, true);
    else tr_cover(fb, r, title, "", "CBZ", false);
}

/* ---- 书架 / Shelf ---- */

static int cmp_entry(const void* a, const void* b) {
    const comic_entry_t* x = a;
    const comic_entry_t* y = b;
    if (!s_sort_name && x->stamp != y->stamp) return x->stamp > y->stamp ? -1 : 1;
    return comic_name_cmp(x->name, y->name);
}

static int shelf_pages(void) { return s_count ? (s_count + PER_PAGE - 1) / PER_PAGE : 1; }

static void load_last(void) {
    s_last[0] = s_last_title[0] = s_last_owner[0] = 0;
    if (!comic_progress_last(s_last, sizeof(s_last))) { s_last[0] = 0; return; }
    char dir[COMIC_PATH_MAX], title[COMIC_NAME_MAX];
    base_title(s_last, title, sizeof(title));
    if (parent_dir(s_last, dir, sizeof(dir)) && strcmp(dir, COMIC_ROOT)) {
        // 文件夹名没有扩展名，直接取最后一段。/ Folder names have no extension; take the last segment as is.
        const char* slash = strrchr(dir, '/');
        utf8_append(s_last_title, sizeof(s_last_title), slash ? slash + 1 : dir);
        utf8_append(s_last_title, sizeof(s_last_title), " · ");
        utf8_append(s_last_title, sizeof(s_last_title), title);
        snprintf(s_last_owner, sizeof(s_last_owner), "%s", dir);
    } else {
        snprintf(s_last_title, sizeof(s_last_title), "%s", title);
        snprintf(s_last_owner, sizeof(s_last_owner), "%s", s_last);
    }
    comic_progress_t p = {0};
    comic_progress_get(s_last, &p);
    s_last_page = p.page;
    s_last_pages = p.pages;
}

static void scan(void) {
    s_count = s_shelf ? comic_store_scan(s_shelf, COMIC_SHELF_MAX) : 0;
    if (s_count > 1) qsort(s_shelf, (size_t)s_count, sizeof(*s_shelf), cmp_entry);
    if (s_page >= shelf_pages()) s_page = shelf_pages() - 1;
    // 排序变了，按路径找回当前系列。/ The order changed; find the current series again by path.
    s_series = -1;
    for (int i = 0; s_series_path[0] && i < s_count; i++)
        if (s_shelf[i].series && !strcmp(s_shelf[i].path, s_series_path)) s_series = i;
    load_last();
}

static void draw_series_stack(uint8_t* fb, int x, int y, int w, int h) {
    // 系列封面后面垫两张浅灰卡片，表示一叠。/ Two light gray cards behind a series cover show a stack.
    for (int k = 2; k >= 1; k--) {
        EpdRect r = {x + 5 * k, y - 5 * k, w, h};
        epd_fill_rect(r, k == 2 ? TR_GRAY_SELECTED : TR_GRAY_SURFACE, fb);
        epd_draw_rect(r, TR_GRAY_OUTLINE, fb);
    }
}

static void draw_shelf(uint8_t* fb) {
    tr_title(fb, T("漫画"));
    tr_icon(fb, TR_ICON_IMPORT, IMPORT_X + 20, TR_S(116), false);
    // 网上书源（和书库同一份书源设置，CBZ 下到 comics/）。/ Online sources (the same list as the library; CBZ goes to
    // comics/).
    tr_icon(fb, TR_ICON_SOURCE, IMPORT_X + 20 - TR_S(72), TR_S(116), false);
    char line[96];
    snprintf(line, sizeof(line), T("%d 部 · %s"), s_count, s_sort_name ? T("按名字") : T("按最近"));
    tr_text_dim(fb, TR_MARGIN, TR_S(156), TR_S(28), line, EPD_DRAW_ALIGN_LEFT);
    text_option(fb, SORT_PILL, s_sort_name ? T("按名字") : T("按最近"), false);
    if (s_message[0]) {
        tr_message(fb, TR_W - TR_MARGIN, TR_S(220), TR_S(210), 400, TR_S(26), s_message, EPD_DRAW_ALIGN_RIGHT, false);
    }
    if (!s_count) {
        tr_wrap(fb, TR_MARGIN, TR_S(330), TR_W - 2 * TR_MARGIN, TR_S(30), TR_S(46),
                T("还没有漫画。设置 → Wi-Fi 与传书，用手机网页上传 CBZ；也可以用读卡器把 CBZ 放进 TF 卡的 comics 文件夹，"
                "一部漫画的多话放在同一个子文件夹里。"), BIG ? 9 : 6);
        tr_tab_bar(fb, TR_TAB_COMIC);
        return;
    }
    // 继续看。/ Continue reading.
    const EpdRect card = CARD;
    if (s_last[0]) {
        // Metro：没有底色的一段，上面一行小号粗体灰字“继续看”，下面小封面、标题和进度。/ Metro: a section with no
        // fill, a small bold gray "继续看" caption above the small cover, title and progress.
        // K 版：和书库的继续阅读一样，铺在带黑竖线的浅灰底上。/ K style: like the library's continue
        // reading, on a light gray area with a black bar.
        const int right = card.x + card.width - TR_S(10), top = card.y + TR_S(38), tx = card.x + MINI_W + TR_S(22);
        tr_text(fb, card.x, card.y, TR_S(24), T("继续看"), EPD_DRAW_ALIGN_LEFT, true);
        tr_text(fb, card.x + card.width, card.y, TR_S(24), T("接着看 →"), EPD_DRAW_ALIGN_RIGHT, true);
        const EpdRect area = {card.x - TR_S(10), top - TR_S(6), card.width + TR_S(20), TR_S(108)};
        tr_surface(fb, area);
        char title[200];
        snprintf(title, sizeof(title), "%s", s_last_title);
        tr_fit(title, TR_S(32), right - tx);
        draw_cover(fb, (EpdRect){card.x, top, MINI_W, MINI_H}, s_last_owner, s_last_title, true);
        tr_text_on(fb, tx, top + TR_S(4), TR_S(32), title, EPD_DRAW_ALIGN_LEFT, true, UI_GRAY_BLACK, TR_GRAY_SURFACE);
        const int pct = s_last_pages ? (s_last_page + 1) * 100 / s_last_pages : 0;
        snprintf(line, sizeof(line), "%u / %u", (unsigned)s_last_page + 1, (unsigned)s_last_pages);
        // 进度条给页码让出宽度。/ The bar leaves room for the page count.
        tr_progress(fb, tx, top + TR_S(76), right - tx - ttf_text_width_px(TR_S(26), line) - TR_S(16), pct);
        tr_text_on(fb, right, top + TR_S(62), TR_S(26), line, EPD_DRAW_ALIGN_RIGHT, true, UI_GRAY_BLACK, TR_GRAY_SURFACE);
    }
    const shelf_geo_t g = shelf_geo();
    for (int k = 0; k < 3 * g.rows; k++) {
        const int i = s_page * 3 * g.rows + k;
        if (i >= s_count) break;
        const comic_entry_t* e = &s_shelf[i];
        const int x = g.x[k % 3], y = cell_y(&g, k);
        if (e->series) draw_series_stack(fb, x, y, g.w, g.h);
        draw_cover(fb, (EpdRect){x, y, g.w, g.h}, e->path, e->name, false);
        char name[COMIC_NAME_MAX];
        snprintf(name, sizeof(name), "%s", e->name);
        tr_fit(name, TR_S(24), g.text_w);
        tr_text(fb, x, y + g.h + TR_S(8), TR_S(24), name, EPD_DRAW_ALIGN_LEFT, true);
        const bool done = e->series ? e->done == e->volumes : e->done;
        if (e->series) {
            if (done) snprintf(line, sizeof(line), T("%u 话 · 看完"), (unsigned)e->volumes);
            else if (e->done) snprintf(line, sizeof(line), T("%u 话 · 看完 %u"), (unsigned)e->volumes, (unsigned)e->done);
            else snprintf(line, sizeof(line), T("%u 话 · %s"), (unsigned)e->volumes, e->stamp ? T("在看") : T("未看"));
        } else {
            if (done) snprintf(line, sizeof(line), T("单本 · 看完"));
            else if (e->stamp) snprintf(line, sizeof(line), T("单本 · %u%%"), (unsigned)e->pct);
            else snprintf(line, sizeof(line), T("单本 · 未看"));
        }
        // 看完的加粗黑字，其余深灰；一页一行时放不下就在“ · ”处折行，两行时截短。/ Finished ones are bold black,
        // the rest dark gray; with one row a line that does not fit folds at " · ", with two rows it is shortened.
        if (BIG && g.rows == 1) {
            draw_split(fb, x, y + g.h + TR_S(46), TR_S(22), TR_S(28), g.text_w, line, done);
            continue;
        }
        if (BIG) {
            tr_fit(line, TR_S(22), g.text_w);
            if (done) tr_text(fb, x, y + g.h + TR_S(46), TR_S(22), line, EPD_DRAW_ALIGN_LEFT, true);
            else tr_text_dim(fb, x, y + g.h + TR_S(46), TR_S(22), line, EPD_DRAW_ALIGN_LEFT);
            continue;
        }
        tr_fit(line, 22, CELL_W);
        if (done) tr_text(fb, x, y + 246, 22, line, EPD_DRAW_ALIGN_LEFT, true);
        else tr_text_dim(fb, x, y + 246, 22, line, EPD_DRAW_ALIGN_LEFT);
    }
    tr_pager(fb, PAGER_Y, s_page, shelf_pages());
    tr_tab_bar(fb, TR_TAB_COMIC);
}

/* ---- 系列 / Series ---- */

// 系列页上半部分的排布。正常档沿用原坐标；放大后右边文字依次往下排，“继续看”按钮放在封面和文字都下面。
// Series header layout. Normal size keeps the original coordinates; scaled up the text beside the cover stacks
// downward and the continue button sits below both the cover and the text.
typedef struct {
    int stats_y, resume_y, dir_y, rule_y, rows_top;
    EpdRect pill;
} series_geo_t;

static void series_stats_line(char* out, size_t cap) {
    snprintf(out, cap, T("共 %d 话 · 看完 %d 话"), s_vol_count, s_ser_done);
}

// 封面上沿：Metro 页头下面。/ Top of the cover: under the Metro header.
#define SER_COVER_Y TR_HEAD_BOTTOM

static series_geo_t series_geo(void) {
    // 页头换成 Metro 后封面比原来（196）低了 d；上半部分整体下移 d，话列表的起点不动，一页的行数不变。
    // The Metro header puts the cover d below where it was (196); the upper part moves down by d while the episode
    // list keeps its start, so rows per page stay the same.
    const int d = SER_COVER_Y - TR_S(196);
    series_geo_t g;
    if (!BIG) {
        g = (series_geo_t){204, 256, 304, 520, 536, {222, 400, TR_W - TR_MARGIN - 222, 76}};
        g.stats_y += d;
        g.resume_y += d;
        g.dir_y += d;
        g.pill.y += d;
        return g;
    }
    char line[96];
    series_stats_line(line, sizeof(line));
    g.stats_y = TR_S(204);
    g.resume_y = g.stats_y + (split_lines(line, TR_S(30), TR_W - TR_MARGIN - 222) - 1) * TR_S(42) + TR_S(52);
    g.dir_y = g.resume_y + TR_S(48);
    int pill_y = TR_S(196) + COVER_H + TR_S(4);
    if (g.dir_y + TR_S(44) > pill_y) pill_y = g.dir_y + TR_S(44);
    g.pill = (EpdRect){222, pill_y, TR_W - TR_MARGIN - 222, TR_S(76)};
    g.rule_y = pill_y + g.pill.height + TR_S(20);
    g.rows_top = g.rule_y + TR_S(16);
    g.stats_y += d;
    g.resume_y += d;
    g.dir_y += d;
    g.pill.y += d;
    return g;
}

static EpdRect continue_pill(void) { return series_geo().pill; }
static int series_rows_top(void) { return series_geo().rows_top; }

// 话列表一页几行：按翻页条上面剩下的高度算（正常档 7 行）。/ Episode rows per page from the height above the pager
// (7 at normal size).
static int series_rows(void) {
    const int rows = (SERIES_PAGER_Y - TR_S(32) - series_rows_top()) / ROW_H;
    return rows < 1 ? 1 : rows > 7 ? 7 : rows;
}

static int vol_pages(void) { return s_vol_count ? (s_vol_count + ROWS_PER - 1) / ROWS_PER : 1; }

static void vol_path(int i, char* out, size_t cap) { snprintf(out, cap, "%s/%s", s_shelf[s_series].path, s_vols[i]); }

static int list_vols(void) {
    s_vol_count = s_vols && s_series >= 0 ? comic_store_volumes(s_shelf[s_series].path, s_vols, COMIC_VOLUME_MAX) : 0;
    return s_vol_count;
}

// 系列里接着看哪一话：最近看过的那话；它已经看完且后面还有就下一话；都没看过就第一话。
// Which episode to continue: the latest read; the one after it if that is finished; else the first.
static void series_stats(void) {
    s_ser_done = s_ser_resume = 0;
    s_ser_page = 0;
    s_ser_dir = s_series >= 0 ? comic_direction_get(s_shelf[s_series].path) : -1;
    uint32_t stamp = 0;
    bool latest_done = false;
    char path[COMIC_PATH_MAX + COMIC_NAME_MAX];
    for (int i = 0; i < s_vol_count; i++) {
        vol_path(i, path, sizeof(path));
        comic_progress_t p;
        if (!comic_progress_get(path, &p)) continue;
        if (p.done) s_ser_done++;
        if (p.stamp > stamp) { stamp = p.stamp; s_ser_resume = i; s_ser_page = p.page; latest_done = p.done; }
    }
    if (latest_done && s_ser_resume + 1 < s_vol_count) { s_ser_resume++; s_ser_page = 0; }
}

static void open_series(int index) {
    s_series = index;
    snprintf(s_series_path, sizeof(s_series_path), "%s", s_shelf[index].path);
    list_vols();
    series_stats();
    s_vol_page = s_ser_resume / ROWS_PER;
    s_view = V_SERIES;
}

static void draw_series(uint8_t* fb) {
    const comic_entry_t* e = &s_shelf[s_series];
    const series_geo_t g = series_geo();
    const int rows_per = ROWS_PER;
    // Metro 页头：上一层“漫画”，下面系列名（话数在下面的统计行里）。/ Metro header: the parent "漫画" above the
    // series name (the episode count is in the stats line below).
    tr_header(fb, T("漫画"), e->name);
    char line[96];
    draw_cover(fb, (EpdRect){TR_MARGIN, SER_COVER_Y, CELL_W, COVER_H}, e->path, e->name, false);
    char path[COMIC_PATH_MAX + COMIC_NAME_MAX];
    series_stats_line(line, sizeof(line));
    if (BIG) draw_split(fb, 222, g.stats_y, TR_S(30), TR_S(42), TR_W - TR_MARGIN - 222, line, true);
    else tr_text(fb, 222, 204, 30, line, EPD_DRAW_ALIGN_LEFT, true);
    const int resume = s_ser_resume;
    char vol[COMIC_NAME_MAX], text[COMIC_NAME_MAX + 48];
    if (s_vol_count) {
        vol_path(resume, path, sizeof(path));
        base_title(path, vol, sizeof(vol));
        snprintf(line, sizeof(line), T(" 第 %u 页"), (unsigned)s_ser_page + 1);
        text[0] = 0;
        utf8_append(text, sizeof(text), T("接着看："));
        utf8_append(text, sizeof(text), vol);
        utf8_append(text, sizeof(text), line);
        tr_fit(text, TR_S(28), TR_W - TR_MARGIN - 222);
        tr_text_dim(fb, 222, g.resume_y, TR_S(28), text, EPD_DRAW_ALIGN_LEFT);
    }
    tr_text_dim(fb, 222, g.dir_y, TR_S(28), s_ser_dir == 1 ? T("翻页：从右往左") : T("翻页：从左往右"), EPD_DRAW_ALIGN_LEFT);
    if (s_vol_count) {
        text[0] = 0;
        utf8_append(text, sizeof(text), T("继续看 "));
        utf8_append(text, sizeof(text), vol);
        tr_fit(text, TR_S(30), g.pill.width - TR_S(40));
        tr_pill(fb, g.pill, text, true, TR_S(30));
    }
    for (int k = 0; k < rows_per; k++) {
        const int i = s_vol_page * rows_per + k;
        if (i >= s_vol_count) break;
        const int y = g.rows_top + k * ROW_H;
        vol_path(i, path, sizeof(path));
        base_title(path, vol, sizeof(vol));
        comic_progress_t p;
        const bool has = comic_progress_get(path, &p);
        const bool now = has && i == resume && !p.done;
        char state[32];
        if (!has) snprintf(state, sizeof(state), T("未看"));
        else if (p.done) snprintf(state, sizeof(state), T("看完"));
        else snprintf(state, sizeof(state), "%s%u / %u", now ? T("在看 ") : "", (unsigned)p.page + 1, (unsigned)p.pages);
        // 话名让出右边状态的宽度。/ The episode name leaves room for the state on the right.
        tr_fit(vol, TR_S(32), BIG ? TR_W - 2 * TR_MARGIN - ttf_text_width_px(TR_S(28), state) - TR_S(20)
                                  : TR_W - 2 * TR_MARGIN - 200);
        tr_text(fb, TR_MARGIN, y + TR_S(14), TR_S(32), vol, EPD_DRAW_ALIGN_LEFT, now);
        if (now) tr_text(fb, TR_W - TR_MARGIN, y + TR_S(18), TR_S(28), state, EPD_DRAW_ALIGN_RIGHT, true);
        else tr_text_dim(fb, TR_W - TR_MARGIN, y + TR_S(18), TR_S(28), state, EPD_DRAW_ALIGN_RIGHT);
    }
    tr_pager(fb, SERIES_PAGER_Y, s_vol_page, vol_pages());
    tr_tab_bar(fb, TR_TAB_COMIC);
}

/* ---- 阅读器 / Reader ---- */

static void reader_close(void) {
    dec_idle();
    zip_close(s_zip);
    s_zip = NULL;
    heap_caps_free(s_pages);
    s_pages = NULL;
    s_page_count = 0;
}

static void save_progress(bool flush) {
    if (!s_book[0] || !s_page_count) return;
    comic_progress_t p = {0};
    comic_progress_get(s_book, &p);
    p.page = (uint16_t)s_cur;
    p.pages = (uint16_t)s_page_count;
    p.stamp = 0;
    p.done = p.done || s_mark_done;
    comic_progress_set(s_book, &p);
    if (flush) comic_progress_flush();
}


static const char* const* s_sort_names;
static int cmp_page(const void* a, const void* b) {
    return comic_name_cmp(s_sort_names[*(const int*)a], s_sort_names[*(const int*)b]);
}

// ComicInfo.xml 写了 Manga=YesAndRightToLeft 就默认从右往左。/ ComicInfo.xml Manga=YesAndRightToLeft means right-to-left.
static bool comicinfo_rtl(zip_reader_t* z) {
    const size_t n = zip_entry_count(z);
    for (size_t i = 0; i < n; i++) {
        const char* name = zip_entry_name(z, (int)i);
        const char* base = name ? strrchr(name, '/') : NULL;
        base = base ? base + 1 : name;
        if (!base || strcasecmp(base, "ComicInfo.xml")) continue;
        const size_t len = zip_entry_size(z, (int)i);
        if (!len || len > 65536) return false;
        char* xml = heap_caps_malloc(len + 1, PSRAM_CAPS);
        if (!xml) return false;
        bool rtl = false;
        if (zip_extract(z, (int)i, xml, len) == ESP_OK) {
            xml[len] = 0;
            rtl = strstr(xml, "YesAndRightToLeft") != NULL;
        }
        heap_caps_free(xml);
        return rtl;
    }
    return false;
}

// 打开一话：列出图片、按自然顺序排、定方向和起始页。新的一话打开成功才换掉当前这话，失败时原来的照常能读。
// start：-1 按进度（看完的从头），-2 最后一页（往回翻进上一话），其余为指定页。
// Open an episode: list images in natural order, set direction and the starting page. The current episode is only
// replaced once the new one opened, so a failure leaves it readable. start: -1 from progress (finished ones restart),
// -2 the last page (turning back into the previous episode), otherwise that page.
static bool reader_open(const char* path, const char* owner, int vol_index, int start) {
    zip_reader_t* z = NULL;
    if (zip_open(path, &z) != ESP_OK) {
        snprintf(s_message, sizeof(s_message), T("打不开这个 CBZ（文件损坏或不是 ZIP）"));
        return false;
    }
    const size_t n = zip_entry_count(z);
    int* pages = heap_caps_malloc((n ? n : 1) * sizeof(int), PSRAM_CAPS);
    char** names = heap_caps_calloc(n ? n : 1, sizeof(char*), PSRAM_CAPS);
    int count = 0;
    if (pages && names) {
        for (size_t i = 0; i < n; i++) {
            const char* name = zip_entry_name(z, (int)i);
            if (!name || !is_image_name(name)) continue;
            names[i] = heap_caps_malloc(strlen(name) + 1, PSRAM_CAPS);
            if (!names[i]) continue;
            strcpy(names[i], name);
            pages[count++] = (int)i;
        }
        s_sort_names = (const char* const*)names;
        qsort(pages, (size_t)count, sizeof(int), cmp_page);
    }
    if (names) for (size_t i = 0; i < n; i++) heap_caps_free(names[i]);
    heap_caps_free(names);
    if (!count) {
        heap_caps_free(pages);
        zip_close(z);
        snprintf(s_message, sizeof(s_message), T("这个 CBZ 里没有能显示的图片（支持 JPEG / PNG）"));
        return false;
    }
    if (s_page_count) save_progress(true);
    reader_close();
    covers_release();
    s_message[0] = 0;
    s_zip = z;
    s_pages = pages;
    s_page_count = count;
    s_mark_done = false;
    snprintf(s_book, sizeof(s_book), "%s", path);
    snprintf(s_owner, sizeof(s_owner), "%s", owner);
    base_title(path, s_book_title, sizeof(s_book_title));
    s_vol_index = vol_index;
    const int d = comic_direction_get(owner);
    s_rtl = d >= 0 ? d == 1 : comicinfo_rtl(s_zip);
    comic_progress_t p;
    if (start == -2) s_cur = s_page_count - 1;
    else if (start >= 0) s_cur = start < s_page_count ? start : s_page_count - 1;
    else if (comic_progress_get(path, &p) && p.page < s_page_count && !(p.done && p.page + 1 >= s_page_count)) s_cur = p.page;
    else s_cur = 0;
    s_toolbar = false;
    s_turns = 0;
    s_view = V_READ;
    s_prefetch_ok = false;
    want_page(s_cur);
    wait_target();
    save_progress(true);
    recent_reads_touch(path, true);
    return true;
}

static bool open_volume(int vol, int start) {
    if (s_series < 0 || vol < 0 || vol >= s_vol_count) return false;
    char path[COMIC_PATH_MAX + COMIC_NAME_MAX];
    vol_path(vol, path, sizeof(path));
    return reader_open(path, s_shelf[s_series].path, vol, start);
}

static int vol_index_of(const char* path) {
    const char* base = strrchr(path, '/');
    base = base ? base + 1 : path;
    for (int v = 0; v < s_vol_count; v++)
        if (!strcmp(s_vols[v], base)) return v;
    return -1;
}

// 打开某个路径（继续看用）：属于系列就先定位系列。/ Open a path (for "continue"), locating its series first.
static bool open_path(const char* path) {
    char dir[COMIC_PATH_MAX];
    if (parent_dir(path, dir, sizeof(dir)) && strcmp(dir, COMIC_ROOT)) {
        for (int i = 0; i < s_count; i++) {
            if (!s_shelf[i].series || strcmp(s_shelf[i].path, dir)) continue;
            open_series(i);
            int v = vol_index_of(path);
            if (v < 0) break;
            // 最近那话已看完且后面还有：直接看下一话。/ The latest episode is finished and more follow: open the next.
            comic_progress_t p;
            if (comic_progress_get(path, &p) && p.done && v + 1 < s_vol_count) return open_volume(v + 1, 0);
            return open_volume(v, -1);
        }
        snprintf(s_message, sizeof(s_message), T("找不到上次看的那一话"));
        s_view = V_SHELF;
        return false;
    }
    s_series = -1;
    s_series_path[0] = 0;
    return reader_open(path, path, -1, -1);
}

static void leave_reader(void) {
    save_progress(true);
    reader_close();
    const bool series = s_vol_index >= 0;
    scan();
    s_view = series && s_series >= 0 ? V_SERIES : V_SHELF;
    if (s_view == V_SERIES) {
        list_vols();
        series_stats();
        s_vol_page = s_vol_index / ROWS_PER;
    }
}

static void open_detail(const char* path, const char* name, bool series, view_t back);

// 退出阅读：系列里的一话回话列表，单本回它的详情。/ Leave the reader: a series episode returns to the episode list,
// a single book to its details.
static app_redraw_t reader_back(void) {
    save_progress(true);
    if (s_vol_index >= 0) { leave_reader(); return APP_REDRAW_FULL; }
    char name[COMIC_NAME_MAX];
    snprintf(name, sizeof(name), "%.120s", s_book_title);
    char path[COMIC_PATH_MAX];
    snprintf(path, sizeof(path), "%s", s_book);
    reader_close();
    scan();
    open_detail(path, name, false, V_SHELF);
    return APP_REDRAW_FULL;
}

static app_redraw_t step_redraw(void) {
    return ++s_turns % FULL_EVERY == 0 ? APP_REDRAW_FULL : APP_REDRAW_PAGE;
}

// 翻到相对的一页；越界就进上一话 / 下一话。/ Turn by delta; crossing the ends moves to the previous / next episode.
// 要显示的页好了：换上屏幕。/ The target is ready: put it on screen.
static app_redraw_t show_target(void) {
    s_cur = s_target;
    if (s_cur + 1 >= s_page_count) s_mark_done = true;
    PERF_LOG("comic show page %d", s_cur);
    // 这次刷完由下一轮 on_tick 放行预读下一页。/ The next on_tick allows prefetching the next page once this refresh
    // is done.
    s_prefetch_ok = false;
    save_progress(s_turns % FLUSH_EVERY == FLUSH_EVERY - 1);
    return step_redraw();
}

// 跳到第 page 页：好了马上刷，没好就等 on_tick 看到它好了再刷，主循环不等。/ Go to page: present at once when ready,
// else on_tick presents it once ready; the main loop never waits.
static app_redraw_t go_page(int page) {
    want_page(page);
    PERF_LOG("comic turn to %d: %s", page, target_ready() ? "ready" : "waiting");
    return target_ready() ? show_target() : APP_REDRAW_NONE;
}

// 翻到相对的一页；越界就进上一话 / 下一话。还在等的时候连按会接着往后算，一次跳过去。/ Turn by delta; crossing the ends
// moves to the previous / next episode. Presses while waiting count on from the pending page and jump there at once.
static app_redraw_t turn(int delta) {
    if (!s_page_count) return APP_REDRAW_NONE;
    const bool pending = s_target >= 0 && s_target != s_cur;
    const int base = pending ? s_target : s_cur;
    const int next = base + delta;
    if (next >= 0 && next < s_page_count) return go_page(next);
    // 还在等时越界的按键不换话，先等这一页出来。/ While waiting, a press past the ends does not switch episodes.
    if (pending) return APP_REDRAW_NONE;
    if (next >= s_page_count) {
        s_cur = s_page_count - 1;
        s_mark_done = true;
        save_progress(true);
        if (s_vol_index >= 0 && s_vol_index + 1 < s_vol_count) {
            // 打不开就停在这话，reader_open 已经写好原因。/ On failure stay here; reader_open set the reason.
            return open_volume(s_vol_index + 1, 0) ? APP_REDRAW_FULL : APP_REDRAW_PAGE;
        }
        snprintf(s_message, sizeof(s_message), T("已经是最后一页"));
        return APP_REDRAW_PAGE;
    }
    if (s_vol_index > 0) return open_volume(s_vol_index - 1, -2) ? APP_REDRAW_FULL : APP_REDRAW_PAGE;
    snprintf(s_message, sizeof(s_message), T("已经是第一页"));
    return APP_REDRAW_PAGE;
}

// 屏幕左边 / 左键：从右往左时是下一页。/ Left side / left key: the next page when reading right-to-left.
static app_redraw_t turn_left(void) { return turn(s_rtl ? 1 : -1); }
static app_redraw_t turn_right(void) { return turn(s_rtl ? -1 : 1); }

static void draw_toolbar(uint8_t* fb);

static void draw_reader(uint8_t* fb) {
    dec_lock();
    const slot_t* sl = slot_of(s_cur);
    const bool shown = sl && sl->frame;
    if (shown) memcpy(fb, sl->frame, (size_t)epd_width() * epd_height() / 2);
    const bool failed = sl && sl->failed;
    dec_unlock();
    if (failed) tr_wrap(fb, TR_MARGIN, TR_S(520), TR_W - 2 * TR_MARGIN, TR_S(32), TR_S(48), T("这一页设备解不了（渐进式 JPEG 太大，或格式不支持）。用传书网页重新上传这部漫画会自动转换。左右翻页继续。"), BIG ? 6 : 4);
    char label[200];
    snprintf(label, sizeof(label), "%d / %d", s_cur + 1, s_page_count);
    char name[200];
    snprintf(name, sizeof(name), "%s", s_book_title);
    tr_fit(name, TR_S(24), BIG ? TR_W - 2 * TR_MARGIN - ttf_text_width_px(TR_S(24), label) - TR_S(24)
                               : TR_W - 2 * TR_MARGIN - 160);
    tr_text(fb, TR_MARGIN, LABEL_Y, TR_S(24), name, EPD_DRAW_ALIGN_LEFT, false);
    tr_text(fb, TR_W - TR_MARGIN, LABEL_Y, TR_S(24), label, EPD_DRAW_ALIGN_RIGHT, false);
    if (s_message[0] && !s_toolbar) {
        epd_fill_rect((EpdRect){0, LABEL_Y - TR_S(50), TR_W, TR_S(44)}, UI_GRAY_WHITE, fb);
        tr_text(fb, TR_W / 2, LABEL_Y - TR_S(46), TR_S(26), s_message, EPD_DRAW_ALIGN_CENTER, true);
    }
    if (s_toolbar) draw_toolbar(fb);
}

// 工具条（盖在漫画页上的一层）：顶部像 Metro 页头（小号灰字“‹ 漫画”，下面细体标题），底部面板上沿一条粗黑线，里面页码、
// 进度、浅灰方块工具、自动翻页和上一话 / 下一话方框按钮。
// The toolbar, a layer over the comic page: the top looks like the Metro header (a small gray "‹ 漫画" over the
// title in light type); the bottom panel has a thick black top edge and holds pages, progress, light gray square tools,
// auto turn and the square previous / next episode buttons.
static void draw_toolbar(uint8_t* fb) {
    char label[200];
    epd_fill_rect((EpdRect){0, 0, TR_W, TR_S(120)}, UI_GRAY_WHITE, fb);
    thick_rule(fb, TR_S(120) - metro_t());
    tr_text(fb, TR_MARGIN, TR_S(20), TR_S(24), T("‹ 漫画"), EPD_DRAW_ALIGN_LEFT, true);
    char title[200];
    if (s_vol_index >= 0 && s_series >= 0) snprintf(title, sizeof(title), "%.80s · %.80s", s_shelf[s_series].name, s_book_title);
    else snprintf(title, sizeof(title), "%s", s_book_title);
    tr_fit(title, TR_S(40), TR_W - 2 * TR_MARGIN);
    tr_text(fb, TR_MARGIN - TR_S(2), TR_S(56), TR_S(36), title, EPD_DRAW_ALIGN_LEFT, false);
    epd_fill_rect((EpdRect){0, BAR_TOP, TR_W, TR_H - BAR_TOP}, UI_GRAY_WHITE, fb);
    thick_rule(fb, BAR_TOP);
    snprintf(label, sizeof(label), T("第 %d / %d 页"), s_cur + 1, s_page_count);
    tr_text_dim(fb, TR_MARGIN, BAR_TOP + TR_S(32), TR_S(28), label, EPD_DRAW_ALIGN_LEFT);
    if (s_vol_index >= 0) {
        snprintf(label, sizeof(label), T("第 %d / %d 话"), s_vol_index + 1, s_vol_count);
        tr_text_dim(fb, TR_W - TR_MARGIN, BAR_TOP + TR_S(32), TR_S(28), label, EPD_DRAW_ALIGN_RIGHT);
    }
    tr_progress(fb, TR_MARGIN, SEEK_Y, TR_W - 2 * TR_MARGIN, s_page_count ? (s_cur + 1) * 100 / s_page_count : 0);
    const int col = (TR_W - 2 * TR_MARGIN) / 3;
    for (int i = 0; i < 3; i++) {
        // 每个工具：浅灰方块里画图标，名字在下面。/ Each tool: the icon in a light gray square, its name below.
        const int cx = TR_MARGIN + col * i + col / 2, cy = TOOL_Y + TR_S(22);
        tr_key(fb, cx, cy, TR_S(34), NULL, false);
        const char* name;
        if (i == 0) {
            tr_icon_on(fb, TR_ICON_TOC, cx, cy, UI_GRAY_BLACK, TR_GRAY_SURFACE);
            name = s_vol_index >= 0 ? T("话列表") : T("详情");
        } else if (i == 1) {
            tr_text_on(fb, cx, cy - TR_S(17) - TR_S(2), TR_S(30), s_rtl ? "←" : "→", EPD_DRAW_ALIGN_CENTER, true,
                       UI_GRAY_BLACK, TR_GRAY_SURFACE);
            name = s_rtl ? T("右→左") : T("左→右");
        } else {
            tr_icon_on(fb, TR_ICON_COMIC, cx, cy, UI_GRAY_BLACK, TR_GRAY_SURFACE);
            name = T("漫画");
        }
        tr_text(fb, cx, TOOL_Y + TR_S(62), TR_S(26), name, EPD_DRAW_ALIGN_CENTER, false);
    }
    draw_auto_row(fb, AUTO_Y, s_auto_level);
    if (s_vol_index >= 0) {
        const int w = (TR_W - 2 * TR_MARGIN - TR_S(24)) / 2;
        tr_pill(fb, (EpdRect){TR_MARGIN, STEP_Y, w, TR_S(76)}, T("‹ 上一话"), false, TR_S(30));
        tr_pill(fb, (EpdRect){TR_W - TR_MARGIN - w, STEP_Y, w, TR_S(76)}, T("下一话 ›"), false, TR_S(30));
    }
    if (s_message[0]) tr_text(fb, TR_W / 2, TR_H - TR_S(40), TR_S(24), s_message, EPD_DRAW_ALIGN_CENTER, false);
}

/* ---- 详情 / Detail ---- */

static void open_detail(const char* path, const char* name, bool series, view_t back) {
    snprintf(s_detail_path, sizeof(s_detail_path), "%s", path);
    snprintf(s_detail_name, sizeof(s_detail_name), "%s", name);
    s_detail_series = series;
    s_detail_back = back;
    s_confirm_delete = false;
    s_message[0] = 0;
    s_view = V_DETAIL;
    // 文件信息在这里查好，render 只画。/ Look up file info here so render only draws.
    struct stat st;
    s_detail_info[1][0] = 0;
    if (series) {
        char (*names)[COMIC_NAME_MAX] = heap_caps_malloc(COMIC_NAME_MAX * COMIC_VOLUME_MAX, PSRAM_CAPS);
        const int n = names ? comic_store_volumes(path, names, COMIC_VOLUME_MAX) : 0;
        heap_caps_free(names);
        snprintf(s_detail_info[0], sizeof(s_detail_info[0]), T("系列 · %d 话"), n);
    } else {
        if (stat(path, &st) == 0) snprintf(s_detail_info[0], sizeof(s_detail_info[0]), "CBZ · %.1f MB", st.st_size / 1048576.0);
        else snprintf(s_detail_info[0], sizeof(s_detail_info[0]), "CBZ");
        comic_progress_t p;
        if (comic_progress_get(path, &p)) {
            if (p.done) snprintf(s_detail_info[1], sizeof(s_detail_info[1]), T("已看完"));
            else snprintf(s_detail_info[1], sizeof(s_detail_info[1]), T("看到第 %u / %u 页"), (unsigned)p.page + 1, (unsigned)p.pages);
        }
    }
}

// Metro 页头下面：名字（最多三行）、信息、提示，再下面两个方框按钮。页头比原来的标题行低 d，下面整体下移 d；放大后连下面的
// 提示一起放不下屏幕时按钮整体上移。
// Under the Metro header: the name (up to three lines), info and a note, then two square buttons. The header ends d
// below the old title line, so everything moves down by d; scaled up, when the buttons and the message below no
// longer fit the screen they move up together.
#define DETAIL_D (TR_HEAD_BOTTOM - TR_S(190))
static int detail_top(void) {
    const int fit = TR_H - TR_S(16) - TR_S(28) - TR_S(38) - TR_S(84) - TR_S(24) - TR_S(84);
    return TR_S(640) + DETAIL_D < fit ? TR_S(640) + DETAIL_D : fit;
}
#define DETAIL_CLEAR (EpdRect){TR_MARGIN, detail_top(), TR_W - 2 * TR_MARGIN, TR_S(84)}
#define DETAIL_DELETE (EpdRect){TR_MARGIN, detail_top() + TR_S(108), TR_W - 2 * TR_MARGIN, TR_S(84)}
// 删除确认条：从顶上落下，“确认删除”黑底在左、“取消”在右。/ The delete band drops from the top with "确认删除"
// black on the left and "取消" on the right.
#define ASK_H TR_S(460)
#define ASK_BTN_Y (ASK_H - TR_S(40) - TR_BUTTON_H)

static const char* detail_note(void) {
    return s_detail_series ? T("删除会删掉这个文件夹里的全部 CBZ。") : T("删除只删这一个 CBZ 文件。");
}

static void draw_delete_ask(uint8_t* fb) {
    // 下面的页面压暗（隔点画 0x80），只是提示点不到。/ Dim the page underneath to show it is out of reach.
    for (int y = ASK_H; y < TR_H; y += 2)
        for (int x = (y / 2) % 2; x < TR_W; x += 2) epd_draw_pixel(x, y, 0x80, fb);
    const int top = tr_band(fb, ASK_H);
    tr_text(fb, TR_MARGIN, top, TR_S(44), s_detail_series ? T("删除这个文件夹？") : T("删除这个文件？"),
            EPD_DRAW_ALIGN_LEFT, true);
    tr_wrap(fb, TR_MARGIN, top + TR_S(80), TR_W - 2 * TR_MARGIN, TR_S(28), TR_S(42), detail_note(), 3);
    const char* labels[2] = {T("确认删除"), T("取消")};
    const bool filled[2] = {true, false};
    tr_buttons(fb, ASK_BTN_Y, labels, filled, 2);
}

static void draw_detail(uint8_t* fb) {
    // Metro 页头：上一层（话列表进来是系列名，否则“漫画”），下面“系列详情 / 漫画详情”。/ Metro header: the parent (the
    // series name when opened from the episode list, else "漫画") above "系列详情 / 漫画详情".
    char crumb[COMIC_NAME_MAX];
    snprintf(crumb, sizeof(crumb), "%s",
             s_detail_back == V_SERIES && s_series >= 0 && s_series < s_count ? s_shelf[s_series].name : T("漫画"));
    tr_fit(crumb, TR_S(26), TR_W - 2 * TR_MARGIN - TR_S(48));
    tr_header(fb, crumb, s_detail_series ? T("系列详情") : T("漫画详情"));
    tr_wrap(fb, TR_MARGIN, TR_S(190) + DETAIL_D, TR_W - 2 * TR_MARGIN, TR_S(40), TR_S(56), s_detail_name, 3);
    tr_text_dim(fb, TR_MARGIN, TR_S(380) + DETAIL_D, TR_S(30), s_detail_info[0], EPD_DRAW_ALIGN_LEFT);
    if (s_detail_info[1][0])
        tr_text_dim(fb, TR_MARGIN, TR_S(430) + DETAIL_D, TR_S(30), s_detail_info[1], EPD_DRAW_ALIGN_LEFT);
    tr_text_dim(fb, TR_MARGIN, TR_S(520) + DETAIL_D, TR_S(26), detail_note(), EPD_DRAW_ALIGN_LEFT);
    tr_pill(fb, DETAIL_CLEAR, s_detail_series ? T("清除这部的全部进度") : T("清除进度"), false, TR_S(32));
    tr_pill(fb, DETAIL_DELETE, T("删除"), false, TR_S(32));
    if (s_message[0])
        tr_text(fb, TR_W / 2, DETAIL_DELETE.y + TR_S(84) + TR_S(38), TR_S(28), s_message, EPD_DRAW_ALIGN_CENTER, false);
    if (s_confirm_delete) draw_delete_ask(fb);
}

static app_redraw_t detail_back(void) {
    s_view = s_detail_back;
    if (s_view == V_SERIES && s_series >= 0) {
        if (!list_vols()) s_view = V_SHELF;
        else series_stats();
    }
    return APP_REDRAW_PAGE;
}

static app_redraw_t delete_detail(void);

static app_redraw_t touch_detail(uint16_t x, uint16_t y) {
    if (s_confirm_delete) {
        // 确认条开着：点“确认删除”才删，点别处都是取消。/ With the band open only "确认删除" deletes; any other tap
        // cancels.
        s_confirm_delete = false;
        if (tr_buttons_hit(ASK_BTN_Y, 2, x, y) != 0) return APP_REDRAW_PAGE;
        return delete_detail();
    }
    // 点 Metro 页头返回。/ Tapping the Metro header goes back.
    if (tr_header_hit(x, y)) return detail_back();
    if (ui_rect_hit(DETAIL_CLEAR, x, y)) {
        comic_progress_forget(s_detail_path);
        snprintf(s_message, sizeof(s_message), comic_progress_flush() == ESP_OK ? T("进度已清除") : T("保存失败，检查 TF 卡"));
        // 内存里的表已经清掉；按它重算“继续看”，卡片不再指向刚清的那一话。
        // The in-memory table is already cleared; recompute "continue" from it so the card no longer points at the cleared episode.
        load_last();
        s_detail_info[1][0] = 0;
        s_confirm_delete = false;
        return APP_REDRAW_PAGE;
    }
    if (ui_rect_hit(DETAIL_DELETE, x, y)) {
        s_confirm_delete = true;
        return APP_REDRAW_PAGE;
    }
    return APP_REDRAW_NONE;
}

// 确认后删除。/ Delete after confirmation.
static app_redraw_t delete_detail(void) {
    const esp_err_t err = comic_store_delete(s_detail_path);
    s_confirm_delete = false;
    // 删了单本或系列回书架；删了系列里的一话回话列表。/ Deleting a single or series returns to the shelf; an
    // episode returns to the list.
    const bool episode = s_detail_back == V_SERIES && !s_detail_series;
    scan();
    snprintf(s_message, sizeof(s_message), err == ESP_OK ? T("已删除") : T("删除没有完成，检查 TF 卡"));
    if (episode && s_series >= 0 && s_series < s_count) {
        s_detail_back = V_SERIES;
        return detail_back();
    }
    s_view = V_SHELF;
    return APP_REDRAW_PAGE;
}

/* ---- 触摸 / Touch ---- */

static int shelf_hit(uint16_t x, uint16_t y) {
    const shelf_geo_t g = shelf_geo();
    for (int k = 0; k < 3 * g.rows; k++) {
        const int i = s_page * 3 * g.rows + k;
        if (i >= s_count) break;
        const int cx = g.x[k % 3], cy = cell_y(&g, k);
        if (x >= cx && x < cx + g.text_w && y + 12 >= cy && y < cy + g.h + CELL_TEXT_H) return i;
    }
    return -1;
}

static app_redraw_t open_entry(int i) {
    s_message[0] = 0;
    if (s_shelf[i].series) { open_series(i); return APP_REDRAW_PAGE; }
    s_series = -1;
    s_series_path[0] = 0;
    return reader_open(s_shelf[i].path, s_shelf[i].path, -1, -1) ? APP_REDRAW_FULL : APP_REDRAW_PAGE;
}

// 网上书源页（app_opds.c）。/ The online sources page (app_opds.c).
extern const app_desc_t app_opds;
void app_opds_open_for_comics(void);

static app_redraw_t tap_shelf(app_ctx_t* ctx, uint16_t x, uint16_t y) {
    if (tr_nav_touch(ctx, x, y, TR_TAB_COMIC)) return APP_REDRAW_NONE;
    if (y >= TR_S(86) && y < TR_S(150) && x >= IMPORT_X - 10 - TR_S(72) && x < IMPORT_X - 10) {
        app_opds_open_for_comics();
        ctx->request_app = &app_opds;
        return APP_REDRAW_NONE;
    }
    if (y >= TR_S(86) && y < TR_S(150) && x >= IMPORT_X - 10) {
        // 先到“设置 › 传书”选 Wi-Fi 还是 USB。/ Go to Settings > Transfer to pick Wi-Fi or USB.
        app_tr_settings_request_transfer();
        ctx->request_app = tr_nav_tab_app(TR_TAB_SETTINGS);
        return APP_REDRAW_NONE;
    }
    if (ui_rect_hit(SORT_PILL, x, y)) {
        s_sort_name = !s_sort_name;
        s_page = 0;
        scan();
        return APP_REDRAW_PAGE;
    }
    if (!s_count) return APP_REDRAW_NONE;
    if (s_last[0] && ui_rect_hit(CARD, x, y)) {
        s_message[0] = 0;
        return open_path(s_last) ? APP_REDRAW_FULL : APP_REDRAW_PAGE;
    }
    const int pg = tr_pager_hit(PAGER_Y, x, y);
    if (pg) {
        const int next = s_page + pg;
        if (next < 0 || next >= shelf_pages()) return APP_REDRAW_NONE;
        s_page = next;
        return APP_REDRAW_PAGE;
    }
    const int i = shelf_hit(x, y);
    return i >= 0 ? open_entry(i) : APP_REDRAW_NONE;
}

static app_redraw_t tap_series(app_ctx_t* ctx, uint16_t x, uint16_t y) {
    if (tr_nav_touch(ctx, x, y, TR_TAB_COMIC)) return APP_REDRAW_NONE;
    // 点 Metro 页头返回书架。/ Tapping the Metro header returns to the shelf.
    if (tr_header_hit(x, y)) { s_view = V_SHELF; s_message[0] = 0; return APP_REDRAW_PAGE; }
    if (s_vol_count && ui_rect_hit(CONTINUE_PILL, x, y)) {
        return open_volume(s_ser_resume, s_ser_page) ? APP_REDRAW_FULL : APP_REDRAW_PAGE;
    }
    const int pg = tr_pager_hit(SERIES_PAGER_Y, x, y);
    if (pg) {
        const int next = s_vol_page + pg;
        if (next < 0 || next >= vol_pages()) return APP_REDRAW_NONE;
        s_vol_page = next;
        return APP_REDRAW_PAGE;
    }
    const int top = ROWS_TOP, rows = ROWS_PER;
    if (y >= top && y < top + rows * ROW_H) {
        const int i = s_vol_page * rows + (y - top) / ROW_H;
        if (i < s_vol_count) return open_volume(i, -1) ? APP_REDRAW_FULL : APP_REDRAW_PAGE;
    }
    return APP_REDRAW_NONE;
}

static app_redraw_t toggle_direction(void) {
    s_rtl = !s_rtl;
    comic_direction_set(s_owner, s_rtl);
    comic_progress_flush();
    s_ser_dir = s_rtl ? 1 : 0;
    return APP_REDRAW_PAGE;
}

static app_redraw_t tap_reader(uint16_t x, uint16_t y) {
    if (!s_toolbar) {
        s_message[0] = 0;
        if (x < TR_W / 3) return turn_left();
        if (x >= TR_W * 2 / 3) return turn_right();
        s_toolbar = true;
        return APP_REDRAW_PAGE;
    }
    if (y < TR_S(120)) {
        if (x < TR_S(200)) { leave_reader(); return APP_REDRAW_FULL; }
        return APP_REDRAW_NONE;
    }
    if (y < BAR_TOP) { s_toolbar = false; s_message[0] = 0; return APP_REDRAW_PAGE; }
    if (y >= SEEK_Y - TR_S(30) && y < SEEK_Y + TR_S(34) && x >= TR_MARGIN && x < TR_W - TR_MARGIN) {
        int page = (x - TR_MARGIN) * s_page_count / (TR_W - 2 * TR_MARGIN);
        if (page >= s_page_count) page = s_page_count - 1;
        return go_page(page);
    }
    const int step = auto_turn_row_hit(AUTO_Y, x, y);
    if (step) {
        s_auto_level = auto_turn_step(s_auto_level, step);
        app_settings_set_auto_turn(true, (uint8_t)s_auto_level);
        return APP_REDRAW_PAGE;
    }
    if (y >= TOOL_Y - TR_S(10) && y < TOOL_Y + TR_S(100)) {
        const int col = (x - TR_MARGIN) * 3 / (TR_W - 2 * TR_MARGIN);
        if (col == 0) return reader_back();
        if (col == 1) return toggle_direction();
        if (col == 2) {
            leave_reader();
            s_view = V_SHELF;
            return APP_REDRAW_FULL;
        }
    }
    if (s_vol_index >= 0 && y >= STEP_Y && y < STEP_Y + TR_S(76)) {
        const int vol = x < TR_W / 2 ? s_vol_index - 1 : s_vol_index + 1;
        if (vol < 0 || vol >= s_vol_count) {
            snprintf(s_message, sizeof(s_message), vol < 0 ? T("已经是第一话") : T("已经是最后一话"));
            return APP_REDRAW_PAGE;
        }
        save_progress(true);
        return open_volume(vol, -1) ? APP_REDRAW_FULL : APP_REDRAW_PAGE;
    }
    return APP_REDRAW_NONE;
}

static app_redraw_t list_turn(int dir) {
    if (s_view == V_SHELF) {
        const int next = s_page + dir;
        if (next < 0 || next >= shelf_pages()) return APP_REDRAW_NONE;
        s_page = next;
        return APP_REDRAW_PAGE;
    }
    if (s_view == V_SERIES) {
        const int next = s_vol_page + dir;
        if (next < 0 || next >= vol_pages()) return APP_REDRAW_NONE;
        s_vol_page = next;
        return APP_REDRAW_PAGE;
    }
    return APP_REDRAW_NONE;
}

static app_redraw_t on_gesture(app_ctx_t* ctx, const ui_gesture_event_t* ev) {
    const uint16_t x = ev->x0, y = ev->y0;
    // 碰屏幕就重新计时。/ Any touch restarts the auto-turn countdown.
    s_auto_ms = ctx->now_ms;
    s_auto_done = false;
    if (ev->type == UI_GESTURE_LONG_PRESS) {
        if (s_view == V_SHELF) {
            const int i = shelf_hit(x, y);
            if (i >= 0) { open_detail(s_shelf[i].path, s_shelf[i].name, s_shelf[i].series, V_SHELF); return APP_REDRAW_PAGE; }
        } else if (s_view == V_SERIES && y >= ROWS_TOP && y < ROWS_TOP + ROWS_PER * ROW_H) {
            const int i = s_vol_page * ROWS_PER + (y - ROWS_TOP) / ROW_H;
            if (i < s_vol_count) {
                char path[COMIC_PATH_MAX + COMIC_NAME_MAX], name[COMIC_NAME_MAX];
                vol_path(i, path, sizeof(path));
                base_title(path, name, sizeof(name));
                open_detail(path, name, false, V_SERIES);
                return APP_REDRAW_PAGE;
            }
        }
        return APP_REDRAW_NONE;
    }
    if (ev->type == UI_GESTURE_TAP) {
        switch (s_view) {
        case V_SHELF: return tap_shelf(ctx, x, y);
        case V_SERIES: return tap_series(ctx, x, y);
        case V_READ: return tap_reader(x, y);
        case V_DETAIL: return touch_detail(x, y);
        }
        return APP_REDRAW_NONE;
    }
    // 滑动：列表翻整页；阅读时左右滑翻页，方向跟着阅读方向走。/ Swipes turn whole list pages; while reading, horizontal
    // swipes turn pages following the reading direction.
    if (s_view == V_READ) {
        if (s_toolbar) return APP_REDRAW_NONE;
        if (ev->type == UI_GESTURE_SWIPE_L) return turn_right();
        if (ev->type == UI_GESTURE_SWIPE_R) return turn_left();
        return APP_REDRAW_NONE;
    }
    if (ev->type == UI_GESTURE_SWIPE_L || ev->type == UI_GESTURE_SWIPE_U) return list_turn(1);
    if (ev->type == UI_GESTURE_SWIPE_R || ev->type == UI_GESTURE_SWIPE_D) return list_turn(-1);
    return APP_REDRAW_NONE;
}

static app_redraw_t on_key(app_ctx_t* ctx, int key) {
    s_auto_ms = ctx->now_ms;
    s_auto_done = false;
    // 三键统一：左键只管返回，中键回阅读首页，右键看漫画时翻下一页（按阅读方向）、话列表翻下一屏、书架上切到下一个功能。
    // The keys are uniform: left only goes back, the middle key goes to the reading home, and right turns to the next
    // page while reading (in reading order), the next screen in the episode list, and the next feature on the shelf.
    if (key == UI_KEY_2) {
        if (s_view == V_READ) save_progress(true);
        s_toolbar = false;
        // 中键回主页（阅读首页）。/ The home key returns to the reading home.
        ctx->request_app = app_home_page();
        return APP_REDRAW_NONE;
    }
    if (s_view == V_READ) {
        s_message[0] = 0;
        if (key == UI_KEY_1) {
            if (s_toolbar) { s_toolbar = false; return APP_REDRAW_PAGE; }
            return reader_back();
        }
        if (key == UI_KEY_3) { s_toolbar = false; return turn(1); }
        return APP_REDRAW_NONE;
    }
    if (key == UI_KEY_1) {
        if (s_view == V_DETAIL && s_confirm_delete) { s_confirm_delete = false; return APP_REDRAW_PAGE; }
        if (s_view == V_DETAIL) return detail_back();
        if (s_view == V_SERIES) { s_view = V_SHELF; return APP_REDRAW_PAGE; }
        return APP_REDRAW_NONE;
    }
    if (key != UI_KEY_3 || s_view == V_DETAIL) return APP_REDRAW_NONE;
    if (s_view == V_SHELF) { ctx->request_menu = true; return APP_REDRAW_NONE; }
    return list_turn(1);
}

/* ---- 生命周期 / Lifecycle ---- */

static void render(app_ctx_t* ctx, uint8_t* fb) {
    (void)ctx;
    ui_clear_page(fb);
    if (s_view == V_READ) { draw_reader(fb); return; }
    tr_status_bar(fb);
    if (s_view == V_SERIES && s_series >= 0) draw_series(fb);
    else if (s_view == V_DETAIL) draw_detail(fb);
    else draw_shelf(fb);
}

// 书架上缺的封面一次生成一张，看得见的都齐了整页刷新一次；阅读时预解码下一页。
// Build one missing visible cover per tick and redraw once they are all there; while reading, prefetch the next page.
// 阅读统计：看漫画页开着时每次动作计一次，不在看漫画页就停。/ Reading statistics: every action counts while the
// comic reader is open; anywhere else the timing stops.
static void stats_note(const app_ctx_t* ctx) {
    if (s_view == V_READ && s_book[0])
        reading_stats_activity(READING_COMIC, s_book, ctx->now_ms, reading_stats_wall());
    else
        reading_stats_pause(ctx->now_ms, reading_stats_wall());
}

// 这一屏要用、还没有的封面里，从第 *at 个往后找一个；没有返回 NULL。/ The next missing cover among those this screen shows,
// starting at *at; NULL when none is left.
static const comic_entry_t* cover_missing(int* at) {
    if (s_view == V_SERIES) {
        if (*at > 0 || s_series < 0 || s_series >= s_count) return NULL;
        *at = 1;
        return cover_find(s_shelf[s_series].path) ? NULL : &s_shelf[s_series];
    }
    if (s_view != V_SHELF) return NULL;
    // 0 是“继续看”那一本，后面是这一页的格子。/ 0 is the continue-reading item, then this page's cells.
    for (; *at <= PER_PAGE; ) {
        const int k = (*at)++;
        if (k == 0) {
            if (!s_last[0] || cover_find(s_last_owner)) continue;
            for (int i = 0; i < s_count; i++)
                if (!strcmp(s_shelf[i].path, s_last_owner)) return &s_shelf[i];
            continue;
        }
        const int i = s_page * PER_PAGE + k - 1;
        if (i < s_count && !cover_find(s_shelf[i].path)) return &s_shelf[i];
    }
    return NULL;
}

// 画书架或话列表之前先读好卡上有缓存的封面，一次刷完；没有缓存的留给 on_tick 生成。/ Before the shelf or episode list is
// drawn, load the covers cached on the card so one refresh is enough; the rest are left for on_tick to build.
static app_redraw_t with_covers(app_redraw_t r) {
    if (r != APP_REDRAW_PAGE && r != APP_REDRAW_FULL) return r;
    char src[COMIC_PATH_MAX + COMIC_NAME_MAX], cache[96];
    int at = 0;
    for (const comic_entry_t* e; (e = cover_missing(&at)) != NULL; )
        if (cover_paths(e, src, cache)) cover_load(e, cache);
    return r;
}

static app_redraw_t on_tick(app_ctx_t* ctx) {
    // 上一次换页的刷屏已经结束：放后台去预读。/ The last page refresh is over: let the background prefetch.
    if (!s_prefetch_ok && s_view == V_READ && s_zip && s_target >= 0 && s_target == s_cur) {
        s_prefetch_ok = true;
        dec_kick();
    }
    if (s_view != V_READ) reading_stats_pause(ctx->now_ms, reading_stats_wall());
    if (ctx->touch && ctx->touch->touched) { s_auto_ms = ctx->now_ms; return APP_REDRAW_NONE; }
    if (ctx->consumed) return APP_REDRAW_NONE;
    tr_time_poll();
    if (s_view == V_READ) {
        // 定时自动翻页：工具条开着暂停；最后一话的最后一页停下，碰一下屏幕再继续。
        // Timed auto turn: paused by the toolbar; stops on the last page of the last episode until the next touch.
        const bool auto_on = s_zip && !s_toolbar && s_auto_level > 0 && !s_auto_done;
        // 刚开始、或隔了很久才又跑到这里（锁屏、菜单）：从现在重新计时，不立刻翻。
        // Just started, or a long gap since the last tick (lock screen, menu): restart the countdown instead of turning.
        if (auto_on && (!s_auto_was_on || ctx->now_ms - s_auto_tick > 1500)) s_auto_ms = ctx->now_ms;
        s_auto_was_on = auto_on;
        s_auto_tick = ctx->now_ms;
        auto_turn_set_active(auto_on);
        if (auto_on && ctx->now_ms - s_auto_ms >= auto_turn_ms(s_auto_level)) {
            s_auto_ms = ctx->now_ms;
            const bool last = s_cur + 1 >= s_page_count && !(s_vol_index >= 0 && s_vol_index + 1 < s_vol_count);
            if (last) {
                s_auto_done = true;
                auto_turn_set_active(false);
                snprintf(s_message, sizeof(s_message), T("已到最后一页，自动翻页停了"));
                return APP_REDRAW_PAGE;
            }
            s_message[0] = 0;
            const app_redraw_t r = turn(1);
            stats_note(ctx);
            return r;
        }
        // 等着的那一页后台解好了就刷上去；解失败先放缓存重试一次。/ Present the awaited page once the background has
        // it; a failure first retries once after reclaiming.
        if (s_zip && s_target >= 0 && s_target != s_cur && target_ready() && !target_retry()) return show_target();
        return APP_REDRAW_NONE;
    }
    auto_turn_set_active(false);
    s_auto_was_on = false;
    if (s_view != V_SHELF && s_view != V_SERIES) return APP_REDRAW_NONE;
    int at = 0;
    const comic_entry_t* need = cover_missing(&at);
    if (need) {
        cover_build(need);
        s_cover_built = true;
        return APP_REDRAW_NONE;
    }
    if (!s_cover_built) return APP_REDRAW_NONE;
    s_cover_built = false;
    return APP_REDRAW_PAGE;
}

// 别的页（阅读首页）要打开的一话，进页扫描完就打开。/ An episode another page (the reading home) asked to open; it
// opens once the shelf is scanned on entry.
static char s_open_request[COMIC_PATH_MAX];

void app_comic_request_open(const char* path) {
    snprintf(s_open_request, sizeof(s_open_request), "%s", path ? path : "");
}

static void on_enter(app_ctx_t* ctx) {
    mem_reclaim_register(comic_reclaim);
    (void)ctx;
    if (!s_shelf) s_shelf = heap_caps_calloc(COMIC_SHELF_MAX, sizeof(*s_shelf), PSRAM_CAPS);
    if (!s_vols) s_vols = heap_caps_calloc(COMIC_VOLUME_MAX, COMIC_NAME_MAX, PSRAM_CAPS);
    s_target = -1;
    s_message[0] = 0;
    s_auto_level = app_settings_auto_turn(true);
    s_auto_ms = ctx->now_ms;
    s_auto_done = false;
    s_auto_was_on = false;
    // 进度表每次进页都从卡上重读，换过卡也不会把旧表写到新卡上。/ Reload the progress table from the card on every
    // entry so a swapped card never receives the old table.
    comic_progress_drop();
    scan();
    // 显示大小可能变了，每页行数跟着变：话列表页码夹回范围。/ The display size may have changed and with it the rows
    // per page: clamp the episode page.
    if (s_vol_page >= vol_pages()) s_vol_page = vol_pages() - 1;
    if (s_vol_page < 0) s_vol_page = 0;
    if (s_open_request[0]) {
        char path[COMIC_PATH_MAX];
        snprintf(path, sizeof(path), "%s", s_open_request);
        s_open_request[0] = 0;
        if (s_page_count) save_progress(true);
        s_book[0] = 0;
        s_page_count = 0;
        if (open_path(path)) return;
        if (s_view == V_READ) s_view = V_SHELF;
    }
    // 锁屏或切页回来时按路径找回那一话，接着刚才那一页。/ Coming back from the lock screen or another page finds the
    // episode by path and resumes the same page.
    if (s_view == V_READ && s_book[0]) {
        char book[COMIC_PATH_MAX], owner[COMIC_PATH_MAX];
        snprintf(book, sizeof(book), "%s", s_book);
        snprintf(owner, sizeof(owner), "%s", s_owner);
        const int page = s_cur;
        s_book[0] = 0;
        s_page_count = 0;
        if (s_series >= 0 && s_series < s_count && s_shelf[s_series].series && list_vols()) {
            const int v = vol_index_of(book);
            if (v >= 0 && open_volume(v, page)) return;
        } else if (reader_open(book, owner, -1, page)) {
            return;
        }
        s_view = V_SHELF;
    }
    if (s_view == V_SERIES && (s_series < 0 || s_series >= s_count || !s_shelf[s_series].series)) s_view = V_SHELF;
    if (s_view == V_SERIES) { list_vols(); series_stats(); }
    if (s_view == V_DETAIL) s_view = V_SHELF;
    with_covers(APP_REDRAW_FULL);
}

static void comic_on_exit(app_ctx_t* ctx) {
    reading_stats_pause(ctx->now_ms, reading_stats_wall());
    mem_reclaim_unregister(comic_reclaim);
    auto_turn_set_active(false);
    save_progress(false);
    comic_progress_flush();
    // 保留 s_view / s_book，回来时接着读；文件和缓冲都放掉。/ Keep s_view / s_book to resume; release files and buffers.
    dec_idle();
    zip_close(s_zip);
    s_zip = NULL;
    heap_caps_free(s_pages);
    s_pages = NULL;
    s_page_count = 0;
    covers_release();
    // 进度表、书架和话名表离开就放掉，进页时 on_enter 重新分配、重读重扫。
    // The progress table, shelf and episode names are freed on leaving; on_enter allocates, rereads and rescans them.
    comic_progress_release();
    heap_caps_free(s_shelf);
    s_shelf = NULL;
    s_count = 0;
    heap_caps_free(s_vols);
    s_vols = NULL;
    s_vol_count = 0;
}

// 每次锁屏前（含浅睡）把正在看的这一页写回卡上；不画屏、不关文件。没在看就什么也不做。
// Before every lock, light sleep included, write the current page to the card; no drawing, files stay open. Nothing to do
// when not reading.
static void comic_on_lock(app_ctx_t* ctx) {
    reading_stats_pause(ctx->now_ms, reading_stats_wall());
    if (s_view != V_READ || !s_page_count) return;
    save_progress(true);
}

static void on_media_lost(app_ctx_t* ctx) {
    (void)ctx;
    // 先尽量把上次落盘后翻过的页写回去，失败也照常收尾；卡已失效时写入只会失败，不会写到别的卡上。
    // Try to save pages turned since the last flush first and close as usual on failure; with the card gone the write just fails.
    save_progress(false);
    (void)comic_progress_flush();
    reader_close();
    covers_release();
    comic_progress_drop();
    reading_stats_drop();
    s_book[0] = 0;
    s_view = V_SHELF;
    s_series = -1;
    s_series_path[0] = 0;
    s_count = 0;
    s_last[0] = 0;
}

// 触摸和按键处理完记一次阅读动作（或离开看漫画页时停止计时）。/ After touch and key handling, note a reading action
// (or stop timing when the reader was left).
// 实体翻页键：看漫画时按阅读顺序翻上一页 / 下一页（工具条开着先收起），书架和话列表翻上一屏 / 下一屏。/ Physical page
// keys: while reading they turn to the previous / next page in reading order (closing the toolbar first), and the
// shelf and episode list move a screen.
static app_redraw_t on_page(app_ctx_t* ctx, int dir) {
    s_auto_ms = ctx->now_ms;
    s_auto_done = false;
    if (s_view == V_READ) {
        s_message[0] = 0;
        s_toolbar = false;
        return turn(dir);
    }
    if (s_view == V_DETAIL) return APP_REDRAW_NONE;
    return list_turn(dir);
}
static app_redraw_t page_stats(app_ctx_t* ctx, int dir) {
    const app_redraw_t r = with_covers(on_page(ctx, dir));
    stats_note(ctx);
    return r;
}
static app_redraw_t gesture_stats(app_ctx_t* ctx, const ui_gesture_event_t* ev) {
    const app_redraw_t r = with_covers(on_gesture(ctx, ev));
    stats_note(ctx);
    return r;
}
static app_redraw_t key_stats(app_ctx_t* ctx, int key) {
    const app_redraw_t r = with_covers(on_key(ctx, key));
    stats_note(ctx);
    return r;
}

const app_desc_t app_comic = {
    .title = N_("漫画"),
    .detail = N_("TF 卡上的 CBZ"),
    .enter_full = true,
    .owns_keys = true,
    .tab_nav = true,
    .render = render,
    .on_enter = on_enter,
    .on_exit = comic_on_exit,
    .on_media_lost = on_media_lost,
    .on_lock = comic_on_lock,
    .on_gesture = gesture_stats,
    .on_key = key_stats,
    .on_page = page_stats,
    .on_tick = on_tick,
};
