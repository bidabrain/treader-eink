/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 中文：存储管理页的演示截图（设计文档用）：空间占用、格式化确认。
 * English: Demo shots of the storage page for the design doc: space usage, format confirmation.
 * 冻结：只在电脑上跑。/ Frozen: host-only.
 */
#include "app_tr_card.c"   // 按 -I 找：当前源码或 SRC_ROOT / Found via -I: current sources or SRC_ROOT
#include "page_render.h"

const char* hr_page = "demo_card";

static void shot(const char* name) {
    app_ctx_t ctx = {.fb = hr_fb};
    hr_no_bar_check();
    render(&ctx, hr_fb);
    hr_shot(name);
}

// 确认条压在页面上：先整页画好，再只记下确认条自己的文字（条下面压暗的页面不算压字）。
// The confirmation band over the page: draw the whole page, then record only the band's own text (the dimmed page
// under it does not count as overlap).
static void shot_ask(const char* name) {
    static uint8_t keep[TR_W * TR_H / 2];
    app_ctx_t ctx = {.fb = hr_fb};
    render(&ctx, hr_fb);
    memcpy(keep, hr_fb, sizeof(keep));
    hr_begin();
    memcpy(hr_fb, keep, sizeof(keep));
    hr_no_bar_check();
    draw_ask(hr_fb);
    hr_shot(name);
}

void hr_scenes(void) {
    // 64 GB 卡，用了三分之一。/ A 64 GB card, a third used.
    memset(&s_info, 0, sizeof(s_info));
    s_info_err = ESP_OK;
    s_info.present = s_info.mounted = true;
    s_info.capacity_bytes = 62537072640ull;
    s_info.free_bytes = 44238163558ull;
    s_msg[0] = 0;
    static const uint32_t MB[K_COUNT] = {2310, 13870, 86, 64, 640, 480};
    s_usage.total = 62524489728ull;
    s_usage.free = s_usage.total;
    for (int i = 0; i < K_COUNT; i++) s_usage.free -= s_usage.size[i] = (uint64_t)MB[i] << 20;
    s_usage.sized = true;
    s_view = V_INFO;
    shot("ui56");
    // 已点过一次“清空并格式化”。/ "Erase" already tapped once.
    s_view = V_ASK;
    s_armed = true;
    shot_ask("ui57");
    s_armed = false;
    s_view = V_INFO;
}
