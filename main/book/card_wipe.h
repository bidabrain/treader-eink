/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 重置时清掉 TF 卡上设备自己写的数据，用户放进去的文件不碰。
 *
 * English: clears what the device itself wrote on the TF card during a reset; files the user put there stay.
 */
#pragma once

#include <stdbool.h>

/// 清 root（设备上是 /sdcard）下的 .treader、comics/.treader、treader/wifi、treader/opds、treader/fanqie；treader/ 空了也删。
/// 本来就没有的算成功；有删不掉的返回 false，再调一次会接着清。
/// Clears .treader, comics/.treader, treader/wifi, treader/opds and treader/fanqie under root (/sdcard on the device), and treader/
/// itself once empty. Missing ones count as done; false when something would not go, and another call carries on.
bool card_wipe_data(const char* root);
