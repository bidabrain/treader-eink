/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：字典设置（设置 › 内容来源 › 字典）：长按查词的开关；英文书、中文书、韩文书各译成什么、先用哪一本；TF 卡上有哪些
 * 字典、方向判断错了在这里改、重新扫描。新字典在这一页开着时分段建索引。
 * English: Dictionary settings (Settings › Content sources › Dictionary): the long-press lookup switch; what English,
 * Chinese and Korean books translate to and which dictionary comes first; the dictionaries on the TF card, correcting a
 * misjudged direction, and rescanning. New dictionaries are indexed in slices while this page is open.
 *
 * 冻结：没有字典也能打开开关，但页面上要马上说明没有字典。离页、锁屏、拔卡时关掉字典文件，还掉内存。
 * Frozen: the switch may be on without any dictionary, but the page must say so at once. Leaving, locking and losing the
 * card close the dictionary files and return the memory.
 */
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "esp_timer.h"
#include "settings.h"
#include "tr_board.h"
#include "tr_dict.h"
#include "tr_i18n.h"
#include "tr_time.h"
#include "tr_ui.h"
#include "ui_kit.h"
#include "ui_menu.h"

#define TOP TR_HEAD_BOTTOM
#define BOTTOM (TR_TABS_Y - TR_S(16))
#define LIST_ROWS 6
#define SCAN_BTN_Y TR_BOTTOM_BUTTON_Y(true)
#define LIST_PAGER_Y (SCAN_BTN_Y - TR_S(76))

extern const app_desc_t app_tr_settings;
void app_tr_settings_open_source(void);

typedef enum { V_MAIN, V_LANG, V_LIST, V_FIX } view_t;
static view_t s_view;
static dict_lang_t s_lang;   // V_LANG 在改哪种书 / Which book language V_LANG edits
static int s_item, s_page;   // V_FIX 的字典、V_LIST 的页 / V_FIX's dictionary and V_LIST's page
static bool s_folder_ok, s_card, s_indexing;
static int s_pct;
static char s_msg[112];

static const char* lang_name(dict_lang_t l) {
    static const char* const NAMES[] = {"", N_("英语"), N_("中文"), N_("韩语")};
    return T(NAMES[l]);
}
static const char* book_name(dict_lang_t l) {
    static const char* const NAMES[] = {"", N_("英文书"), N_("中文书"), N_("韩文书")};
    return T(NAMES[l]);
}

static int usable(void) {
    int n = 0;
    for (int i = 0; i < dict_count(); ++i) n += dict_item(i)->state == DICT_READY;
    return n;
}
static bool need_index(void) {
    for (int i = 0; i < dict_count(); ++i) if (dict_item(i)->state == DICT_NEED_INDEX) return true;
    return false;
}

static void load(bool force) {
    tr_sd_info_t info = {0};
    s_card = tr_board_sd_get_info(&info) == ESP_OK && info.mounted;
    s_folder_ok = tr_dict_make_folder();
    tr_dict_sync(force);
    s_indexing = need_index();
    s_pct = 0;
}

/* ---- 绘制 / Drawing ---- */

static int main_h(void) { return tr_items_h(TOP, BOTTOM - TR_S(100), 5); }
static int list_h(void) { return tr_items_h(TOP, LIST_PAGER_Y - TR_S(24), LIST_ROWS); }

// 这个方向能用的字典，按扫描顺序。/ Usable dictionaries of a direction in scan order.
static int choices(dict_lang_t from, dict_lang_t to, int* ids) {
    int n = 0;
    for (int i = 0; i < dict_count(); ++i)
        if (dict_item(i)->state == DICT_READY && dict_item(i)->from == from && dict_item(i)->to == to) ids[n++] = i;
    return n;
}

// 不用选先用哪一本时只有四行，行高放开。/ With no order to choose there are only four rows, so they get the full height.
static int lang_h(void) {
    int ids[DICT_MAX];
    const dict_lang_t to = tr_dict_target(s_lang);
    const bool pick = to != DICT_LANG_NONE && choices(s_lang, to, ids) > 1;
    return tr_items_h(TOP, BOTTOM - TR_S(40), pick ? 7 : 4);
}

static const char* dict_note(dict_lang_t from, dict_lang_t to) {
    const int i = dict_first(from, to);
    return i >= 0 ? dict_item(i)->name : T("没有字典");
}

static void draw_status(uint8_t* fb, int y) {
    char line[160];
    const int bad = dict_count() - usable();
    if (s_msg[0]) snprintf(line, sizeof(line), "%s", s_msg);
    else if (!s_card) snprintf(line, sizeof(line), "%s", T("没有插卡"));
    else if (!s_folder_ok) snprintf(line, sizeof(line), "%s", T("TF 卡写不进去，没法建 dict 文件夹"));
    else if (s_indexing) snprintf(line, sizeof(line), T("正在准备新字典，%d%%"), s_pct);
    else if (!dict_count()) snprintf(line, sizeof(line), "%s", T("没有字典，请放进 TF 卡 dict 文件夹"));
    else if (bad) snprintf(line, sizeof(line), T("有 %d 本字典用不了"), bad);
    else snprintf(line, sizeof(line), "%s", T("长按书里的词查字典；长按空白处打开目录。"));
    tr_wrap(fb, TR_MARGIN, y, TR_W - 2 * TR_MARGIN, TR_S(26), TR_S(38), line, 2);
}

static void draw_main(uint8_t* fb) {
    tr_header(fb, T("内容来源"), T("字典"));
    const int h = main_h(), right = TR_W - TR_MARGIN;
    const bool on = app_settings_dict_on();
    tr_item_rules(fb, TOP, h, 5);
    tr_item(fb, TOP, h, T("长按查词"), on ? T("已开启") : T("关着时长按打开目录"), right - tr_switch_width(), false, false);
    tr_switch(fb, right, TOP + h / 2, on);
    for (int l = 1; l <= 3; ++l) {
        const dict_lang_t from = (dict_lang_t)l, to = tr_dict_target(from);
        char value[128];
        if (to == DICT_LANG_NONE) snprintf(value, sizeof(value), "%s", T("不查，长按打开目录"));
        else snprintf(value, sizeof(value), "%s · %s", tr_dict_direction(from, to), dict_note(from, to));
        tr_item(fb, TOP + l * h, h, book_name(from), value, right - TR_S(30), false, !on);
        tr_chevron_small(fb, right - TR_S(6), TOP + l * h + h / 2, TR_S(8), TR_GRAY_SECONDARY);
    }
    char count[48];
    snprintf(count, sizeof(count), T("%d 本"), dict_count());
    tr_item(fb, TOP + 4 * h, h, T("TF 卡上的字典"), count, right - TR_S(30), false, false);
    tr_chevron_small(fb, right - TR_S(6), TOP + 4 * h + h / 2, TR_S(8), TR_GRAY_SECONDARY);
    draw_status(fb, TOP + 5 * h + TR_S(16));
}

// 译成哪种语言四选一；这个方向不止一本时，下面再选先用哪一本。/ One of four targets; when the direction has more than one
// dictionary, which one comes first is chosen below.
static const dict_lang_t TARGETS[4] = {DICT_LANG_ZH, DICT_LANG_EN, DICT_LANG_KO, DICT_LANG_NONE};
static int extra_rows(int* ids) {
    const dict_lang_t to = tr_dict_target(s_lang);
    if (to == DICT_LANG_NONE) return 0;
    const int n = choices(s_lang, to, ids), room = (BOTTOM - TOP - TR_S(50)) / lang_h() - 4;
    return n < 2 ? 0 : n < room ? n : room;
}
static void draw_lang(uint8_t* fb) {
    tr_header(fb, T("字典"), book_name(s_lang));
    const int h = lang_h(), right = TR_W - TR_MARGIN;
    const dict_lang_t cur = tr_dict_target(s_lang);
    tr_item_rules(fb, TOP, h, 4);
    for (int i = 0; i < 4; ++i) {
        const dict_lang_t to = TARGETS[i];
        char label[48];
        if (to == DICT_LANG_NONE) snprintf(label, sizeof(label), "%s", T("不查"));
        else if (to == s_lang) snprintf(label, sizeof(label), T("用%s解释"), lang_name(to));
        else snprintf(label, sizeof(label), T("译成%s"), lang_name(to));
        tr_item(fb, TOP + i * h, h, label, to == DICT_LANG_NONE ? T("长按打开目录") : dict_note(s_lang, to),
                right - TR_S(56), to == cur, false);
        tr_radio(fb, right - TR_S(18), TOP + i * h + h / 2, to == cur);
    }
    int ids[DICT_MAX];
    const int n = extra_rows(ids), y = TOP + 4 * h + TR_S(50);
    if (!n) return;
    tr_text_dim(fb, TR_MARGIN, y - TR_S(36), TR_S(24), T("先用哪一本，查不到再查其余的"), EPD_DRAW_ALIGN_LEFT);
    tr_item_rules(fb, y, h, n);
    for (int i = 0; i < n; ++i) {
        const bool on = dict_first(s_lang, cur) == ids[i];
        tr_item(fb, y + i * h, h, dict_item(ids[i])->name, NULL, right - TR_S(56), on, false);
        tr_radio(fb, right - TR_S(18), y + i * h + h / 2, on);
    }
}

static int list_pages(void) { return dict_count() ? (dict_count() + LIST_ROWS - 1) / LIST_ROWS : 1; }
static void draw_list(uint8_t* fb) {
    tr_header(fb, T("字典"), T("TF 卡上的字典"));
    const int h = list_h(), right = TR_W - TR_MARGIN;
    const int left = dict_count() - s_page * LIST_ROWS;
    if (!dict_count()) draw_status(fb, TOP + TR_S(8));
    else tr_item_rules(fb, TOP, h, left < LIST_ROWS ? left : LIST_ROWS);
    for (int k = 0; k < LIST_ROWS; ++k) {
        const dict_info_t* d = dict_item(s_page * LIST_ROWS + k);
        if (!d) break;
        const char* note = d->state == DICT_READY ? tr_dict_direction(d->from, d->to) :
                           d->state == DICT_NEED_INDEX ? T("正在准备") :
                           d->state == DICT_NO_WRITE ? T("TF 卡写不进去") : T("文件不全或格式不支持");
        tr_item(fb, TOP + k * h, h, d->name, note, right - TR_S(30), false, d->state != DICT_READY);
        if (d->state == DICT_READY) tr_chevron_small(fb, right - TR_S(6), TOP + k * h + h / 2, TR_S(8), TR_GRAY_SECONDARY);
    }
    tr_pager(fb, LIST_PAGER_Y, s_page, list_pages());
    const char* labels[1] = {T("重新扫描 dict 文件夹")};
    const bool filled[1] = {false};
    tr_buttons(fb, SCAN_BTN_Y, labels, filled, 1);
}

static void draw_fix(uint8_t* fb) {
    const dict_info_t* d = dict_item(s_item);
    tr_header(fb, T("TF 卡上的字典"), T("字典方向"));
    if (!d) return;
    const int right = TR_W - TR_MARGIN;
    tr_item_rules(fb, TOP, TR_ITEM_H, 2);
    tr_item(fb, TOP, TR_ITEM_H, T("词头语言"), lang_name(d->from), right - TR_S(30), false, false);
    tr_item(fb, TOP + TR_ITEM_H, TR_ITEM_H, T("释义语言"), lang_name(d->to), right - TR_S(30), false, false);
    for (int i = 0; i < 2; ++i) tr_chevron_small(fb, right - TR_S(6), TOP + i * TR_ITEM_H + TR_ITEM_H / 2, TR_S(8), TR_GRAY_SECONDARY);
    int y = TOP + 2 * TR_ITEM_H + TR_S(16);
    char name[64];
    snprintf(name, sizeof(name), "%s", d->name);
    tr_fit(name, TR_S(28), TR_W - 2 * TR_MARGIN);
    tr_text(fb, TR_MARGIN, y, TR_S(28), name, EPD_DRAW_ALIGN_LEFT, true);
    tr_wrap(fb, TR_MARGIN, y + TR_S(48), TR_W - 2 * TR_MARGIN, TR_S(26), TR_S(38),
            s_msg[0] ? s_msg : T("方向是自动判断的。判断错了，点上面两行改过来，改动存在 TF 卡上。"), 3);
}

static void render(app_ctx_t* ctx, uint8_t* fb) {
    (void)ctx;
    ui_clear_page(fb);
    tr_status_bar(fb);
    switch (s_view) {
    case V_MAIN: draw_main(fb); break;
    case V_LANG: draw_lang(fb); break;
    case V_LIST: draw_list(fb); break;
    case V_FIX: draw_fix(fb); break;
    }
    tr_tab_bar(fb, TR_TAB_SETTINGS);
}

/* ---- 事件 / Events ---- */

static app_redraw_t back(app_ctx_t* ctx) {
    s_msg[0] = 0;
    if (s_view == V_MAIN) {
        app_tr_settings_open_source();
        ctx->request_app = &app_tr_settings;
        return APP_REDRAW_NONE;
    }
    s_view = s_view == V_FIX ? V_LIST : V_MAIN;
    return APP_REDRAW_PAGE;
}

static app_redraw_t on_touch(app_ctx_t* ctx, const tr_touch_t* touch) {
    const int x = touch->x, y = touch->y;
    if (tr_header_hit(x, y)) return back(ctx);
    if (y < TOP) return APP_REDRAW_NONE;
    switch (s_view) {
    case V_MAIN: {
        const int i = (y - TOP) / main_h();
        s_msg[0] = 0;
        if (i == 0) app_settings_set_dict_on(!app_settings_dict_on());
        else if (i <= 3) { s_lang = (dict_lang_t)i; s_view = V_LANG; }
        else if (i == 4) { s_page = 0; s_view = V_LIST; }
        else return APP_REDRAW_NONE;
        return APP_REDRAW_PAGE;
    }
    case V_LANG: {
        const int h = lang_h(), i = (y - TOP) / h;
        if (i < 4) {
            app_settings_set_dict_target(s_lang, TARGETS[i] == DICT_LANG_NONE ? APP_DICT_NONE : (uint8_t)TARGETS[i]);
            return APP_REDRAW_PAGE;
        }
        int ids[DICT_MAX];
        const int n = extra_rows(ids), top = TOP + 4 * h + TR_S(50);
        if (y < top || (y - top) / h >= n) return APP_REDRAW_NONE;
        dict_set_preferred(ids[(y - top) / h]);
        return APP_REDRAW_PAGE;
    }
    case V_LIST: {
        if (tr_buttons_hit(SCAN_BTN_Y, 1, x, y) == 0) {
            load(true);
            s_page = 0;
            return APP_REDRAW_PAGE;
        }
        const int turn = list_pages() > 1 ? tr_pager_hit(LIST_PAGER_Y, x, y) : 0;
        if (turn) { s_page = (s_page + turn + list_pages()) % list_pages(); return APP_REDRAW_PAGE; }
        const int k = (y - TOP) / list_h(), i = s_page * LIST_ROWS + k;
        if (k >= LIST_ROWS || !dict_item(i) || dict_item(i)->state != DICT_READY) return APP_REDRAW_NONE;
        s_item = i;
        s_view = V_FIX;
        return APP_REDRAW_PAGE;
    }
    case V_FIX: {
        const dict_info_t* d = dict_item(s_item);
        const int i = (y - TOP) / TR_ITEM_H;
        if (!d || i > 1) return APP_REDRAW_NONE;
        const dict_lang_t from = i ? d->from : (dict_lang_t)(d->from % 3 + 1), to = i ? (dict_lang_t)(d->to % 3 + 1) : d->to;
        snprintf(s_msg, sizeof(s_msg), "%s", dict_set_direction(s_item, from, to) == ESP_OK ? T("已保存") : T("保存失败"));
        return APP_REDRAW_PAGE;
    }
    }
    return APP_REDRAW_NONE;
}

static app_redraw_t on_key(app_ctx_t* ctx, int key) { return key == UI_KEY_1 ? back(ctx) : APP_REDRAW_NONE; }

static app_redraw_t on_tick(app_ctx_t* ctx) {
    tr_time_poll();
    if (!s_indexing || (ctx->touch && ctx->touch->touched)) return APP_REDRAW_NONE;
    const int64_t until = esp_timer_get_time() + 100000;
    uint32_t done, total;
    do {
        if (!dict_index_step(&done, &total)) continue;
        s_indexing = false;
        dict_release();
        return APP_REDRAW_PAGE;
    } while (esp_timer_get_time() < until);
    const int pct = total ? (int)((uint64_t)done * 100 / total) : 0;
    const bool show = pct / 20 != s_pct / 20 && s_view == V_MAIN;
    s_pct = pct;
    return show ? APP_REDRAW_PAGE : APP_REDRAW_NONE;
}

static void on_enter(app_ctx_t* ctx) {
    (void)ctx;
    s_view = V_MAIN;
    s_msg[0] = 0;
    load(false);
}
static void page_on_exit(app_ctx_t* ctx) { (void)ctx; s_indexing = false; tr_dict_shutdown(); }
// 只放掉文件和内存，醒来接着建。/ Only release files and memory; indexing goes on after waking.
static void on_lock(app_ctx_t* ctx) { (void)ctx; dict_release(); }
static void on_media_lost(app_ctx_t* ctx) {
    (void)ctx;
    tr_dict_shutdown();
    s_view = V_MAIN;
    s_card = s_folder_ok = s_indexing = false;
}

const app_desc_t app_dict = {
    .title = N_("字典"),
    .detail = N_("长按查词"),
    .enter_full = true,
    .tab_nav = true,
    .render = render,
    .on_enter = on_enter,
    .on_exit = page_on_exit,
    .on_lock = on_lock,
    .on_media_lost = on_media_lost,
    .on_touch = on_touch,
    .on_key = on_key,
    .on_tick = on_tick,
};
