/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 只做开机装配：拉起板级硬件、读设置、定 VCOM、放开机图、开字体；
 * 未标定则先拦住进设定页。然后把控制权交给 app_loop。
 *
 * Boot wiring only: board init, settings, VCOM, splash, fonts. If VCOM
 * is unset, the factory page blocks first. Then control goes to app_loop.
 */

#include "heap_diag.h"
#include "perf_diag.h"
#include "book_cover.h"
#include "mem_reclaim.h"
#include "pinyin_ime.h"
#include "esp_ota_ops.h"
#include <stdint.h>

#include "app_loop.h"
#include "app_registry.h"
#include "display.h"
#include "epd_highlevel.h"
#include "epdiy.h"
#include "esp_log.h"
#include "pmu_selftest.h"
#include "read_pico_board.h"
#include "read_pico_init.h"
#include "read_pico_pmu.h"
#include "settings.h"
#include "sleep.h"
#include "tr_i18n.h"
#include "tr_ui.h"
#include "tr_wifi.h"
#include "ttf_font.h"
#include "ui_kit.h"
#include "vcom_setup.h"

static const char* TAG = "read_pico";

extern const uint8_t lock_4bpp_bin_start[] asm("_binary_lock_4bpp_bin_start");
extern const uint8_t lock_4bpp_bin_end[] asm("_binary_lock_4bpp_bin_end");

// 已标定则开机读一次喂给 epdiy。未标定先用板级默认出开机图，随后拦住进标定页。
// Load VCOM once when set. Otherwise keep the board default for the splash,
// then gate into the setup page.
static bool resolve_vcom_at_boot(void) {
    int mv = 0;
    for (int i = 0; i < 3; i++) {
        if (read_pico_pmu_vcom_get(&mv) == ESP_OK) {
            epd_set_vcom((uint16_t)mv);
            ESP_LOGI(TAG, "panel VCOM loaded from PMU");
            return true;
        }
    }
    ESP_LOGW(TAG, "panel VCOM unset, keeping board default until setup");
    return false;
}

// 锁屏图是预先转好的 4bpp 全屏位图，尺寸对不上说明资源和面板不匹配。
// The lock image is a pre-baked 4bpp full frame. A size mismatch means the asset does not match the panel.
static bool images_match_panel(void) {
    size_t lock_size = (size_t)(lock_4bpp_bin_end - lock_4bpp_bin_start);
    size_t expected = (size_t)epd_width() * epd_height() / 2;
    if (lock_size == expected) return true;
    ESP_LOGE(TAG, "Image size mismatch: lock %u expected %u", (unsigned)lock_size, (unsigned)expected);
    return false;
}

// 开机页：用内置字体按界面语言画，卡上的字体之后再加载。开机用竖版 logo；软睡后按键唤醒（PMU 报按键开机、设置是
// 软睡）用横版，提示“正在唤醒…”。关机后按键开机也报按键，所以设成软睡时偶尔会把开机当成唤醒，只差在画面上。
// The boot page: drawn with the built-in font in the UI language; the card font loads afterwards. A boot shows the
// vertical logo; a key wake after soft sleep (the PMU reports a key power-on and the setting is soft sleep) shows the
// horizontal one with "Waking up…". A key power-on after power off reports the same, so with soft sleep set a boot
// may occasionally look like a wake; only the picture differs.
static bool booting_from_soft_sleep(bool pmu_ready) {
    if (!pmu_ready || app_settings_sleep_mode() != APP_SLEEP_DEEP) return false;
    (void)read_pico_pmu_poll();
    const pmu_snapshot_t* s = read_pico_pmu_get();
    return s && s->wake_reason == 2;   // 2 = 按键开机 / key power-on
}

static void draw_boot_page(uint8_t* fb, bool wake) {
    int w, h;
    tr_logo_size(wake, &w, &h);
    const int top = TR_H / 2 - h / 2 - TR_S(40);
    tr_logo(fb, wake, (TR_W - w) / 2, top);
    tr_text_dim(fb, TR_W / 2, top + h + TR_S(56), TR_S(30), wake ? T("正在唤醒…") : T("正在启动…"),
                EPD_DRAW_ALIGN_CENTER);
}

// 选界面语言的页（apps/app_lang.c）。/ The UI language page (apps/app_lang.c).
extern const app_desc_t app_lang;

void app_main(void) {
    read_pico_handle_t hw;
    if (read_pico_init(&hw) != ESP_OK) return;
    app_settings_init();
    // 多个保存的 Wi-Fi：注册联网的换网回调，记下当前网络名给状态栏。/ Several saved Wi-Fi networks: register the
    // network-switch hooks and remember the current name for the status bar.
    tr_wifi_init();
    const bool vcom_ok = resolve_vcom_at_boot();
    pmu_selftest_bind(hw.sensor);
    app_sleep_bind(hw.touch, hw.sensor);
    const bool st_resume = pmu_selftest_boot_resume();

    if (!images_match_panel()) return;

    EpdiyHighlevelState hl = hw.hl;
    uint8_t* framebuffer = hw.framebuffer;

    // 字体加载前先定好文字深浅，加载时就用这一档的字重。/ Set text darkness before fonts load so they start at
    // this level's weight.
    tr_text_depth_apply(app_settings_text_depth());
    ttf_font_open_builtin();

    epd_poweron();
    read_pico_i2c_census_take();
    epd_clear();
    epd_hl_set_all_white(&hl);
    draw_boot_page(framebuffer, booting_from_soft_sleep(hw.pmu_ready));
    update_display_from_white(&hl);

    // 再换成设置里的字体；打不开时留着内置字体。/ Then switch to the chosen font; the built-in one stays if it fails.
    const char* font = app_settings_font_path();
    if (!ttf_font_path_is_builtin(font)) ttf_font_open(font);

    if (!hw.touch_ready) {
        ESP_LOGE(TAG, "No touch controller, UI cannot run");
        return;
    }

    if (hw.pmu_ready && !vcom_ok) {
        vcom_setup_run(&hl, framebuffer, hw.touch);
    }

    // Treader：屏幕、触摸都起来了才算这版固件可用；TF 卡升级后没走到这里就会在下次复位时退回旧版本。
    // Treader: the app counts as good only once display and touch are up; a TF-upgraded app that never gets
    // here is rolled back on the next reset.
    esp_ota_mark_app_valid_cancel_rollback();
    heap_diag_start();
    perf_diag_boot();
    // 内存不够时可以整个放掉的缓存：书库封面、拼音词库（都能从 TF 卡再读回来）。
    // Caches that can go entirely when memory runs short: library covers and the pinyin lexicon (both read back from
    // the card).
    mem_reclaim_register(book_cover_release);
    mem_reclaim_register(pinyin_ime_unload);

    app_loop_run(&(app_loop_config_t){
        .hl = &hl,
        .fb = framebuffer,
        .acc = hw.sensor,
        .tp = hw.touch,
        .sensor_ready = hw.sensor_ready,
        // 自检跑到一半断电的话，重新上电直接回自检页接着跑；还没选过界面语言就先选语言。
        // Resume the self-test page if a power-cut interrupted it. With no UI language chosen yet, choose one first.
        .first_app = st_resume ? app_selftest_page() : !app_settings_lang_chosen() ? &app_lang : app_home_page(),
    });
}
