/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 中文：TF 卡页的渲染测试。/ English: Render bench for the TF card page.
 * 冻结：只在电脑上跑。/ Frozen: host-only.
 */
#include "app_tr_card.c"   // 按 -I 找：当前源码或 SRC_ROOT / Found via -I: current sources or SRC_ROOT
#include "page_render.h"

const char* hr_page = "card";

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

#ifndef HR_BASELINE
// 占用：各类多少 MB（最后的“其他”照实填），统计完了的样子。/ Usage in MB per kind, as after a finished scan.
static void usage(uint64_t total, const uint32_t mb[K_COUNT]) {
    uint64_t used = 0;
    for (int i = 0; i < K_COUNT; i++) used += s_usage.size[i] = (uint64_t)mb[i] << 20;
    s_usage.total = total;
    s_usage.free = total - used;
    s_usage.sized = true;
}
#endif

void hr_scenes(void) {
#ifndef HR_BASELINE
    static const uint32_t MIXED[K_COUNT] = {1290, 9340, 86, 41, 512, 730};
    static const uint32_t TINY[K_COUNT] = {3, 0, 30, 1, 2, 1};
    static const uint32_t FULL[K_COUNT] = {4000, 24000, 80, 200, 900, 1236};
#endif
    memset(&s_info, 0, sizeof(s_info));
    s_info_err = ESP_OK;
    s_info.present = s_info.mounted = true;
    s_info.capacity_bytes = 31914983424ull;
    s_info.free_bytes = 12884901888ull;
    s_view = V_INFO;
    s_msg[0] = 0;
#ifndef HR_BASELINE
    usage(31902400512ull, MIXED);
#endif
    shot("info");
#ifndef HR_BASELINE
    usage(63864569856ull, TINY);
    shot("info_tiny");
    usage(31902400512ull, FULL);
    shot("info_full");
    usage(31902400512ull, MIXED);
    s_usage.sized = false;
    s_scan.running = true;
    shot("scanning");
    s_scan.running = false;
    s_usage.sized = true;
#endif
    snprintf(s_msg, sizeof(s_msg), HR_T("格式化完成，但有文件夹没建好，请重新挂载后再试。"));
    shot("info_message");
    s_msg[0] = 0;
    s_info.mounted = false;
    s_info.needs_format = true;
    shot("needs_format");
    snprintf(s_msg, sizeof(s_msg), "%s", HR_T("挂载失败，可以试试格式化"));
    shot("mount_failed");
    s_msg[0] = 0;
    memset(&s_info, 0, sizeof(s_info));
    shot("no_card");
    s_info.present = s_info.mounted = true;
    s_view = V_ASK;
    s_armed = false;
    shot_ask("ask");
    s_armed = true;
    shot_ask("ask_armed");
#ifndef HR_BASELINE
    s_ask_reset = true;
    s_armed = false;
    shot_ask("reset_ask");
    s_armed = true;
    shot_ask("reset_ask_armed");
    s_ask_reset = false;
#endif
    s_view = V_WORKING;
    shot("working");
}
