/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：Metalio 浅睡等待：电源键和拿起两个来源共用 GPIO2，读清后才睡。照搬 TreaderOS。
 *
 * English: Metalio light-sleep wait: the power key and pickup share GPIO2 and are read and cleared before sleeping. Taken
 * from TreaderOS.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef struct {
    void* context;
    // 两个中断源都读完再清；idle 表示清完后共用线是高的。
    // Read both interrupt sources before clearing them; idle means shared line high after acknowledgement.
    bool (*read)(void*, bool* power, bool* motion, bool* idle);
    bool (*sleep)(void*);
    void (*delay)(void*, unsigned ms);
} metalio_sleep_io_t;
typedef enum { METALIO_SLEEP_ERROR=-1, METALIO_WAKE_KEY=0, METALIO_WAKE_PICKUP=1 } metalio_wake_t;
metalio_wake_t metalio_sleep_wait(const metalio_sleep_io_t* io, bool pickup);

typedef struct {
    void* context;
    bool (*read)(void*, uint16_t* input);
    int64_t (*now_ms)(void*);
    void (*delay)(void*, unsigned ms);
} metalio_lock_io_t;
// 准备失败仍保持锁屏，只接受新的完整电源键短按。/ Failed preparation remains locked until a fresh short power press.
void metalio_sleep_poll_key(const metalio_lock_io_t* io);
