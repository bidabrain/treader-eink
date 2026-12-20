/* SPDX-License-Identifier: Apache-2.0
 * 联网状态替身：后台不联网。/ Network status shim: nothing runs in the background.
 */
#pragma once
#include <stdbool.h>
static inline bool tr_net_busy(void) { return false; }
