/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * NVS 读写。打开失败就用默认值（睡眠默认深睡），不擦除整个分区。
 *
 * NVS load/store. A failed open keeps the defaults (deep sleep for
 * sleep); the partition is not erased.
 */

#include "settings.h"

#include <string.h>

#include "esp_log.h"
#include "esp_random.h"
#include "psa/crypto.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "tr_i18n.h"

#define TAG "settings"
#define NVS_NS "read_pico"
#define NVS_KEY_SLEEP "sleep"
#define NVS_KEY_FONT "font"
#define NVS_KEY_WAKE "lwake"
#define NVS_KEY_BOOT "lboot"
#define NVS_KEY_PICKUP "pickup"
#define NVS_KEY_TAROT "tarot_on"
#define NVS_KEY_SHELF_GRID "shelfgrid"
#define NVS_KEY_DICT_ON "dict_on"
static const char* const NVS_KEY_DICT_TO[3] = {"dict_en", "dict_zh", "dict_ko"};
#define NVS_KEY_FAST_TURN "fastturn"
#define NVS_KEY_TEXT_DEPTH "txtdepth2"
#define NVS_KEY_GUIDE "guide_todo"   // 使用指南还没看完 / The first-boot guide is unfinished
#define NVS_KEY_LANG "lang"
// 旧的三档（标准 / 深 / 更深）去掉了最浅的一档，旧值读进来往下挪一档。/ The old three levels lost the lightest, so an
// old value is read one level down.
#define NVS_KEY_TEXT_DEPTH_OLD "txtdepth"
#define NVS_KEY_BOOK_PX "bk_px"
#define NVS_KEY_BOOK_SHAKE "bk_shake"
#define NVS_KEY_BOOK_STYLE "bk_style"
#define NVS_KEY_BOOK_BLANK "bk_blank" // 1 = 保留空行 / Keep blank lines
#define NVS_KEY_BOOK_DECOR "bk_decor" // 低两位是标题样式，第 2 位是首字下沉 / Title style in the low two bits, drop cap in bit 2
#define NVS_KEY_BOOK_PAPER "bk_paper" // 1 = 全新安装，排版还没动过，用纸书预设 / New install, layout untouched: the Book preset
#define NVS_KEY_BOOK_NOHYPH "bk_nohyph" // 1 = 英文不断词 / No English hyphenation
// 隐藏功能、底部常用、虎扑和微信读书的旧键（hide_hupu、tabs_off、tabs_off16、tabs_x、tab_pins、hupu_img、hupu_pg、
// weread_on、weread_fmt）不再读写，也不擦掉：Treader 2.0 去掉了这些功能，降级回旧固件时设置还在。
// The old keys for hidden features, pinned tabs, Hupu and WeRead (hide_hupu, tabs_off, tabs_off16, tabs_x, tab_pins,
// hupu_img, hupu_pg, weread_on, weread_fmt) are neither read, written nor erased: Treader 2.0 dropped those features,
// and a downgrade to older firmware still finds them.
#define NVS_KEY_BOOK_AUTO "bk_auto"
#define NVS_KEY_COMIC_AUTO "cm_auto"
#define NVS_KEY_LOCK_IDLE "lock_idle"
#define NVS_KEY_DISPLAY "disp_size"   // 显示大小档位 / Display size level
#define NVS_KEY_TIME_AUTO "time_auto"
#define NVS_KEY_TURN_ZONE "turn_zone" // 看书时的翻页区域 / Reader tap zones
#define NVS_KEY_TZ "tz"
#define NVS_KEY_LIGHT "flight"      // 前光：开关、亮度、冷暖三个字节 / Frontlight: on, brightness, warmth bytes
#define NVS_KEY_PIN_FAILS "pin_fails" // 连续输错次数 / Consecutive wrong PIN tries
#define NVS_KEY_PIN "pin_hash"      // 8 字节盐 + 32 字节 SHA-256 / 8-byte salt + 32-byte SHA-256
#define PIN_SALT_LEN 8
#define PIN_HASH_LEN 32
#define FONT_PATH_MAX 160

static app_sleep_mode_t s_sleep = APP_SLEEP_DEEP;
// 从没选过字体（NVS 里没有这一项）时用卡上的源样圆体；卡上没有就由字体加载退回内置字体。主动选“内建”存的是空串，
// 和“没选过”分开。/ With no font ever chosen (no NVS entry) the card's Resource Han Rounded is used; when the card
// lacks it, font loading falls back to the built-in font. Choosing "built-in" stores an empty string, kept apart
// from "never chosen".
#define DEFAULT_FONT "/sdcard/fonts/ResourceHanRoundedSC-Medium.ttf"
static char s_font[FONT_PATH_MAX] = DEFAULT_FONT;
static uint8_t s_last_wake;
static uint8_t s_last_boot;
static bool s_pickup_wake;
static bool s_tarot = true;
static bool s_dict_on;
static uint8_t s_dict_to[3];
static bool s_shelf_grid;
static bool s_fast_turn;
static uint8_t s_text_depth;
// 界面语言（tr_lang_t）；0xFF 是还没选过。/ The UI language (tr_lang_t); 0xFF means not chosen yet.
static uint8_t s_lang = 0xFF;
static uint8_t s_book_px = 48;
static bool s_book_shake;
// 默认：标准行距、小段距、中页边距、按原文缩进、无下划线（和以前的排版一样）。
// Defaults: standard line spacing, small paragraph gap, medium margins, indent as written, no rules (the old layout).
static uint8_t s_book_style = 0x15;
static bool s_book_keep_blank;
static bool s_book_no_hyphen;
static uint8_t s_book_decor;
static bool s_book_paper;
static uint8_t s_book_auto, s_comic_auto;
static uint8_t s_lock_idle = 1;
static uint8_t s_display;
static uint8_t s_pin_fails;
static bool s_time_auto = true;
static bool s_guide_pending;
static uint8_t s_turn_zone;   // 默认左右 / Left and right by default
static uint8_t s_tz;
static bool s_pin_on;
// 前光默认关，亮度、冷暖都 50（同 TreaderOS）。/ The frontlight defaults off at 50 brightness and 50 warmth (as in
// TreaderOS).
static uint8_t s_light[3] = {0, 50, 50};
static uint8_t s_pin[PIN_SALT_LEN + PIN_HASH_LEN];

static void nvs_put_u8(const char* key, uint8_t value);

// 时区表：中文名、偏移、POSIX TZ（含夏令时规则）。第 0 项是默认。/ Zone table: name, offset label, POSIX TZ with
// daylight-saving rules. Entry 0 is the default.
static const struct { const char* name; const char* offset; const char* posix; } TZ_TABLE[] = {
    {N_("北京、上海"), "UTC+8", "CST-8"},
    {N_("香港、台北"), "UTC+8", "HKT-8"},
    {N_("东京、首尔"), "UTC+9", "JST-9"},
    {N_("新加坡、吉隆坡"), "UTC+8", "SGT-8"},
    {N_("曼谷、河内"), "UTC+7", "ICT-7"},
    {N_("新德里"), "UTC+5:30", "IST-5:30"},
    {N_("迪拜"), "UTC+4", "GST-4"},
    {N_("莫斯科"), "UTC+3", "MSK-3"},
    {N_("柏林、巴黎"), "UTC+1/+2", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {N_("伦敦"), "UTC+0/+1", "GMT0BST,M3.5.0/1,M10.5.0"},
    {N_("协调世界时"), "UTC", "UTC0"},
    {N_("纽约"), "UTC-5/-4", "EST5EDT,M3.2.0,M11.1.0"},
    {N_("芝加哥"), "UTC-6/-5", "CST6CDT,M3.2.0,M11.1.0"},
    {N_("洛杉矶"), "UTC-8/-7", "PST8PDT,M3.2.0,M11.1.0"},
    {N_("悉尼"), "UTC+10/+11", "AEST-10AEDT,M10.1.0,M4.1.0/3"},
};

static app_book_style_t unpack_style(uint8_t v) {
    app_book_style_t s = {.line = v & 3, .para = (v >> 2) & 3, .margin = (v >> 4) & 3,
                          .indent = (v >> 6) & 1, .underline = (v >> 7) & 1};
    if (s.para > 2) s.para = 1;
    if (s.margin > 2) s.margin = 1;
    return s;
}

static uint8_t pack_style(const app_book_style_t* s) {
    return (uint8_t)((s->line & 3) | (s->para & 3) << 2 | (s->margin & 3) << 4 | (s->indent ? 1 : 0) << 6 |
                     (s->underline ? 1 : 0) << 7);
}

static uint8_t valid_book_px(uint8_t px) {
    return px >= 36 && px <= 72 && (px - 36) % 4 == 0 ? px : 48;
}

static void nvs_put_u8(const char* key, uint8_t value);

// 一项设置都没存过：全新安装，或者重置之后。/ Not a single setting saved: a new install, or after a reset.
static bool first_start(void) {
    nvs_handle_t h;
    const esp_err_t err = nvs_open(NVS_NS, NVS_READONLY, &h);
    if (err != ESP_OK) return err == ESP_ERR_NVS_NOT_FOUND;
    size_t used = 1;
    const bool empty = nvs_get_used_entry_count(h, &used) == ESP_OK && !used;
    nvs_close(h);
    return empty;
}

void app_settings_init(void) {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "nvs init %s, use power off", esp_err_to_name(err));
        return;
    }

    // 只有全新安装默认用“纸书”；已经在用的设备升级上来，排版不变。/ Only a new install defaults to the Book preset; a device
    // already in use keeps its layout after an upgrade.
    if (first_start()) {
        s_book_paper = true;
        nvs_put_u8(NVS_KEY_BOOK_PAPER, 1);
    }

    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return;
    uint8_t raw = APP_SLEEP_OFF;
    if (nvs_get_u8(h, NVS_KEY_SLEEP, &raw) == ESP_OK && raw <= APP_SLEEP_OFF) {
        s_sleep = (app_sleep_mode_t)raw;
    }
    size_t font_len = sizeof(s_font);
    if (nvs_get_str(h, NVS_KEY_FONT, s_font, &font_len) != ESP_OK) {
        strlcpy(s_font, DEFAULT_FONT, sizeof(s_font));
    }
    uint8_t wake = 0;
    if (nvs_get_u8(h, NVS_KEY_WAKE, &wake) == ESP_OK) s_last_wake = wake;
    uint8_t boot = 0;
    if (nvs_get_u8(h, NVS_KEY_BOOT, &boot) == ESP_OK) s_last_boot = boot;
    uint8_t pickup = 0;
    if (nvs_get_u8(h, NVS_KEY_PICKUP, &pickup) == ESP_OK) s_pickup_wake = pickup != 0;
    uint8_t tarot = 1;
    if (nvs_get_u8(h, NVS_KEY_TAROT, &tarot) == ESP_OK) s_tarot = tarot != 0;
    uint8_t dict = 0;
    if (nvs_get_u8(h, NVS_KEY_DICT_ON, &dict) == ESP_OK) s_dict_on = dict != 0;
    for (int i = 0; i < 3; ++i)
        if (nvs_get_u8(h, NVS_KEY_DICT_TO[i], &dict) == ESP_OK && dict <= APP_DICT_NONE) s_dict_to[i] = dict;
    uint8_t grid = 0;
    if (nvs_get_u8(h, NVS_KEY_SHELF_GRID, &grid) == ESP_OK) s_shelf_grid = grid != 0;
    uint8_t fast = 0;
    if (nvs_get_u8(h, NVS_KEY_FAST_TURN, &fast) == ESP_OK) s_fast_turn = fast != 0;
    uint8_t lang = 0xFF;
    if (nvs_get_u8(h, NVS_KEY_LANG, &lang) == ESP_OK && lang < TR_LANG_COUNT) {
        s_lang = lang;
        tr_lang_set((tr_lang_t)lang);
    }
    uint8_t depth = 0;
    if (nvs_get_u8(h, NVS_KEY_TEXT_DEPTH, &depth) == ESP_OK) {
        if (depth < 3) s_text_depth = depth;
    } else if (nvs_get_u8(h, NVS_KEY_TEXT_DEPTH_OLD, &depth) == ESP_OK && depth < 3) {
        s_text_depth = depth ? depth - 1 : 0;
    }
    uint8_t book_px = 48, book_shake = 0;
    if (nvs_get_u8(h, NVS_KEY_BOOK_PX, &book_px) == ESP_OK) s_book_px = valid_book_px(book_px);
    if (nvs_get_u8(h, NVS_KEY_BOOK_SHAKE, &book_shake) == ESP_OK) s_book_shake = book_shake != 0;
    uint8_t book_style = 0;
    if (nvs_get_u8(h, NVS_KEY_BOOK_STYLE, &book_style) == ESP_OK) s_book_style = book_style;
    uint8_t keep_blank = 0;
    if (nvs_get_u8(h, NVS_KEY_BOOK_BLANK, &keep_blank) == ESP_OK) s_book_keep_blank = keep_blank != 0;
    uint8_t no_hyphen = 0;
    if (nvs_get_u8(h, NVS_KEY_BOOK_NOHYPH, &no_hyphen) == ESP_OK) s_book_no_hyphen = no_hyphen != 0;
    uint8_t paper = 0;
    if (nvs_get_u8(h, NVS_KEY_BOOK_PAPER, &paper) == ESP_OK) s_book_paper = paper != 0;
    uint8_t decor = 0;
    if (nvs_get_u8(h, NVS_KEY_BOOK_DECOR, &decor) == ESP_OK) s_book_decor = decor & 7;
    uint8_t book_auto = 0, comic_auto = 0;
    if (nvs_get_u8(h, NVS_KEY_BOOK_AUTO, &book_auto) == ESP_OK) s_book_auto = book_auto;
    if (nvs_get_u8(h, NVS_KEY_COMIC_AUTO, &comic_auto) == ESP_OK) s_comic_auto = comic_auto;
    uint8_t lock_idle = 0;
    if (nvs_get_u8(h, NVS_KEY_LOCK_IDLE, &lock_idle) == ESP_OK && lock_idle < APP_LOCK_IDLE_LEVELS) {
        s_lock_idle = lock_idle;
    }
    uint8_t pin_fails = 0;
    if (nvs_get_u8(h, NVS_KEY_PIN_FAILS, &pin_fails) == ESP_OK) s_pin_fails = pin_fails;
    uint8_t display = 0;
    if (nvs_get_u8(h, NVS_KEY_DISPLAY, &display) == ESP_OK && display < APP_DISPLAY_SIZES) s_display = display;
    uint8_t time_auto = 1, tz = 0;
    if (nvs_get_u8(h, NVS_KEY_TIME_AUTO, &time_auto) == ESP_OK) s_time_auto = time_auto != 0;
    uint8_t guide = 0;
    if (nvs_get_u8(h, NVS_KEY_GUIDE, &guide) == ESP_OK) s_guide_pending = guide != 0;
    uint8_t turn_zone = 0;
    if (nvs_get_u8(h, NVS_KEY_TURN_ZONE, &turn_zone) == ESP_OK && turn_zone < APP_TURN_ZONES) s_turn_zone = turn_zone;
    if (nvs_get_u8(h, NVS_KEY_TZ, &tz) == ESP_OK && tz < app_settings_tz_count()) s_tz = tz;
    uint8_t light[3];
    size_t light_len = sizeof(light);
    if (nvs_get_blob(h, NVS_KEY_LIGHT, light, &light_len) == ESP_OK && light_len == sizeof(light) && light[0] <= 1 &&
        light[1] <= 100 && light[2] <= 100)
        memcpy(s_light, light, sizeof(light));
    size_t pin_len = sizeof(s_pin);
    s_pin_on = nvs_get_blob(h, NVS_KEY_PIN, s_pin, &pin_len) == ESP_OK && pin_len == sizeof(s_pin);
    nvs_close(h);
    ESP_LOGI(
        TAG, "sleep mode %s, font %s",
        app_sleep_mode_name(s_sleep),
        s_font[0] != '\0' ? s_font : "(builtin)"
    );
}

app_sleep_mode_t app_settings_sleep_mode(void) {
    return s_sleep;
}

const char* app_sleep_mode_name(app_sleep_mode_t mode) {
    switch (mode) {
        case APP_SLEEP_LIGHT: return "light";
        case APP_SLEEP_DEEP: return "deep";
        case APP_SLEEP_OFF: return "off";
        default: return "?";
    }
}

void app_settings_set_sleep_mode(app_sleep_mode_t mode) {
    if (mode > APP_SLEEP_OFF) mode = APP_SLEEP_OFF;
    s_sleep = mode;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, NVS_KEY_SLEEP, (uint8_t)mode);
    nvs_commit(h);
    nvs_close(h);
}

const char* app_settings_font_path(void) {
    return s_font;
}

static void nvs_put_u8(const char* key, uint8_t value) {
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, key, value);
    nvs_commit(h);
    nvs_close(h);
}

uint8_t app_settings_last_wake(void) {
    return s_last_wake;
}

void app_settings_set_last_wake(uint8_t src) {
    if (src == s_last_wake) return;
    s_last_wake = src;
    nvs_put_u8(NVS_KEY_WAKE, src);
}

uint8_t app_settings_last_boot(void) {
    return s_last_boot;
}

void app_settings_set_last_boot(uint8_t reason) {
    if (reason == 0 || reason == s_last_boot) return;
    s_last_boot = reason;
    nvs_put_u8(NVS_KEY_BOOT, reason);
}

bool app_settings_pickup_wake(void) {
    return s_pickup_wake;
}

void app_settings_set_pickup_wake(bool on) {
    if (s_pickup_wake == on) return;
    s_pickup_wake = on;
    nvs_put_u8(NVS_KEY_PICKUP, on ? 1 : 0);
}

bool app_settings_tarot(void) {
    return s_tarot;
}

void app_settings_set_tarot(bool on) {
    if (s_tarot == on) return;
    s_tarot = on;
    nvs_put_u8(NVS_KEY_TAROT, on ? 1 : 0);
}

bool app_settings_dict_on(void) {
    return s_dict_on;
}

void app_settings_set_dict_on(bool on) {
    if (s_dict_on == on) return;
    s_dict_on = on;
    nvs_put_u8(NVS_KEY_DICT_ON, on ? 1 : 0);
}

uint8_t app_settings_dict_target(int lang) {
    return lang >= 1 && lang <= 3 ? s_dict_to[lang - 1] : APP_DICT_NONE;
}

void app_settings_set_dict_target(int lang, uint8_t target) {
    if (lang < 1 || lang > 3 || target > APP_DICT_NONE || s_dict_to[lang - 1] == target) return;
    s_dict_to[lang - 1] = target;
    nvs_put_u8(NVS_KEY_DICT_TO[lang - 1], target);
}

bool app_settings_shelf_grid(void) {
    return s_shelf_grid;
}

void app_settings_set_shelf_grid(bool on) {
    if (s_shelf_grid == on) return;
    s_shelf_grid = on;
    nvs_put_u8(NVS_KEY_SHELF_GRID, on ? 1 : 0);
}

uint8_t app_settings_text_depth(void) {
    return s_text_depth;
}

void app_settings_set_text_depth(uint8_t level) {
    if (level >= 3 || s_text_depth == level) return;
    s_text_depth = level;
    nvs_put_u8(NVS_KEY_TEXT_DEPTH, level);
}

bool app_settings_lang_chosen(void) {
    return s_lang < TR_LANG_COUNT;
}

bool app_settings_guide_pending(void) {
    return s_guide_pending;
}

void app_settings_set_guide_pending(bool on) {
    if (s_guide_pending == on) return;
    s_guide_pending = on;
    nvs_put_u8(NVS_KEY_GUIDE, on ? 1 : 0);
}

void app_settings_set_lang(uint8_t lang) {
    if (lang >= TR_LANG_COUNT) return;
    tr_lang_set((tr_lang_t)lang);
    if (s_lang == lang) return;
    s_lang = lang;
    nvs_put_u8(NVS_KEY_LANG, lang);
}

bool app_settings_fast_turn(void) {
    return s_fast_turn;
}

void app_settings_set_fast_turn(bool on) {
    if (s_fast_turn == on) return;
    s_fast_turn = on;
    nvs_put_u8(NVS_KEY_FAST_TURN, on ? 1 : 0);
}

void app_settings_set_font_path(const char* path) {
    if (path == NULL) path = "";
    strlcpy(s_font, path, sizeof(s_font));
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_str(h, NVS_KEY_FONT, s_font);
    nvs_commit(h);
    nvs_close(h);
}

uint8_t app_settings_book_px(void) {
    return s_book_px;
}

void app_settings_set_book_px(uint8_t px) {
    px = valid_book_px(px);
    if (s_book_px == px) return;
    s_book_px = px;
    nvs_put_u8(NVS_KEY_BOOK_PX, px);
}

bool app_settings_book_shake(void) {
    return s_book_shake;
}

app_book_style_t app_settings_book_style(void) {
    app_book_style_t s = unpack_style(s_book_style);
    s.keep_blank = s_book_keep_blank;
    s.no_hyphen = s_book_no_hyphen;
    s.title = s_book_decor & 3;
    s.drop_cap = (s_book_decor >> 2) & 1;
    return s;
}

bool app_settings_book_paper(void) { return s_book_paper; }

void app_settings_set_book_style(const app_book_style_t* style) {
    if (style->keep_blank != s_book_keep_blank) {
        s_book_keep_blank = style->keep_blank;
        nvs_put_u8(NVS_KEY_BOOK_BLANK, s_book_keep_blank ? 1 : 0);
    }
    if (style->no_hyphen != s_book_no_hyphen) {
        s_book_no_hyphen = style->no_hyphen;
        nvs_put_u8(NVS_KEY_BOOK_NOHYPH, s_book_no_hyphen ? 1 : 0);
    }
    const uint8_t decor = (uint8_t)((style->title & 3) | (style->drop_cap ? 4 : 0));
    if (decor != s_book_decor) {
        s_book_decor = decor;
        nvs_put_u8(NVS_KEY_BOOK_DECOR, decor);
    }
    const app_book_style_t clean = unpack_style(pack_style(style));
    const uint8_t v = pack_style(&clean);
    if (v != s_book_style) {
        s_book_style = v;
        nvs_put_u8(NVS_KEY_BOOK_STYLE, v);
    }
    // 各项都存好了再放掉默认预设，中途断电也不会丢成旧默认。/ Drop the default preset after everything is stored, so losing power
    // midway never falls back to the old defaults.
    if (s_book_paper) {
        s_book_paper = false;
        nvs_put_u8(NVS_KEY_BOOK_PAPER, 0);
    }
}

uint8_t app_settings_auto_turn(bool comic) {
    const uint8_t v = comic ? s_comic_auto : s_book_auto;
    return v > 10 ? 10 : v;   // 坏值按最长一档 / Clamp a corrupt value to the longest level
}

void app_settings_set_auto_turn(bool comic, uint8_t level) {
    uint8_t* v = comic ? &s_comic_auto : &s_book_auto;
    if (*v == level) return;
    *v = level;
    nvs_put_u8(comic ? NVS_KEY_COMIC_AUTO : NVS_KEY_BOOK_AUTO, level);
}

void app_settings_set_book_shake(bool on) {
    if (s_book_shake == on) return;
    s_book_shake = on;
    nvs_put_u8(NVS_KEY_BOOK_SHAKE, on ? 1 : 0);
}

/* ---- 显示大小 / Display size ---- */

// 存的是档位序号，上移一档后旧设备的“正常”自动变成 115%。/ The stored value is the level index, so an existing
// device's "normal" becomes 115% after the shift.
static const int DISPLAY_PCT[APP_DISPLAY_SIZES] = {115, 130, 145};
static const char* const DISPLAY_LABEL[APP_DISPLAY_SIZES] = {N_("正常"), N_("大"), N_("特大")};

uint8_t app_settings_display_size(void) { return s_display; }

void app_settings_set_display_size(uint8_t level) {
    if (level >= APP_DISPLAY_SIZES || level == s_display) return;
    s_display = level;
    nvs_put_u8(NVS_KEY_DISPLAY, level);
}

int app_settings_display_pct(void) { return DISPLAY_PCT[s_display]; }

const char* app_settings_display_label(uint8_t level) {
    return level < APP_DISPLAY_SIZES ? T(DISPLAY_LABEL[level]) : "";
}

/* ---- 自动锁屏 / Idle lock ---- */

static const uint8_t LOCK_IDLE_MIN[APP_LOCK_IDLE_LEVELS] = {1, 2, 5, 10, 0};
static const char* const LOCK_IDLE_LABEL[APP_LOCK_IDLE_LEVELS] = {N_("1 分钟"), N_("2 分钟"), N_("5 分钟"), N_("10 分钟"), N_("从不")};

uint8_t app_settings_lock_idle(void) {
    return s_lock_idle;
}

void app_settings_set_lock_idle(uint8_t level) {
    if (level >= APP_LOCK_IDLE_LEVELS || level == s_lock_idle) return;
    s_lock_idle = level;
    nvs_put_u8(NVS_KEY_LOCK_IDLE, level);
}

int64_t app_settings_lock_idle_ms(void) {
    return (int64_t)LOCK_IDLE_MIN[s_lock_idle] * 60 * 1000;
}

const char* app_settings_lock_idle_label(uint8_t level) {
    return level < APP_LOCK_IDLE_LEVELS ? T(LOCK_IDLE_LABEL[level]) : "";
}

/* ---- 锁屏密码 / Lock PIN ---- */

static bool pin_valid(const char* pin) {
    if (!pin || strlen(pin) != 4) return false;
    for (int i = 0; i < 4; i++) if (pin[i] < '0' || pin[i] > '9') return false;
    return true;
}

static bool pin_hash(const uint8_t* salt, const char* pin, uint8_t out[PIN_HASH_LEN]) {
    uint8_t buf[PIN_SALT_LEN + 4];
    memcpy(buf, salt, PIN_SALT_LEN);
    memcpy(buf + PIN_SALT_LEN, pin, 4);
    // IDF 6 的 mbedtls 走 PSA 接口；初始化可以重复调用。/ IDF 6's mbedtls uses the PSA API; init may be repeated.
    size_t len = 0;
    const bool ok = psa_crypto_init() == PSA_SUCCESS &&
        psa_hash_compute(PSA_ALG_SHA_256, buf, sizeof(buf), out, PIN_HASH_LEN, &len) == PSA_SUCCESS &&
        len == PIN_HASH_LEN;
    memset(buf, 0, sizeof(buf));
    return ok;
}

bool app_settings_pin_enabled(void) {
    return s_pin_on;
}

bool app_settings_pin_check(const char* pin) {
    if (!s_pin_on || !pin_valid(pin)) return false;
    uint8_t h[PIN_HASH_LEN];
    if (!pin_hash(s_pin, pin, h)) return false;
    uint8_t diff = 0;
    for (int i = 0; i < PIN_HASH_LEN; i++) diff |= h[i] ^ s_pin[PIN_SALT_LEN + i];
    return diff == 0;
}

esp_err_t app_settings_pin_set(const char* pin) {
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    if (!pin || !pin[0]) {
        err = nvs_erase_key(h, NVS_KEY_PIN);
        if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
        if (err == ESP_OK) err = nvs_commit(h);
        nvs_close(h);
        if (err == ESP_OK) { s_pin_on = false; memset(s_pin, 0, sizeof(s_pin)); }
        return err;
    }
    if (!pin_valid(pin)) { nvs_close(h); return ESP_ERR_INVALID_ARG; }
    uint8_t rec[PIN_SALT_LEN + PIN_HASH_LEN];
    esp_fill_random(rec, PIN_SALT_LEN);
    if (!pin_hash(rec, pin, rec + PIN_SALT_LEN)) { nvs_close(h); return ESP_FAIL; }
    err = nvs_set_blob(h, NVS_KEY_PIN, rec, sizeof(rec));
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err == ESP_OK) { memcpy(s_pin, rec, sizeof(rec)); s_pin_on = true; }
    return err;
}

uint8_t app_settings_pin_fails(void) { return s_pin_fails; }

void app_settings_set_pin_fails(uint8_t fails) {
    if (fails == s_pin_fails) return;
    s_pin_fails = fails;
    nvs_put_u8(NVS_KEY_PIN_FAILS, fails);
}

/* ---- 时间与时区 / Time and zone ---- */

uint8_t app_settings_turn_zone(void) { return s_turn_zone; }

void app_settings_set_turn_zone(uint8_t zone) {
    if (zone >= APP_TURN_ZONES || zone == s_turn_zone) return;
    s_turn_zone = zone;
    nvs_put_u8(NVS_KEY_TURN_ZONE, zone);
}

void app_settings_frontlight(bool* on, int* brightness, int* warmth) {
    *on = s_light[0] != 0;
    // 亮度最低 10%：0% 等于没开（同 TreaderOS）。/ Brightness is at least 10%: 0% is the same as off (as in TreaderOS).
    *brightness = s_light[1] < 10 ? 10 : s_light[1];
    *warmth = s_light[2];
}

void app_settings_set_frontlight(bool on, int brightness, int warmth) {
    if (brightness < 10) brightness = 10;
    if (brightness > 100) brightness = 100;
    if (warmth < 0) warmth = 0;
    if (warmth > 100) warmth = 100;
    const uint8_t next[3] = {on ? 1 : 0, (uint8_t)brightness, (uint8_t)warmth};
    if (!memcmp(next, s_light, sizeof(next))) return;
    memcpy(s_light, next, sizeof(next));
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    if (nvs_set_blob(h, NVS_KEY_LIGHT, next, sizeof(next)) == ESP_OK) nvs_commit(h);
    nvs_close(h);
}

bool app_settings_time_auto(void) {
    return s_time_auto;
}

void app_settings_set_time_auto(bool on) {
    if (on == s_time_auto) return;
    s_time_auto = on;
    nvs_put_u8(NVS_KEY_TIME_AUTO, on ? 1 : 0);
}

int app_settings_tz_count(void) {
    return (int)(sizeof(TZ_TABLE) / sizeof(TZ_TABLE[0]));
}

uint8_t app_settings_tz(void) {
    return s_tz;
}

void app_settings_set_tz(uint8_t index) {
    if (index >= app_settings_tz_count() || index == s_tz) return;
    s_tz = index;
    nvs_put_u8(NVS_KEY_TZ, index);
}

const char* app_settings_tz_name(uint8_t index) {
    return index < app_settings_tz_count() ? T(TZ_TABLE[index].name) : "";
}

const char* app_settings_tz_offset(uint8_t index) {
    return index < app_settings_tz_count() ? TZ_TABLE[index].offset : "";
}

const char* app_settings_tz_posix(uint8_t index) {
    return index < app_settings_tz_count() ? TZ_TABLE[index].posix : "CST-8";
}
