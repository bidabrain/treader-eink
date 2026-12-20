/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 字体。选 TTF、看排版、测冷/热缓存。页眉右栏循环字重，底栏冷/热启动。
 *
 * Fonts. Pick a TTF, preview type, and bench cold/warm cache. Header right
 * cycles weight; bar is cold/warm start.
 *
 * 冻结：列表走 UI_BTN_H；行数和样本数由剩余高度解出；换字体或字重整屏 GC16。
 * Frozen: list rows use UI_BTN_H; row and sample counts come from leftover
 * height; switching font or weight is a full-screen GC16.
 */

#include <stdio.h>
#include <string.h>

#include "app.h"
#include "display.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "read_pico_sd.h"
#include "settings.h"
#include "ttf_font.h"
#include "ui_kit.h"
#include "tr_ui.h"
#include "ui_menu.h"
#include "tr_i18n.h"

#define TAG "app_font"
#define FONT_TITLE T("字体")
#define FONT_ROW_H UI_BTN_H
// 随显示大小放大。/ Scales with the display size.
#define FONT_NAV_H UI_S(56)
#define FONT_MIN_LIST 2
// 预览至少留几行；字体多时先少放预览，让整张列表（含内置字体）一页放下。/ Preview lines kept at least; with many
// fonts the preview shrinks first so the whole list, the built-in font included, fits on one page.
#define FONT_SAMPLE_MIN 3
#define FONT_SCORE_ROWS 2
#define FONT_WGHT_W UI_S(96)
#define FONT_WGHT_H UI_S(44)
#define FONT_HIT_NONE (-1)
#define FONT_HIT_PREV (-2)
#define FONT_HIT_NEXT (-3)
#define FONT_HIT_COLD (-4)
#define FONT_HIT_WARM (-5)
#define FONT_HIT_WGHT (-6)

typedef struct {
    int list_y;
    int nav_y;
    int sample_y;
    int score_y;
    int per_page;
    int sample_n;
    int spec_w;
    bool paged;
    EpdRect prev;
    EpdRect next;
    EpdRect cold;
    EpdRect warm;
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

static ui_header_skel_t font_head(const char* sub) {
    return ui_header_skel_box(FONT_TITLE, sub, FONT_WGHT_W, FONT_WGHT_H);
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

static int rows_for(int budget) {
    int per = (budget - UI_SEC_HEAD + UI_GAP) / (FONT_ROW_H + UI_GAP);
    return per < 1 ? 1 : per;
}

// 列表上方两行说明：自己的字体放哪里。/ Two lines above the list on where to put your own fonts.
#define FONT_NOTE_LH UI_S(36)
#define FONT_NOTE_H (2 * FONT_NOTE_LH + UI_GAP)

static font_geom_t font_geom(void) {
    const int top = UI_CONTENT_TOP + FONT_NOTE_H;
    const int content = UI_CONTENT_BOTTOM - top;
    // Treader：去掉跑分区，空间留给字体列表和预览。/ Treader: no benchmark section; the space goes to the list and preview.
    const int score_h = 0;
    const int min_list = UI_SEC_HEAD + FONT_MIN_LIST * FONT_ROW_H
        + (FONT_MIN_LIST - 1) * UI_GAP;
    int sample_n = sample_fit(
        content - min_list - score_h - 2 * UI_SECTION_GAP - UI_SEC_HEAD
    );
    int sample_h, per;
    bool paged;
    // 放大后翻页按钮会把列表挤到一行：少放几行预览，保证至少两行字体。/ At larger sizes the pager can squeeze the
    // list to one row: drop preview lines until at least two font rows fit.
    for (;;) {
        sample_h = UI_SEC_HEAD + sample_inner_h(sample_n);
        const int budget = content - sample_h - score_h - 2 * UI_SECTION_GAP;
        per = rows_for(budget);
        paged = leaf_count(per) > 1;
        if (paged) {
            per = rows_for(budget - UI_GAP - FONT_NAV_H);
            paged = leaf_count(per) > 1;
        }
        if (!paged) break;
        if (sample_n > FONT_SAMPLE_MIN || (per < FONT_MIN_LIST && sample_n > 1)) {
            sample_n--;
            continue;
        }
        break;
    }

    const int list_h = UI_SEC_HEAD + per * FONT_ROW_H + (per - 1) * UI_GAP;
    const int nav_y = paged ? top + list_h + UI_GAP : 0;
    const int sample_y = top + list_h
        + (paged ? UI_GAP + FONT_NAV_H : 0) + UI_SECTION_GAP;
    char sub[80];
    font_sub(sub, sizeof(sub));

    return (font_geom_t){
        .list_y = top,
        .nav_y = nav_y,
        .sample_y = sample_y,
        .score_y = sample_y + sample_h + UI_SECTION_GAP,
        .per_page = per,
        .sample_n = sample_n,
        .spec_w = ttf_text_width_px(UI_PX_CAPTION, "000") + UI_GAP,
        .paged = paged,
        .prev = ui_row_rect(0, 2, nav_y, FONT_NAV_H),
        .next = ui_row_rect(1, 2, nav_y, FONT_NAV_H),
        .cold = ui_bar_rect(0, 1),
        .warm = (EpdRect){0, 0, 0, 0},
        .wght = font_head(sub).accessory,
    };
}

static EpdRect font_item_rect(const font_geom_t* g, int row) {
    return (EpdRect){
        .x = UI_MARGIN,
        .y = g->list_y + UI_SEC_HEAD + row * (FONT_ROW_H + UI_GAP),
        .width = ui_content_width(),
        .height = FONT_ROW_H,
    };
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

static void draw_fonts(uint8_t* fb, const font_geom_t* g, int leaf) {
    const int n = font_total();
    const int first = leaf * g->per_page;
    ui_draw_section(fb, g->list_y, T("TF 卡和内置字体"));
    for (int row = 0; row < g->per_page; row++) {
        const int index = first + row;
        if (index >= n) break;
        const char* name = NULL;
        const char* dir = NULL;
        font_item(index, &name, &dir);
        const bool on = font_is_current(index);
        const EpdRect card = font_item_rect(g, row);
        const int cy = card.y + card.height / 2;
        ui_draw_choice_round_rect(fb, card, UI_BTN_RADIUS, on);
        ui_text_vc(
            fb, card.x + UI_PAD, cy, UI_PX_LABEL, name,
            EPD_DRAW_ALIGN_LEFT, false
        );
        ui_text_vc(
            fb, card.x + card.width - UI_PAD, cy, UI_PX_CAPTION,
            on ? T("使用中") : dir, EPD_DRAW_ALIGN_RIGHT, false
        );
    }
    if (!g->paged) return;
    const int leaves = leaf_count(g->per_page);
    ui_draw_button(fb, g->prev, T("上一页"), leaf > 0);
    ui_draw_button(fb, g->next, T("下一页"), leaf + 1 < leaves);
}

static void draw_page(uint8_t* fb, int leaf, bool time_samples) {
    if (!ttf_font_ready()) {
        read_pico_sd_info_t sd = { 0 };
        read_pico_sd_get_info(&sd);
        ui_draw_no_font_page(fb, sd.present, false);
        return;
    }

    ttf_set_weight(ttf_base_weight());
    const font_geom_t g = font_geom();
    const int leaves = leaf_count(g.per_page);
    leaf = clamp_leaf(leaf, leaves);

    char sub[80];
    char wght[8];
    font_sub(sub, sizeof(sub));
    snprintf(wght, sizeof(wght), "%d", current_wght());
    ui_header_skel_t head = font_head(sub);

    ui_clear_page(fb);
    ui_draw_header_skel(fb, &head, FONT_TITLE, sub);
    ui_draw_button(fb, g.wght, wght, false);
    tr_wrap(fb, UI_MARGIN, UI_CONTENT_TOP, TR_W - 2 * UI_MARGIN, UI_PX_CAPTION, FONT_NOTE_LH,
            T("自己的字体：把 TTF 文件放进 TF 卡的 fonts 文件夹（或用 Wi-Fi 传书上传），回到这页就能选。"), 2);
    draw_fonts(fb, &g, leaf);
    ui_draw_section(fb, g.sample_y, T("预览"));
    if (time_samples) ttf_bench_begin();
    draw_sample_lines(fb, g.sample_y + UI_SEC_HEAD, g.spec_w, g.sample_n);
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
    ui_draw_button(fb, g.cold, T("返回设置"), false);
    ui_draw_menu_handle(fb, false);
}

static int hit_test(uint16_t x, uint16_t y, int leaf) {
    const font_geom_t g = font_geom();
    const int n = font_total();
    const int leaves = leaf_count(g.per_page);
    leaf = clamp_leaf(leaf, leaves);

    if (ui_rect_hit(g.wght, x, y)) return FONT_HIT_WGHT;
    if (ui_rect_hit(g.cold, x, y)) return FONT_HIT_COLD;
    if (ui_rect_hit(g.warm, x, y)) return FONT_HIT_WARM;
    if (g.paged) {
        if (ui_rect_hit(g.prev, x, y)) return leaf > 0 ? FONT_HIT_PREV : FONT_HIT_NONE;
        if (ui_rect_hit(g.next, x, y)) return leaf + 1 < leaves ? FONT_HIT_NEXT : FONT_HIT_NONE;
    }

    const int first = leaf * g.per_page;
    for (int row = 0; row < g.per_page; row++) {
        const int index = first + row;
        if (index >= n) break;
        if (ui_rect_hit(font_item_rect(&g, row), x, y)) return index;
    }
    return FONT_HIT_NONE;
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
        read_pico_sd_info_t sd = {0};
        read_pico_sd_get_info(&sd);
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
    ttf_set_weight(ttf_base_weight());
}

static app_redraw_t on_touch(app_ctx_t* ctx, const cst836u_touch_t* touch) {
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
    if (hit == FONT_HIT_WGHT) {
        s_wght_i = (s_wght_i + 1) % FONT_WGHT_N;
        bench_reset();
        return APP_REDRAW_FULL;
    }
    // Treader：底栏只剩“返回设置”。/ Treader: the bar holds only "Back to Settings".
    if (hit == FONT_HIT_COLD) { ctx->request_return = true; return APP_REDRAW_NONE; }
    if (hit < 0) return APP_REDRAW_NONE;
    return pick(hit);
}

static app_redraw_t on_key(app_ctx_t* ctx, int key) {
    if (key == UI_KEY_1 && ctx->leaf > 0) {
        ctx->leaf--;
        return APP_REDRAW_PAGE;
    }
    return APP_REDRAW_NONE;
}

const app_desc_t app_font_pick = {
    .title = N_("字体"),
    .detail = N_("选择阅读和界面字体"),
    .enter_full = true,
    .render = render,
    .on_enter = on_enter,
    .on_exit = font_on_exit,
    .on_touch = on_touch,
    .on_key = on_key,
};
