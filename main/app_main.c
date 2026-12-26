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
#include "mem_pool.h"
#include "mem_reclaim.h"
#include "pinyin_ime.h"
#include "esp_ota_ops.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdint.h>

#include "app_loop.h"
#include "app_registry.h"
#include "board_pages.h"
#include "display.h"
#include "epd_highlevel.h"
#include "epdiy.h"
#include "esp_log.h"
#include "settings.h"
#include "sleep.h"
#include "tr_board.h"
#include "tr_i18n.h"
#include "tr_reset.h"
#include "tr_ui.h"
#include "tr_wifi.h"
#include "ttf_font.h"
#include "ui_kit.h"

static const char* TAG = "read_pico";

extern const uint8_t lock_4bpp_bin_start[] asm("_binary_lock_4bpp_bin_start");
extern const uint8_t lock_4bpp_bin_end[] asm("_binary_lock_4bpp_bin_end");

// 锁屏图是预先转好的 4bpp 全屏位图，尺寸对不上说明资源和面板不匹配。
// The lock image is a pre-baked 4bpp full frame. A size mismatch means the asset does not match the panel.
static bool images_match_panel(void) {
    size_t lock_size = (size_t)(lock_4bpp_bin_end - lock_4bpp_bin_start);
    size_t expected = (size_t)epd_width() * epd_height() / 2;
    if (lock_size == expected) return true;
    ESP_LOGE(TAG, "Image size mismatch: lock %u expected %u", (unsigned)lock_size, (unsigned)expected);
    return false;
}

// 开机页：用内置字体按界面语言画，卡上的字体之后再加载。开机用竖版 logo；软睡后按键唤醒（板子报按键开机、设置是
// 软睡）用横版，提示“正在载入…”。关机后按键开机也报按键，所以设成软睡时偶尔会把开机当成唤醒，只差在画面上。
// The boot page: drawn with the built-in font in the UI language; the card font loads afterwards. A boot shows the
// vertical logo; a key wake after soft sleep (the board reports a key power-on and the setting is soft sleep) shows the
// horizontal one with "Loading…". A key power-on after power off reports the same, so with soft sleep set a boot
// may occasionally look like a wake; only the picture differs.
static bool booting_from_soft_sleep(void) {
    if (app_settings_sleep_mode() != APP_SLEEP_DEEP) return false;
    return tr_board_boot_by_key();
}

static void draw_boot_page(uint8_t* fb, bool wake, const char* text) {
    int w, h;
    tr_logo_size(wake, &w, &h);
    const int top = TR_H / 2 - h / 2 - TR_S(40);
    tr_logo(fb, wake, (TR_W - w) / 2, top);
    tr_text_dim(fb, TR_W / 2, top + h + TR_S(56), TR_S(30), text, EPD_DRAW_ALIGN_CENTER);
}

// 存储管理里点过“重置”：清完马上重启，从选语言开始。没清成就说一声，照常开机。
// "Reset" was chosen in Storage: clear, then restart at once into choosing a language. When it fails, say so and boot
// as usual.
static void run_reset(EpdiyHighlevelState* hl, uint8_t* fb) {
    if (tr_reset_run()) app_restart_now();
    epd_hl_set_all_white(hl);
    draw_boot_page(fb, false, T("重置没有完成，请到存储管理再试一次"));
    update_display_full(hl);
    vTaskDelay(pdMS_TO_TICKS(3000));
}

// 选界面语言的页（apps/app_lang.c）。/ The UI language page (apps/app_lang.c).
extern const app_desc_t app_lang;
// 使用指南（apps/app_guide.c）。/ The guide (apps/app_guide.c).
extern const app_desc_t app_guide;

void app_main(void) {
    tr_board_hw_t hw;
    if (tr_board_init(&hw) != ESP_OK) return;
    // 屏幕起来就按这块板子划好整屏帧区和解码区，之后的分配碰不到它们。/ Once the panel is up, set aside the frame
    // and decode areas for this board; nothing allocated later can touch them.
    mem_pool_init((size_t)epd_width() * epd_height() / 2);
    app_settings_init();
    // 多个保存的 Wi-Fi：注册联网的换网回调，记下当前网络名给状态栏。/ Several saved Wi-Fi networks: register the
    // network-switch hooks and remember the current name for the status bar.
    tr_wifi_init();
    // 已标定则开机读一次喂给 epdiy。未标定先用板级默认出开机图，随后拦住进标定页。
    // Load VCOM once when set. Otherwise keep the board default for the splash, then gate into the setup page.
    const bool vcom_ok = tr_board_vcom_load();
    board_pages_bind();
    app_sleep_bind();
    const bool st_resume = board_pages_resume();

    if (!images_match_panel()) return;

    EpdiyHighlevelState hl = hw.hl;
    uint8_t* framebuffer = hw.framebuffer;

    // 字体加载前先定好文字深浅，加载时就用这一档的字重。/ Set text darkness before fonts load so they start at
    // this level's weight.
    tr_text_depth_apply(app_settings_text_depth());
    ttf_font_open_builtin();

    epd_poweron();
    tr_board_boot_rails_on();
    epd_clear();
    epd_hl_set_all_white(&hl);
    const bool reset = tr_reset_pending();
    const bool wake = !reset && booting_from_soft_sleep();
    draw_boot_page(framebuffer, wake,
                   reset ? T("正在重置，请勿断电和拔卡…") : wake ? T("正在载入…") : T("正在启动…"));
    update_display_from_white(&hl);
    if (reset) run_reset(&hl, framebuffer);

    // 再换成设置里的字体；打不开时留着内置字体。/ Then switch to the chosen font; the built-in one stays if it fails.
    const char* font = app_settings_font_path();
    if (!ttf_font_path_is_builtin(font)) ttf_font_open(font);

    if (!hw.touch_ready) {
        ESP_LOGE(TAG, "No touch controller, UI cannot run");
        return;
    }

    if ((tr_board_caps() & TR_BOARD_CAP_FACTORY_VCOM) && !vcom_ok) {
        board_pages_vcom_gate(&hl, framebuffer);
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
        .sensor_ready = hw.accel_ready,
        // 自检跑到一半断电的话，重新上电直接回自检页接着跑；还没选过界面语言就先选语言，指南没看完就接着放。
        // Resume the self-test page if a power-cut interrupted it. With no UI language chosen yet, choose one first; an unfinished
        // guide plays again.
        .first_app = st_resume ? app_selftest_page()
                     : !app_settings_lang_chosen() ? &app_lang
                     : app_settings_guide_pending() ? &app_guide
                                                    : app_home_page(),
    });
}
