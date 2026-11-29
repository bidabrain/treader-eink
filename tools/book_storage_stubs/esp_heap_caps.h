/* SPDX-License-Identifier: Apache-2.0 */
// 主机替身：PSRAM 分配就是 malloc。/ Host stand-in: PSRAM allocation is malloc.
#pragma once
#include <stdlib.h>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define heap_caps_malloc(n, caps) ((void)(caps), malloc(n))
#define heap_caps_realloc(p, n, caps) ((void)(caps), realloc((p), (n)))
#define heap_caps_calloc(c, n, caps) ((void)(caps), calloc((c), (n)))
