/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：metalio_vcom.h 的实现。应答解析照搬 TreaderOS 的 metalio_vcom.c 和 metalio_audio.c（槽 470 的格式见
 * CloudZao/Metalio-E-INK4-Plus @2742932 的 tools/vcom/README_zn.md），串口任务照 metalio_sound.c 的开机流程：等模块
 * 上电 700 ms、切模式（最多两次）、读标定、写缓存。读完关串口、把脚停成输入。
 *
 * English: Implementation of metalio_vcom.h. Reply parsing is taken from TreaderOS metalio_vcom.c and metalio_audio.c
 * (slot 470's format: tools/vcom/README_zn.md in CloudZao/Metalio-E-INK4-Plus @2742932); the UART task follows the
 * boot flow of metalio_sound.c: 700 ms for the module to power up, set the mode (twice at most), read the calibration,
 * store the cache. Afterwards the UART is closed and its pins parked as inputs.
 */
#include "metalio_vcom.h"

#include <string.h>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "metalio_vcom_cache.h"

static const char* TAG = "metalio_vcom";

#define VCOM_UART UART_NUM_1
#define VCOM_TX GPIO_NUM_39
#define VCOM_RX GPIO_NUM_38

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static unsigned s_factory;

/* ---- 应答解析 / Reply parsing ---- */

// 只认完整、一模一样的整行；过长或带二进制的行丢掉。/ Only complete, exact lines count; overlong or binary lines are
// dropped.
typedef struct { char line[128]; size_t used; bool overflow; } reply_t;
static int reply_bytes(reply_t* r, const char* data, int size, bool expect_mode) {
    int result = 0;
    for (int i = 0; i < size; i++) {
        const unsigned char c = (unsigned char)data[i];
        if (c == '\r' || c == '\n') {
            r->line[r->used] = 0;
            if (!r->overflow) {
                char* line = r->line;
                while (*line == ' ') line++;
                size_t n = strlen(line);
                while (n && line[n - 1] == ' ') line[--n] = 0;
                if (strstr(line, "ERROR") || strstr(line, "FAIL")) result = -1;
                if (expect_mode && result >= 0 && strcmp(line, "SET MODE 1") == 0) result = 1;
            }
            r->used = 0;
            r->overflow = false;
        } else if (c < 32 || c >= 127 || r->used + 1 >= sizeof(r->line)) {
            r->overflow = true;
        } else if (!r->overflow) {
            r->line[r->used++] = (char)c;
        }
    }
    return result;
}

bool metalio_vcom_mode(const metalio_vcom_io_t* io) {
    char data[64];
    reply_t reply = {0};
    if (!io->send(io->ctx, "AT+RX=2\r\n")) return false;
    io->delay(io->ctx, 700);
    // 先看有没有报错，旧的应答不算数；串口一直有数据也有上限。/ Check for errors, never accept an old
    // acknowledgement, and bound a flooded UART.
    for (int i = 0; i < 8; i++) {
        const int n = io->read(io->ctx, data, sizeof(data), 0);
        if (n < 0 || reply_bytes(&reply, data, n, false) < 0) return false;
        if (!n) break;
        if (i == 7) return false;
    }
    // 旧的半截行的尾巴不能在解析器重置后变成新的应答。/ A delayed suffix of an old partial line must never become a
    // new acknowledgement after the parser resets.
    if (reply.used || reply.overflow) return false;
    memset(&reply, 0, sizeof(reply));
    if (!io->send(io->ctx, "AT+MODE=1\r\n")) return false;
    const int64_t deadline = io->now(io->ctx) + 1000;
    while (io->now(io->ctx) < deadline) {
        const int64_t left = deadline - io->now(io->ctx);
        if (left <= 0) break;
        const int n = io->read(io->ctx, data, sizeof(data), (unsigned)(left < 20 ? left : 20));
        if (n < 0 || io->now(io->ctx) > deadline) return false;
        const int result = reply_bytes(&reply, data, n, true);
        if (result) return result > 0;
    }
    return false;
}

typedef struct { char line[160]; size_t used; bool invalid, received; } vcom_reply_t;

static bool vcom_value(const char* line, unsigned* mv) {
    const char prefix[] = "AT+RDATA=470,V1|-";
    if (strncmp(line, prefix, sizeof(prefix) - 1)) return false;
    const char* p = line + sizeof(prefix) - 1;
    if (strlen(p) < 6) return false;
    unsigned value = 0;
    for (unsigned i = 0; i < 4; i++) {
        if (p[i] < '0' || p[i] > '9') return false;
        value = value * 10 + (unsigned)(p[i] - '0');
    }
    if (p[4] != '|' || value < 1000 || value > 3000 || value % 10) return false;
    const char* id = p + 5;
    const size_t n = strlen(id);
    if (!n || n > 79) return false;
    for (size_t i = 0; i < n; i++) {
        const char c = id[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_'))
            return false;
    }
    *mv = value;
    return true;
}

// 0 没有新值，1 拿到一个值，-1 应答不干净。调用方等串口安静下来再定，跨分片的错误和重复都算失败。/ 0: no new value,
// 1: a value staged, -1: a dirty response. The caller waits for a quiet boundary, so errors and duplicates across UART
// fragments fail.
static int vcom_bytes(vcom_reply_t* r, const char* data, int n, unsigned* mv, bool accept) {
    int result = 0;
    for (int i = 0; i < n; i++) {
        const unsigned char c = (unsigned char)data[i];
        if (c == '\r' || c == '\n') {
            r->line[r->used] = 0;
            if (r->invalid) return -1;
            if (accept) {
                if (!strcmp(r->line, "ERROR") || !strcmp(r->line, "FAIL")) return -1;
                if (!strncmp(r->line, "AT+RDATA=470,", 13)) {
                    unsigned value;
                    if (r->received || !vcom_value(r->line, &value)) return -1;
                    r->received = true;
                    *mv = value;
                    result = 1;
                }
            }
            r->used = 0;
            r->invalid = false;
        } else if (c < 32 || c >= 127 || r->used + 1 >= sizeof(r->line)) {
            r->invalid = true;
        } else if (!r->invalid) {
            r->line[r->used++] = (char)c;
        }
    }
    return result;
}

bool metalio_vcom_read(const metalio_vcom_io_t* io, unsigned* mv) {
    if (!io || !mv) return false;
    char data[64];
    vcom_reply_t reply = {0};
    unsigned value = 0;
    // 先把旧的整行读掉，但旧半截应答的尾巴不能当成新记录；串口一直有数据也有上限。/ Drain old complete lines, but
    // never turn a delayed suffix of a stale partial response into a fresh record; bound unsolicited traffic.
    for (unsigned i = 0; i < 8; i++) {
        const int n = io->read(io->ctx, data, sizeof(data), 0);
        if (n < 0 || n > (int)sizeof(data) || vcom_bytes(&reply, data, n, &value, false) < 0) return false;
        if (!n) break;
        if (i == 7) return false;
    }
    if (reply.used || reply.invalid) return false;
    if (!io->send(io->ctx, "AT+RDATA=470\r\n")) return false;
    const int64_t deadline = io->now(io->ctx) + 1800;
    int64_t quiet_until = 0;
    for (unsigned bytes = 0; bytes < 4096;) {
        const int64_t left = deadline - io->now(io->ctx);
        if (left <= 0) return false;
        const int n = io->read(io->ctx, data, sizeof(data), (unsigned)(left < 20 ? left : 20));
        if (n < 0 || n > (int)sizeof(data) || io->now(io->ctx) > deadline) return false;
        bytes += (unsigned)n;
        const int result = vcom_bytes(&reply, data, n, &value, true);
        if (result < 0) return false;
        if (n > 0) quiet_until = io->now(io->ctx) + 20;
        if (!n && reply.received && io->now(io->ctx) >= quiet_until) {
            if (reply.used || reply.invalid) return false;
            *mv = value;
            return true;
        }
    }
    return false;
}

/* ---- 串口任务 / UART task ---- */

static bool uart_send(void* ctx, const char* text) {
    (void)ctx;
    const size_t n = strlen(text);
    return uart_write_bytes(VCOM_UART, text, n) == (int)n &&
           uart_wait_tx_done(VCOM_UART, pdMS_TO_TICKS(100)) == ESP_OK;
}

// IDF 的超时对每个分片重新算：只等第一个字节，其余不等直接读走。/ IDF applies the timeout per fragment: wait for one
// byte only and drain the rest without waiting.
static int uart_recv(void* ctx, char* data, size_t n, unsigned timeout_ms) {
    (void)ctx;
    const int first = uart_read_bytes(VCOM_UART, data, 1, pdMS_TO_TICKS(timeout_ms));
    if (first <= 0) return first;
    size_t available = 0;
    if (uart_get_buffered_data_len(VCOM_UART, &available) != ESP_OK) return -1;
    if (available > n - 1) available = n - 1;
    const int more = available ? uart_read_bytes(VCOM_UART, data + 1, available, 0) : 0;
    return more < 0 ? -1 : first + more;
}

static void uart_delay(void* ctx, unsigned ms) {
    (void)ctx;
    vTaskDelay(pdMS_TO_TICKS(ms));
}

static int64_t uart_now(void* ctx) {
    (void)ctx;
    return esp_timer_get_time() / 1000;
}

static void park_pins(void) {
    const gpio_num_t pins[] = {VCOM_TX, VCOM_RX};
    for (unsigned i = 0; i < 2; i++) {
        gpio_reset_pin(pins[i]);
        gpio_set_direction(pins[i], GPIO_MODE_INPUT);
        gpio_set_pull_mode(pins[i], pins[i] == VCOM_TX ? GPIO_PULLUP_ONLY : GPIO_FLOATING);
    }
}

static void vcom_task(void* arg) {
    (void)arg;
    const metalio_vcom_io_t io = {NULL, uart_send, uart_recv, uart_delay, uart_now};
    // 等共用电源轨稳下来。/ Let the shared rail settle.
    vTaskDelay(pdMS_TO_TICKS(700));
    bool mode = false, read = false;
    for (int attempt = 0; attempt < 2 && !read; attempt++) {
        uart_flush_input(VCOM_UART);
        mode = metalio_vcom_mode(&io);
        unsigned mv = 0;
        // 标定和模式应答无关，没切成也试着读。/ The calibration does not depend on the mode acknowledgement; read anyway.
        read = metalio_vcom_read(&io, &mv);
        if (read) {
            portENTER_CRITICAL(&s_lock);
            s_factory = mv;
            portEXIT_CRITICAL(&s_lock);
            (void)metalio_vcom_cache_store(mv);
            ESP_LOGI(TAG, "factory VCOM: -%u mV (validated record)", mv);
        } else if (attempt == 0) {
            vTaskDelay(pdMS_TO_TICKS(3000));
        }
    }
    if (!read) ESP_LOGW(TAG, "factory VCOM unavailable (mode %d); cached/default retained", mode);
    uart_driver_delete(VCOM_UART);
    park_pins();
    vTaskDeleteWithCaps(NULL);
}

unsigned metalio_vcom_load(void) {
    const unsigned value = metalio_vcom_cache_load();
    portENTER_CRITICAL(&s_lock);
    s_factory = value;
    portEXIT_CRITICAL(&s_lock);
    return value;
}

void metalio_vcom_start(void) {
    const uart_config_t config = {.baud_rate = 115200, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
                                  .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
                                  .source_clk = UART_SCLK_DEFAULT};
    esp_err_t err = uart_param_config(VCOM_UART, &config);
    if (err == ESP_OK) err = uart_set_pin(VCOM_UART, VCOM_TX, VCOM_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    if (err == ESP_OK) err = uart_driver_install(VCOM_UART, 1024, 0, 0, NULL, 0);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "UART: %s", esp_err_to_name(err));
        park_pins();
        return;
    }
    // 写 NVS 要片内栈。/ Writing NVS needs an internal stack.
    if (xTaskCreateWithCaps(vcom_task, "metalio_vcom", 4096, NULL, tskIDLE_PRIORITY + 3, NULL,
                            MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) != pdPASS) {
        uart_driver_delete(VCOM_UART);
        park_pins();
    }
}

bool metalio_vcom_factory(unsigned* mv) {
    portENTER_CRITICAL(&s_lock);
    const unsigned value = s_factory;
    portEXIT_CRITICAL(&s_lock);
    if (value && mv) *mv = value;
    return value != 0;
}
