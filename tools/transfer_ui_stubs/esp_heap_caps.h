/* 中文：配网界面测试替身：堆查询。
 * English: Provisioning UI test stand-in: heap queries. */
#pragma once
#include <stddef.h>
#include <stdint.h>
#define MALLOC_CAP_8BIT (1 << 2)
#define MALLOC_CAP_INTERNAL (1 << 11)
#define MALLOC_CAP_SPIRAM (1 << 10)
size_t heap_caps_get_free_size(uint32_t caps);
