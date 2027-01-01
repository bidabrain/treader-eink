/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 中文：使用指南的渲染测试（第一次开机每一页、从设置进来的首尾页、没插卡、带前光和音量键的板子）。/ English: Render bench
 * for the guide (every page on the first boot, the first and last pages from settings, no card, and a board with a
 * frontlight and volume keys).
 * 冻结：只在电脑上跑。/ Frozen: host-only.
 */
#include "app_guide.c"   // 按 -I 找：当前源码或 SRC_ROOT / Found via -I: current sources or SRC_ROOT
#include "page_render.h"

const char* hr_page = "guide";

static bool s_metalio;

uint32_t tr_board_caps(void) {
    return s_metalio ? TR_BOARD_CAP_POWER_KEY | TR_BOARD_CAP_USB_MSC | TR_BOARD_CAP_FRONTLIGHT | TR_BOARD_CAP_PAGE_KEYS
                     : TR_BOARD_CAP_POWER_KEY | TR_BOARD_CAP_USB_MSC;
}

int tr_board_key_hit(int x, int y) {
    static const int METALIO[3] = {TR_KEY_HOME, TR_KEY_BACK, TR_KEY_NEXT};
    if (y < 1500) return -1;
    return x / 228 > 2 ? -1 : s_metalio ? METALIO[x / 228] : x / 228;
}

static void shot(const char* name) {
    app_ctx_t ctx = {.fb = hr_fb};
    hr_no_bar_check();
    render(&ctx, hr_fb);
    hr_shot(name);
}

void hr_scenes(void) {
    static const char* const NAMES[G_COUNT] = {"1_welcome", "2_size", "3_keys", "4_tabs", "5_read", "6_layout", "7_books",
                                               "8_more", "9_done"};
    s_metalio = false;
    find_keys();
    s_first = true;
    s_no_card = false;
    for (s_page = 0; s_page < G_COUNT; s_page++) shot(NAMES[s_page]);
    s_page = G_BOOKS;
    s_no_card = true;
    shot("no_card");
    s_page = G_DONE;
    s_first = false;
    shot("done_settings");
    s_metalio = true;
    find_keys();
    s_page = G_KEYS;
    shot("keys_metalio");
}
