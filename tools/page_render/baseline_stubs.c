/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：compare.sh 基线（Treader 2.0 之前的代码）用的弱替身：那时的书库、漫画、设置画图时会问番茄和微信读书的状态，
 * 电脑上没有这些组件。当前代码编译时这个文件是空的。
 *
 * English: Weak stand-ins for the compare.sh baseline (code before Treader 2.0): its library, comics and settings ask
 * Tomato and WeRead for their state while drawing, and the host has no such components. Empty when building the
 * current code.
 *
 * 冻结：只在电脑上跑。/ Frozen: host-only.
 */
#if defined(HR_BASELINE) && __has_include("tomato.h")
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "tomato.h"

#define WEAK __attribute__((weak))

// 番茄后台任务：一律空闲。/ The Tomato worker: always idle.
WEAK bool tomato_sync_busy(void) { return false; }
WEAK bool tomato_sync_downloading(void) { return false; }
WEAK uint32_t tomato_sync_seq(void) { return 0; }
WEAK void tomato_sync_get_status(tomato_status_t* out) { memset(out, 0, sizeof(*out)); }
WEAK bool tomato_wt_updating(void) { return false; }

#if __has_include("read_pico_weread.h")
#include "app.h"
#include "read_pico_weread.h"

// 微信读书：没登录、没在下载。/ WeRead: signed out and idle.
WEAK bool weread_busy(void) { return false; }
WEAK void weread_snapshot(weread_snapshot_t* out) { memset(out, 0, sizeof(*out)); }
WEAK bool weread_logged_in(void) { return false; }
WEAK int weread_shelf_count(void) { return 0; }
WEAK bool weread_is_book(const char* path) { (void)path; return false; }
extern const app_desc_t app_tr_store;
WEAK const app_desc_t* tr_store_entry(bool tomato_on) { (void)tomato_on; return &app_tr_store; }
WEAK void tr_store_draw_source(uint8_t* fb, bool tomato_on, bool weread) { (void)fb, (void)tomato_on, (void)weread; }
#endif
#endif
