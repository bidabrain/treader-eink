/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 中文：锁屏密码键盘的演示图（README / 网站预览用）。/ English: Demo shots of the lock PIN keypad (README / site).
 * 冻结：只在电脑上跑。/ Frozen: host-only.
 */
#include "tr_pin.c"   // 按 -I 找 / Found via -I
#include "page_render.h"

#include <stdio.h>

const char* hr_page = "demo_pin";

// 和固件一样先翻译格式串再填数字，三种语言的截图都对。/ Translate the format first and then fill the number, as the
// firmware does, so the shots are right in all three languages.
static const char* fmt(const char* f, int n) {
    static char buf[4][96];
    static int k;
    char* b = buf[k++ & 3];
    snprintf(b, sizeof(buf[0]), HR_T(f), n);
    return b;
}

void hr_scenes(void) {
    // 设密码：已输两位。/ Setting a PIN with two digits entered.
    hr_no_bar_check();
    draw_all(hr_fb, HR_T("设置锁屏密码"), HR_T("输入 4 位数字"), 2, true);
    hr_shot("set");
    // 解锁：输错一次。/ Unlocking after one wrong try.
    hr_no_bar_check();
    draw_all(hr_fb, HR_T("输入密码解锁"), fmt("密码不对，还能试 %d 次", 4), 0, false);
    hr_shot("gate");
    // 输错太多次的倒计时。/ Lockout countdown after too many tries.
    hr_no_bar_check();
    draw_locked(hr_fb, fmt("输错太多次，%d 秒后再试", 268));
    hr_shot("locked");

    // 设计文档 ui.html 的图（编号见 docs/local/ui-figures.json）。/ Figures for the design doc ui.html (numbers from
    // docs/local/ui-figures.json).
    hr_no_bar_check();
    draw_all(hr_fb, HR_T("设置锁屏密码"), HR_T("输入 4 位数字"), 2, true);
    hr_shot("ui63");
    hr_no_bar_check();
    draw_all(hr_fb, HR_T("输入密码解锁"), "", 1, false);
    hr_shot("ui64");
    // 第 6 次输错后要等 60 秒，倒计时走了几秒。/ After the sixth miss the wait is 60 s, a few seconds in.
    hr_no_bar_check();
    draw_locked(hr_fb, fmt("输错太多次，%d 秒后再试", 55));
    hr_shot("ui65");
}
