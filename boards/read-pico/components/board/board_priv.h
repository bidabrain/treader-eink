/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：小纸 Pico 板级实现内部共用的东西：board.c 开机后把触摸和加速度计交给 power.c。
 *
 * English: Shared internals of the Read Pico board implementation: after bring-up board.c hands touch and the
 * accelerometer to power.c.
 */
#pragma once

#include "cst836u.h"
#include "sc7a20h.h"

/// 登记常开 3V3 上的触摸与加速度计，睡前由 power.c 送进最低功耗态。/ Register the always-on touch and accelerometer
/// so power.c can park them before sleeping.
void pico_power_bind(cst836u_handle_t tp, sc7a20h_handle_t acc);
