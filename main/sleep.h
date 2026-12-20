/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 锁屏、浅睡等待、软睡/关机下电。
 *
 * Lock, light-sleep wait, and soft-sleep / power-off rail drop.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "epd_highlevel.h"
#include "esp_err.h"
#include "settings.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    APP_WAKE_NONE = 0,
    APP_WAKE_KEY,
    APP_WAKE_PICKUP,
} app_wake_source_t;

/// 开机调一次：让浅睡时 CPU 能掉电。触摸、加速度计这些外设由板子自己在睡前停放。
/// Call once at boot: lets the CPU power down in light sleep. The board parks touch, the accelerometer and other
/// peripherals itself before sleeping.
void app_sleep_bind(void);
/// 当前锁屏设置是否走软睡/关机。
/// Whether the stored lock choice powers the host down (soft sleep or off).
bool app_lock_powers_down(void);

void enter_lock_and_sleep(EpdiyHighlevelState* hl, int64_t* ignore_until_ms);

/// 等电源键松开，避免进睡瞬间被同一下按住立刻唤醒。
/// Wait for the power key to release so the same press does not wake immediately.
void app_lock_wait_key_idle(int timeout_ms);
/// 浅睡，按键或拿起唤醒。pickup_ok 为假，或设置里没开拿起唤醒，就只等按键。
/// Light sleep; wake on key or pickup. Key only when pickup_ok is false or pickup wake is off in settings.
app_wake_source_t app_light_sleep_wait(bool pickup_ok);
app_wake_source_t app_last_wake_source(void);
/// 软睡或关机：停外设、落盘后由板子断主机电。成功不返回；返回即失败，外设已恢复。
/// Soft sleep or power-off: park peripherals, sync, and the board cuts host power. Does not return on success; a return means failure with peripherals restored.
esp_err_t app_enter_host_sleep(app_sleep_mode_t mode);
/// 设置里的“关机”：画关机画面后断电，板子关不了机就退到浅睡，醒来回原页。/ Settings' "power off": draw the power-off
/// face and cut power; a board that cannot power off falls back to light sleep and returns to the page on wake.
void app_power_off_now(EpdiyHighlevelState* hl, int64_t* ignore_until_ms);
/// 设置里的“重启”：卡上数据落盘后重启。/ Settings' "restart": sync the card, then restart.
void app_restart_now(void);

#ifdef __cplusplus
}
#endif
