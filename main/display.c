/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 刷屏出口：按模式推屏、HV 轨空闲下电、pclk 欠载回退。
 *
 * Present path: push by mode, drop HV rails on idle, fall back pclk on
 * underrun.
 */

#include "perf_diag.h"
#include "display.h"

#include <stdbool.h>
#include <stdint.h>

#include "app_config.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "tr_board.h"
#include "treader_net.h"

static const char* TAG = "read_pico";
static bool s_bulk_io;
static volatile int s_refreshing;

bool display_refreshing(void) { return s_refreshing > 0; }

void display_set_bulk_io(bool active) {
    s_bulk_io = active;
    ESP_LOGI(TAG, "bulk I/O scan margin %s", active ? "on" : "off");
}

// HV 轨道空闲多久才断电。断电要等 500ms 放电，再上电又要几十毫秒，
// 所以连续操作期间一直保持常开，只有真的没人动才关掉省电并卸掉 VCOM。
// How long HV rails stay up when idle. Power-off waits 500 ms to discharge,
// and power-on takes tens of ms, so keep them on during a burst of work and
// drop them — and VCOM — only when nothing is happening.
// 板子可以在 board.cmake 里改（BOARD_RAILS_IDLE_MS，0 = 刷完马上断）：Metalio 的 TPS65185 在高压保持、VCOM 撤掉时，
// 静置的画面会慢慢发灰发黑，官方固件和 FreeInk 都是每刷一次就断电。/ A board may override it in board.cmake
// (BOARD_RAILS_IDLE_MS; 0 = off right after each update): on Metalio's TPS65185 a still image drifts gray while the
// rails are held with VCOM released; the stock firmware and FreeInk power down after every update.
#ifdef BOARD_RAILS_IDLE_MS
#define RAILS_IDLE_TIMEOUT_MS BOARD_RAILS_IDLE_MS
#else
#define RAILS_IDLE_TIMEOUT_MS 8000
#endif

// 0 表示轨道已断电；否则是到期时间（ms），到点后主循环断电。
// 0 means the rails are off; otherwise a deadline (ms) after which the loop powers them down.
static int64_t rails_deadline_ms;
// 撤驱动的 I2C 写失败时下次重试的时刻，0 表示不用重试。/ When to retry a failed drive release; 0 means none pending.
static int64_t drive_retry_ms;

static bool s_hold_power;

void display_hold_power(bool hold) { s_hold_power = hold; }

// 每次推屏后都调（包括没有变化、刷新失败）：高压轨保留到空闲超时，面板驱动和 VCOM 马上撤掉。
// Called after every update (unchanged or failed ones too): the rails stay until the idle timeout, but the panel
// drive and VCOM are released at once.
void rails_keepalive(void) {
#if RAILS_IDLE_TIMEOUT_MS == 0
    // 板子要求刷完马上断电（Metalio）：驱动和高压一起关，不留只撤 VCOM、高压还开着的空档。/ The board wants power
    // off right after (Metalio): drop the drive and the rails together, with no gap where VCOM is released but the
    // rails are still up.
    // 紧接着还要刷（翻页的正文和页脚）就先不断：VCOM 和驱动都留着，只隔几毫秒，省掉一次断电加上电。/ With another
    // update right behind (a page turn's body and footer) stay on: VCOM and the drive remain for the few milliseconds
    // between, saving a power cycle.
    if (s_hold_power) return;
    rails_deadline_ms = 0;
    drive_retry_ms = 0;
    epd_poweroff();
    return;
#endif
    const int64_t now_ms = esp_timer_get_time() / 1000;
    rails_deadline_ms = now_ms + RAILS_IDLE_TIMEOUT_MS;
    drive_retry_ms = tr_board_epd_release_drive() ? 0 : now_ms + 50;
}

// 每次刷完就断电的板子，按下后最多等这么久；短到画面来不及发灰。/ On boards that power down after each update, how long to
// wait after a press; short enough that the image does not drift.
#define TOUCH_HOLD_MS 1000

void rails_touch_down(void) {
    const int64_t hold_ms = RAILS_IDLE_TIMEOUT_MS > TOUCH_HOLD_MS ? RAILS_IDLE_TIMEOUT_MS : TOUCH_HOLD_MS;
    const int64_t start_ms = esp_timer_get_time() / 1000;
    // 还上着电：别让它在手指按着时断。/ Still powered: keep it from powering down under the finger.
    if (rails_deadline_ms != 0) {
        if (rails_deadline_ms < start_ms + TOUCH_HOLD_MS) rails_deadline_ms = start_ms + TOUCH_HOLD_MS;
        return;
    }
    epd_poweron();
    const int64_t now_ms = esp_timer_get_time() / 1000;
    rails_deadline_ms = now_ms + hold_ms;
    drive_retry_ms = tr_board_epd_release_drive() ? 0 : now_ms + 50;
}

void rails_idle_check(int64_t now_ms) {
    // I2C 偶发失败：每 50 ms 再撤一次驱动。/ Transient I2C failure: retry the drive release every 50 ms.
    if (drive_retry_ms != 0 && now_ms >= drive_retry_ms) {
        drive_retry_ms = tr_board_epd_release_drive() ? 0 : now_ms + 50;
    }
    if (rails_deadline_ms != 0 && now_ms >= rails_deadline_ms) {
        rails_deadline_ms = 0;
        drive_retry_ms = 0;
        epd_poweroff();
    }
}

// 每次推屏前让板子按波形和模式调扫描时序（小纸 Pico：跟随 DU 走快扫描，其余按厂家时序）。
// Before every update the board sets the scan timing for the waveform and mode (Read Pico: fast scan for FOLLOW DU,
// vendor timing otherwise).
static void use_scan_for(const EpdWaveform* waveform, enum EpdDrawMode mode) {
    // 后台联网时 TLS 和 Wi-Fi 缓冲都在 PSRAM，和喂行抢带宽，按大量 I/O 处理（书城边下封面边刷屏时实测欠载）。
    // While the background is online, TLS and Wi-Fi buffers in PSRAM compete with line feeding, so treat it as bulk
    // I/O (the bookstore underran while fetching covers during a refresh).
    const bool busy = s_bulk_io || tr_net_busy();
    tr_board_epd_prepare(waveform, mode, busy);
}

// 自上次 GC16 以来的差分刷（DU/GL16）次数。
// Soft (DU/GL16) updates since the last GC16.
static int s_soft_refreshes;

// 所有按 fb 刷屏的出口都经这里。GL16 必须全像素（白底补 1 帧靠它打到）。
// 差分刷攒够 APP_GC16_EVERY 次就把这一次升为全像素 GC16：区域、fb 都不变，只换模式，
// 屏上内容仍由 fb 决定，不会丢；全像素是为了让未变化像素也过一遍 LUT，否则压不掉灰底。
// 跟随 DU 波形只有 DU 一张表，不计数也不升级。
// Every fb present goes through here. GL16 must be full-pixel (the extra white
// frame depends on that). After APP_GC16_EVERY soft updates, this one is
// promoted to full-pixel GC16: area and fb stay the same, only the mode
// changes, so content is not lost. Full-pixel is so unchanged pixels also run
// the LUT; otherwise the gray floor will not clear. FOLLOW DU has only a DU
// table and does not count or promote.
static enum EpdDrawError hl_update(
    EpdiyHighlevelState* hl, const EpdWaveform* waveform, enum EpdDrawMode mode, bool full,
    const EpdRect* area
) {
    full = full || (mode & 0xF) == MODE_GL16;
    // VCOM 换了新值：这一次升成整屏 GC16。/ VCOM changed: make this one a full-screen GC16.
    if (tr_board_epd_vcom_changed()) {
        mode = (enum EpdDrawMode)((mode & ~0xF) | MODE_GC16);
        full = true;
        area = NULL;
        ESP_LOGI(TAG, "VCOM changed: full GC16");
    }
    if (waveform != tr_board_follow_waveform()) {
        if ((mode & 0xF) == MODE_GC16) {
            s_soft_refreshes = 0;
        } else if (APP_GC16_EVERY > 0 && ++s_soft_refreshes >= APP_GC16_EVERY) {
            s_soft_refreshes = 0;
            mode = (enum EpdDrawMode)((mode & ~0xF) | MODE_GC16);
            full = true;
            ESP_LOGI(TAG, "promote to GC16 after %d soft refreshes", APP_GC16_EVERY);
        }
    }
#ifdef TREADER_PERF_DIAG
    long glyphs, glyph_us;
    perf_glyph_take(&glyphs, &glyph_us);
    PERF_T0(t_update);
#endif
    // GC16 用板子的补全波形（Metalio 是完整 48 相表），刷完换回这次的波形。/ GC16 uses the board's cleanup
    // waveform (the full 48-phase tables on Metalio); this update's waveform goes back afterwards.
    const EpdWaveform* cleanup = (mode & 0xF) == MODE_GC16 ? tr_board_cleanup_waveform() : NULL;
    if (cleanup != NULL) epd_hl_waveform(hl, cleanup);
    enum EpdDrawError err;
    s_refreshing++;
    if (area != NULL) {
        err = full ? epd_hl_update_area_full(hl, mode, 25, *area)
                   : epd_hl_update_area(hl, mode, 25, *area);
    } else {
        err = full ? epd_hl_update_screen_full(hl, mode, 25) : epd_hl_update_screen(hl, mode, 25);
    }
    s_refreshing--;
    if (cleanup != NULL) epd_hl_waveform(hl, waveform);
    PERF_LOG("refresh mode %d%s %dx%d: %ld ms; glyphs since last %ld in %ld ms", mode & 0xF, full ? " full" : "",
             area ? area->width : 0, area ? area->height : 0, PERF_US(t_update) / 1000, glyphs, glyph_us / 1000);
    return err;
}

enum EpdDrawError update_display_mode(
    EpdiyHighlevelState* hl, enum EpdDrawMode mode
) {
    use_scan_for(tr_board_waveform(), mode);
    epd_poweron();
    enum EpdDrawError result = hl_update(hl, tr_board_waveform(), mode, false, NULL);
    rails_keepalive();
    return result;
}

enum EpdDrawError update_display_from_white_with(
    EpdiyHighlevelState* hl, const EpdWaveform* waveform, enum EpdDrawMode mode
) {
    use_scan_for(waveform, mode);
    epd_poweron();
    const EpdWaveform* cleanup = (mode & 0xF) == MODE_GC16 && waveform == tr_board_waveform()
                                     ? tr_board_cleanup_waveform() : NULL;
    epd_hl_waveform(hl, cleanup != NULL ? cleanup : waveform);
    s_refreshing++;
    enum EpdDrawError result = epd_hl_update_screen_from_white(hl, mode, 25);
    s_refreshing--;
    epd_hl_waveform(hl, tr_board_waveform());
    s_soft_refreshes = 0;
    rails_keepalive();
    return result;
}

enum EpdDrawError update_display_from_white(EpdiyHighlevelState* hl) {
    return update_display_from_white_with(hl, tr_board_waveform(), MODE_GC16);
}

enum EpdDrawError update_display_white(EpdiyHighlevelState* hl) {
    epd_hl_set_all_white(hl);
    return update_display_full(hl);
}

static bool s_white_exit;

void display_hold_white_exit(bool hold) {
    s_white_exit = hold;
}

bool display_take_white_exit(void) {
    const bool hold = s_white_exit;
    s_white_exit = false;
    return hold;
}

enum EpdDrawError update_display_full(EpdiyHighlevelState* hl) {
    use_scan_for(tr_board_waveform(), MODE_GC16);
    epd_poweron();
    enum EpdDrawError result = hl_update(hl, tr_board_waveform(), MODE_GC16, true, NULL);
    rails_keepalive();
    return result;
}

// 指定波形整屏刷一次，刷完把默认波形装回去。用来 A/B 两条灰阶表。
// Present the whole screen with a given waveform, then restore the default. Used to A/B two gray tables.
enum EpdDrawError update_display_with(
    EpdiyHighlevelState* hl, const EpdWaveform* waveform, enum EpdDrawMode mode
) {
    use_scan_for(waveform, mode);
    epd_poweron();
    epd_hl_waveform(hl, waveform);
    enum EpdDrawError result = hl_update(hl, waveform, mode, false, NULL);
    epd_hl_waveform(hl, tr_board_waveform());
    rails_keepalive();
    return result;
}

enum EpdDrawError update_display_area_with(
    EpdiyHighlevelState* hl, const EpdWaveform* waveform, enum EpdDrawMode mode,
    EpdRect area
) {
    use_scan_for(waveform, mode);
    epd_poweron();
    epd_hl_waveform(hl, waveform);
    enum EpdDrawError result = hl_update(hl, waveform, mode, false, &area);
    epd_hl_waveform(hl, tr_board_waveform());
    rails_keepalive();
    return result;
}

// 供数不足时的兜底：让板子把频率退回安全值，整屏白一次，让后面的差分刷有干净参考帧。
// Underrun fallback: the board drops to the safe clock, then wipe the panel white so later differentials have a clean
// reference.
int display_pclk_mhz(void) { return tr_board_epd_pclk_mhz(); }

void guard_draw_result(EpdiyHighlevelState* hl, enum EpdDrawError result) {
    if (!(result & EPD_DRAW_EMPTY_LINE_QUEUE)) return;
    const int pclk_mhz = tr_board_epd_underrun();
    use_scan_for(tr_board_waveform(), MODE_GC16);
    epd_poweron();
    s_refreshing++;
    epd_clear();
    // 清物理屏后仅重置旧帧基准，保留目标页；否则局部刷新会留下整页白屏。
    // Reset only the old-frame baseline after clearing; preserving the target prevents blank pages after partial updates.
    const EpdWaveform* cleanup = tr_board_cleanup_waveform();
    if (cleanup != NULL) epd_hl_waveform(hl, cleanup);
    epd_hl_update_screen_from_white(hl, MODE_GC16, 25);
    if (cleanup != NULL) epd_hl_waveform(hl, tr_board_waveform());
    s_refreshing--;
    s_soft_refreshes = 0;
    rails_keepalive();
    ESP_LOGW(TAG, "line queue underrun, pclk back to %d MHz", pclk_mhz);
}
