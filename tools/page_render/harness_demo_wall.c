/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 中文：锁屏壁纸页的演示截图（设计文档、README 和网站用）：壁纸网格和全屏预览。
 * English: Demo shots of the wallpaper page for the design doc, README and site: the grid and the full-screen preview.
 * 冻结：只在电脑上跑。/ Frozen: host-only.
 */
#include "app_tr_wall.c"   // 按 -I 找：当前源码或 SRC_ROOT / Found via -I: current sources or SRC_ROOT
#include "page_render.h"

const char* hr_page = "demo_wall";

// 预览图：整屏渐变当照片。/ Preview: a full-screen gradient as the photo.
void book_screen_draw(uint8_t* fb, const uint8_t* packed) {
    (void)packed;
    hr_gradient(fb, (EpdRect){0, 0, TR_W, TR_H}, 7);
}

static void shot(const char* name) {
    app_ctx_t ctx = {.fb = hr_fb};
    hr_no_bar_check();
    render(&ctx, hr_fb);
    hr_shot(name);
}

void hr_scenes(void) {
    // 文件名用英文，三种语言的截图都合适。/ English file names suit the shots in all three languages.
    static const char* const NAMES[] = {"city-night.jpg", "morning-mist.jpg", "forest-path.jpg", "seaside-sunset.jpg",
                                        "rainy-street.png", "snow-peak.png"};
    s_count = 6;
    for (int i = 0; i < s_count; i++) snprintf(s_names[i], NAME_LEN, "%s", NAMES[i]);
    s_no_card = false;
    s_view = V_LIST;
    s_page = 0;
    s_msg[0] = 0;
    snprintf(s_current, sizeof(s_current), WALL_DIR "/morning-mist.jpg");
    hr_allow_fit();
    shot("ui58");
    static uint8_t img[4];
    s_preview = img;
    s_view = V_PREVIEW;
    s_confirm_del = false;
    shot("ui59");
    s_preview = NULL;
    s_view = V_LIST;
}
