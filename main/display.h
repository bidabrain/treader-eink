/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 墨水屏刷新、HV 轨空闲超时、pclk 回退。
 *
 * EPD present, HV-rail idle timeout, and pclk fallback.
 */

#pragma once

#include <stdint.h>

#include "epd_highlevel.h"
#include "epdiy.h"

#ifdef __cplusplus
extern "C" {
#endif

void rails_keepalive(void);
/// 接下来马上还有一次刷新：true 时刷完不断电（只对每刷一次就断电的板子有用），最后一次刷新之前设回 false。
/// Another update follows at once: while true, an update does not power the panel down (matters only on boards that do so
/// after each update); set it back to false before the last one.
void display_hold_power(bool hold);
void rails_idle_check(int64_t now_ms);
/// 手指按下、多半要刷屏了：先上电，撤着驱动等；一直没刷就由 rails_idle_check 断电。/ A finger is down and an update is
/// likely: power up now with the drive released; without an update rails_idle_check powers down again.
void rails_touch_down(void);

/// 大量文件I/O期间增加扫描预填，调用方离开时恢复。/ Increase scan prefill during bulk file I/O; caller restores on exit.
void display_set_bulk_io(bool active);
/// 正在刷屏（喂行在读 PSRAM）。后台解图在这期间停下，免得抢带宽把喂行饿断。/ A refresh is in progress (line
/// feeding reads PSRAM). Background image work pauses meanwhile so it does not starve line feeding.
bool display_refreshing(void);

enum EpdDrawError update_display_mode(EpdiyHighlevelState* hl, enum EpdDrawMode mode);
enum EpdDrawError update_display_from_white(EpdiyHighlevelState* hl);
enum EpdDrawError update_display_from_white_with(
    EpdiyHighlevelState* hl, const EpdWaveform* waveform, enum EpdDrawMode mode
);
/// 把前缓冲铺白再 GC16 全刷，物理屏回到白底。
/// Paint the front buffer white and GC16 the panel back to white.
enum EpdDrawError update_display_white(EpdiyHighlevelState* hl);
enum EpdDrawError update_display_full(EpdiyHighlevelState* hl);
enum EpdDrawError update_display_with(
    EpdiyHighlevelState* hl, const EpdWaveform* waveform, enum EpdDrawMode mode
);
/// 灰阶图还在屏上时置位：菜单盖上来或离页先刷白，避免从中间灰差分。
/// Set while a gray image is still on panel: wipe to white before the menu or leave so the next update is not a mid-gray differential.
void display_hold_white_exit(bool hold);
bool display_take_white_exit(void);
enum EpdDrawError update_display_area_with(
    EpdiyHighlevelState* hl, const EpdWaveform* waveform, enum EpdDrawMode mode,
    EpdRect area
);

/// 当前像素时钟（板子定，见 tr_board_epd_pclk_mhz）。/ Current pixel clock (set by the board; see
/// tr_board_epd_pclk_mhz).
int display_pclk_mhz(void);
/// 出现供数不足就让板子退回安全频率并整屏重刷，其它错误码原样忽略。
/// On underrun, drop to the safe clock and full-refresh; other error bits are ignored.
void guard_draw_result(EpdiyHighlevelState* hl, enum EpdDrawError result);

#ifdef __cplusplus
}
#endif
