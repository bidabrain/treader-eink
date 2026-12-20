/* SPDX-License-Identifier: Apache-2.0
 * 测试日志替身。/ Test logging shim.
 */
#pragma once
#define ESP_LOGI(tag, ...) ((void)(tag))
// 参数照样求值，免得只在日志里用的变量被当成没用。/ Arguments are still evaluated so variables used only in logs
// count as used.
static inline void esp_log_args(int unused, ...) { (void)unused; }
#define ESP_LOGW(tag, ...) ((void)(tag), esp_log_args(0, __VA_ARGS__))
