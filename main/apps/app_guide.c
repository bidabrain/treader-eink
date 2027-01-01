/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：使用指南：欢迎、显示大小、按键、四个标签、看书操作、排版预设、放书的办法、其他功能、收尾，一屏一页。第一次开机选完语言
 * 接着放（没看完就断电，下次开机从头再放），看完或跳过后进阅读首页，最后一页能先去连 Wi-Fi；之后从 设置 › 电源与设备
 * › 使用指南 再看，看完回设置。翻页用底部按钮、左右滑、返回键和下一个键或实体翻页键。按键那一页的左中右照板子实际的位置写。
 *
 * English: The guide: welcome, display size, keys, the four tabs, reading gestures, layout presets, ways to add books, more features and
 * a last page, one screen each. The first boot plays it after the language choice (a power cut before the end replays
 * it next boot) and goes on to the reading home when finished or skipped, with a Wi-Fi shortcut on the last page; later
 * it opens from Settings › Power & device › Guide and returns there. Turn pages with the bottom buttons, swipes, the
 * back and next keys or physical page keys. The key page names left, middle and right as they are on the board.
 *
 * 冻结：只讲操作，除了显示大小不在这里改别的设置；写的操作要和固件实际行为一致，改了按键或入口要一起改这里。
 * Frozen: it only explains; apart from the display size it changes no setting. What it says must match the firmware, so
 * a change to keys or entry points changes this page too.
 */
#include "app.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "settings.h"
#include "tr_board.h"
#include "tr_i18n.h"
#include "tr_nav.h"
#include "tr_ui.h"
#include "ui_gesture.h"
#include "ui_kit.h"
#include "ui_menu.h"

extern const app_desc_t app_transfer;
void app_transfer_open_wifi(void);

typedef enum { G_WELCOME, G_SIZE, G_KEYS, G_TABS, G_READ, G_LAYOUT, G_BOOKS, G_MORE, G_DONE, G_COUNT } guide_page_t;

static int s_page;
static bool s_first;      // 第一次开机，看完进首页 / First boot: ends at the reading home
static bool s_keep;       // 去连 Wi-Fi 了，回来还在最后一页 / Off to Wi-Fi; coming back stays on the last page
static bool s_no_card;    // 没有能用的 TF 卡 / No usable TF card
static int s_keys[3];     // 屏下三键从左到右各是什么 / What the keys below the panel are, left to right
static int s_key_count;

#define BAR_Y TR_S(98)
#define TITLE_Y TR_HEAD_TITLE_Y
#define BODY_Y TR_HEAD_BOTTOM
#define BUTTON_Y TR_BOTTOM_BUTTON_Y(false)
#define BODY_BOTTOM (BUTTON_Y - TR_S(20))
#define TEXT_W (TR_W - 2 * TR_MARGIN)

/* ---- 一条说明：图标、名字、一两行说明 / One entry: icon, name, a line or two of text ---- */

typedef struct {
    int icon;            ///< tr_icon_t，或下面的记号 / A tr_icon_t or a mark below
    const char* name;    ///< 已翻译 / Already translated
    const char* text;    ///< 已翻译 / Already translated
} entry_t;

enum { MARK_BACK = 1000, MARK_NEXT, MARK_VOLUME, MARK_BOOT, MARK_SWIPE, MARK_HOLD, MARK_DENSE, MARK_BOOK, MARK_AIRY };

#define ENTRY_MAX 7
#define ENTRY_LINES 3
#define ICON_COL TR_S(64)

static int entry_height(const entry_t* e, int pct) {
    const int px = TR_S(26) * pct / 100, lines = tr_wrap(NULL, 0, 0, TEXT_W - ICON_COL, px, px * 7 / 5, e->text, ENTRY_LINES);
    return TR_S(32) * pct / 100 + TR_S(10) + lines * (px * 7 / 5);
}

// 一张缩小的书页，画出三套预设的样子：密排满页细线，纸书有居中的章名和首字，疏朗行少、边宽、段落分开。/ A tiny page for each
// preset: Dense full of lines, Book with a centered title and a drop cap, Airy with few lines, wide margins and a gap.
static void draw_mini_page(uint8_t* fb, int mark, int cx, int cy) {
    const int w = TR_S(44), h = TR_S(58), t = TR_S(2), x = cx - w / 2, y = cy - TR_S(18);
    const int m = mark == MARK_DENSE ? TR_S(5) : mark == MARK_BOOK ? TR_S(8) : TR_S(11), lw = w - 2 * m;
    epd_draw_rect((EpdRect){x, y, w, h}, UI_GRAY_BLACK, fb);
#define MINI(px, py, pw) epd_fill_rect((EpdRect){x + m + (px), y + (py), (pw), t}, UI_GRAY_BLACK, fb)
    if (mark == MARK_DENSE) {
        for (int i = 0; i < 9; i++) MINI(0, TR_S(6) + i * TR_S(5), i == 4 || i == 8 ? lw / 2 : lw);
    } else if (mark == MARK_AIRY) {
        static const int Y[4] = {10, 19, 34, 43};
        for (int i = 0; i < 4; i++) MINI(0, TR_S(Y[i]), i & 1 ? lw * 2 / 3 : lw);
    } else {
        const int cap = TR_S(8);
        epd_fill_rect((EpdRect){cx - TR_S(8), y + TR_S(9), TR_S(16), TR_S(3)}, UI_GRAY_BLACK, fb);
        epd_fill_rect((EpdRect){x + m, y + TR_S(20), cap, cap}, UI_GRAY_BLACK, fb);
        for (int i = 0; i < 2; i++) MINI(cap + TR_S(3), TR_S(20) + i * TR_S(6), lw - cap - TR_S(3));
        for (int i = 2; i < 5; i++) MINI(i == 3 ? TR_S(5) : 0, TR_S(20) + i * TR_S(6) + TR_S(2), i == 3 ? lw - TR_S(5) : i == 4 ? lw * 2 / 3 : lw);
    }
#undef MINI
}

static void draw_mark(uint8_t* fb, int mark, int cx, int cy) {
    switch (mark) {
    case MARK_BACK: tr_chevron(fb, cx, cy, TR_S(13), -1); break;
    case MARK_NEXT: tr_chevron(fb, cx, cy, TR_S(13), 1); break;
    case MARK_SWIPE:
        tr_chevron(fb, cx - TR_S(12), cy, TR_S(11), -1);
        tr_chevron(fb, cx + TR_S(12), cy, TR_S(11), 1);
        break;
    case MARK_VOLUME: tr_text(fb, cx, cy - TR_S(20), TR_S(30), "+ -", EPD_DRAW_ALIGN_CENTER, true); break;
    case MARK_BOOT: tr_text(fb, cx, cy - TR_S(12), TR_S(17), "BOOT", EPD_DRAW_ALIGN_CENTER, true); break;
    case MARK_DENSE:
    case MARK_BOOK:
    case MARK_AIRY: draw_mini_page(fb, mark, cx, cy); break;
    case MARK_HOLD:
        tr_radio(fb, cx, cy, true);
        break;
    default: tr_icon(fb, (tr_icon_t)mark, cx, cy, false); break;
    }
}

// 从 top 到 BODY_BOTTOM 排 n 条，放不下就把字缩小一点（最多缩到 75%，仍不小于“正常”大小的字）。/ Lay out n entries from
// top to BODY_BOTTOM; text that does not fit steps down (to 75% at most, still no smaller than the normal size).
static void draw_entries(uint8_t* fb, int top, const entry_t* e, int n) {
    int pct = 100, total = 0;
    for (;; pct -= 5) {
        total = 0;
        for (int i = 0; i < n; i++) total += entry_height(&e[i], pct);
        if (total + n * TR_S(24) <= BODY_BOTTOM - top || pct <= 75) break;
    }
    // 余下的地方平分到条目之间，太空时不撑开。/ Spare room is shared between entries without stretching too far.
    int gap = (BODY_BOTTOM - top - total) / n;
    if (gap > TR_S(48)) gap = TR_S(48);
    const int name_px = TR_S(32) * pct / 100, px = TR_S(26) * pct / 100;
    int y = top + gap / 2;
    for (int i = 0; i < n; i++) {
        if (i) tr_hline(fb, y - gap / 2, TR_MARGIN, TEXT_W, true);
        const int x = TR_MARGIN + ICON_COL;
        draw_mark(fb, e[i].icon, TR_MARGIN + TR_S(22), y + name_px / 2 + TR_S(4));
        tr_text(fb, x, y, name_px, e[i].name, EPD_DRAW_ALIGN_LEFT, true);
        tr_wrap(fb, x, y + name_px + TR_S(10), TEXT_W - ICON_COL, px, px * 7 / 5, e[i].text, ENTRY_LINES);
        y += entry_height(&e[i], pct) + gap;
    }
}

// 标题下的一段话，返回下面内容开始的 y。/ A paragraph under the title; returns where content below starts.
static int draw_intro(uint8_t* fb, const char* text) {
    const int px = TR_S(28), line = TR_S(44);
    return BODY_Y + tr_wrap(fb, TR_MARGIN, BODY_Y, TEXT_W, px, line, text, 4) * line + TR_S(16);
}

/* ---- 各页 / Pages ---- */

static void draw_welcome(uint8_t* fb) {
    int w, h;
    tr_logo_size(false, &w, &h);
    const int px = TR_S(44), sub = TR_S(28);
    const char* note = T("花一分钟，看看按键怎么用、书怎么放进来。");
    int y = (BUTTON_Y - h - TR_S(60) - px - TR_S(28) - 2 * TR_S(40)) / 2;
    tr_logo(fb, false, (TR_W - w) / 2, y);
    y += h + TR_S(60);
    char title[64];
    snprintf(title, sizeof(title), "%s", T("欢迎使用 Treader"));
    const int tpx = tr_fit_shrink(title, px, TEXT_W);
    tr_text(fb, TR_W / 2, y, tpx, title, EPD_DRAW_ALIGN_CENTER, true);
    y += px + TR_S(28);
    tr_message(fb, TR_W / 2, y, y, TEXT_W, sub, note, EPD_DRAW_ALIGN_CENTER, false);
}

static int size_top(void) {
    const int line = TR_S(44);
    return BODY_Y + tr_wrap(NULL, 0, 0, TEXT_W, TR_S(28), line, T("字、图标和按钮一起变，点一下马上看效果。书里的字号看书时另外调。"), 4) * line +
           TR_S(16);
}

static EpdRect size_rect(int i) { return (EpdRect){TR_MARGIN, size_top() + i * TR_ITEM_H, TEXT_W, TR_ITEM_H}; }

static void draw_size(uint8_t* fb) {
    draw_intro(fb, T("字、图标和按钮一起变，点一下马上看效果。书里的字号看书时另外调。"));
    tr_item_rules(fb, size_top(), TR_ITEM_H, APP_DISPLAY_SIZES);
    for (int i = 0; i < APP_DISPLAY_SIZES; i++) {
        const EpdRect r = size_rect(i);
        const bool on = i == app_settings_display_size();
        tr_item(fb, r.y, r.height, app_settings_display_label((uint8_t)i), NULL, TR_W - TR_MARGIN - TR_S(60), on, !on);
        tr_radio(fb, TR_W - TR_MARGIN - TR_S(20), r.y + r.height / 2, on);
    }
}

static void draw_keys(uint8_t* fb) {
    static const char* const LEFT[3] = {N_("左键：返回"), N_("左键：主页"), N_("左键：下一个")};
    static const char* const MID[3] = {N_("中键：返回"), N_("中键：主页"), N_("中键：下一个")};
    static const char* const RIGHT[3] = {N_("右键：返回"), N_("右键：主页"), N_("右键：下一个")};
    static const char* const* const POS[3] = {LEFT, MID, RIGHT};
    static const char* const TEXT[3] = {
        N_("回上一层；看书时退出到书架"),
        N_("短按回阅读首页；按住半秒整屏刷新，清掉残影"),
        N_("切换底部标签；看书时翻到下一页"),
    };
    static const int ICON[3] = {MARK_BACK, TR_ICON_HOME, MARK_NEXT};
    entry_t e[ENTRY_MAX];
    int n = 0;
    for (int i = 0; i < s_key_count; i++) {
        const int k = s_keys[i];
        e[n++] = (entry_t){ICON[k], T(POS[i][k]), T(TEXT[k])};
    }
    const uint32_t caps = tr_board_caps();
    if (caps & TR_BOARD_CAP_POWER_KEY) e[n++] = (entry_t){TR_ICON_POWER, T("电源键"), T("短按锁屏，再按一下回来")};
    if (caps & TR_BOARD_CAP_PAGE_KEYS)
        e[n++] = (entry_t){MARK_VOLUME, T("音量键"), T("看书时翻页：加是上一页，减是下一页")};
    if (caps & TR_BOARD_CAP_FRONTLIGHT) e[n++] = (entry_t){MARK_BOOT, T("侧面 BOOT 键"), T("开关前光")};
    // 键多的板子省掉这段话，留地方给条目。/ Boards with more keys drop the paragraph to leave room for the entries.
    const int top = n > 4 ? BODY_Y
                          : draw_intro(fb, T("屏幕下面有三个触摸键。在这份指南里，返回键和下一个键就是前后翻页。"));
    draw_entries(fb, top, e, n);
}

static void draw_tabs(uint8_t* fb) {
    const entry_t e[] = {
        {tr_tab_icon(TR_TAB_HOME), tr_tab_label(TR_TAB_HOME), T("时钟、接着上次读、阅读统计；开机先到这里")},
        {tr_tab_icon(TR_TAB_LIBRARY), tr_tab_label(TR_TAB_LIBRARY), T("TXT、EPUB、MOBI、AZW3 书；右上角能搜索、传书")},
        {tr_tab_icon(TR_TAB_COMIC), tr_tab_label(TR_TAB_COMIC), T("CBZ 漫画；一个文件夹算一部系列")},
        {tr_tab_icon(TR_TAB_SETTINGS), tr_tab_label(TR_TAB_SETTINGS), T("字体、壁纸、Wi-Fi、传书、升级和存储管理")},
    };
    draw_entries(fb, draw_intro(fb, T("屏幕底部的四个标签，点一下就切过去。")), e, 4);
}

static void draw_read(uint8_t* fb) {
    // 默认的翻页区域：左右各 3/10。/ The default tap zones: 3/10 on each side.
    const EpdRect box = {TR_MARGIN, BODY_Y, TEXT_W, TR_S(210)};
    const int side = box.width * 3 / 10, cy = box.y + box.height / 2;
    const char* labels[3] = {T("上一页"), T("工具条"), T("下一页")};
    const int x[4] = {box.x, box.x + side, box.x + box.width - side, box.x + box.width};
    epd_fill_rect((EpdRect){x[0], box.y, side, box.height}, TR_GRAY_SELECTED, fb);
    epd_fill_rect((EpdRect){x[2], box.y, side, box.height}, TR_GRAY_SELECTED, fb);
    for (int i = 0; i < 3; i++) {
        char text[48];
        snprintf(text, sizeof(text), "%s", labels[i]);
        const int px = tr_fit_shrink(text, TR_S(28), x[i + 1] - x[i] - TR_S(16)), cx = (x[i] + x[i + 1]) / 2;
        const uint8_t bg = i == 1 ? UI_GRAY_WHITE : TR_GRAY_SELECTED;
        if (i == 1) tr_icon(fb, TR_ICON_MENU, cx, cy - TR_S(30), false);
        else tr_chevron(fb, cx, cy - TR_S(30), TR_S(18), i ? 1 : -1);
        tr_text_on(fb, cx, cy + TR_S(18), px, text, EPD_DRAW_ALIGN_CENTER, true, UI_GRAY_BLACK, bg);
    }
    tr_frame_round(fb, box);
    const entry_t e[] = {
        {MARK_SWIPE, T("左右滑"), T("也能翻页，看书看漫画都一样")},
        {MARK_HOLD, T("长按正文"), T("打开目录；开了字典以后，长按一个词就是查词")},
        {TR_ICON_MENU, T("点中间"), T("打开工具条：目录、字号、排版、定时自动翻页")},
    };
    draw_entries(fb, box.y + box.height + TR_S(12), e, 3);
}

static void draw_layout(uint8_t* fb) {
    const entry_t e[] = {
        {MARK_DENSE, T("密排"), T("行距和页边距都小，一页放的字最多")},
        {MARK_BOOK, T("纸书"), T("像正式出版的书：章名居中、首行缩进、章首大字。新装默认用这套")},
        {MARK_AIRY, T("疏朗"), T("行距和页边距都大，段落分得开，看着轻松")},
        {TR_ICON_FONT, T("自己调"), T("字体、行距、页边距、章节标题这些，也能一项一项改")},
    };
    draw_entries(fb, draw_intro(fb, T("有三套排版可以选：看书时点中间打开工具条，点“排版”，第一行就是。")), e, 4);
}

static void draw_books(uint8_t* fb) {
    entry_t e[ENTRY_MAX];
    int n = 0;
    e[n++] = (entry_t){TR_ICON_WIFI, T("Wi-Fi 传书"), T("设置 › 传书，用手机或电脑的浏览器上传书、漫画和字体")};
    if (tr_board_caps() & TR_BOARD_CAP_USB_MSC)
        e[n++] = (entry_t){TR_ICON_USB, T("USB 传书"), T("设置 › 传书，数据线连电脑，TF 卡当 U 盘用")};
    e[n++] = (entry_t){TR_ICON_CARD, T("直接拷到 TF 卡"), T("书放 books 文件夹，漫画放 comics 文件夹")};
    e[n++] = (entry_t){TR_ICON_SOURCE, T("网上书源"), T("设置 › 内容来源，从 Calibre、Komga 等书源下载")};
    draw_entries(fb, draw_intro(fb, s_no_card ? T("现在没有读到 TF 卡。书和漫画都存在卡上，请先插好卡。")
                                             : T("书和漫画都存在 TF 卡上，有这几种放法。")), e, n);
}

static void draw_more(uint8_t* fb) {
    const entry_t e[] = {
        {TR_ICON_SEARCH, T("长按查词"), T("设置 › 内容来源 › 字典里打开，不联网也能查")},
        {TR_ICON_IMAGE, T("锁屏壁纸"), T("默认显示在读的书，也能换成自己的图片")},
        {TR_ICON_FONT, T("换字体"), T("把 TTF 字体放进 fonts 文件夹，在显示与阅读里选")},
        {TR_ICON_FOLDER, T("存储管理"), T("看 TF 卡用了多少，改名、删除文件")},
        {TR_ICON_CLOUD, T("在线升级"), T("连上 Wi-Fi 就能检查和安装新版本")},
    };
    draw_entries(fb, BODY_Y, e, 5);
}

static void draw_done(uint8_t* fb) {
    const entry_t e[] = {
        {TR_ICON_WIFI, T("连接 Wi-Fi"), T("自动对时、在线升级和网上书源要用，只支持 2.4 GHz；也可以以后在设置里连")},
        {TR_ICON_BOOK, T("想再看一遍"), T("设置 › 电源与设备 › 使用指南")},
    };
    draw_entries(fb, BODY_Y, e, 2);
}

static const char* page_title(int page) {
    static const char* const TITLES[G_COUNT] = {
        "", N_("显示大小"), N_("认识按键"), N_("四个标签"), N_("翻页和工具条"), N_("选一套排版"), N_("把书放进来"), N_("还能做这些"), N_("准备好了"),
    };
    return T(TITLES[page]);
}

/* ---- 框架 / Frame ---- */

// 右上角的“跳过”（从设置进来是“关闭”）。/ "Skip" at the top right ("Close" when opened from settings).
static EpdRect skip_rect(void) { return (EpdRect){TR_W - TR_MARGIN - TR_S(150), BAR_Y - TR_S(34), TR_S(150) + TR_MARGIN, TR_S(68)}; }

static void button_labels(const char* out[2]) {
    if (s_page == G_WELCOME) {
        out[0] = s_first ? T("跳过") : T("关闭");
        out[1] = T("开始");
    } else if (s_page == G_DONE) {
        out[0] = s_first ? T("连接 Wi-Fi") : T("上一页");
        out[1] = s_first ? T("开始使用") : T("完成");
    } else {
        out[0] = T("上一页");
        out[1] = T("下一页");
    }
}

static void render(app_ctx_t* ctx, uint8_t* fb) {
    (void)ctx;
    ui_clear_page(fb);
    tr_status_bar(fb);
    if (s_page != G_WELCOME) {
        // 看到第几页：一排短线，走过的黑、没到的灰。/ Progress: a row of short bars, black up to here and gray beyond.
        const int n = G_COUNT - 1, gap = TR_S(8), w = (TEXT_W - TR_S(170)) / n;
        for (int i = 0; i < n; i++)
            epd_fill_rect((EpdRect){TR_MARGIN + i * w, BAR_Y - TR_S(2), w - gap, TR_S(4)},
                          i < s_page ? UI_GRAY_BLACK : TR_GRAY_SELECTED, fb);
        if (s_page != G_DONE)
            tr_text(fb, TR_W - TR_MARGIN, BAR_Y - TR_S(18), TR_S(26), s_first ? T("跳过") : T("关闭"),
                    EPD_DRAW_ALIGN_RIGHT, true);
        tr_header(fb, NULL, page_title(s_page));
    }
    switch (s_page) {
    case G_WELCOME: draw_welcome(fb); break;
    case G_SIZE: draw_size(fb); break;
    case G_KEYS: draw_keys(fb); break;
    case G_TABS: draw_tabs(fb); break;
    case G_READ: draw_read(fb); break;
    case G_LAYOUT: draw_layout(fb); break;
    case G_BOOKS: draw_books(fb); break;
    case G_MORE: draw_more(fb); break;
    default: draw_done(fb); break;
    }
    const char* labels[2];
    button_labels(labels);
    tr_buttons(fb, BUTTON_Y, labels, (const bool[]){false, true}, 2);
}

static app_redraw_t finish(app_ctx_t* ctx) {
    app_settings_set_guide_pending(false);
    if (s_first) ctx->request_app = tr_nav_tab_app(TR_TAB_HOME);
    else ctx->request_return = true;
    return APP_REDRAW_NONE;
}

static app_redraw_t turn(app_ctx_t* ctx, int dir) {
    (void)ctx;
    const int to = s_page + dir;
    if (to < 0 || to >= G_COUNT) return APP_REDRAW_NONE;
    s_page = to;
    return APP_REDRAW_PAGE;
}

static app_redraw_t on_tap(app_ctx_t* ctx, uint16_t x, uint16_t y) {
    if (s_page != G_WELCOME && s_page != G_DONE && ui_rect_hit(skip_rect(), x, y)) return finish(ctx);
    if (s_page == G_SIZE)
        for (int i = 0; i < APP_DISPLAY_SIZES; i++) {
            if (!ui_rect_hit(size_rect(i), x, y)) continue;
            if (i == app_settings_display_size()) return APP_REDRAW_NONE;
            app_settings_set_display_size((uint8_t)i);
            ui_set_scale(app_settings_display_pct());
            return APP_REDRAW_FULL;
        }
    const int hit = tr_buttons_hit(BUTTON_Y, 2, x, y);
    if (hit < 0) return APP_REDRAW_NONE;
    if (hit == 1) return s_page == G_DONE ? finish(ctx) : turn(ctx, 1);
    if (s_page == G_WELCOME) return finish(ctx);
    if (s_page == G_DONE && s_first) {
        // 指南算看完了；连好或退出 Wi-Fi 页再回到这一页。/ The guide counts as finished; leaving the Wi-Fi page comes back
        // here.
        app_settings_set_guide_pending(false);
        s_keep = true;
        app_transfer_open_wifi();
        ctx->request_app = &app_transfer;
        return APP_REDRAW_NONE;
    }
    return turn(ctx, -1);
}

static app_redraw_t on_gesture(app_ctx_t* ctx, const ui_gesture_event_t* ev) {
    if (ev->type == UI_GESTURE_TAP) return on_tap(ctx, ev->x0, ev->y0);
    if (ev->type == UI_GESTURE_SWIPE_L) return turn(ctx, 1);
    if (ev->type == UI_GESTURE_SWIPE_R) return turn(ctx, -1);
    return APP_REDRAW_NONE;
}

// 返回键上一页（从设置进来时第一页回设置），下一个键下一页，主页键不离开。/ The back key goes a page back (to settings
// from the first page when opened there), the next key goes on, and the home key stays here.
static app_redraw_t on_key(app_ctx_t* ctx, int key) {
    if (key == UI_KEY_1) return s_page == G_WELCOME && !s_first ? finish(ctx) : turn(ctx, -1);
    if (key == UI_KEY_3) return turn(ctx, 1);
    return APP_REDRAW_NONE;
}

static app_redraw_t on_page(app_ctx_t* ctx, int dir) { return turn(ctx, dir); }

// 三个键在屏幕外的触摸条里，位置由板子定；从左到右扫一遍就知道顺序。/ The three keys sit in the touch strip outside the
// panel where the board puts them; one left-to-right scan gives their order.
static void find_keys(void) {
    s_key_count = 0;
    for (int x = 0; x < TR_W; x += 20)
        for (int y = TR_H; y < TR_H + 600; y += 20) {
            const int k = tr_board_key_hit(x, y);
            bool known = k < UI_KEY_1 || k > UI_KEY_3;
            for (int i = 0; i < s_key_count; i++) known |= s_keys[i] == k;
            if (!known && s_key_count < 3) s_keys[s_key_count++] = k;
        }
}

static void on_enter(app_ctx_t* ctx) {
    (void)ctx;
    if (!s_keep) {
        s_page = G_WELCOME;
        s_first = app_settings_guide_pending();
    }
    s_keep = false;
    tr_sd_info_t info = {0};
    s_no_card = tr_board_sd_get_info(&info) != ESP_OK || !info.mounted;
    find_keys();
}

static void on_media_lost(app_ctx_t* ctx) {
    (void)ctx;
    s_no_card = true;
}

const app_desc_t app_guide = {
    .title = N_("使用指南"),
    .detail = "",
    .enter_full = true,
    .owns_keys = true,   // 返回和下一个键翻页，主页键不离开 / Back and next turn pages; home does not leave
    .tab_nav = true,     // 右下角菜单把手让出来（本页不画标签栏）/ Yield the corner menu handle (no tab bar here)
    .render = render,
    .on_enter = on_enter,
    .on_media_lost = on_media_lost,
    .on_gesture = on_gesture,
    .on_key = on_key,
    .on_page = on_page,
};
