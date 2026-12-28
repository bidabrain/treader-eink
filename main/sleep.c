/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 锁屏进睡、浅睡等待按键或拿起、软睡/关机拉掉 EN。
 *
 * Enter lock and sleep, light-sleep wait for key or pickup, and drop EN
 * for soft sleep / power-off.
 */

#include "tr_lock.h"
#include "sleep.h"

#include "app.h"
#include "display.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_private/sleep_cpu.h"
#include "esp_timer.h"
#include "settings.h"
#include "tr_board.h"
#include "tr_i18n.h"
#include "tr_ui.h"
#include "ui_kit.h"

static const char* TAG = "read_pico";

extern const uint8_t lock_4bpp_bin_start[] asm("_binary_lock_4bpp_bin_start");

void app_sleep_bind(void) {
    // 没开 PM 时 IDF 不分配 CPU 保存区，浅睡里 CPU 不会掉电；这里手动申请一次。
    // Without PM, IDF never allocates CPU retention, so light sleep keeps the CPU powered; request it once here.
    esp_err_t err = sleep_cpu_configure(true);
    if (err != ESP_OK) ESP_LOGW(TAG, "CPU light-sleep power-down off: %s", esp_err_to_name(err));
}

bool app_lock_powers_down(void) {
    return app_settings_sleep_mode() != APP_SLEEP_LIGHT;
}

void app_lock_wait_key_idle(int timeout_ms) {
    tr_board_wait_power_key_release(timeout_ms);
}

app_wake_source_t app_last_wake_source(void) {
    return (app_wake_source_t)app_settings_last_wake();
}

// 外设停放、唤醒源和确认屏轨已断都由板子做（小纸 Pico 见 boards/read-pico/components/board/power.c）。
// Parking peripherals, the wake sources and confirming the rails are off are the board's job (Read Pico: see
// boards/read-pico/components/board/power.c).
app_wake_source_t app_light_sleep_wait(bool pickup_ok) {
    const tr_board_wake_t wake = tr_board_light_sleep(pickup_ok && app_settings_pickup_wake());
    const app_wake_source_t src = wake == TR_BOARD_WAKE_KEY ? APP_WAKE_KEY
                                : wake == TR_BOARD_WAKE_PICKUP ? APP_WAKE_PICKUP : APP_WAKE_NONE;
    app_settings_set_last_wake((uint8_t)src);
    return src;
}

esp_err_t app_enter_host_sleep(app_sleep_mode_t mode) {
    return mode == APP_SLEEP_OFF ? tr_board_power_off() : tr_board_soft_sleep();
}

// 锁屏画面完整画上去了：参考帧就是屏上的样子，解锁时可以直接从它刷到页面。/ The lock face was drawn in full: the
// reference frame matches the panel, so unlocking can refresh from it straight to the page.
static bool s_face_drawn;

static void lock_face_show(EpdiyHighlevelState* hl, bool power_off) {
    // 乐曲的 32 kHz 采样中断和线圈电流会干扰锁屏整屏刷新，先停再上屏轨。
    // The score's 32 kHz sample ISR and coil current disturb the lock-face full refresh; stop it before the rails come up.
    tr_board_sound_stop();
    uint8_t* framebuffer = epd_hl_get_framebuffer(hl);
    tr_lock_prepare();
    epd_poweron();
    epd_clear();
    epd_hl_set_all_white(hl);
    // Treader：关机画竖版 logo；锁屏有在读的书就画书卡，否则用官方锁屏图。/ Treader: power off draws the vertical
    // logo; the lock face draws the book card when reading, else the stock image.
    if (power_off) {
        ui_clear_page(framebuffer);
        int w, h;
        tr_logo_size(false, &w, &h);
        const int top = TR_H / 2 - h / 2 - TR_S(40);
        tr_logo(framebuffer, false, (TR_W - w) / 2, top);
        tr_text_dim(framebuffer, TR_W / 2, top + h + TR_S(56), TR_S(30), T("已关机"), EPD_DRAW_ALIGN_CENTER);
    } else if (!tr_lock_draw(framebuffer)) {
        ui_draw_full_image(framebuffer, lock_4bpp_bin_start);
    }
    s_face_drawn = epd_hl_update_screen_from_white(hl, MODE_GC16, 25) == EPD_DRAW_SUCCESS;

    app_lock_wait_key_idle(800);
}

// 回到主循环前的收尾：清掉要画的内容，回到主循环后由当前页（或密码键盘）整屏 GC16 画一遍，不必知道是哪一页。屏上还是锁屏
// 画面，GC16 从它直接刷过去，不再先黑白闪三遍（约 0.9 秒）；锁屏画面没画完整时才照旧先清屏。
// Wrap-up before the main loop resumes: clear the frame to draw; the current page (or the PIN pad) then paints the whole
// screen with GC16, without knowing here which page it is. The panel still shows the lock face and GC16 goes straight from
// it, without three black and white flashes first (about 0.9 s); only an incompletely drawn lock face is cleared as
// before.
static void lock_face_leave(EpdiyHighlevelState* hl, int64_t* ignore_until_ms) {
    tr_board_discard_events();
    if (!s_face_drawn) {
        epd_poweron();
        epd_clear();
    }
    epd_hl_set_all_white(hl);
    tr_board_discard_events();
    if (ignore_until_ms) {
        *ignore_until_ms = esp_timer_get_time() / 1000 + APP_LOCK_IGNORE_BOOT_MS;
    }
    ESP_LOGI(TAG, "unlocked");
}

void app_power_off_now(EpdiyHighlevelState* hl, int64_t* ignore_until_ms) {
    lock_face_show(hl, true);
    ESP_LOGI(TAG, "power off from settings");
    ESP_LOGW(TAG, "power off failed: %s, light sleep", esp_err_to_name(app_enter_host_sleep(APP_SLEEP_OFF)));
    epd_poweroff();
    app_light_sleep_wait(true);
    lock_face_leave(hl, ignore_until_ms);
}

void app_restart_now(void) {
    ESP_LOGI(TAG, "restart from settings");
    (void)tr_board_sd_sync();
    esp_restart();
}

void enter_lock_and_sleep(EpdiyHighlevelState* hl, int64_t* ignore_until_ms) {
    app_sleep_mode_t mode = app_settings_sleep_mode();
    lock_face_show(hl, mode == APP_SLEEP_OFF);
    ESP_LOGI(TAG, "lock %s", app_sleep_mode_name(mode));

    // 主机下电只在失败时返回，退到浅睡，至少外设已停、按键可唤醒。
    // Host power-down returns only on failure; fall back to light sleep with peripherals parked and the key as wake.
    if (mode == APP_SLEEP_OFF || mode == APP_SLEEP_DEEP) {
        ESP_LOGW(TAG, "host sleep failed: %s, light sleep", esp_err_to_name(app_enter_host_sleep(mode)));
    }
    epd_poweroff();
    app_light_sleep_wait(true);

    lock_face_leave(hl, ignore_until_ms);
}
