/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：冷暖两路前光的 PWM 驱动，照搬 TreaderOS（Metalio 上实机验过）：LEDC 低速定时器 0、通道 0（冷）和 1（暖），
 * 20 kHz、10 位；两路加起来最多 10% 占空比。
 *
 * English: PWM driver for a two-channel (cool / warm) frontlight, taken from TreaderOS (tested on the Metalio): LEDC
 * low-speed timer 0, channels 0 (cool) and 1 (warm), 20 kHz, 10 bits; both channels together stay under 10% duty.
 *
 * 冻结：总占空比上限 10%（TreaderOS 定的，实机验过），不放宽。
 * Frozen: the 10% total duty cap (set by TreaderOS and tested on hardware) is not raised.
 */

#pragma once

#include <stdbool.h>

#include "esp_err.h"

/// 前光的当前状态。/ The frontlight's current state.
typedef struct {
    bool ready;            ///< 初始化成功 / Initialised
    bool enabled;          ///< 开着 / On
    int brightness;        ///< 亮度 0..100 / Brightness 0..100
    int warmth;            ///< 暖光占比 0..100 / Share of warm light 0..100
    unsigned cool_duty;    ///< 冷光通道占空比 / Cool channel duty
    unsigned warm_duty;    ///< 暖光通道占空比 / Warm channel duty
} frontlight_pwm_t;

/// 占用 LEDC 低速定时器 0 和通道 0、1，开机关着（亮度 50、冷暖 50）。/ Take LEDC low-speed timer 0 and channels 0/1;
/// starts off (brightness 50, warmth 50).
esp_err_t frontlight_pwm_init(frontlight_pwm_t* h, int cool_gpio, int warm_gpio);

/// 设开关、亮度和冷暖（都是 0..100）。/ Set on/off, brightness and warmth (all 0..100).
esp_err_t frontlight_pwm_set(frontlight_pwm_t* h, bool enabled, int brightness, int warmth);
