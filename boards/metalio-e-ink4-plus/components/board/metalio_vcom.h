/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：Metalio 出厂 VCOM：面板标定值存在音频模块里（槽 470），开机经 UART1 读一次，读到就缓存（见
 * metalio_vcom_cache.h）。读法和校验照搬 TreaderOS（实机验过），这里只读 VCOM，不放声音。
 *
 * English: The Metalio factory VCOM: the panel calibration lives in the audio module (slot 470) and is read once over
 * UART1 at boot, then cached (see metalio_vcom_cache.h). Reading and validation are taken from TreaderOS (tested on
 * hardware); only VCOM is read here, no sound is played.
 *
 * 冻结：只读出厂记录，不写模块；读不到就用缓存或默认值。
 * Frozen: the factory record is only read, never written; without it the cache or default stays.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/// 串口读写的几个动作，便于主机测试换掉。/ The UART actions, replaceable for host tests.
typedef struct {
    void* ctx;
    bool (*send)(void*, const char*);
    int (*read)(void*, char*, size_t, unsigned timeout_ms);
    void (*delay)(void*, unsigned ms);
    int64_t (*now)(void*);   ///< 单调毫秒 / Monotonic milliseconds
} metalio_vcom_io_t;

/// 把模块切到模式 1（读标定前要先切）。/ Put the module in mode 1 (needed before reading the calibration).
bool metalio_vcom_mode(const metalio_vcom_io_t* io);

/// 读出厂记录，严格校验；失败时不动 *mv。/ Read the factory record with strict validation; *mv is untouched on
/// failure.
bool metalio_vcom_read(const metalio_vcom_io_t* io, unsigned* mv);

/// 开机读缓存（第一次给屏上电前调）。返回 0 表示没有。/ Load the cache at boot (before the panel's first power-up).
/// Zero means none.
unsigned metalio_vcom_load(void);

/// 起一个后台任务经串口读出厂值，读完放掉串口。/ Start a background task that reads the factory value over the
/// UART and releases the UART when done.
void metalio_vcom_start(void);

/// 现在知道的出厂值（缓存或刚读到的）。/ The factory value known now (cached or just read).
bool metalio_vcom_factory(unsigned* mv);
