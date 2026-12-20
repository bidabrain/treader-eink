/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：开机按板子的 PSRAM 和屏幕现算、划好的两块 PSRAM，防止用久了碎片化后要不到大块：整屏帧区（漫画的两格、看书的下一页、壁纸）和图片解码区
 * （解码的输入、中间和输出）。两块都挂成独立的堆，普通 malloc 不会落进去，申请的地方换成这里的函数，释放照旧用
 * free() / heap_caps_free()；满了就退回普通 PSRAM。
 *
 * English: Two PSRAM areas sized at boot from the board's PSRAM and panel and set aside so long uptime cannot fragment away the big blocks: the frame area
 * (the comic slots, the reader's next page, wallpapers) and the image decode area (decode input, work and output).
 * Both are registered as heaps of their own that plain malloc never lands in; allocating sites call the functions
 * here and still release with free() / heap_caps_free(); when an area is full it falls back to ordinary PSRAM.
 *
 * 冻结：区里只放用完就还的东西，不放常驻缓存（封面、字形），否则又会把区切碎。
 * Frozen: the areas only hold memory that is given back after use, never resident caches (covers, glyphs), which
 * would fragment them again.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifndef ESP_PLATFORM
// 主机测试和页面渲染：没有分区，直接用 malloc。/ Host tests and page rendering: no areas, plain malloc.
#include <stdlib.h>
static inline void mem_pool_init(size_t frame_bytes) { (void)frame_bytes; }
static inline void* mem_frame_alloc(size_t n) { return aligned_alloc(16, (n + 15) / 16 * 16); }
static inline bool mem_frame_room(size_t n) { (void)n; return true; }
static inline void* mem_decode_alloc(size_t n) { return malloc(n); }
static inline void* mem_decode_calloc(size_t count, size_t size) { return calloc(count, size); }
static inline void* mem_decode_realloc(void* p, size_t n) { return realloc(p, n); }
static inline bool mem_decode_room(size_t n) { (void)n; return true; }
static inline void mem_pool_log(const char* why) { (void)why; }
#else
/// 开机调用一次（屏幕起来之后、别的大块分配之前）：按 PSRAM 总量和一帧的字节数划出两块区并挂成堆。
/// Call once at boot (after the panel is up, before other big allocations): size both areas from the PSRAM total and
/// the bytes of one frame, and register them as heaps.
void mem_pool_init(size_t frame_bytes);

/// 整屏帧（不超过一屏 4 位灰度）。/ A whole frame (up to one 4-bit screen).
void* mem_frame_alloc(size_t n);
/// 帧区里还能再给一帧吗（不算退回普通 PSRAM）。/ Can the frame area give one more frame (not counting the fallback).
bool mem_frame_room(size_t n);

/// 解码用的内存，先从解码区拿。/ Memory for decoding, from the decode area first.
void* mem_decode_alloc(size_t n);
/// 同上，清零。/ The same, zeroed.
void* mem_decode_calloc(size_t count, size_t size);
/// 改大小：能留在原区就留，不能就挪到另一边。/ Resize: stay in the same area when possible, else move.
void* mem_decode_realloc(void* p, size_t n);
/// 解码区或普通 PSRAM 放得下 n 字节吗（普通 PSRAM 另留 256 KB 余量）。/ Does the decode area, or ordinary PSRAM with
/// 256 KB to spare, have room for n bytes.
bool mem_decode_room(size_t n);

/// 日志写两块区的用量。/ Log the use of both areas.
void mem_pool_log(const char* why);
#endif
