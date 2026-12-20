/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：选界面语言（中文、English、한국어），单选圆点列表。第一次开机先到这里，选好进阅读首页；从设置首页进来时
 * 左上角能返回。选了马上生效（tr_lang_set）并存 NVS，整页按新语言重画。
 *
 * English: Choose the UI language (中文, English, 한국어) from a radio list. The first boot comes here first and goes
 * on to the reading home once one is chosen; opened from the settings home it has a back arrow at the top left. A
 * choice takes effect at once (tr_lang_set), is saved in NVS and the page redraws in the new language.
 *
 * 冻结：每种语言的名字用它自己的文字写，不翻译；标题三种语言并列，谁都能看懂。
 * Frozen: each language name is written in its own script, never translated; the title shows all three languages so
 * anyone can read it.
 */
#include "app.h"

#include <stdbool.h>

#include "settings.h"
#include "tr_i18n.h"
#include "tr_nav.h"
#include "tr_ui.h"
#include "ui_kit.h"

#define LANG_BACK_RECT (EpdRect){0, TR_S(70), 320, TR_S(90)}
#define LANG_ROW_Y TR_S(196)
#define LANG_ROW_H TR_S(100)

static bool s_first;   // 第一次开机：没有返回，选好去阅读首页 / First boot: no back, the reading home after a choice

static EpdRect lang_rect(int i) {
    return (EpdRect){TR_MARGIN, LANG_ROW_Y + i * LANG_ROW_H, TR_W - 2 * TR_MARGIN, LANG_ROW_H};
}

static void on_enter(app_ctx_t* ctx) {
    (void)ctx;
    s_first = !app_settings_lang_chosen();
}

static void render(app_ctx_t* ctx, uint8_t* fb) {
    (void)ctx;
    ui_clear_page(fb);
    tr_status_bar(fb);
    const int title_x = s_first ? TR_MARGIN : TR_MARGIN + TR_S(56);
    if (!s_first) tr_text(fb, TR_MARGIN, TR_S(96), TR_S(44), "‹", EPD_DRAW_ALIGN_LEFT, false);
    tr_text(fb, title_x, TR_S(100), TR_S(36), "语言 / Language / 언어", EPD_DRAW_ALIGN_LEFT, true);
    tr_hline(fb, TR_S(158), 0, TR_W, true);
    // 第一次开机还没选，哪个都不点上。/ Nothing is marked on the first boot, before a choice.
    const tr_lang_t cur = tr_lang();
    for (int i = 0; i < TR_LANG_COUNT; i++) {
        const EpdRect r = lang_rect(i);
        tr_radio(fb, r.x + TR_S(20), r.y + r.height / 2, !s_first && i == (int)cur);
        tr_text(fb, r.x + TR_S(64), r.y + (r.height - TR_S(36)) / 2 - TR_S(2), TR_S(36), tr_lang_name((tr_lang_t)i),
                EPD_DRAW_ALIGN_LEFT, false);
    }
    tr_hill_arcs(fb, TR_H - TR_S(90));
}

static app_redraw_t on_touch(app_ctx_t* ctx, const cst836u_touch_t* touch) {
    const uint16_t x = touch->x, y = touch->y;
    if (!s_first && ui_rect_hit(LANG_BACK_RECT, x, y)) {
        ctx->request_return = true;
        return APP_REDRAW_NONE;
    }
    for (int i = 0; i < TR_LANG_COUNT; i++) {
        if (!ui_rect_hit(lang_rect(i), x, y)) continue;
        app_settings_set_lang((uint8_t)i);
        if (s_first) {
            ctx->request_app = tr_nav_tab_app(TR_TAB_HOME);
            return APP_REDRAW_NONE;
        }
        return APP_REDRAW_PAGE;
    }
    return APP_REDRAW_NONE;
}

const app_desc_t app_lang = {
    .title = "语言 / Language / 언어",
    .detail = "",
    .enter_full = true,
    .render = render,
    .on_enter = on_enter,
    .on_touch = on_touch,
};
