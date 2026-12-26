/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 睡眠与唤醒。试浅睡看按键/拿起；深睡和关机从本页下电。
 * 三项锁屏选择写入 NVS，电源键锁屏时由 sleep.c 执行。
 *
 * Sleep and wake. Trial light sleep for key/pickup; deep and off power down
 * from this page. The three lock choices go to NVS; sleep.c runs them on
 * a power-key lock.
 *
 * 冻结：试睡 / 读取是标签栏上方一排 Metro 按钮（tr_buttons）；锁屏后三档是 tr_segment，唤醒源是不带框的
 * 列表项加方形开关，放不下时按键一行先省掉；拿起默认关；浅睡 350mg/3 拍；说明随模式变；KEY3 走主循环切功能。
 * 决策变更（2026-12-20）：原来底栏走 ui_bar_rect、右下角有菜单把手；用户选定所有页面统一成 Metro 风格，
 * 本页改成状态栏、Metro 页头（点页头返回）和底部标签栏。
 * Frozen: try-sleep / read are a row of Metro buttons above the tab bar (tr_buttons); the three lock modes are a
 * tr_segment and the wake sources are frameless list items with square switches, the key row dropped first when space
 * runs out; pickup defaults off; light sleep is 350mg / 3 samples; the description follows the mode; KEY3 goes to the
 * next feature via the loop.
 * Decision change (2026-12-20): the bar used ui_bar_rect with a corner menu handle; the user chose to unify every page
 * in the Metro style, so this page now has the status bar, a Metro header (tap it to go back) and the tab bar.
 */

#include <stdio.h>

#include "app.h"
#include "app_touch.h"
#include "display.h"
#include "esp_log.h"
#include "settings.h"
#include "sleep.h"
#include "treader_net.h"
#include "tr_pin.h"
#include "tr_nav.h"
#include "tr_ui.h"
#include "ui_kit.h"
#include "ui_menu.h"
#include "tr_i18n.h"

extern const app_desc_t app_sleep;

#define TAG "app_sleep"

#define SLEEP_TITLE T("睡眠与唤醒")
#define SLEEP_POLL_MS 1500
// 随显示大小放大。/ Scales with the display size.
#define SLEEP_LABEL_PX TR_S(24)
#define SLEEP_SEG_H TR_S(56)
#define SLEEP_NOTE_PX TR_S(26)
#define SLEEP_BTN_Y TR_BOTTOM_BUTTON_Y(true)
// 唤醒源一行最矮多高（方形开关要放得下）。/ Shortest wake-source row (the square switch must fit).
#define SLEEP_ROW_MIN TR_S(60)
#define SLEEP_WAKE_ALL 4

#define SLEEP_HIT_NONE (-1)
#define SLEEP_HIT_LIGHT 0
#define SLEEP_HIT_DEEP 1
#define SLEEP_HIT_OFF 2
#define SLEEP_HIT_TRY 10
#define SLEEP_HIT_READ 11
#define SLEEP_HIT_PICKUP 12
#define SLEEP_HIT_BACK 13

// 从上往下：“锁屏后”和三档、说明、“唤醒源”和上次/开机一行、唤醒源各行、底部按钮。
// Top to bottom: "after lock" with the three modes, the note, "wake sources" with the last/boot line, the wake rows,
// the bottom buttons.
typedef struct {
    int lock_y;
    EpdRect seg;
    int note_y;
    bool note_en;     // 英文说明那一行放不放得下 / Whether the English note line fits
    int wake_y;
    int last_y;
    int rows_y;
    int row_h;
    int rows;         // 4 行带按键，3 行省掉按键 / 4 rows with the key, 3 without it
} sleep_geom_t;

typedef struct {
    bool pickup_ok;
    uint8_t wake_reason;
    uint8_t alarm_mode;
    uint8_t wake_on_charge;
    bool pmu_ok;
} sleep_ui_t;

static sleep_ui_t s_ui;
static int64_t s_last_poll_ms;

static const char* const k_mode_btn[] = {
    N_("浅睡"), N_("深睡"), N_("关机"),
};
static const char* const k_chip_btn[] = {
    N_("按键"), N_("拿起"), N_("闹钟"), N_("来电开机"),
};
static const char* const k_bar_btn[] = { N_("试睡"), N_("读取") };

static sleep_geom_t sleep_geom(void) {
    sleep_geom_t g;
    g.lock_y = TR_HEAD_BOTTOM;
    g.seg = (EpdRect){TR_MARGIN, g.lock_y + TR_S(30), TR_W - 2 * TR_MARGIN, SLEEP_SEG_H};
    g.note_y = g.seg.y + g.seg.height + TR_S(10);
    const int bottom = SLEEP_BTN_Y - TR_S(12);
    // 说明下面固定的部分：间距、“唤醒源”、上次/开机一行。/ The fixed part under the note: gap, "wake sources", the
    // last/boot line.
    const int fixed = TR_S(34) + TR_S(14) + TR_S(30) + TR_S(36);
    // 先保证唤醒源四行都放得下，剩下的地方够才画英文说明。/ All four wake rows come first; the English note line is
    // drawn only when room is left.
    g.note_en = bottom - (g.note_y + fixed + TR_S(32)) >= SLEEP_WAKE_ALL * TR_S(72);
    g.wake_y = g.note_y + TR_S(34) + (g.note_en ? TR_S(32) : 0) + TR_S(14);
    g.last_y = g.wake_y + TR_S(30);
    g.rows_y = g.last_y + TR_S(36);
    g.rows = bottom - g.rows_y >= SLEEP_WAKE_ALL * SLEEP_ROW_MIN ? SLEEP_WAKE_ALL : SLEEP_WAKE_ALL - 1;
    g.row_h = tr_items_h(g.rows_y, bottom, g.rows);
    return g;
}

// 小号粗体灰字的分组名。/ A group name in small bold gray.
static void sleep_label(uint8_t* fb, int y, const char* text) {
    tr_text_on(fb, TR_MARGIN, y, SLEEP_LABEL_PX, text, EPD_DRAW_ALIGN_LEFT, true, TR_GRAY_SECONDARY, UI_GRAY_WHITE);
}

static bool sleep_pickup_on(void) {
    return s_ui.pickup_ok && app_settings_pickup_wake();
}

static const char* trial_text(app_wake_source_t src) {
    switch (src) {
        case APP_WAKE_KEY: return T("按键");
        case APP_WAKE_PICKUP: return T("拿起");
        default: return "-";
    }
}

static const char* boot_text(uint8_t reason) {
    static const char* const t[] = {
        N_("未知"),
        N_("通过冷启动"),
        N_("通过按键"),
        N_("通过主机"),
        N_("通过看门狗"),
        N_("通过来电开机"),
        N_("通过闹钟"),
    };
    if (reason < sizeof(t) / sizeof(t[0])) return T(t[reason]);
    return T("其它");
}

static void sleep_mode_note(app_sleep_mode_t mode, bool pickup, const char** zh, const char** en) {
    switch (mode) {
        case APP_SLEEP_DEEP:
            *zh = T("断电，再短按开机。");
            *en = "Power off. Short-press to boot.";
            break;
        case APP_SLEEP_OFF:
            *zh = T("断电，长按约 1 秒开机。");
            *en = "Power off. Long-press about 1 s to boot.";
            break;
        case APP_SLEEP_LIGHT:
        default:
            *zh = pickup ? T("短按或拿起，回到当前页。") : T("短按电源键，回到当前页。");
            *en = pickup ? "Short-press or pick up to resume."
                         : "Short-press the power key to resume.";
            break;
    }
}

static void sleep_notice_text(app_sleep_mode_t mode, const char** zh, const char** en) {
    switch (mode) {
        case APP_SLEEP_DEEP:
            *zh = T("已深度睡眠");
            *en = "Deepsleep";
            break;
        case APP_SLEEP_OFF:
            *zh = T("已关机");
            *en = "Power Off";
            break;
        case APP_SLEEP_LIGHT:
        default:
            *zh = T("已浅度睡眠");
            *en = "Lightsleep";
            break;
    }
}

static uint8_t shown_boot(void) {
    if (s_ui.pmu_ok && s_ui.wake_reason != 0) return s_ui.wake_reason;
    return app_settings_last_boot();
}

static const char* last_text(void) {
    app_wake_source_t src = app_last_wake_source();
    if (src != APP_WAKE_NONE) return trial_text(src);
    uint8_t boot = shown_boot();
    return boot != 0 ? boot_text(boot) : "-";
}

// 开机原因、闹钟和来电开机由板子报（小纸 Pico 是 PMU）；板子没有就都当没有。/ The boot reason, alarm and power-on
// on charge come from the board (the PMU on Read Pico); a board without them reports none.
static void sleep_sync_pmu(app_ctx_t* ctx, const tr_board_power_status_t* s) {
    s_ui.pmu_ok = s->ok;
    s_ui.wake_reason = s->boot_reason;
    s_ui.alarm_mode = s->alarm_mode;
    s_ui.wake_on_charge = s->wake_on_charge;
    s_ui.pickup_ok = ctx->sensor_ready;
    if (s_ui.pmu_ok) app_settings_set_last_boot(s_ui.wake_reason);
}

static void sleep_reload(app_ctx_t* ctx) {
    tr_board_power_status_t s = {0};
    (void)tr_board_power_status(true, &s);
    sleep_sync_pmu(ctx, &s);
    s_last_poll_ms = ctx->now_ms;
}

static bool sleep_ui_same(const sleep_ui_t* a, const sleep_ui_t* b) {
    return a->wake_reason == b->wake_reason && a->alarm_mode == b->alarm_mode
        && a->wake_on_charge == b->wake_on_charge && a->pmu_ok == b->pmu_ok;
}

// 试睡先整屏定稿，避免客人把静止的演示页当成死机。/ Settle the whole screen before a trial sleep so a still demo page is not taken for a hang.
static void sleep_show_notice(app_ctx_t* ctx, app_sleep_mode_t mode) {
    const char* zh;
    const char* en;
    sleep_notice_text(mode, &zh, &en);
    ui_clear_page(ctx->fb);
    const int cx = epd_rotated_display_width() / 2;
    const int gap = UI_S(16);
    const int block = UI_PX_TITLE + gap + UI_PX_BODY;
    const int y0 = (epd_rotated_display_height() - block) / 2;
    ui_text(ctx->fb, cx, y0, UI_PX_TITLE, zh, EPD_DRAW_ALIGN_CENTER, false);
    ui_text(
        ctx->fb, cx, y0 + UI_PX_TITLE + gap, UI_PX_BODY, en,
        EPD_DRAW_ALIGN_CENTER, false
    );
    guard_draw_result(ctx->hl, update_display_full(ctx->hl));
}

// 唤醒源一行：名字，下面灰字写开或关（行矮时省掉），方形开关在右边。拿起不能用时变灰。
// One wake-source row: the name with on or off in gray below (left out when the row is short) and the square switch
// on the right. Pickup grays out when it is unavailable.
static void sleep_wake_row(uint8_t* fb, int y, int h, const char* name, bool on, const char* on_text, bool dim) {
    const bool two = h >= TR_ITEM_PX + TR_ITEM_SUB_PX + TR_S(30);
    tr_item(fb, y, h, name, two ? (on ? on_text : T("关")) : "", TR_W - TR_MARGIN - tr_switch_width() - TR_S(24),
            false, dim);
    tr_switch(fb, TR_W - TR_MARGIN, y + h / 2, on);
}

static void draw_sleep_page(uint8_t* framebuffer) {
    const sleep_geom_t g = sleep_geom();
    const app_sleep_mode_t mode = app_settings_sleep_mode();
    const bool pickup = sleep_pickup_on();
    const char* note_zh;
    const char* note_en;
    sleep_mode_note(mode, pickup, &note_zh, &note_en);

    ui_clear_page(framebuffer);
    tr_status_bar(framebuffer);
    tr_header(framebuffer, T("电源与设备"), SLEEP_TITLE);
    // PMU 没应答时写在页头小字那一行的右边。/ A silent PMU is reported right on the header's small line.
    if (!s_ui.pmu_ok)
        tr_text_dim(framebuffer, TR_W - TR_MARGIN, TR_HEAD_CRUMB_Y, SLEEP_LABEL_PX, T("CW32 无应答"),
                    EPD_DRAW_ALIGN_RIGHT);

    sleep_label(framebuffer, g.lock_y, T("锁屏后"));
    const char* modes[3] = {T(k_mode_btn[0]), T(k_mode_btn[1]), T(k_mode_btn[2])};
    tr_segment(framebuffer, g.seg, modes, 3, (int)mode);
    tr_text_dim(framebuffer, TR_MARGIN, g.note_y, SLEEP_NOTE_PX, note_zh, EPD_DRAW_ALIGN_LEFT);
    if (g.note_en)
        tr_text_dim(framebuffer, TR_MARGIN, g.note_y + TR_S(34), TR_S(22), note_en, EPD_DRAW_ALIGN_LEFT);

    sleep_label(framebuffer, g.wake_y, T("唤醒源"));
    const uint8_t boot = shown_boot();
    char last[128];
    snprintf(last, sizeof(last), "%s %s  ·  %s %s", T("上次"), last_text(), T("开机"), boot != 0 ? boot_text(boot) : "-");
    const int last_px = tr_fit_shrink(last, SLEEP_NOTE_PX, TR_W - 2 * TR_MARGIN);
    tr_text_dim(framebuffer, TR_MARGIN, g.last_y + (SLEEP_NOTE_PX - last_px) / 2, last_px, last, EPD_DRAW_ALIGN_LEFT);

    // 按键唤醒一直开着；放不下时这一行先省掉。/ Key wake is always on; this row is the first to go when space runs out.
    int y = g.rows_y;
    tr_item_rules(framebuffer, y, g.row_h, g.rows);
    if (g.rows == SLEEP_WAKE_ALL) {
        sleep_wake_row(framebuffer, y, g.row_h, T(k_chip_btn[0]), true, T("开"), false);
        y += g.row_h;
    }
    sleep_wake_row(framebuffer, y, g.row_h, T(k_chip_btn[1]), sleep_pickup_on(), T("开"), !s_ui.pickup_ok);
    y += g.row_h;
    sleep_wake_row(framebuffer, y, g.row_h, T(k_chip_btn[2]), s_ui.pmu_ok && s_ui.alarm_mode != 0, T("已设"), false);
    y += g.row_h;
    sleep_wake_row(framebuffer, y, g.row_h, T(k_chip_btn[3]), s_ui.pmu_ok && s_ui.wake_on_charge != 0, T("开"), false);

    const char* bar[2] = {T(k_bar_btn[0]), T(k_bar_btn[1])};
    tr_buttons(framebuffer, SLEEP_BTN_Y, bar, NULL, 2);
    tr_tab_bar(framebuffer, TR_TAB_SETTINGS);
}

static int sleep_hit_test(const sleep_geom_t* g, uint16_t x, uint16_t y) {
    if (tr_header_hit(x, y)) return SLEEP_HIT_BACK;
    const int seg = tr_segment_hit(g->seg, 3, x, y);
    if (seg >= 0) return SLEEP_HIT_LIGHT + seg;
    const int pickup_y = g->rows_y + (g->rows == SLEEP_WAKE_ALL ? g->row_h : 0);
    if (y >= pickup_y && y < pickup_y + g->row_h) return SLEEP_HIT_PICKUP;
    const int b = tr_buttons_hit(SLEEP_BTN_Y, 2, x, y);
    if (b == 0) return SLEEP_HIT_TRY;
    if (b == 1) return SLEEP_HIT_READ;
    return SLEEP_HIT_NONE;
}

static void sleep_try(app_ctx_t* ctx) {
    app_sleep_mode_t mode = app_settings_sleep_mode();
    sleep_show_notice(ctx, mode);
    // 试睡期间不替主循环排触摸，醒来时排着的丢掉。/ Nothing is queued for the loop during a trial sleep; the queue is
    // dropped on waking.
    app_touch_pause();
    app_lock_wait_key_idle(800);
    if (mode != APP_SLEEP_LIGHT) {
        // 和真正锁屏一样，断主机电之前先停下后台下载和同步，免得写到一半的 TF 卡文件坏掉。
        // As the real lock does, stop background downloads and syncs before cutting host power so a half-written TF
        // card file is not damaged.
        if (!tr_net_stop(8000)) ESP_LOGW(TAG, "sync still running at power-down");
        ESP_LOGW(TAG, "host sleep failed: %s, light sleep", esp_err_to_name(app_enter_host_sleep(mode)));
    }
    epd_poweroff();
    app_light_sleep_wait(s_ui.pickup_ok);
    app_lock_ignore_for(APP_LOCK_IGNORE_BOOT_MS);
    // 试睡醒来和真正锁屏一样要过锁屏密码。/ Waking from a trial sleep passes the lock PIN like a real lock.
    tr_pin_gate(ctx->hl, NULL);
    app_touch_resume();
}

static app_redraw_t sleep_on_hit(app_ctx_t* ctx, int hit) {
    switch (hit) {
        case SLEEP_HIT_DEEP:
        case SLEEP_HIT_OFF:
            // 板子不能软睡或关机就不让选。/ Not selectable when the board cannot soft-sleep or power off.
            if (!(tr_board_caps() & (hit == SLEEP_HIT_DEEP ? TR_BOARD_CAP_SOFT_SLEEP : TR_BOARD_CAP_POWER_OFF)))
                return APP_REDRAW_NONE;
            // fall through
        case SLEEP_HIT_LIGHT:
            app_settings_set_sleep_mode((app_sleep_mode_t)hit);
            ESP_LOGI(TAG, "lock mode %s", app_sleep_mode_name((app_sleep_mode_t)hit));
            return APP_REDRAW_PAGE;
        case SLEEP_HIT_PICKUP:
            if (!s_ui.pickup_ok) return APP_REDRAW_NONE;
            app_settings_set_pickup_wake(!app_settings_pickup_wake());
            ESP_LOGI(TAG, "pickup wake %s", sleep_pickup_on() ? "on" : "off");
            return APP_REDRAW_PAGE;
        case SLEEP_HIT_READ:
            sleep_reload(ctx);
            return APP_REDRAW_PAGE;
        case SLEEP_HIT_BACK:
            ctx->request_return = true;
            return APP_REDRAW_NONE;
        case SLEEP_HIT_TRY:
            sleep_try(ctx);
            sleep_reload(ctx);
            return APP_REDRAW_FULL;
        default:
            return APP_REDRAW_NONE;
    }
}

static void on_enter(app_ctx_t* ctx) {
    sleep_reload(ctx);
}

static void render(app_ctx_t* ctx, uint8_t* fb) {
    (void)ctx;
    draw_sleep_page(fb);
}

static EpdRect area_hint(app_ctx_t* ctx) {
    (void)ctx;
    // 状态栏以下、标签栏以上。/ Below the status bar and above the tab bar.
    return (EpdRect){0, TR_S(70), TR_W, TR_TABS_Y - TR_S(70)};
}

static app_redraw_t on_touch(app_ctx_t* ctx, const tr_touch_t* touch) {
    // 标签栏：点设置也回设置首页（本页是设置的子页）。/ Tab bar: tapping Settings also goes to the settings home (this
    // page sits under Settings).
    const int tab = tr_tab_hit(touch->x, touch->y);
    if (tab >= 0) {
        ctx->request_app = tr_nav_tab_app(tab);
        return APP_REDRAW_NONE;
    }
    const sleep_geom_t g = sleep_geom();
    return sleep_on_hit(ctx, sleep_hit_test(&g, touch->x, touch->y));
}

static app_redraw_t on_tick(app_ctx_t* ctx) {
    if (ctx->now_ms - s_last_poll_ms < SLEEP_POLL_MS) return APP_REDRAW_NONE;
    s_last_poll_ms = ctx->now_ms;
    tr_board_power_status_t s = {0};
    if (tr_board_power_status(false, &s) != ESP_OK) return APP_REDRAW_NONE;
    sleep_ui_t prev = s_ui;
    sleep_sync_pmu(ctx, &s);
    if (sleep_ui_same(&s_ui, &prev)) return APP_REDRAW_NONE;
    draw_sleep_page(ctx->fb);
    return APP_REDRAW_AREA;
}

// 左键和点页头一样回上一层。/ The left key goes back like a header tap.
static app_redraw_t on_key(app_ctx_t* ctx, int key) {
    return key == UI_KEY_1 ? sleep_on_hit(ctx, SLEEP_HIT_BACK) : APP_REDRAW_NONE;
}

const app_desc_t app_sleep = {
    .title = N_("睡眠与唤醒"),
    .detail = N_("试睡与锁屏"),
    .enter_full = true,
    .tab_nav = true,
    .render = render,
    .on_enter = on_enter,
    .on_touch = on_touch,
    .on_key = on_key,
    .on_tick = on_tick,
    .area_hint = area_hint,
};
