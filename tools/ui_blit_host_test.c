/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 中文：ui_blit_nib 直接写帧缓冲的结果要和逐点 epd_draw_pixel 一模一样（四种方向，含出界裁剪）。
 * English: ui_blit_nib's direct framebuffer writes must match epd_draw_pixel point by point (all four rotations,
 * clipping included).
 * 冻结：仅用于主机测试。/ Frozen: Host tests only.
 */
#include "ui_kit.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// 小号“物理屏”：宽 64、高 40（倒置竖屏时界面是 40×64）。/ A small "physical panel": 64 wide, 40 high (the UI is
// 40 x 64 in inverted portrait).
#define PW 64
#define PH 40
static enum EpdRotation s_rot;
int epd_width(void) { return PW; }
int epd_height(void) { return PH; }
enum EpdRotation epd_get_rotation(void) { return s_rot; }

// 照 epdiy 的 _rotate 和 epd_draw_pixel。/ After epdiy's _rotate and epd_draw_pixel.
void epd_draw_pixel(int x, int y, uint8_t color, uint8_t* fb) {
    int t;
    switch (s_rot) {
    case EPD_ROT_LANDSCAPE: break;
    case EPD_ROT_PORTRAIT: t = x; x = y; y = t; x = PW - x - 1; break;
    case EPD_ROT_INVERTED_LANDSCAPE: x = PW - x - 1; y = PH - y - 1; break;
    case EPD_ROT_INVERTED_PORTRAIT: t = x; x = y; y = t; y = PH - y - 1; break;
    }
    if (x < 0 || x >= PW || y < 0 || y >= PH) return;
    uint8_t* b = &fb[y * PW / 2 + x / 2];
    *b = (x % 2) ? (uint8_t)((*b & 0x0F) | (color & 0xF0)) : (uint8_t)((*b & 0xF0) | (color >> 4));
}

int main(void) {
    static uint8_t a[PW * PH / 2], b[PW * PH / 2];
    const int w = 13, h = 21;
    uint8_t nib[(13 * 21 + 1) / 2];
    for (size_t i = 0; i < sizeof(nib); i++) nib[i] = (uint8_t)(i * 37 + 11);
    static const int at[][2] = {{0, 0}, {3, 5}, {-4, -6}, {30, 50}, {35, 60}, {1, 43}};
    for (int rot = 0; rot < 4; rot++) {
        s_rot = (enum EpdRotation)rot;
        for (size_t k = 0; k < sizeof(at) / sizeof(at[0]); k++) {
            memset(a, 0x5A, sizeof(a));
            memset(b, 0x5A, sizeof(b));
            ui_blit_nib(a, at[k][0], at[k][1], w, h, nib);
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++) {
                    const size_t i = (size_t)y * w + x;
                    const uint8_t v = (i & 1) ? nib[i >> 1] >> 4 : nib[i >> 1] & 0x0F;
                    epd_draw_pixel(at[k][0] + x, at[k][1] + y, (uint8_t)(v * 17), b);
                }
            if (memcmp(a, b, sizeof(a))) {
                fprintf(stderr, "mismatch rot %d at %d,%d\n", rot, at[k][0], at[k][1]);
                return 1;
            }
        }
    }
    puts("ui_blit: ok");
    return 0;
}
