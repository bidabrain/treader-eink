/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 中文：番茄主机测试的时钟，由测试推进。/ English: The Fanqie host test's clock, advanced by the test.
 * 冻结：只在电脑上用。/ Frozen: host-only.
 */
#pragma once
#include <stdint.h>
int64_t esp_timer_get_time(void);
