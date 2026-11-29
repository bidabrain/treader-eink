/* SPDX-License-Identifier: Apache-2.0 */
// 主机替身：挂载代数由测试提供。/ Host stand-in: the test supplies the mount generation.
#pragma once
#include <stdint.h>
uint32_t read_pico_sd_generation(void);
