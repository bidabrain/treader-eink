/* 中文：配网界面测试替身：真头文件用到的 EPDiy 类型和绘制函数。
 * English: Provisioning UI test stand-in: the EPDiy types and drawing calls the real headers use. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef struct { int x, y, width, height; } EpdRect;
typedef struct { int unused; } EpdWaveform;
typedef struct { int unused; } EpdFont;
enum EpdDrawMode { MODE_DU = 1, MODE_GC16 = 2, MODE_GL16 = 5 };
enum EpdDrawError { EPD_DRAW_SUCCESS = 0 };
enum EpdFontFlags { EPD_DRAW_ALIGN_LEFT = 0, EPD_DRAW_ALIGN_RIGHT = 1, EPD_DRAW_ALIGN_CENTER = 2 };
int epd_rotated_display_width(void);
int epd_rotated_display_height(void);
void epd_fill_rect(EpdRect rect, uint8_t color, uint8_t* framebuffer);
void epd_draw_rect(EpdRect rect, uint8_t color, uint8_t* framebuffer);
void epd_draw_pixel(int x, int y, uint8_t color, uint8_t* framebuffer);
