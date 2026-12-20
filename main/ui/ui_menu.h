/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 菜单把手和屏幕下方那条触摸按键区。把手和 KEY3 切到下一个功能（见 app_loop.c）。
 *
 * The menu handle and the touch-key strip below the display. The handle and KEY3 go to the next feature (see
 * app_loop.c).
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// 三个按键：返回、主页、下一个（编号同 tr_key_t），位置由板子定，见 tr_board_key_hit。
// The three keys: back, home, next (numbered as tr_key_t); the board decides where they are, see tr_board_key_hit.
#define UI_KEY_COUNT 3
#define UI_KEY_1 0
#define UI_KEY_2 1
#define UI_KEY_3 2

/// 没有标签栏的老页面右下角的菜单把手，点了打开“全部”页。menu_open 只决定箭头朝向。
/// Menu handle in the bottom-right corner of legacy pages without a tab bar; a tap opens the All page. menu_open only
/// sets the arrow direction.
void ui_draw_menu_handle(uint8_t* framebuffer, bool menu_open);
bool ui_menu_handle_hit_test(uint16_t x, uint16_t y);

/// 屏幕下方触摸按键区的命中测试，返回 UI_KEY_1/2/3，不在按键区时返回 -1。
/// Hit-test for the keys below the display. Returns UI_KEY_1/2/3, or -1 outside the key strip.
int ui_key_hit_test(uint16_t x, uint16_t y);

#ifdef __cplusplus
}
#endif
