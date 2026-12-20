/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 */

#include "tr_time.h"

#include <stdint.h>
#include <stdlib.h>
#include <sys/time.h>
#include <time.h>

#include "esp_log.h"
#include "settings.h"
#include "tr_board.h"
#include "treader_net.h"

#define TAG "tr_time"
#define VALID_AFTER 1735689600   // 2025-01-01
// NVS 里旧固件为验证器记的时钟漂移（trtime / drift）不再读写，也不擦掉。/ The clock drift that older firmware kept in
// NVS for the authenticator (trtime / drift) is no longer read, written or erased.

void tr_time_apply_settings(void) {
    setenv("TZ", app_settings_tz_posix(app_settings_tz()), 1);
    tzset();
    tr_net_set_sntp(app_settings_time_auto());
}

bool tr_time_valid(void) {
    return time(NULL) > VALID_AFTER;
}

// 板子上的 RTC（小纸 Pico 在 PMU 里）；没有 RTC 返回 ESP_ERR_INVALID_STATE。/ The board's RTC (in the PMU on Read
// Pico); ESP_ERR_INVALID_STATE without one.
static esp_err_t push_to_pmu(void) {
    return tr_board_rtc_set((int64_t)time(NULL));
}

esp_err_t tr_time_set_local(int year, int month, int day, int hour, int minute) {
    struct tm tm = {.tm_year = year - 1900, .tm_mon = month - 1, .tm_mday = day, .tm_hour = hour, .tm_min = minute,
                    .tm_isdst = -1};
    const time_t t = mktime(&tm);
    if (t <= VALID_AFTER) return ESP_ERR_INVALID_ARG;
    struct timeval tv = {.tv_sec = t};
    if (settimeofday(&tv, NULL) != 0) return ESP_FAIL;
    const esp_err_t err = push_to_pmu();
    ESP_LOGI(TAG, "time set by hand, PMU RTC: %s", esp_err_to_name(err));
    return ESP_OK;
}

void tr_time_restore(void) {
    tr_time_apply_settings();
    if (time(NULL) > VALID_AFTER || !(tr_board_caps() & TR_BOARD_CAP_RTC)) return;
    int64_t sec = 0;
    if (!tr_board_rtc_get(&sec) || sec < VALID_AFTER) return;
    struct timeval tv = {.tv_sec = (time_t)sec};
    settimeofday(&tv, NULL);
    ESP_LOGI(TAG, "restored from PMU RTC");
}

void tr_time_poll(void) {
    if (!tr_net_take_time_synced()) return;
    if (!(tr_board_caps() & TR_BOARD_CAP_RTC)) return;
    ESP_LOGI(TAG, "PMU RTC sync: %s", esp_err_to_name(push_to_pmu()));
}
