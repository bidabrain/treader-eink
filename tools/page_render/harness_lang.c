/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 中文：选语言页的渲染测试（第一次开机和从设置进来两种）。/ English: Render bench for the language page (first boot
 * and opened from settings).
 * 冻结：只在电脑上跑。/ Frozen: host-only.
 */
#include "app_lang.c"   // 按 -I 找：当前源码或 SRC_ROOT / Found via -I: current sources or SRC_ROOT
#include "page_render.h"

const char* hr_page = "lang";

static void shot(const char* name) {
    app_ctx_t ctx = {.fb = hr_fb};
    hr_no_bar_check();
    render(&ctx, hr_fb);
    hr_shot(name);
}

void hr_scenes(void) {
    s_first = true;
    shot("first_boot");
    s_first = false;
    shot("from_settings");
}
