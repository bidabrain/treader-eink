/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 字体。选 TTF、看排版；预览上方一排选字重。点页头回设置。
 *
 * Fonts. Pick a TTF and preview type; a row above the preview picks the
 * weight. Tap the header to go back to Settings.
 *
 * 冻结：列表是 Metro 列表项（tr_item，在用的粗黑、其余灰），行高 TR_ITEM_H，放不下时压到 FONT_ITEM_MIN；
 * 字重是 tr_segment，翻页是 tr_pager；行数和样本数由剩余高度解出；换字体或字重整屏 GC16。
 * 决策变更（2026-12-20）：原来列表走 UI_BTN_H 的圆角选择框、底栏“返回设置”加菜单把手；用户选定所有页面统一成
 * Metro 风格，本页改成状态栏、Metro 页头（点页头返回）和底部标签栏。
 * Frozen: the list is Metro items (tr_item, the font in use bold black, others gray) TR_ITEM_H tall, squeezed down to
 * FONT_ITEM_MIN when short; the weight is a tr_segment and paging a tr_pager; row and sample counts come from leftover
 * height; switching font or weight is a full-screen GC16.
 * Decision change (2026-12-20): the list used rounded UI_BTN_H choice boxes with a "Back to Settings" bar and the menu
 * handle; the user chose to unify every page in the Metro style, so this page now has the status bar, a Metro header
 * (tap it to go back) and the tab bar.
 */

#include <stdio.h>
#include <string.h>

#include "app.h"
#include "book_store.h"
#include "display.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "tr_board.h"
#include "settings.h"
#include "ttf_font.h"
#include "ui_kit.h"
#include "tr_nav.h"
#include "tr_ui.h"
#include "ui_menu.h"
#include "tr_i18n.h"

#define TAG "app_font"
#define FONT_TITLE T("字体")
// 随显示大小放大。/ Scales with the display size.
#define FONT_ITEM_MIN TR_S(72)
#define FONT_LABEL_PX TR_S(24)
#define FONT_LABEL_H TR_S(40)
#define FONT_SEG_H TR_S(64)
#define FONT_PAGER_H TR_S(90)
// 预览至少留几行；字体多时先少放预览，让整张列表（含内置字体）一页放下。/ Preview lines kept at least; with many
// fonts the preview shrinks first so the whole list, the built-in font included, fits on one page.
#define FONT_SAMPLE_MIN 3
#define FONT_HIT_NONE (-1)
#define FONT_HIT_PREV (-2)
#define FONT_HIT_NEXT (-3)
#define FONT_HIT_BACK (-4)
#define FONT_HIT_WGHT (-10)   // 减去段号：-10 … -15 / Minus the segment: -10 … -15

// 从上往下：说明两行、“TF 卡和内置字体”、列表、翻页、“预览”和字重一排、样字。
// Top to bottom: the two-line note, "SD card and built-in fonts", the list, the pager, "preview" with the weight row,
// the samples.
typedef struct {
    int label_y;
    int list_y;
    int item_h;
    int pager_y;
    int preview_y;
    int sample_y;
    int per_page;
    int sample_n;
    int spec_w;
    bool paged;
    EpdRect wght;
} font_geom_t;

typedef struct {
    ttf_bench_stats_t cold;
    ttf_bench_stats_t warm;
    int32_t last_refresh_ms;
    bool cold_ok;
    bool warm_ok;
    bool last_cold;
} font_bench_t;

static font_bench_t s_bench;
static const int k_wght[] = { 300, 400, 500, 600, 700, 800 };
#define FONT_WGHT_N ((int)(sizeof(k_wght) / sizeof(k_wght[0])))
static int s_wght_i = 1;

static int font_total(void) {
    return 1 + ttf_font_scan();
}

static int current_wght(void) {
    return k_wght[s_wght_i];
}

static void font_sub(char* buf, size_t n) {
    const char* name = ttf_font_display_name();
    snprintf(buf, n, T("当前：%s"), name[0] != '\0' ? name : T("内置字体"));
}

static int sample_inner_h(int n) {
    int h = 0;
    for (int i = 0; i < n; i++) {
        if (i) h += UI_GAP;
        h += ui_sample_lines[i].px;
    }
    return h;
}

static int sample_fit(int budget) {
    const int lines = ui_sample_line_count();
    int n = 0;
    int rest = budget;
    for (int i = 0; i < lines; i++) {
        const int need = ui_sample_lines[i].px + (n ? UI_GAP : 0);
        if (need > rest) break;
        rest -= need;
        n++;
    }
    return n < 1 ? 1 : n;
}

static int leaf_count(int per_page) {
    const int n = font_total();
    if (per_page < 1) return 1;
    return (n + per_page - 1) / per_page;
}

static int clamp_leaf(int leaf, int leaves) {
    if (leaf < 0) return 0;
    if (leaf >= leaves) return leaves - 1;
    return leaf;
}

// 列表上方两行说明：自己的字体放哪里。/ Two lines above the list on where to put your own fonts.
#define FONT_NOTE_LH TR_S(36)
#define FONT_NOTE_H (2 * FONT_NOTE_LH + TR_S(12))
#define FONT_LIST_BOTTOM (TR_TABS_Y - TR_S(16))

// “预览”一排：左边小字，右边字重选项。/ The preview row: the small label on the left, the weight options on the right.
static EpdRect wght_rect(int y) {
    const int lw = ttf_text_width_px(FONT_LABEL_PX, T("预览")) + TR_S(28);
    return (EpdRect){TR_MARGIN + lw, y, TR_W - 2 * TR_MARGIN - lw, FONT_SEG_H};
}

static font_geom_t font_geom(void) {
    font_geom_t g = {0};
    g.label_y = TR_HEAD_BOTTOM + FONT_NOTE_H;
    g.list_y = g.label_y + FONT_LABEL_H;
    const int n = font_total();
    // 预览固定的部分：上方间距、字重一排和它下面的间距。/ The fixed part of the preview: the gap above, the weight row
    // and the gap below it.
    const int fixed = TR_S(16) + FONT_SEG_H + TR_S(16);
    // 先给列表留足整行高，剩下的放样字；放不下全部字体时少放样字、压矮行，还不行再翻页。
    // Full-height rows come first and the samples take the rest; when not every font fits, drop sample lines and
    // squeeze rows, and page only after that.
    int sample_n = sample_fit(FONT_LIST_BOTTOM - g.list_y - n * TR_ITEM_H - fixed);
    for (;;) {
        const int budget = FONT_LIST_BOTTOM - g.list_y - fixed - sample_inner_h(sample_n);
        if (budget / n >= FONT_ITEM_MIN) {
            g.per_page = n;
            g.item_h = budget / n < TR_ITEM_H ? budget / n : TR_ITEM_H;
            g.paged = false;
            break;
        }
        if (sample_n > FONT_SAMPLE_MIN) { sample_n--; continue; }
        const int room = budget - FONT_PAGER_H;
        int per = room / FONT_ITEM_MIN;
        // 放大后翻页会把列表挤到一行：再少放样字，保证至少两行字体。/ At larger sizes paging can squeeze the list to
        // one row: drop more sample lines until at least two font rows fit.
        if (per < 2 && sample_n > 1) { sample_n--; continue; }
        if (per < 1) per = 1;
        g.per_page = per;
        g.item_h = room / per < TR_ITEM_H ? room / per : TR_ITEM_H;
        g.paged = true;
        break;
    }
    g.sample_n = sample_n;
    const int list_end = g.list_y + g.per_page * g.item_h;
    g.pager_y = g.paged ? list_end + TR_S(24) : 0;
    g.preview_y = (g.paged ? list_end + FONT_PAGER_H : list_end) + TR_S(16);
    g.wght = wght_rect(g.preview_y);
    g.sample_y = g.preview_y + FONT_SEG_H + TR_S(16);
    g.spec_w = ttf_text_width_px(UI_PX_CAPTION, "000") + UI_GAP;
    return g;
}

static const char* font_dir_label(const char* path) {
    if (ttf_font_path_is_builtin(path)) return T("内置");
    if (strstr(path, "/assets/fonts/") != NULL) return "assets/fonts";
    if (strstr(path, "/fonts/") != NULL) return "fonts";
    return path;
}

static void font_item(int index, const char** name, const char** dir) {
    *name = T("内置字体");
    *dir = T("内置");
    if (index <= 0) return;
    const ttf_font_item_t* item = ttf_font_item(index - 1);
    if (item == NULL) return;
    *name = item->name;
    *dir = font_dir_label(item->path);
}

static bool font_is_current(int index) {
    if (index == 0) {
        return ttf_font_is_builtin() || ttf_font_path_is_builtin(ttf_font_path());
    }
    const ttf_font_item_t* item = ttf_font_item(index - 1);
    const char* cur = ttf_font_path();
    return item != NULL && cur != NULL && strcmp(cur, item->path) == 0;
}

static int leaf_for_current(int per_page) {
    if (per_page < 1) return 0;
    if (ttf_font_is_builtin() || ttf_font_path_is_builtin(ttf_font_path())) return 0;
    const int n = ttf_font_scan();
    const char* cur = ttf_font_path();
    for (int i = 0; i < n; i++) {
        const ttf_font_item_t* item = ttf_font_item(i);
        if (item != NULL && cur != NULL && strcmp(cur, item->path) == 0) {
            return (i + 1) / per_page;
        }
    }
    return 0;
}

static void bench_reset(void) {
    memset(&s_bench, 0, sizeof(s_bench));
}

static int draw_sample_lines(uint8_t* fb, int y, int spec_w, int n) {
    const int old = ttf_get_weight();
    const int wght = current_wght();
    for (int i = 0; i < n; i++) {
        const ui_sample_line_t* line = &ui_sample_lines[i];
        char spec[16];
        snprintf(spec, sizeof(spec), "%d", line->px);
        ttf_set_weight(ttf_base_weight());
        // 字号标注不比这行样字大，小字号几行挨得近时不互相压。/ The size label is never larger than its sample line,
        // so the tightly spaced small sizes do not overlap.
        const int spec_px = line->px < UI_PX_CAPTION ? line->px : UI_PX_CAPTION;
        ui_text_vc(
            fb, UI_MARGIN, y + line->px / 2, spec_px, spec,
            EPD_DRAW_ALIGN_LEFT, false
        );
        ttf_set_weight(wght);
        ui_text(
            fb, UI_MARGIN + spec_w, y, line->px, T(line->text),
            EPD_DRAW_ALIGN_LEFT, false
        );
        y += line->px + UI_GAP;
    }
    ttf_set_weight(old);
    return y;
}

// 字体列表：名字，下面灰字写来源；在用的粗黑并写“使用中”，其余灰色。/ The font list: the name with its source
// in gray below; the font in use is bold black and says "in use", the others gray.
// 从书里进来时是那本书的路径：返回时请书库再打开它；从设置进来是空的。/ The book's path when opened from a book, which the
// library is asked to reopen on the way back; empty when opened from the settings.
static char s_return_book[BOOK_STORE_PATH_MAX];
void app_font_pick_return_to(const char* book) { snprintf(s_return_book, sizeof(s_return_book), "%s", book ? book : ""); }
static const char* parent_title(void) { return s_return_book[0] ? T("返回阅读") : T("显示与阅读"); }
static void go_back(app_ctx_t* ctx) {
    if (s_return_book[0]) app_book_request_open(s_return_book);
    ctx->request_return = true;
}

static void draw_fonts(uint8_t* fb, const font_geom_t* g, int leaf) {
    const int n = font_total();
    const int first = leaf * g->per_page;
    tr_text_on(fb, TR_MARGIN, g->label_y, FONT_LABEL_PX, T("TF 卡和内置字体"), EPD_DRAW_ALIGN_LEFT, true,
               TR_GRAY_SECONDARY, UI_GRAY_WHITE);
    tr_item_rules(fb, g->list_y, g->item_h, n - first < g->per_page ? n - first : g->per_page);
    for (int row = 0; row < g->per_page; row++) {
        const int index = first + row;
        if (index >= n) break;
        const char* name = NULL;
        const char* dir = NULL;
        font_item(index, &name, &dir);
        const bool on = font_is_current(index);
        char value[256];
        if (on) snprintf(value, sizeof(value), "%s · %s", dir, T("使用中"));
        else snprintf(value, sizeof(value), "%s", dir);
        // 行矮到值挪到右边时，名字先给值让出位置，免得压在一起。/ When the row is short and the value moves right, the
        // name leaves room for it first so the two do not collide.
        char shown[256];
        snprintf(shown, sizeof(shown), "%s", name);
        if (g->item_h < TR_ITEM_PX + TR_ITEM_SUB_PX + TR_S(30))
            tr_fit(shown, TR_ITEM_PX, TR_W - 2 * TR_MARGIN - ttf_text_width_px(TR_ITEM_SUB_PX, value) - TR_S(48));
        tr_item(fb, g->list_y + row * g->item_h, g->item_h, shown, value, TR_W - TR_MARGIN, on, !on);
    }
    if (g->paged) tr_pager(fb, g->pager_y, leaf, leaf_count(g->per_page));
}

static void draw_page(uint8_t* fb, int leaf, bool time_samples) {
    if (!ttf_font_ready()) {
        tr_sd_info_t sd = { 0 };
        tr_board_sd_get_info(&sd);
        ui_draw_no_font_page(fb, sd.present, false);
        return;
    }

    ttf_set_weight(ttf_base_weight());
    const font_geom_t g = font_geom();
    const int leaves = leaf_count(g.per_page);
    leaf = clamp_leaf(leaf, leaves);

    ui_clear_page(fb);
    tr_status_bar(fb);
    tr_header(fb, parent_title(), FONT_TITLE);
    // 当前字体写在页头小字那一行的右边（列表翻到别页时也看得到）。/ The current font sits right on the header's small
    // line, visible even when the list shows another page.
    char sub[80];
    font_sub(sub, sizeof(sub));
    const int crumb_w = ttf_text_width_px(TR_S(24), parent_title()) + TR_S(80);
    const int sub_px = tr_fit_shrink(sub, TR_S(24), TR_W - 2 * TR_MARGIN - crumb_w);
    tr_text_dim(fb, TR_W - TR_MARGIN, TR_HEAD_CRUMB_Y + (TR_S(24) - sub_px) / 2, sub_px, sub, EPD_DRAW_ALIGN_RIGHT);
    tr_wrap(fb, TR_MARGIN, TR_HEAD_BOTTOM, TR_W - 2 * TR_MARGIN, TR_S(26), FONT_NOTE_LH,
            T("自己的字体：把 TTF 文件放进 TF 卡的 fonts 文件夹（或用 Wi-Fi 传书上传），回到这页就能选。"), 2);
    draw_fonts(fb, &g, leaf);
    tr_text_on(fb, TR_MARGIN, g.preview_y + (FONT_SEG_H - FONT_LABEL_PX) / 2 - TR_S(6), FONT_LABEL_PX, T("预览"),
               EPD_DRAW_ALIGN_LEFT, true, TR_GRAY_SECONDARY, UI_GRAY_WHITE);
    char wl[FONT_WGHT_N][8];
    const char* labels[FONT_WGHT_N];
    for (int i = 0; i < FONT_WGHT_N; i++) {
        snprintf(wl[i], sizeof(wl[i]), "%d", k_wght[i]);
        labels[i] = wl[i];
    }
    tr_segment(fb, g.wght, labels, FONT_WGHT_N, s_wght_i);
    if (time_samples) ttf_bench_begin();
    draw_sample_lines(fb, g.sample_y, g.spec_w, g.sample_n);
    if (time_samples) {
        ttf_bench_stats_t st;
        ttf_bench_end(&st);
        if (s_bench.last_cold) {
            s_bench.cold = st;
            s_bench.cold_ok = true;
        } else {
            s_bench.warm = st;
            s_bench.warm_ok = true;
        }
    }
    tr_tab_bar(fb, TR_TAB_SETTINGS);
}

static int hit_test(uint16_t x, uint16_t y, int leaf) {
    const font_geom_t g = font_geom();
    const int n = font_total();
    const int leaves = leaf_count(g.per_page);
    leaf = clamp_leaf(leaf, leaves);

    if (tr_header_hit(x, y)) return FONT_HIT_BACK;
    const int w = tr_segment_hit(g.wght, FONT_WGHT_N, x, y);
    if (w >= 0) return FONT_HIT_WGHT - w;
    if (g.paged) {
        const int turn = tr_pager_hit(g.pager_y, x, y);
        if (turn < 0) return leaf > 0 ? FONT_HIT_PREV : FONT_HIT_NONE;
        if (turn > 0) return leaf + 1 < leaves ? FONT_HIT_NEXT : FONT_HIT_NONE;
    }

    if (y < g.list_y) return FONT_HIT_NONE;
    const int row = (y - g.list_y) / g.item_h;
    if (row >= g.per_page) return FONT_HIT_NONE;
    const int index = leaf * g.per_page + row;
    return index < n ? index : FONT_HIT_NONE;
}

static app_redraw_t pick(int index) {
    if (font_is_current(index)) return APP_REDRAW_NONE;
    bench_reset();
    if (index == 0) {
        app_settings_set_font_path("");
        ttf_font_open_builtin();
    } else {
        const ttf_font_item_t* item = ttf_font_item(index - 1);
        if (item == NULL) return APP_REDRAW_NONE;
        tr_sd_info_t sd = {0};
        tr_board_sd_get_info(&sd);
        if (!sd.present || !sd.mounted) return APP_REDRAW_FULL;
        // 先打开，确认真的换上了再存；坏字体不写进设置，免得开机和换卡时反复重试它。
        // Open first and save only once it is really in use; a broken font never reaches the settings, so boot and
        // card swaps do not keep retrying it.
        esp_err_t err = ttf_font_open(item->path);
        if (err == ESP_OK && !ttf_font_is_builtin() && strcmp(ttf_font_path(), item->path) == 0) {
            app_settings_set_font_path(item->path);
        } else {
            ESP_LOGW(TAG, "font switch %s: %s", item->path, esp_err_to_name(err));
        }
    }
    ESP_LOGI(TAG, "font %s", ttf_font_path());
    return APP_REDRAW_FULL;
}

static void render(app_ctx_t* ctx, uint8_t* fb) {
    draw_page(fb, ctx->leaf, false);
}

static void on_enter(app_ctx_t* ctx) {
    ctx->leaf = leaf_for_current(font_geom().per_page);
}

static void font_on_exit(app_ctx_t* ctx) {
    (void)ctx;
    s_return_book[0] = 0;
    ttf_set_weight(ttf_base_weight());
}

static app_redraw_t on_touch(app_ctx_t* ctx, const tr_touch_t* touch) {
    // 标签栏：点设置也回设置首页（本页是设置的子页）。/ Tab bar: tapping Settings also goes to the settings home (this
    // page sits under Settings).
    const int tab = tr_tab_hit(touch->x, touch->y);
    if (tab >= 0) {
        ctx->request_app = tr_nav_tab_app(tab);
        return APP_REDRAW_NONE;
    }
    if (!ttf_font_ready()) return APP_REDRAW_NONE;
    const int hit = hit_test(touch->x, touch->y, ctx->leaf);
    if (hit == FONT_HIT_PREV) {
        ctx->leaf--;
        return APP_REDRAW_PAGE;
    }
    if (hit == FONT_HIT_NEXT) {
        ctx->leaf++;
        return APP_REDRAW_PAGE;
    }
    if (hit <= FONT_HIT_WGHT) {
        const int i = FONT_HIT_WGHT - hit;
        if (i == s_wght_i) return APP_REDRAW_NONE;
        s_wght_i = i;
        bench_reset();
        return APP_REDRAW_FULL;
    }
    // 点页头回设置（原来底栏的“返回设置”）。/ The header goes back to Settings (the old "Back to Settings" bar).
    if (hit == FONT_HIT_BACK) { go_back(ctx); return APP_REDRAW_NONE; }
    if (hit < 0) return APP_REDRAW_NONE;
    return pick(hit);
}

static app_redraw_t on_key(app_ctx_t* ctx, int key) {
    if (key != UI_KEY_1) return APP_REDRAW_NONE;
    // 后面几页先翻回前一页，第一页再回上一层。/ Later pages step back a page first; the first page goes back a level.
    if (ctx->leaf > 0) {
        ctx->leaf--;
        return APP_REDRAW_PAGE;
    }
    go_back(ctx);
    return APP_REDRAW_NONE;
}

const app_desc_t app_font_pick = {
    .title = N_("字体"),
    .detail = N_("选择阅读和界面字体"),
    .enter_full = true,
    .tab_nav = true,
    .render = render,
    .on_enter = on_enter,
    .on_exit = font_on_exit,
    .on_touch = on_touch,
    .on_key = on_key,
};
