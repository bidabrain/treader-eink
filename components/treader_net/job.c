/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：后台联网任务：检查升级、下载升级包、校时。同一时间只跑一个。
 *
 * English: The background network job: upgrade check, upgrade download and time sync. One at a time.
 *
 * 冻结：不在主循环任务里做网络；状态用临界区保护，页面只读快照。
 * Frozen: no networking on the main loop task; status is guarded by a critical section and pages read snapshots.
 */

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "net_internal.h"
#include "tr_i18n.h"

#define TAG "tr_net_job"
// HTTPS 握手吃栈。/ TLS handshakes need stack.
#define TASK_STACK 14336
#define NET_TIMEOUT_MS 20000

typedef enum { OP_OTA_CHECK, OP_OTA_DOWNLOAD, OP_TIME } op_t;

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static tr_net_status_t s_status;
static volatile bool s_cancel;
static volatile bool s_busy;
static op_t s_op;
static tr_net_ota_info_t s_ota;   // 检查结果，也是下载目标 / Check result, also the download target
static bool s_ota_valid;
// 每启动一次任务加一；页面据此认出“这是不是我发起的那个任务”。/ Bumped per started job so a page can tell its own job.
static uint32_t s_seq;

/* ---- 状态 / Status ---- */

static void set_phase(tr_net_phase_t phase, const char* message) {
    portENTER_CRITICAL(&s_lock);
    s_status.phase = phase;
    if (message) tr_net_copy_utf8(s_status.message, sizeof(s_status.message), message);
    s_status.revision++;
    portEXIT_CRITICAL(&s_lock);
}

static void set_progress(int current, int total) {
    portENTER_CRITICAL(&s_lock);
    s_status.current = current;
    s_status.total = total;
    s_status.revision++;
    portEXIT_CRITICAL(&s_lock);
}

static void fail(esp_err_t err, const char* message) {
    portENTER_CRITICAL(&s_lock);
    s_status.error = err;
    portEXIT_CRITICAL(&s_lock);
    // 有具体原因就接在后面（截断按字符边界）。/ Append the specific cause when there is one (cut on a char boundary).
    const char* detail = tr_http_detail();
    if (message && detail[0] && err != ESP_ERR_INVALID_STATE) {
        char full[104];
        snprintf(full, sizeof(full), T("%.56s（%.36s）"), message, detail);
        set_phase(TR_NET_FAILED, full);
        return;
    }
    set_phase(TR_NET_FAILED, message);
}

void tr_net_get_status(tr_net_status_t* out) {
    portENTER_CRITICAL(&s_lock);
    *out = s_status;
    portEXIT_CRITICAL(&s_lock);
}

bool tr_net_busy(void) { return s_busy; }
void tr_net_cancel(void) { s_cancel = true; }

uint32_t tr_net_seq(void) {
    portENTER_CRITICAL(&s_lock);
    const uint32_t seq = s_seq;
    portEXIT_CRITICAL(&s_lock);
    return seq;
}

bool tr_net_stop(int timeout_ms) {
    if (s_busy) {
        s_cancel = true;
        for (int waited = 0; s_busy && waited < timeout_ms; waited += 50) vTaskDelay(pdMS_TO_TICKS(50));
    }
    // 任务做完还留着的 Wi-Fi 也一起断掉，锁屏浅睡前不能开着。/ Also drop Wi-Fi lingering after a job; it must not stay
    // up into light sleep.
    if (!s_busy) tr_net_idle_off();
    return !s_busy;
}

/* ---- 任务 / Task ---- */

static void job_task(void* arg) {
    (void)arg;
    tr_http_clear_detail();
    set_phase(TR_NET_CONNECTING, T("连接 Wi-Fi"));
    esp_err_t err = tr_net_up(NET_TIMEOUT_MS, &s_cancel);
    if (err != ESP_OK) {
        // 只有真的取消才用 ESP_ERR_INVALID_STATE，页面据此不提示；其余失败一律 ESP_FAIL 带原因。
        // Only a real cancel reports ESP_ERR_INVALID_STATE (pages stay quiet); other failures are ESP_FAIL with a cause.
        fail(s_cancel ? ESP_ERR_INVALID_STATE : err == ESP_ERR_NOT_FOUND ? ESP_ERR_NOT_FOUND : ESP_FAIL,
             s_cancel ? T("已取消") : err == ESP_ERR_NOT_FOUND ? T("未设置 Wi-Fi") : T("Wi-Fi 连接失败"));
        goto out;
    }
    switch (s_op) {
    case OP_OTA_CHECK: {
        set_phase(TR_NET_CHECKING, T("正在检查"));
        char msg[96] = "";
        tr_net_ota_info_t info;
        err = tr_net_ota_check(&info, &s_cancel, msg, sizeof(msg));
        if (err == ESP_OK) {
            portENTER_CRITICAL(&s_lock);
            s_ota = info;
            s_ota_valid = true;
            portEXIT_CRITICAL(&s_lock);
            set_phase(TR_NET_DONE, msg);
        } else {
            fail(err, s_cancel ? T("已取消") : msg);
        }
        break;
    }
    case OP_OTA_DOWNLOAD: {
        set_phase(TR_NET_DOWNLOADING, T("正在下载"));
        char msg[96] = "";
        tr_net_ota_info_t info;
        portENTER_CRITICAL(&s_lock);
        info = s_ota;
        portEXIT_CRITICAL(&s_lock);
        err = tr_net_ota_download(&info, &s_cancel, set_progress, msg, sizeof(msg));
        if (err == ESP_OK) set_phase(TR_NET_DONE, msg);
        else fail(s_cancel ? ESP_ERR_INVALID_STATE : err, msg);
        break;
    }
    case OP_TIME:
        set_phase(TR_NET_CHECKING, T("正在校时"));
        if (tr_net_sync_time(8000)) set_phase(TR_NET_DONE, T("已校时"));
        else fail(ESP_FAIL, T("校时失败，连不上时间服务器"));
        break;
    }
    // Wi-Fi 先留一会儿：紧接着的任务（检查完马上下载）不用重新连。/ Keep Wi-Fi a little: a job right after this one
    // (a download after a check) need not reconnect.
    tr_net_linger();
out:
    s_busy = false;
    vTaskDelete(NULL);
}

static esp_err_t start(op_t op) {
    tr_net_json_use_psram();
    portENTER_CRITICAL(&s_lock);
    if (s_busy) { portEXIT_CRITICAL(&s_lock); return ESP_ERR_INVALID_STATE; }
    s_busy = true;
    s_seq++;
    s_cancel = false;
    s_op = op;
    memset(&s_status, 0, sizeof(s_status));
    portEXIT_CRITICAL(&s_lock);
    if (xTaskCreate(job_task, "tr_net_job", TASK_STACK, NULL, 4, NULL) != pdPASS) {
        s_busy = false;
        ESP_LOGE(TAG, "task create failed");
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t tr_net_start_time(void) { return start(OP_TIME); }
esp_err_t tr_net_start_ota_check(void) { return start(OP_OTA_CHECK); }

bool tr_net_ota_info(tr_net_ota_info_t* out) {
    portENTER_CRITICAL(&s_lock);
    const bool ok = s_ota_valid;
    if (ok) *out = s_ota;
    portEXIT_CRITICAL(&s_lock);
    return ok;
}

esp_err_t tr_net_start_ota_download(const tr_net_ota_info_t* info) {
    if (!info) return ESP_ERR_INVALID_ARG;
    if (s_busy) return ESP_ERR_INVALID_STATE;
    portENTER_CRITICAL(&s_lock);
    s_ota = *info;
    s_ota.name[sizeof(s_ota.name) - 1] = 0;
    s_ota.url[sizeof(s_ota.url) - 1] = 0;
    s_ota.version[sizeof(s_ota.version) - 1] = 0;
    s_ota_valid = true;
    portEXIT_CRITICAL(&s_lock);
    return start(OP_OTA_DOWNLOAD);
}
