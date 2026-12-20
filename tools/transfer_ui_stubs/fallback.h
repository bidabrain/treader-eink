/* 中文：配网界面测试替身：只留回退位图的类型，位图本身不需要。
 * English: Provisioning UI test stand-in: only the fallback bitmap type; the bitmaps are not needed. */
#pragma once
#include <stdint.h>
typedef struct {
    int width;
    int height;
    const uint8_t* bits;
} ui_fallback_bmp_t;
