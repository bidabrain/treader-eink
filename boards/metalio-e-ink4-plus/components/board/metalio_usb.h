/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：板子内部：TF 卡交给 USB（metalio_sd.c）和 Type-C 模拟开关（metalio_usb.c）。
 *
 * English: Board internals: handing the TF card to USB (metalio_sd.c) and the Type-C analog switch (metalio_usb.c).
 */

#pragma once

#include <stdbool.h>

#include "esp_err.h"
#include "sd_protocol_types.h"

/// 把卡从文件系统拿下来、重新初始化成裸卡。之后只能重启恢复。/ Take the card off the filesystem and initialise it
/// again as a raw card. Only a restart recovers.
esp_err_t metalio_sd_take_for_usb(sdmmc_card_t** out);

/// Type-C 口接哪一套 USB：true = 串口 / JTAG（开机默认），false = U 盘。/ Which USB the Type-C port reaches: true =
/// Serial/JTAG (the boot default), false = the drive.
void metalio_usb_route_serial(bool serial);
