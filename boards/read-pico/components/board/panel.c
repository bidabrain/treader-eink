/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：小纸 Pico 墨水屏这一侧的 tr_board.h：波形表、每次推屏前的扫描时序和预填行数、撤驱动、供数不足时降像素时钟。
 * 搬自 main/display.c，行为不变；单独一个文件，显示主机测试能连同真实的 display.c 一起编。
 *
 * English: The panel side of Read Pico's tr_board.h: waveform tables, scan timing and prefill lines before each
 * update, drive release, and lowering the pixel clock on underrun. Moved from main/display.c with unchanged behavior;
 * a file of its own so the display host test can build it with the real display.c.
 */

#include "tr_board.h"

#include "e0470_epaper_waveform.h"
#include "read_pico_board.h"
#include "read_pico_epd_timing.h"

/* ---- 墨水屏 / Panel ---- */

const EpdWaveform* tr_board_waveform(void) { return &E0470_WAVEFORM; }
const EpdWaveform* tr_board_follow_waveform(void) { return &E0470_FOLLOW_WAVEFORM; }
const EpdWaveform* tr_board_gray8_waveform(void) { return &E0470_GRAY8_WAVEFORM; }
// 补全刷也用日常的裁剪表。/ Cleanups use the everyday trimmed table too.
const EpdWaveform* tr_board_cleanup_waveform(void) { return NULL; }
// VCOM 开机从 PMU 读一次，不会中途换。/ VCOM is read once from the PMU at boot and never changes later.
bool tr_board_epd_vcom_changed(void) { return false; }

// 20 相完整/原厂 DU 按厂家时序走 FULL；只有触摸笔迹用的 8 帧跟随 DU 走 FAST。
// 20-phase full / vendor DU uses FULL timing; the 8-frame FOLLOW DU used for ink trails uses FAST.
void tr_board_epd_prepare(const EpdWaveform* waveform, enum EpdDrawMode mode, bool bulk_io) {
    const bool fast = (mode & 0xF) == MODE_DU && waveform == &E0470_FOLLOW_WAVEFORM;
    read_pico_epd_use_scan(fast ? READ_PICO_EPD_SCAN_FAST : READ_PICO_EPD_SCAN_FULL);
    // 高层刷新保持整屏扫描；两条63行可用队列在第127行入队前启动。
    // High-level updates scan the full panel; two 63-slot queues start before line 127 is enqueued.
    epd_lcd_set_prefill_lines(bulk_io ? 127 : (fast ? 64 : 32));
}

bool tr_board_epd_release_drive(void) { return read_pico_epd_release_drive(); }

// LCD 像素时钟：只决定有效像素段占一行的多少，剩下的由行结束段补足——行周期被锁在
// 波形标定的帧周期上，所以调 pclk 不会让刷新变快，只影响 DMA 的供数余量。12MHz 是
// epdiy 的保守默认值，18MHz 实测稳定（前提是 PSRAM 跑在 120MHz，80MHz 下 16MHz
// 就喂不满 DMA），开机锁 18MHz 留足余量（read_pico_init）。出现供数不足就退回 12MHz。
// LCD pixel clock: it only sets how much of the line the active pixels occupy;
// the line-end pad fills the rest. The line period is locked to the waveform
// frame time, so pclk does not make refresh faster — it only changes DMA slack.
// 12 MHz is epdiy's conservative default; 18 MHz is stable here when PSRAM runs
// at 120 MHz (at 80 MHz even 16 MHz starves DMA). Boot locks 18 MHz for margin (read_pico_init). An underrun falls
// back to 12 MHz.
int tr_board_epd_underrun(void) {
    read_pico_epd_set_pclk(READ_PICO_EPD_PCLK_MIN_MHZ);
    return READ_PICO_EPD_PCLK_MIN_MHZ;
}

int tr_board_epd_pclk_mhz(void) { return read_pico_epd_pclk_mhz(); }
