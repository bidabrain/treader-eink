/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 重置：清掉阅读进度、统计、缓存、保存的 Wi-Fi、书源和全部设置，回到第一次开机的样子。页面只登记并重启，真正的
 * 清除在下次开机、还没有别的代码打开卡上文件时做，中途断电会接着清。
 *
 * English: the reset: clears reading progress, statistics, caches, saved Wi-Fi, sources and every setting, back to a
 * first boot. The page only records the request and restarts; the clearing runs on the next boot, before anything else
 * opens files on the card, and carries on after a power cut.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

/// 登记重置，之后由调用方重启。capacity 是当前卡的容量，开机时卡对不上就取消，不会清到换进来的卡。
/// Records the reset; the caller then restarts. capacity is the current card's size: when the card differs at boot the
/// reset is cancelled, so a swapped-in card is never cleared.
esp_err_t tr_reset_request(uint64_t capacity);

/// 有登记过、还没做完的重置。/ Whether a recorded reset is still to be done.
bool tr_reset_pending(void);

/// 执行重置，阻塞到做完，之后应马上重启。卡不在、换过或有东西删不掉时返回 false，设备内部的设置原样不动，登记取消。
/// Runs the reset and blocks until done; restart right after. False when the card is missing, swapped or something would
/// not go: the settings inside the device stay as they were and the request is dropped.
bool tr_reset_run(void);
