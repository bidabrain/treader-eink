/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：选界面语言（中文、English、한국어），Metro 列表：选中的粗黑，其余灰色。第一次开机先到这里，选好接着放使用
 * 指南；从设置首页进来时页头写“设置”，点页头返回。选了马上生效（tr_lang_set）并存 NVS，整页按新语言重画。
 *
 * English: Choose the UI language (中文, English, 한국어) from a Metro list: the chosen one bold black, the rest gray.
 * The first boot comes here first and goes on to the guide once one is chosen; opened from the settings home
 * the header names "settings" and a tap on it goes back. A choice takes effect at once (tr_lang_set), is saved in NVS
 * and the page redraws in the new language.
 *
 * 冻结：每种语言的名字用它自己的文字写，不翻译；标题三种语言并列，谁都能看懂。
 * Frozen: each language name is written in its own script, never translated; the title shows all three languages so
 * anyone can read it.
 */
#include "app.h"

#include <stdbool.h>

#include "settings.h"
#include "tr_i18n.h"
#include "tr_ui.h"
#include "ui_kit.h"
#include "ui_menu.h"

extern const app_desc_t app_guide;

#define LANG_ROW_Y TR_HEAD_BOTTOM
#define LANG_ROW_H TR_ITEM_H

static bool s_first;   // 第一次开机：没有返回，选好去使用指南 / First boot: no back, the guide after a choice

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
    // 第一次开机没有上一层，页头只有标题。/ The first boot has no level above; the header is the title alone.
    tr_header(fb, s_first ? NULL : T("设置"), "语言 / Language / 언어");
    // 第一次开机还没选，三项都是黑色常规字；之后选中的粗黑，其余灰色。/ Before the first choice all three are plain
    // black; afterwards the chosen one is bold black and the rest gray.
    const tr_lang_t cur = tr_lang();
    tr_item_rules(fb, LANG_ROW_Y, LANG_ROW_H, TR_LANG_COUNT);
    for (int i = 0; i < TR_LANG_COUNT; i++) {
        const EpdRect r = lang_rect(i);
        const bool on = !s_first && i == (int)cur;
        tr_item(fb, r.y, r.height, tr_lang_name((tr_lang_t)i), NULL, TR_W - TR_MARGIN, on, !s_first && !on);
    }
}

static app_redraw_t on_touch(app_ctx_t* ctx, const tr_touch_t* touch) {
    const uint16_t x = touch->x, y = touch->y;
    if (!s_first && tr_header_hit(x, y)) {
        ctx->request_return = true;
        return APP_REDRAW_NONE;
    }
    for (int i = 0; i < TR_LANG_COUNT; i++) {
        if (!ui_rect_hit(lang_rect(i), x, y)) continue;
        // 先记下指南没看，再存语言：中间断电也不会漏掉指南。/ Record the unseen guide before the language, so a power cut in
        // between does not lose it.
        if (s_first) app_settings_set_guide_pending(true);
        app_settings_set_lang((uint8_t)i);
        if (s_first) {
            ctx->request_app = &app_guide;
            return APP_REDRAW_NONE;
        }
        return APP_REDRAW_PAGE;
    }
    return APP_REDRAW_NONE;
}

// 左键和点页头一样回上一层；第一次开机没有上一层。/ The left key goes back like a header tap; the first boot has no
// level above.
static app_redraw_t on_key(app_ctx_t* ctx, int key) {
    if (key == UI_KEY_1 && !s_first) ctx->request_return = true;
    return APP_REDRAW_NONE;
}

const app_desc_t app_lang = {
    .title = "语言 / Language / 언어",
    .detail = "",
    .enter_full = true,
    .render = render,
    .on_enter = on_enter,
    .on_touch = on_touch,
    .on_key = on_key,
};
