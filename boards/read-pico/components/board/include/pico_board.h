/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：只给小纸 Pico 自己的出厂和设备页（main/pico/）用：拿到开机时带起的芯片句柄。产品代码只用 tr_board.h。
 *
 * English: For Read Pico's own factory and device pages (main/pico/) only: the chip handles brought up at boot.
 * Product code uses tr_board.h only.
 */
#pragma once

#include "read_pico_init.h"

#ifdef __cplusplus
extern "C" {
#endif

/// 开机时 read_pico_init() 填好的句柄。/ The handles read_pico_init() filled in at boot.
const read_pico_handle_t* pico_board_hw(void);

#ifdef __cplusplus
}
#endif
