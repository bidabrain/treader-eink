/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：开机划好的整屏帧区和图片解码区，见 mem_pool.h。
 *
 * English: The frame and image decode areas set aside at boot; see mem_pool.h.
 */

#include "mem_pool.h"

#include <stdint.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_heap_caps_init.h"
#include "esp_log.h"
#include "heap_memory_layout.h"

#define TAG "mem_pool"
#define PSRAM_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)

// 每块区一个别人不用的能力位，普通申请（malloc、要 PSRAM 的）都对不上，只有指名的才落进来。
// Each area gets a capability bit nobody else uses, so ordinary requests (malloc, PSRAM) never match and only named
// ones land there.
#define FRAME_CAPS (MALLOC_CAP_PID6 | MALLOC_CAP_8BIT | MALLOC_CAP_32BIT)
#define DECODE_CAPS (MALLOC_CAP_PID7 | MALLOC_CAP_8BIT | MALLOC_CAP_32BIT)

// 两块区都在开机时按这块板子的屏幕现算，不写死，大小只按固件用到的地方定：帧区放两帧（漫画两格；看书的下一页、
// 壁纸和它们不会同时用）；解码区放一张解码：一屏灰度图加原文件和解码器状态。PSRAM 其余全部留给普通分配，
// PSRAM 大的板子多出来的也都在普通这边。
// Both areas are sized at boot from this board's panel, nothing hard-coded, and only by what the firmware uses: the
// frame area holds two frames (the comic slots; the reader's next page and wallpapers are never used at the same
// time); the decode area holds one decode: a screen of gray plus the file and decoder state. All other PSRAM stays
// ordinary, so a board with more PSRAM gets all of the extra there.
#define FRAME_COUNT 2
#define HEAP_SLACK (24 * 1024)   // 堆自己的控制块和每块的头 / The heap's control block and block headers

// 帧区里每块都按同一个大小要，而且取到堆的分档边界上：堆找空块时会把请求向上取到下一档（档宽是块大小的 1/32），
// 不在边界上的话，放掉的一帧留下的空位比下次的请求低一档，明明大小一样却用不上（实机上第二帧总放不进去）。
// Every frame-area block is requested at one size, on the heap's size-class boundary: the heap rounds a request up to
// the next class (classes are 1/32 of the block size wide), so off a boundary the hole a freed frame leaves sits one
// class below the next request and goes unused although the sizes match (on the device the second frame never fit).
static size_t frame_round(size_t n) {
    if (n < 1024) return (n + 15) & ~(size_t)15;
    const size_t step = ((size_t)1 << (31 - __builtin_clz((unsigned)n))) / 32;
    return (n + step - 1) / step * step;
}

static uint8_t* s_frame_area;
static uint8_t* s_decode_area;
static size_t s_frame_bytes, s_frame_area_bytes, s_decode_area_bytes;
static bool s_frame_ok, s_decode_ok;

// 从普通 PSRAM 要一块，换成只有指名才用的能力挂成新堆（IDF 允许在已有堆的已分配块里再建堆，新堆排在前面，
// free() 按地址先找到它）。/ Take a block from ordinary PSRAM and register it as a new heap with a capability only
// named requests use (IDF allows a heap inside an allocated block of an existing heap; the new heap goes first, so
// free() finds it by address).
static uint8_t* add_area(size_t n, uint32_t caps, const char* name, bool* ok) {
    uint8_t* area = heap_caps_aligned_alloc(16, n, PSRAM_CAPS);
    if (!area) {
        ESP_LOGE(TAG, "%s area: no %u bytes of PSRAM", name, (unsigned)n);
        return NULL;
    }
    uint32_t prio[SOC_MEMORY_TYPE_NO_PRIOS] = {caps};
    const esp_err_t err = heap_caps_add_region_with_caps(prio, (intptr_t)area, (intptr_t)(area + n));
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "%s area not registered: %s", name, esp_err_to_name(err));
        heap_caps_free(area);
        return NULL;
    }
    *ok = true;
    return area;
}

void mem_pool_init(size_t frame_bytes) {
    const size_t total = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
    s_frame_bytes = frame_bytes;
    s_frame_area_bytes = FRAME_COUNT * (frame_round(frame_bytes) + 64) + HEAP_SLACK;
    // 一屏灰度图（每像素一字节，是帧的两倍）加原文件、解码器状态的余量。/ One screen of gray (a byte per pixel,
    // twice a frame) plus room for the file and decoder state.
    const size_t one = frame_bytes * 2 + frame_bytes / 2 + 128 * 1024;
    s_decode_area_bytes = one;
    // PSRAM 太小（放不下两块区还剩一半）就不划，全部走普通 PSRAM。/ With too little PSRAM (both areas would leave
    // under half), set nothing aside and use ordinary PSRAM throughout.
    if (!frame_bytes || s_frame_area_bytes + s_decode_area_bytes > total / 2) {
        ESP_LOGW(TAG, "PSRAM %u too small for the areas, not set aside", (unsigned)total);
        return;
    }
    s_frame_area = add_area(s_frame_area_bytes, FRAME_CAPS, "frame", &s_frame_ok);
    s_decode_area = add_area(s_decode_area_bytes, DECODE_CAPS, "decode", &s_decode_ok);
    ESP_LOGI(TAG, "psram %u: frame area %u (%d x %u), decode area %u", (unsigned)total, (unsigned)s_frame_area_bytes,
             FRAME_COUNT, (unsigned)frame_bytes, (unsigned)s_decode_area_bytes);
    mem_pool_log("boot");
}

void* mem_frame_alloc(size_t n) {
    void* p = s_frame_ok && n <= s_frame_bytes ? heap_caps_malloc(frame_round(s_frame_bytes), FRAME_CAPS) : NULL;
    if (!p) {
        p = heap_caps_aligned_alloc(16, n, PSRAM_CAPS);
        // 退回普通 PSRAM 时记一笔，好看区够不够。/ Note each fallback to ordinary PSRAM to judge the area's size.
        if (s_frame_ok)
            ESP_LOGI(TAG, "frame %u from ordinary PSRAM (area free %u largest %u, caller %p)%s", (unsigned)n,
                     (unsigned)heap_caps_get_free_size(FRAME_CAPS), (unsigned)heap_caps_get_largest_free_block(FRAME_CAPS),
                     __builtin_return_address(0), p ? "" : ", failed too");
    }
    return p;
}

bool mem_frame_room(size_t n) {
    return s_frame_ok && n <= s_frame_bytes && heap_caps_get_largest_free_block(FRAME_CAPS) >= frame_round(s_frame_bytes);
}

void* mem_decode_alloc(size_t n) {
    void* p = s_decode_ok ? heap_caps_malloc(n, DECODE_CAPS) : NULL;
    if (!p) {
        p = heap_caps_malloc(n, PSRAM_CAPS);
        if (s_decode_ok && n >= 64 * 1024)
            ESP_LOGI(TAG, "decode %u from ordinary PSRAM (area largest %u)%s", (unsigned)n,
                     (unsigned)heap_caps_get_largest_free_block(DECODE_CAPS), p ? "" : ", failed too");
    }
    return p;
}

void* mem_decode_calloc(size_t count, size_t size) {
    if (size && count > SIZE_MAX / size) return NULL;
    void* p = mem_decode_alloc(count * size);
    if (p) memset(p, 0, count * size);
    return p;
}

static bool in_decode_area(const void* p) {
    return s_decode_area && (const uint8_t*)p >= s_decode_area && (const uint8_t*)p < s_decode_area + s_decode_area_bytes;
}

void* mem_decode_realloc(void* p, size_t n) {
    if (!p) return mem_decode_alloc(n);
    // heap_caps_realloc 在要求的能力和原块所在的堆对不上时，会在要求的地方新申请再拷过去。
    // heap_caps_realloc allocates anew where asked and copies when the asked caps do not match the block's heap.
    void* q = heap_caps_realloc(p, n, in_decode_area(p) ? DECODE_CAPS : PSRAM_CAPS);
    if (!q) q = heap_caps_realloc(p, n, in_decode_area(p) ? PSRAM_CAPS : DECODE_CAPS);
    return q;
}

bool mem_decode_room(size_t n) {
    if (s_decode_ok && heap_caps_get_largest_free_block(DECODE_CAPS) >= n + 64) return true;
    return heap_caps_get_largest_free_block(PSRAM_CAPS) >= n + 256 * 1024;
}

void mem_pool_log(const char* why) {
    ESP_LOGI(TAG, "%s: frame area %s free %u largest %u; decode area %s free %u largest %u; psram free %u largest %u",
             why ? why : "?", s_frame_ok ? "on" : "off", (unsigned)heap_caps_get_free_size(FRAME_CAPS),
             (unsigned)heap_caps_get_largest_free_block(FRAME_CAPS), s_decode_ok ? "on" : "off",
             (unsigned)heap_caps_get_free_size(DECODE_CAPS), (unsigned)heap_caps_get_largest_free_block(DECODE_CAPS),
             (unsigned)heap_caps_get_free_size(PSRAM_CAPS), (unsigned)heap_caps_get_largest_free_block(PSRAM_CAPS));
}
