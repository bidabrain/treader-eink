/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 重置的登记和执行：先清卡上的数据，再清 NVS，最后擦登记。
 *
 * The reset request and its execution: the card data first, then NVS, and the request itself last.
 *
 * 冻结：NVS 里屏幕出厂 VCOM 的缓存、射频校准和工厂自检记录不清。登记的次数用完就取消，免得反复重启。
 * Frozen: the cached factory VCOM, the radio calibration and the factory self-test record stay in NVS. The request is
 * dropped after a few tries, so it can never loop restarts.
 */

#include "tr_reset.h"

#include <string.h>

#include "card_wipe.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "tr_board.h"

#define TAG "tr_reset"
#define NS "tr_reset"
#define KEY_TRIES "tries"
#define KEY_CARD "card"
#define TRIES 3
#define MOUNT_WAIT_MS 10000

static bool read_request(uint8_t* tries, uint64_t* capacity) {
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) return false;
    const bool ok = nvs_get_u8(h, KEY_TRIES, tries) == ESP_OK && nvs_get_u64(h, KEY_CARD, capacity) == ESP_OK;
    nvs_close(h);
    return ok;
}

static esp_err_t write_request(uint8_t tries, uint64_t capacity) {
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_set_u64(h, KEY_CARD, capacity);
    if (err == ESP_OK) err = nvs_set_u8(h, KEY_TRIES, tries);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

static esp_err_t erase_namespace(const char* ns) {
    nvs_handle_t h;
    esp_err_t err = nvs_open(ns, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_erase_all(h);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

static bool kept(const char* ns) {
    static const char* const KEEP[] = {NS, "metalio_vcom", "pmu_st", "phy"};
    for (size_t i = 0; i < sizeof(KEEP) / sizeof(KEEP[0]); i++)
        if (!strcmp(ns, KEEP[i])) return true;
    return false;
}

// 一次擦一个不在保留名单里的命名空间，擦到找不到为止。/ Erase one namespace outside the keep list at a time until none is
// left.
static bool erase_settings(void) {
    for (int guard = 0; guard < 64; guard++) {
        char ns[NVS_NS_NAME_MAX_SIZE] = "";
        nvs_iterator_t it = NULL;
        esp_err_t err = nvs_entry_find(NVS_DEFAULT_PART_NAME, NULL, NVS_TYPE_ANY, &it);
        while (err == ESP_OK) {
            nvs_entry_info_t info;
            if (nvs_entry_info(it, &info) == ESP_OK && !kept(info.namespace_name)) {
                strlcpy(ns, info.namespace_name, sizeof(ns));
                break;
            }
            err = nvs_entry_next(&it);
        }
        nvs_release_iterator(it);
        if (!ns[0]) return err == ESP_ERR_NVS_NOT_FOUND;
        if (erase_namespace(ns) != ESP_OK) return false;
        ESP_LOGI(TAG, "cleared settings \"%s\"", ns);
    }
    return false;
}

esp_err_t tr_reset_request(uint64_t capacity) { return write_request(TRIES, capacity); }

bool tr_reset_pending(void) {
    uint8_t tries;
    uint64_t capacity;
    return read_request(&tries, &capacity);
}

static bool card_ready(uint64_t capacity) {
    tr_sd_info_t info = {0};
    for (int waited = 0;; waited += 50) {
        const esp_err_t err = tr_board_sd_get_info(&info);
        if (err == ESP_OK && info.mounted) return info.capacity_bytes == capacity;
        if (waited >= MOUNT_WAIT_MS) return false;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

bool tr_reset_run(void) {
    uint8_t tries = 0;
    uint64_t capacity = 0;
    if (!read_request(&tries, &capacity)) return false;
    bool ok = tries > 0 && write_request((uint8_t)(tries - 1), capacity) == ESP_OK && card_ready(capacity);
    if (!ok) ESP_LOGW(TAG, "cancelled: no tries left, or the card is missing or different");
    if (ok && !card_wipe_data("/sdcard")) {
        ESP_LOGE(TAG, "some card data would not go");
        ok = false;
    }
    if (ok && !erase_settings()) {
        ESP_LOGE(TAG, "settings not fully cleared");
        ok = false;
    }
    // 登记最后擦：前面断电的话下次开机接着做。/ The request goes last: after a power cut above, the next boot carries on.
    if (erase_namespace(NS) != ESP_OK) ESP_LOGE(TAG, "request not cleared");
    ESP_LOGI(TAG, "reset %s", ok ? "done" : "not done");
    return ok;
}
