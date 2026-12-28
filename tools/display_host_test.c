/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 真实 display.c 欠载恢复回归（连同小纸 Pico 的 board/panel.c）；仅模拟硬件与高层 framebuffer 边界。
 * Regression for real display.c underrun recovery (with Read Pico's board/panel.c), mocking hardware and high-level
 * framebuffer boundaries only.
 * 冻结：目标画面不得丢失；白色基准只作用于后缓冲。
 * Frozen: Preserve the requested picture; the white baseline affects only the back buffer.
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "display.h"
#include "e0470_epaper_waveform.h"
#include "read_pico_epd_timing.h"

#define FB_BYTES 128
const EpdWaveform E0470_WAVEFORM = {0}, E0470_FOLLOW_WAVEFORM = {1}, E0470_GRAY8_WAVEFORM = {2};
static uint8_t target[FB_BYTES], presented[FB_BYTES];
static int clocks, powerons, clears, draws, full_draws, safe_clock = 18, prefill;
static bool white_baseline, correct_target_at_draw;

void read_pico_epd_set_pclk(int mhz) { ++clocks; safe_clock = mhz; }
int read_pico_epd_pclk_mhz(void) { return safe_clock; }
void read_pico_epd_use_scan(read_pico_epd_scan_profile_t scan) { assert(scan == READ_PICO_EPD_SCAN_FULL); }
void epd_lcd_set_prefill_lines(int lines) { prefill = lines; }
void epd_poweron(void) { ++powerons; }
static int poweroffs;
void epd_poweroff(void) { ++poweroffs; }
void epd_clear(void) { assert(powerons > 0); ++clears; }
int64_t esp_timer_get_time(void) { return 1000000; }

// 与 highlevel.c:307 相同：该 API 清前缓冲，而不是参考后缓冲。
// Match highlevel.c:307: this API clears the front buffer, not the reference back buffer.
void epd_hl_set_all_white(EpdiyHighlevelState* hl) { memset(hl->front_fb, 255, FB_BYTES); }
void epd_hl_waveform(EpdiyHighlevelState* hl, const EpdWaveform* waveform) { hl->waveform = waveform; }
static enum EpdDrawError draw(EpdiyHighlevelState* hl, enum EpdDrawMode mode, int temperature, bool full) {
    assert(mode == MODE_GC16 && temperature == 25 && clears > 0);
    ++draws;
    full_draws += full;
    white_baseline = true;
    for (size_t i = 0; i < FB_BYTES; ++i) if (hl->back_fb[i] != 255) white_baseline = false;
    correct_target_at_draw = memcmp(hl->front_fb, target, FB_BYTES) == 0;
    memcpy(presented, hl->front_fb, FB_BYTES);
    memcpy(hl->back_fb, hl->front_fb, FB_BYTES);
    return EPD_DRAW_SUCCESS;
}
enum EpdDrawError epd_hl_update_screen(EpdiyHighlevelState* hl, enum EpdDrawMode mode, int temperature) {
    return draw(hl, mode, temperature, false);
}
enum EpdDrawError epd_hl_update_screen_full(EpdiyHighlevelState* hl, enum EpdDrawMode mode, int temperature) {
    return draw(hl, mode, temperature, true);
}
// 与 highlevel.c:142 相同：白后缓冲后，强制整屏推目标前缓冲。
// Match highlevel.c:142: whiten the back buffer, then force a full update from the target front buffer.
enum EpdDrawError epd_hl_update_screen_from_white(EpdiyHighlevelState* hl, enum EpdDrawMode mode, int temperature) {
    memset(hl->back_fb, 255, FB_BYTES);
    return epd_hl_update_screen_full(hl, mode, temperature);
}

int main(void) {
    uint8_t front[FB_BYTES], back[FB_BYTES];
    for (size_t i = 0; i < FB_BYTES; ++i) target[i] = (uint8_t)(i * 37U + 3U);
    memcpy(front, target, FB_BYTES);
    memset(back, 0x55, FB_BYTES);
    EpdiyHighlevelState hl = {.front_fb = front, .back_fb = back, .waveform = &E0470_WAVEFORM};
    guard_draw_result(&hl, EPD_DRAW_SUCCESS);
    guard_draw_result(&hl, EPD_DRAW_OTHER_ERROR);
    assert(!clocks && !clears && !draws && !memcmp(front, target, FB_BYTES));
    for (int bulk = 0; bulk < 2; ++bulk) {
        memcpy(front, target, FB_BYTES);
        memset(back, 0x55, FB_BYTES);
        clocks = powerons = clears = draws = full_draws = 0;
        display_set_bulk_io(bulk != 0);
        guard_draw_result(&hl, EPD_DRAW_EMPTY_LINE_QUEUE | EPD_DRAW_OTHER_ERROR);
        if (memcmp(front, target, FB_BYTES)) {
            fputs("FAIL: underrun recovery erased target front_fb (white screen regression)\n", stderr);
            return 1;
        }
        assert(correct_target_at_draw && !memcmp(presented, target, FB_BYTES));
        assert(white_baseline && full_draws == 1 && draws == 1);
        assert(!memcmp(back, target, FB_BYTES));
        assert(clocks == 1 && safe_clock == READ_PICO_EPD_PCLK_MIN_MHZ && display_pclk_mhz() == READ_PICO_EPD_PCLK_MIN_MHZ);
        assert(powerons == 1 && clears == 1 && prefill == (bulk ? 127 : 32));
    }
#ifdef BOARD_RAILS_IDLE_MS
    // 每刷一次就断电的板子：后面还有一次刷新时不断，最后一次才断。/ A board that powers down after each update stays on
    // while another update follows and powers down after the last.
    poweroffs = 0;
    display_hold_power(true);
    rails_keepalive();
    assert(!poweroffs);
    display_hold_power(false);
    rails_keepalive();
    assert(poweroffs == 1);
    // 按下先上电；一直没刷就断，刷了马上断。/ A press powers up; without an update it powers down after the hold, with
    // one right after it.
    powerons = 0;
    rails_touch_down();
    rails_touch_down();
    rails_idle_check(1999);
    assert(powerons == 1 && poweroffs == 1);
    rails_idle_check(2000);
    rails_idle_check(3000);
    assert(poweroffs == 2);
    rails_touch_down();
    rails_keepalive();
    rails_idle_check(9000);
    assert(powerons == 2 && poweroffs == 3);
#endif
    puts("display underrun: front retained, white back baseline, full GC16 recovery and bulk prefill passed");
}
