/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 * 编码手机可识别的WiFi二维码，缓存后纯绘制。/ Encode phone-compatible WiFi QR codes and cache for pure drawing.
 * 冻结：使用标准QR而非Data Matrix；不向日志输出载荷。/ Frozen: use standard QR, not Data Matrix; never log payloads.
 */
#include "ui_wifi_qr.h"
#include <string.h>
#include "qrcode.h"
#include "esp_log.h"

#ifdef TREADER_FANQIE
// 番茄登录的地址有 480 个字符左右，要 17 版（85 格）；18 版放 718 字节。/ Fanqie's login address is about 480 characters and
// needs version 17 (85 modules); version 18 holds 718 bytes.
#define QR_SIDE_MAX 89
#define QR_VERSION_MAX 18
#define QR_LINK_MAX 700
#else
#define QR_SIDE_MAX 57
#define QR_VERSION_MAX 10
#define QR_LINK_MAX 120
#endif
static uint8_t s_modules[(QR_SIDE_MAX * QR_SIDE_MAX + 7) / 8];
static int s_side;

void ui_wifi_qr_clear(void) {
    s_side = 0;
    memset(s_modules, 0, sizeof(s_modules));
}

static void cache_qr(esp_qrcode_handle_t qr) {
    int side = esp_qrcode_get_size(qr);
    if (side > QR_SIDE_MAX) return;
    s_side = side;
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x) {
            int bit = y * side + x;
            if (esp_qrcode_get_module(qr, x, y)) s_modules[bit / 8] |= 1u << (bit % 8);
        }
}

static char* escape_field(char* out, const char* in) {
    while (*in) {
        if (strchr("\\;,:\"", *in)) *out++ = '\\';
        *out++ = *in++;
    }
    return out;
}

static bool prepare_payload(const char* payload) {
    esp_qrcode_config_t cfg = ESP_QRCODE_CONFIG_DEFAULT();
    // 长链接才用更大的码（默认的 10 版放 271 字节）。/ Only long links need a larger code (the default version 10 holds 271
    // bytes).
    if (strlen(payload) > 270) cfg.max_qrcode_version = QR_VERSION_MAX;
    cfg.display_func = cache_qr;
    // 组件默认会打印载荷；编码期间保留错误日志，不输出连接口令。
    // The component logs payloads by default; retain errors without printing the connection password.
    esp_log_level_t previous = esp_log_level_get("QRCODE");
    esp_log_level_set("QRCODE", ESP_LOG_WARN);
    esp_err_t err = esp_qrcode_generate(&cfg, payload);
    esp_log_level_set("QRCODE", previous);
    if (err != ESP_OK) ui_wifi_qr_clear();
    return err == ESP_OK && s_side != 0;
}

bool ui_wifi_qr_prepare(const char* ssid, const char* password) {
    ui_wifi_qr_clear();
    if (!ssid || !password || !*ssid || strlen(ssid) > 32 || strlen(password) > 64) return false;
    char payload[224];
    strcpy(payload, "WIFI:T:WPA;S:");
    char* end = escape_field(payload + strlen(payload), ssid);
    memcpy(end, ";P:", 3); end += 3;
    end = escape_field(end, password);
    memcpy(end, ";;", 3);
    bool ok = prepare_payload(payload);
    volatile char* clear = payload;
    for (size_t i = 0; i < sizeof(payload); ++i) clear[i] = 0;
    return ok;
}

bool ui_wifi_qr_prepare_url(const char* url) {
    ui_wifi_qr_clear();
    if (!url || strncmp(url, "http://", 7)) return false;
    const char* p = url + 7;
    for (int i = 0; i < 4; ++i) {
        unsigned value = 0, digits = 0;
        while (*p >= '0' && *p <= '9') {
            if (++digits > 3) return false;
            value = value * 10 + (unsigned)(*p++ - '0');
        }
        if (!digits || value > 255) return false;
        if (i < 3 && *p++ != '.') return false;
    }
    if (*p == '/') ++p;
    if (*p) return false;
    return prepare_payload(url);
}

bool ui_wifi_qr_prepare_link(const char* url) {
    ui_wifi_qr_clear();
    if (!url || strncmp(url, "https://", 8) || strlen(url) > QR_LINK_MAX) return false;
    return prepare_payload(url);
}

void ui_wifi_qr_draw(uint8_t* fb, EpdRect area) {
    epd_fill_rect(area, 0xff, fb);
    if (!s_side) return;
    int width = area.width < area.height ? area.width : area.height;
    int scale = width / (s_side + 8);
    if (scale < 1) return;
    int x0 = area.x + (area.width - s_side * scale) / 2;
    int y0 = area.y + (area.height - s_side * scale) / 2;
    for (int y = 0; y < s_side; ++y)
        for (int x = 0; x < s_side; ++x) {
            int bit = y * s_side + x;
            if (s_modules[bit / 8] & (1u << (bit % 8)))
                epd_fill_rect((EpdRect){x0 + x * scale, y0 + y * scale, scale, scale}, 0, fb);
        }
}
