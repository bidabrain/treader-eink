/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 事件循环入口。app_main 只负责把硬件句柄填进来。
 *
 * Event-loop entry. app_main only fills in the hardware handles.
 */

#pragma once

#include "app.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    EpdiyHighlevelState* hl;
    uint8_t* fb;
    /// 加速度计能用。/ The accelerometer works.
    bool sensor_ready;
    /// 开机停在哪一页。断电续跑自检时是自检页，平时是概览页。/ First page: self-test when resuming a power-cut run, otherwise overview.
    const app_desc_t* first_app;
} app_loop_config_t;

/// 不返回。/ Does not return.
void app_loop_run(const app_loop_config_t* config);

/// 页面临时要求不自动锁屏（比如设置页开着网页填写）；离页前要放开。/ A page temporarily blocks the idle lock
/// (say, while settings serves its web form); release it before leaving.
void app_loop_hold_awake(bool on);

/// 设前光并存进设置；板子没有前光或设不上返回 false，设置不变。/ Set the frontlight and save it in the settings; false
/// without a frontlight or when setting fails, leaving the settings unchanged.
bool app_frontlight_set(bool on, int brightness, int warmth);

#ifdef __cplusplus
}
#endif
