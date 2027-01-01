/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * NVS 里的用户设置：睡眠档、字体路径、上次唤醒/开机原因、拿起唤醒开关。
 *
 * User settings in NVS: sleep mode, font path, last wake/boot reason,
 * pickup-wake switch.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

/// 默认深睡（没选过的设备；选过的照旧）。浅睡：按键回原页；拿起唤醒默认关。软睡：SOFT_SLEEP 拉低 EN，再短按开机。关机：EN=0，长按开机。
/// Default is deep sleep (for devices that never chose; a saved choice stays). Light: key returns to the page; pickup-wake defaults off. Soft sleep: SOFT_SLEEP drops EN, then a short press boots. Off: EN=0, long-press to boot.
typedef enum {
    APP_SLEEP_LIGHT = 0,
    APP_SLEEP_DEEP = 1,
    APP_SLEEP_OFF = 2,
} app_sleep_mode_t;

void app_settings_init(void);
app_sleep_mode_t app_settings_sleep_mode(void);
void app_settings_set_sleep_mode(app_sleep_mode_t mode);
const char* app_sleep_mode_name(app_sleep_mode_t mode);
/// 空路径表示固件内建字体；非空为 SD 上的 TTF。没选过时是卡上的源样圆体（fonts/ResourceHanRoundedSC-Medium.ttf）。
/// Empty path is the built-in font; non-empty is a TTF on the SD card. Never chosen, it is the card's Resource Han
/// Rounded (fonts/ResourceHanRoundedSC-Medium.ttf).
const char* app_settings_font_path(void);
void app_settings_set_font_path(const char* path);
/// 上次浅睡唤醒源（app_wake_source_t），掉电也保留。/ Last light-sleep wake source (app_wake_source_t); kept across power loss.
uint8_t app_settings_last_wake(void);
void app_settings_set_last_wake(uint8_t src);
/// 最近一次非 0 的 PMU wake_reason。STATUS 报 0 时用这个回显。/ Last non-zero PMU wake_reason. Used when STATUS reports 0.
uint8_t app_settings_last_boot(void);
void app_settings_set_last_boot(uint8_t reason);
/// 浅睡拿起唤醒。默认关；有加速度计也不会自动开。/ Light-sleep pickup wake. Defaults off; an accelerometer does not turn it on.
bool app_settings_pickup_wake(void);
void app_settings_set_pickup_wake(bool on);
/// 壁纸锁屏上的今日塔罗。默认开。/ The daily tarot on the wallpaper lock face. Defaults on.
bool app_settings_tarot(void);
void app_settings_set_tarot(bool on);
/// 长按查词。默认关：长按仍打开目录。/ Long-press word lookup. Defaults off: a long press still opens the contents.
bool app_settings_dict_on(void);
void app_settings_set_dict_on(bool on);
/// 一种语言的书译成什么：lang 是 dict_lang_t（1 英 2 中 3 韩），返回 0 自动、1～3 目标语言、4 不查。
/// What a book language translates to: lang is a dict_lang_t (1 English, 2 Chinese, 3 Korean); returns 0 automatic, 1-3
/// the target language, 4 no lookup.
#define APP_DICT_AUTO 0
#define APP_DICT_NONE 4
uint8_t app_settings_dict_target(int lang);
void app_settings_set_dict_target(int lang, uint8_t target);
/// 书库用封面网格（否则列表）。/ Library shows a cover grid (otherwise a list).
bool app_settings_shelf_grid(void);
void app_settings_set_shelf_grid(bool on);
/// 快速翻页刷新：正文和页脚一次刷完、用 8 灰阶表；默认关（正常档）。
/// / Fast page-turn refresh: body and footer in one pass with the 8-gray table; off by default (normal).
bool app_settings_fast_turn(void);
void app_settings_set_fast_turn(bool on);
/// 文字深浅：0 标准、1 深、2 更深（标准是原来的“深”），界面和阅读正文一起变。
/// Text darkness: 0 standard, 1 dark, 2 darker (standard is the old dark), for the UI and reading text alike.
uint8_t app_settings_text_depth(void);
void app_settings_set_text_depth(uint8_t level);
/// 界面语言选过没有（没选过开机先进选语言页）。当前语言见 tr_lang()；开机读设置时已经设好。/ Whether a UI language
/// was chosen (if not, boot opens the language page first). The current one is tr_lang(), set when settings load.
bool app_settings_lang_chosen(void);
/// 第一次开机的使用指南还没看完或跳过（选语言时记下）；没有这一项的老设备算看过。/ The first-boot guide is neither
/// finished nor skipped yet (recorded with the language choice); older devices without the entry count as done.
bool app_settings_guide_pending(void);
void app_settings_set_guide_pending(bool on);
/// 改界面语言（tr_lang_t），马上生效并存 NVS。/ Change the UI language (tr_lang_t); takes effect at once and is saved.
void app_settings_set_lang(uint8_t lang);
/// 阅读默认字号，36..72、步长 4，默认 48。/ Default reading size, 36..72 in steps of 4, initially 48.
uint8_t app_settings_book_px(void);
/// 无效字号恢复 48。/ Invalid sizes fall back to 48.
void app_settings_set_book_px(uint8_t px);
/// 实验性晃动翻页，默认关闭。/ Experimental shake page turn, off by default.
bool app_settings_book_shake(void);

/// 阅读排版。/ Reading layout.
typedef struct {
    uint8_t line;      ///< 行距：0 紧凑 1 标准 2 宽松 3 更紧 / Line spacing: compact, standard, loose, tightest
    uint8_t para;      ///< 段距：0 无 1 小 2 大 / Paragraph spacing: none, small, large
    uint8_t margin;    ///< 页边距：0 窄 1 中 2 宽 / Page margins: narrow, medium, wide
    bool indent;       ///< 首行自动缩进两字（否则按原文）/ Indent first lines by two characters (else as written)
    bool underline;    ///< 每行下面画虚线 / Draw a dashed rule under each line
    bool keep_blank;   ///< 保留原文空行（默认忽略，空行不占高度）/ Keep blank lines (skipped by default, taking no height)
    uint8_t title;     ///< 章节标题：0 原样 1 居中 2 竖线 3 横线 / Chapter titles: as is, centered, bar, line
    bool drop_cap;     ///< 首字下沉 / Drop caps
    bool no_hyphen;    ///< 英文单词不在词里断行（默认会断）/ Never split English words at line ends (split by default)
} app_book_style_t;

/// 读写阅读排版，存 NVS（样式一个字节，标题和首字下沉一个，空行、英文断词各一个）。/ Get or set the reading layout, stored in NVS (one
/// byte for the style, one for titles and drop caps, one each for blank lines and hyphenation).
app_book_style_t app_settings_book_style(void);
void app_settings_set_book_style(const app_book_style_t* style);
/// 全新安装而且还没改过排版：阅读用“纸书”预设（行距随字体挑）。存过一次排版就变回 false。/ A new install whose layout was never
/// changed: reading uses the Book preset (its line spacing follows the font). False once a layout has been saved.
bool app_settings_book_paper(void);

/// 自动翻页档位（0 关，1～10 对应 3～30 秒），阅读和漫画各存一份。/ Auto-turn level (0 off, 1-10 = 3-30 s), kept
/// separately for the reader and comics.
uint8_t app_settings_auto_turn(bool comic);
void app_settings_set_auto_turn(bool comic, uint8_t level);

/// 不操作多久自动锁屏的档位：0～3 对应 1、2、5、10 分钟，4 是从不；默认 1（2 分钟）。
/// Idle auto-lock level: 0-3 are 1, 2, 5 and 10 minutes, 4 is never; 1 (2 minutes) by default.
#define APP_LOCK_IDLE_LEVELS 5
/// 显示大小：0 正常、1 大、2 特大。/ Display size: 0 normal, 1 large, 2 largest.
#define APP_DISPLAY_SIZES 3
uint8_t app_settings_display_size(void);
void app_settings_set_display_size(uint8_t level);
/// 这一档的百分比（115 / 130 / 145）和名字。/ The level's percentage (115 / 130 / 145) and name.
int app_settings_display_pct(void);
const char* app_settings_display_label(uint8_t level);

uint8_t app_settings_lock_idle(void);
void app_settings_set_lock_idle(uint8_t level);
/// 当前档位的毫秒数，从不返回 0。/ Milliseconds for the current level; 0 means never.
int64_t app_settings_lock_idle_ms(void);
/// 档位的文字（“2 分钟”“从不”）。/ The level's label ("2 分钟", "从不").
const char* app_settings_lock_idle_label(uint8_t level);

/// 前光（板子有前光才用）：开关、亮度 10..100、冷暖 0..100（0 全冷、100 全暖）。默认关、50、50。
/// The frontlight (only on boards with one): on, brightness 10..100, warmth 0..100 (0 fully cool, 100 fully warm).
/// Defaults: off, 50, 50.
void app_settings_frontlight(bool* on, int* brightness, int* warmth);
void app_settings_set_frontlight(bool on, int brightness, int warmth);

/// 自动校时：开着时联网顺便用 SNTP 对时（默认开）；关着时只用手动设置的时间。
/// Auto time: when on, SNTP sets the clock whenever the device goes online (on by default); when off, only the
/// manually set time is used.
bool app_settings_time_auto(void);
void app_settings_set_time_auto(bool on);

/// 看书时点屏幕的翻页区域。/ Where taps turn pages in the book reader.
typedef enum {
    APP_TURN_SIDES = 0,   ///< 左右：左 3/10 上一页，中间工具条，右 3/10 下一页 / Left back, middle toolbar, right forward
    APP_TURN_LOWER,       ///< 中下翻页：上 1/4 工具条，下面左 3/10 上一页、其余下一页 / Top quarter toolbar; below, left back and the rest forward
    APP_TURN_ANY,         ///< 点哪都翻：上 1/4 工具条，其余下一页 / Top quarter toolbar; the rest forward
    APP_TURN_ZONES,
} app_turn_zone_t;
/// 默认 APP_TURN_SIDES（升级前的行为）。/ Defaults to APP_TURN_SIDES (the behavior before this setting).
uint8_t app_settings_turn_zone(void);
void app_settings_set_turn_zone(uint8_t zone);

/// 时区，按表里的序号存；默认 0（北京时间 UTC+8）。夏令时按 POSIX 规则自动切换。
/// Time zone stored as an index into the table; 0 (Beijing, UTC+8) by default. Daylight saving follows the POSIX rule.
int app_settings_tz_count(void);
uint8_t app_settings_tz(void);
void app_settings_set_tz(uint8_t index);
/// 时区的中文名（“北京、上海”）、偏移（“UTC+8”）和 POSIX TZ 串。/ The zone's name, offset label and POSIX TZ string.
const char* app_settings_tz_name(uint8_t index);
const char* app_settings_tz_offset(uint8_t index);
const char* app_settings_tz_posix(uint8_t index);

/// 锁屏密码（4 位数字）。NVS 里只存加盐的 SHA-256，不存原文；默认关。
/// The lock PIN (4 digits). NVS keeps only a salted SHA-256, never the digits; off by default.
bool app_settings_pin_enabled(void);
/// 和存的密码比对。/ Compare against the stored PIN.
bool app_settings_pin_check(const char* pin);
/// 设新密码；NULL 或空串关闭密码。/ Set a new PIN; NULL or empty turns the PIN off.
esp_err_t app_settings_pin_set(const char* pin);
/// 连续输错次数，存在 NVS 里，重启不清零（关机再开不能重置等待时间）。/ Consecutive wrong tries, kept in NVS so a
/// restart does not clear them (power-cycling must not reset the wait).
uint8_t app_settings_pin_fails(void);
void app_settings_set_pin_fails(uint8_t fails);
/// 保存实验性晃动翻页开关。/ Persist the experimental shake page-turn switch.
void app_settings_set_book_shake(bool on);
