/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 中文：状态栏电池图标的渲染测试：几档电量，各画没充电和充电两种。
 * English: Render bench for the status bar's battery icon: several levels, each on battery and charging.
 * 冻结：只在电脑上跑。/ Frozen: host-only.
 */
#include <stdio.h>

#include "tr_ui.h"
#include "ui_kit.h"
#include "page_render.h"

const char* hr_page = "battery";
extern int hr_battery;
extern bool hr_charging;

void hr_scenes(void) {
    static const int LEVELS[] = {0, 5, 20, 35, 50, 82, 100};
    for (unsigned i = 0; i < sizeof(LEVELS) / sizeof(LEVELS[0]); i++) {
        for (int on = 0; on < 2; on++) {
            hr_battery = LEVELS[i];
            hr_charging = on;
            ui_clear_page(hr_fb);
            tr_status_bar(hr_fb);
            hr_no_bar_check();
            char name[24];
            snprintf(name, sizeof(name), "%s_%d", on ? "charge" : "use", LEVELS[i]);
            hr_shot(name);
        }
    }
}
