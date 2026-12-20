/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：出厂 VCOM 缓存的接口。
 *
 * English: The factory VCOM cache interface.
 */
#pragma once
#include <stdbool.h>
/// 第一次给屏上电前调；返回 0 表示没有缓存（用默认值）。
/// Call before the panel's first power-up; zero means no cache (use the default).
unsigned metalio_vcom_cache_load(void);
/// 只给校验过的出厂值调；NVS 写不进也照样留在 RTC 里，返回 false 报告写失败。
/// Only for a validated factory value; it stays in RTC memory even if NVS fails, and false reports that failure.
bool metalio_vcom_cache_store(unsigned mv);
