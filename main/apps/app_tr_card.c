/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * TF 卡：显示状态和容量，重新挂载，格式化。格式化前有两步确认，做完建好 Treader 用的文件夹。
 * 从设置页进入，不在菜单里。Metro 样式：页头写“电源与设备”，点页头返回；状态是列表项，按钮在屏幕底部一排；
 * 格式化的确认是从顶上落下的白条，下面的页面压暗。
 *
 * TF card: status and capacity, remount and format. Formatting needs two confirmations and then creates the
 * folders Treader uses. Opened from Settings; not in the menu. Metro style: the header names "power & device" and
 * a tap on it goes back; the status is list items, the buttons a row at the screen bottom; the format confirmation
 * is a band dropping from the top over the dimmed page.
 *
 * 冻结：格式化只在用户两次确认后执行；后台联网任务在跑时拒绝；格式化前先切回内置字体，不留卡上的句柄。
 * Frozen: format only after two user confirmations; refuse while a background network job runs; switch to the
 * built-in font first so no card handle stays open.
 */

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "app.h"
#include "book_cover.h"
#include "esp_log.h"
#include "pinyin_ime.h"
#include "tr_board.h"
#include "tr_lock.h"
#include "tr_time.h"
#include "tr_ui.h"
#include "treader_net.h"
#include "ttf_font.h"
#include "ui_kit.h"
#include "ui_menu.h"
#include "tr_i18n.h"

#define TAG "tr_card"
// 底部一排按钮（这一页没有标签栏）。/ The bottom button row (this page has no tab bar).
#define BTN_Y TR_BOTTOM_BUTTON_Y(false)

extern const app_desc_t app_tr_settings;

typedef enum { V_INFO, V_ASK, V_WORKING } view_t;

static view_t s_view;
static bool s_armed;          // 已经点过一次“清空并格式化” / "Erase" tapped once already
static bool s_remounting;
static char s_msg[96];
static tr_sd_info_t s_info;
static esp_err_t s_info_err;

// Treader 在卡上用到的文件夹。/ Folders Treader uses on the card.
static const char* const DIRS[] = {
    "/sdcard/books", "/sdcard/comics", "/sdcard/fonts", "/sdcard/ime", "/sdcard/wallpapers",
    "/sdcard/update",
};

static void refresh(void) {
    memset(&s_info, 0, sizeof(s_info));
    s_info_err = tr_board_sd_get_info(&s_info);
}

static bool card_ok(void) {
    return s_info_err == ESP_OK && s_info.mounted;
}

/* ---- 绘制 / Drawing ---- */

// 放大后状态行压矮（值挪到名字右边），给文件夹说明和按钮留位置。/ At larger sizes the status rows get shorter (the
// value moves right of the name), leaving room for the folder notes and buttons.
static int info_h(void) { return ui_scale_pct != 100 ? TR_S(64) : TR_ITEM_H; }

static const char* state_text(void) {
    if (s_info_err == ESP_ERR_NOT_FINISHED) return T("正在检测…");
    if (!s_info.present) return T("没有插卡");
    if (s_info.mounted) return T("正常");
    if (s_info.needs_format) return T("无法读取，可能需要格式化");
    return T("已插入，未挂载");
}

static void draw_info(uint8_t* fb) {
    char line[96];
    const int h = info_h();
    int y = TR_HEAD_BOTTOM;
    tr_item(fb, y, h, T("状态"), state_text(), TR_W - TR_MARGIN, false, false);
    y += h;
    if (card_ok()) {
        snprintf(line, sizeof(line), "%.1f GB", s_info.capacity_bytes / 1073741824.0);
        tr_item(fb, y, h, T("容量"), line, TR_W - TR_MARGIN, false, false);
        snprintf(line, sizeof(line), "%.1f GB", s_info.free_bytes / 1073741824.0);
        tr_item(fb, y + h, h, T("可用"), line, TR_W - TR_MARGIN, false, false);
    }
    // 文件夹说明的位置不随有没有卡变，插拔卡时不跳。/ The folder notes keep their place with or without a card, so
    // nothing jumps on insert or removal.
    y = TR_HEAD_BOTTOM + 3 * h + TR_S(16);
    // 放大后行距收紧，给提示和按钮留出位置。/ At larger sizes the lines get tighter, leaving room for the message and
    // buttons.
    const bool tight = ui_scale_pct != 100;
    const int head = y, step = tight ? TR_S(34) : TR_S(40);
    // Metro 段落小标题，下面是不带底色的说明。/ A Metro section caption over plain notes with no fill.
    tr_text_on(fb, TR_MARGIN, head, TR_S(24), T("Treader 用到的文件夹"), EPD_DRAW_ALIGN_LEFT, true, TR_GRAY_SECONDARY,
               UI_GRAY_WHITE);
    static const char* const LINES[] = {
        N_("books　书籍（TXT、EPUB、MOBI、AZW3）"),
        N_("comics　漫画（CBZ，一部多话放一个子文件夹）"),
        N_("fonts　中文字体（TTF）"),
        N_("ime　拼音词库"),
        N_("wallpapers　锁屏壁纸（JPG、PNG）"),
    };
    const int lines = (int)(sizeof(LINES) / sizeof(LINES[0]));
    const int card_y = head + TR_S(40), card_h = lines * step;
    for (int i = 0; i < lines; i++) {
        char t[96];
        snprintf(t, sizeof(t), "%s", T(LINES[i]));
        // 放大后一行放不下就缩小字号（最小回到正常档的大小附近），不截断。/ A line too long at larger sizes
        // shrinks (down to about the normal size) rather than being cut.
        int px = TR_S(28);
        while (px > 24 && ttf_text_width_px(px, t) > TR_W - 2 * TR_MARGIN) px--;
        tr_fit(t, px, TR_W - 2 * TR_MARGIN);
        tr_text(fb, TR_MARGIN, card_y + i * step + (TR_S(28) - px) / 2, px, t, EPD_DRAW_ALIGN_LEFT, false);
    }
    const int note = card_y + card_h + TR_S(10);
    // 提示在说明下面放不下（碰到按钮）时，顶替说明那一行。/ When the message does not fit below the note (it would
    // reach the buttons), it takes the note's line instead.
    const int msg_lines = s_msg[0] ? tr_wrap(NULL, TR_MARGIN, 0, TR_W - 2 * TR_MARGIN, TR_S(28), TR_S(40), s_msg, 2) : 0;
    const bool replace = s_info.present && msg_lines && note + TR_S(46) + msg_lines * TR_S(40) > BTN_Y - TR_S(8);
    if (!replace)
        tr_text_dim(fb, TR_MARGIN, note, TR_S(26), T("书、图片和缓存只存在 TF 卡上，不占系统存储。"), EPD_DRAW_ALIGN_LEFT);
    if (s_msg[0])
        tr_wrap(fb, TR_MARGIN, replace ? note : note + TR_S(46), TR_W - 2 * TR_MARGIN, TR_S(28), TR_S(40), s_msg, 2);
    if (s_info.present) {
        // 格式化是这一页的主要操作，黑底。/ Formatting is the page's main action, filled black.
        const char* labels[2] = {T("重新挂载"), T("格式化 TF 卡")};
        const bool filled[2] = {false, true};
        tr_buttons(fb, BTN_Y, labels, filled, 2);
    }
}

// 格式化确认条：从顶上落下，两段说明，“清空并格式化”（黑底，在左）和“取消”；点过一次后按钮下面提醒不能撤销。
// 高度按说明的行数算，提醒那一行总是留着，点第一次时条不变高。
// The format band drops from the top with two paragraphs, "erase and format" (filled, left) and "cancel"; after the
// first tap a line under the buttons warns it cannot be undone. Its height follows the paragraphs; the warning line
// is always reserved so the band keeps its size on the first tap.
static const char* ask_text1(void) {
    return T("TF 卡上的所有文件都会被删除，无法恢复：书籍和阅读用的文件、字体、拼音词库、壁纸。");
}
static const char* ask_text2(void) {
    return T("格式化后会建好 Treader 需要的文件夹。字体和拼音词库要从电脑重新复制到 fonts 和 ime。");
}
#define ASK_W (TR_W - 2 * TR_MARGIN)
#define ASK_PX TR_S(28)
#define ASK_LH TR_S(42)

static void ask_layout(int* p2_y, int* btn_y, int* band_h) {
    const int top = TR_S(96);
    const int n1 = tr_wrap(NULL, TR_MARGIN, 0, ASK_W, ASK_PX, ASK_LH, ask_text1(), 5);
    const int n2 = tr_wrap(NULL, TR_MARGIN, 0, ASK_W, ASK_PX, ASK_LH, ask_text2(), 4);
    *p2_y = top + TR_S(80) + n1 * ASK_LH + TR_S(14);
    *btn_y = *p2_y + n2 * ASK_LH + TR_S(30);
    *band_h = *btn_y + TR_BUTTON_H + TR_S(24) + TR_S(28) + TR_S(40);
}

static void draw_ask(uint8_t* fb) {
    int p2_y, btn_y, band_h;
    ask_layout(&p2_y, &btn_y, &band_h);
    // 下面的页面压暗，只是提示它点不到。/ Dim the page underneath to show it is out of reach.
    for (int y = band_h; y < TR_H; y += 2)
        for (int x = (y / 2) % 2; x < TR_W; x += 2) epd_draw_pixel(x, y, 0x80, fb);
    const int y = tr_band(fb, band_h);
    tr_text(fb, TR_MARGIN, y, TR_S(44), T("格式化 TF 卡？"), EPD_DRAW_ALIGN_LEFT, true);
    tr_wrap(fb, TR_MARGIN, y + TR_S(80), ASK_W, ASK_PX, ASK_LH, ask_text1(), 5);
    tr_wrap(fb, TR_MARGIN, p2_y, ASK_W, ASK_PX, ASK_LH, ask_text2(), 4);
    const char* labels[2] = {s_armed ? T("再点一次确认") : T("清空并格式化"), T("取消")};
    const bool filled[2] = {true, false};
    tr_buttons(fb, btn_y, labels, filled, 2);
    if (s_armed)
        tr_text(fb, TR_MARGIN, btn_y + TR_BUTTON_H + TR_S(24), TR_S(28), T("这一步不能撤销"), EPD_DRAW_ALIGN_LEFT, true);
}

static void render(app_ctx_t* ctx, uint8_t* fb) {
    (void)ctx;
    ui_clear_page(fb);
    tr_status_bar(fb);
    // 格式化进行中不能返回，页头不写上一层。/ No way back while formatting, so the header names no level above.
    tr_header(fb, s_view == V_WORKING ? NULL : T("电源与设备"), T("TF 卡"));
    if (s_view == V_WORKING)
        tr_text(fb, TR_W / 2, TR_S(560), TR_S(36), T("正在格式化，请勿拔卡…"), EPD_DRAW_ALIGN_CENTER, true);
    else draw_info(fb);
    if (s_view == V_ASK) draw_ask(fb);
}

/* ---- 操作 / Actions ---- */

static bool make_dirs(void) {
    bool ok = true;
    for (size_t i = 0; i < sizeof(DIRS) / sizeof(DIRS[0]); i++) {
        struct stat st;
        if (mkdir(DIRS[i], 0775) != 0 && !(stat(DIRS[i], &st) == 0 && S_ISDIR(st.st_mode))) ok = false;
    }
    FILE* f = fopen("/sdcard/README.txt", "w");
    if (f) {
        fputs("Treader TF card\n\n"
              "books/       TXT and EPUB books\n"
              "comics/      CBZ comics; one subfolder per series\n"
              "fonts/       Chinese TTF font (copy sdcard/fonts from the repo)\n"
              "ime/         pinyin lexicon (copy sdcard/ime from the repo)\n"
              "wallpapers/  lock-screen wallpapers, JPG or PNG\n"
              "update/      firmware for TF-card updates (Read_Pico.bin or treader-full.bin)\n"
              ".treader/    reading progress and other data kept by the device\n", f);
        fclose(f);
    }
    return ok;
}

// 格式化：先让出所有卡上的句柄和缓存，再格式化、建目录。/ Release card handles and caches, then format and create folders.
static void do_format(void) {
    if (ttf_font_ready() && !ttf_font_is_builtin()) ttf_font_open_builtin();
    book_cover_release();
    pinyin_ime_unload();
    esp_err_t err = tr_board_sd_format();
    if (err == ESP_OK) {
        bool dirs = make_dirs();
        tr_lock_wallpaper_set(NULL);   // 原壁纸已被删除 / The old wallpaper is gone
        snprintf(s_msg, sizeof(s_msg), dirs ? T("格式化完成，文件夹已建好。请从电脑复制字体和词库。")
                                            : T("格式化完成，但有文件夹没建好，请重新挂载后再试。"));
    } else {
        snprintf(s_msg, sizeof(s_msg), T("格式化失败（%s），请检查卡或换一张卡。"), esp_err_to_name(err));
    }
    ESP_LOGI(TAG, "format: %s", esp_err_to_name(err));
    refresh();
}

/* ---- 事件 / Events ---- */

static app_redraw_t on_touch(app_ctx_t* ctx, const tr_touch_t* touch) {
    const int x = touch->x, y = touch->y;
    if (s_view == V_WORKING) return APP_REDRAW_NONE;
    if (s_view == V_ASK) {
        // 条下面（压暗的页面）和“取消”都是取消；左边的主要操作要点两次。/ The dimmed page below the band and
        // "cancel" both cancel; the main action on the left takes two taps.
        int p2_y, btn_y, band_h;
        ask_layout(&p2_y, &btn_y, &band_h);
        const int b = tr_buttons_hit(btn_y, 2, x, y);
        if (b == 1 || (b < 0 && y >= band_h)) { s_view = V_INFO; s_armed = false; return APP_REDRAW_PAGE; }
        if (b != 0) return APP_REDRAW_NONE;
        if (!s_armed) { s_armed = true; return APP_REDRAW_PAGE; }
        s_armed = false;
        s_view = V_WORKING;
        return APP_REDRAW_PAGE;
    }
    if (tr_header_hit(x, y)) {
        ctx->request_app = &app_tr_settings;
        return APP_REDRAW_NONE;
    }
    const int b = tr_buttons_hit(BTN_Y, 2, x, y);
    if (b < 0) return APP_REDRAW_NONE;
    const bool left = b == 0;
    if (!s_info.present) return APP_REDRAW_NONE;
    if (tr_net_busy()) {
        snprintf(s_msg, sizeof(s_msg), T("后台联网还在进行，等它结束再操作。"));
        return APP_REDRAW_PAGE;
    }
    if (left) {
        // 重新挂载前同样先放开卡上的字体。/ Release the card font before remounting too.
        if (ttf_font_ready() && !ttf_font_is_builtin()) ttf_font_open_builtin();
        book_cover_release();
        pinyin_ime_unload();
        s_remounting = tr_board_sd_remount() == ESP_ERR_NOT_FINISHED;
        snprintf(s_msg, sizeof(s_msg), s_remounting ? T("正在挂载…") : T("挂载失败"));
        refresh();
        return APP_REDRAW_PAGE;
    }
    s_msg[0] = 0;
    s_view = V_ASK;
    return APP_REDRAW_PAGE;
}

static app_redraw_t on_key(app_ctx_t* ctx, int key) {
    if (key != UI_KEY_1 || s_view == V_WORKING) return APP_REDRAW_NONE;
    if (s_view == V_ASK) { s_view = V_INFO; s_armed = false; return APP_REDRAW_PAGE; }
    ctx->request_app = &app_tr_settings;
    return APP_REDRAW_NONE;
}

static app_redraw_t on_tick(app_ctx_t* ctx) {
    (void)ctx;
    tr_time_poll();
    if (s_view == V_WORKING) {
        do_format();
        s_view = V_INFO;
        return APP_REDRAW_FULL;
    }
    // 插拔卡或挂载结束时更新状态。/ Update when the card is inserted, removed or finishes mounting.
    tr_sd_info_t before = s_info;
    esp_err_t before_err = s_info_err;
    refresh();
    if (s_remounting && s_info_err != ESP_ERR_NOT_FINISHED) {
        s_remounting = false;
        snprintf(s_msg, sizeof(s_msg), card_ok() ? T("已挂载") : T("挂载失败，可以试试格式化"));
        return APP_REDRAW_PAGE;
    }
    if (before.present != s_info.present || before.mounted != s_info.mounted || before_err != s_info_err)
        return s_view == V_INFO ? APP_REDRAW_PAGE : APP_REDRAW_NONE;
    return APP_REDRAW_NONE;
}

static void on_enter(app_ctx_t* ctx) {
    (void)ctx;
    s_view = V_INFO;
    s_armed = false;
    s_remounting = false;
    s_msg[0] = 0;
    refresh();
}

static void page_on_exit(app_ctx_t* ctx) {
    (void)ctx;
    s_view = V_INFO;
    s_armed = false;
}

const app_desc_t app_tr_card = {
    .title = N_("TF 卡"),
    .detail = N_("状态、重新挂载与格式化"),
    .enter_full = true,
    .tab_nav = true,
    .render = render,
    .on_enter = on_enter,
    .on_exit = page_on_exit,
    .on_touch = on_touch,
    .on_key = on_key,
    .on_tick = on_tick,
};
