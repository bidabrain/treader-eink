/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：小纸 Pico 屏下三键的命中（tr_board_key_hit）。搬自 main/ui/ui_menu.c，行为不变；单独一个文件，主机测试也能编它。
 *
 * English: Hit-test for the three Read Pico keys below the display (tr_board_key_hit). Moved from main/ui/ui_menu.c
 * with unchanged behavior; a file of its own so host tests can build it too.
 */

#include "tr_board.h"

// 触摸面板比显示区长，屏幕下方那条感应区里有三个按键。它们不在画面里，
// 没有东西可画，只能按坐标识别：实测中心 x=80/240/400，y≈1500。
// 显示区最大 y 是 1216，所以用 1300 当分界就不会和底部标签栏抢点击。
// The touch panel is taller than the display; three keys sit in the strip
// below the image. They are not drawn; hit-test is by coordinate. Measured
// centers are x=80/240/400, y≈1500. Display y max is 1216, so 1300 as the
// split does not steal taps from the bottom bar.
#define KEY_COUNT 3
#define KEY_AREA_TOP 1300
#define KEY_PITCH 160

// 按 KEY_PITCH 均分，三个按键的中心（80/240/400）正好落在各段中点，
// 手指偏一点也还在同一段里。
// Split by KEY_PITCH so the three key centers (80/240/400) sit at mid-segment;
// a slight finger miss still lands in the same segment.
int tr_board_key_hit(int x, int y) {
    if (y < KEY_AREA_TOP) return -1;
    int index = x / KEY_PITCH;
    if (index >= KEY_COUNT) return -1;
    return index;
}
