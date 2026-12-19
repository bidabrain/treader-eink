/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：OPDS 主机测试用的 esp_heap_caps.h 替身，直接用 libc。
 * English: esp_heap_caps.h stand-in for the OPDS host test, straight to libc.
 */
#pragma once
#include <stdlib.h>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
static inline void* heap_caps_malloc(size_t n, int caps) { (void)caps; return malloc(n); }
static inline void* heap_caps_calloc(size_t c, size_t n, int caps) { (void)caps; return calloc(c, n); }
static inline void heap_caps_free(void* p) { free(p); }
