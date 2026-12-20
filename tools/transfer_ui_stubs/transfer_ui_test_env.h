/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：配网界面的宿主依赖替身。页面用到的头文件都是固件的真头文件（本目录里的同名文件只是转过去），这里只给出
 * 实现：排版函数按真实算法算位置但不画，联网、存储、Wi-Fi 列表用可控的测试状态代替。
 *
 * English: Host dependency substitutes for the provisioning UI. Every header the page uses is the firmware's real
 * header (same-named files in this directory only forward to it); this file supplies the implementations: layout
 * helpers compute positions as the real ones do but draw nothing, and networking, storage and the Wi-Fi list are
 * replaced by controllable test state.
 *
 * 冻结：仅供测试，不访问网络。/ Frozen: tests only; no network access.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "book_progress.h"
#include "book_store.h"
#include "display.h"
#include "esp_heap_caps.h"
#include "read_pico_transfer.h"
#include "tr_board.h"
#include "tr_i18n.h"
#include "tr_nav.h"
#include "tr_ui.h"
#include "tr_wifi.h"
#include "treader_net.h"
#include "ttf_font.h"
#include "ui_kit.h"
#include "ui_wifi_qr.h"

/* ---- 测试状态 / Test state ---- */

static read_pico_transfer_status_t test_status;
static bool test_busy;
static int test_stop_count;
static bool test_font_suspended;
static int test_store_changes;
// 当前网络（NVS 或本次开机的临时网络）。/ The current network (NVS or this boot's temporary one).
static bool test_configured = true;
static char test_current_ssid[33] = "saved";
// 扫描结果：test_scan_count 个，第 0 个是中文名。/ Scan results: test_scan_count of them, the first with a Chinese name.
static int test_scan_error;
static size_t test_scan_count = 8;
// 保存的网络列表和它的操作记录。/ The saved-network list and a record of operations on it.
static tr_wifi_item_t test_known[TR_WIFI_LIST_MAX];
static int test_known_count;
static int test_forget_count, test_forget_error;
static int test_use_once_count, test_use_once_error, test_commit_count, test_take_count;
static char test_used_ssid[33], test_used_pass[65], test_committed_ssid[33];
// 二维码编码记录。/ QR encoding record.
static int test_qr_encodes;
static bool test_qr_failure;
static char test_qr_payload[128];

/* ---- ESP-IDF ---- */

const char* esp_err_to_name(esp_err_t err) { (void)err; return "error"; }
size_t heap_caps_get_free_size(uint32_t caps) { (void)caps; return 1000000; }

/* ---- 屏幕和排版：按真实算法算位置，不画 / Panel and layout: real geometry, no drawing ---- */

int ui_scale_pct = 100;
void ui_set_scale(int pct) { ui_scale_pct = pct == 115 || pct == 130 || pct == 145 ? pct : 100; }
int epd_rotated_display_width(void) { return UI_LOCK_WIDTH; }
int epd_rotated_display_height(void) { return UI_LOCK_HEIGHT; }
void epd_fill_rect(EpdRect r, uint8_t c, uint8_t* fb) { (void)r; (void)c; (void)fb; }
void epd_draw_rect(EpdRect r, uint8_t c, uint8_t* fb) { (void)r; (void)c; (void)fb; }
void epd_draw_pixel(int x, int y, uint8_t c, uint8_t* fb) { (void)x; (void)y; (void)c; (void)fb; }
int ui_content_right(void) { return epd_rotated_display_width() - UI_MARGIN; }
int ui_content_width(void) { return epd_rotated_display_width() - 2 * UI_MARGIN; }
EpdRect ui_row_rect(int col, int cols, int y0, int h) {
    const int w = (ui_content_width() - (cols - 1) * UI_GAP) / cols;
    return (EpdRect){UI_MARGIN + col * (w + UI_GAP), y0, w, h};
}
bool ui_rect_hit(EpdRect r, uint16_t x, uint16_t y) {
    return (int)x >= r.x && (int)x < r.x + r.width && (int)y >= r.y && (int)y < r.y + r.height;
}
EpdRect ui_rect_union(EpdRect a, EpdRect b) {
    if (a.width <= 0 || a.height <= 0) return b;
    if (b.width <= 0 || b.height <= 0) return a;
    const int x0 = a.x < b.x ? a.x : b.x, y0 = a.y < b.y ? a.y : b.y;
    const int x1 = a.x + a.width > b.x + b.width ? a.x + a.width : b.x + b.width;
    const int y1 = a.y + a.height > b.y + b.height ? a.y + a.height : b.y + b.height;
    return (EpdRect){x0, y0, x1 - x0, y1 - y0};
}
EpdRect ui_inset_rect(EpdRect r, int d) { return (EpdRect){r.x + d, r.y + d, r.width - 2 * d, r.height - 2 * d}; }
void ui_clear_page(uint8_t* fb) { (void)fb; }
void ui_clear_rect_fast(uint8_t* fb, EpdRect r) { (void)fb; (void)r; }
void ui_text(uint8_t* fb, int x, int y, int px, const char* s, enum EpdFontFlags a, bool inv) {
    (void)fb; (void)x; (void)y; (void)px; (void)s; (void)a; (void)inv;
}
void ui_text_vc(uint8_t* fb, int x, int cy, int px, const char* s, enum EpdFontFlags a, bool inv) {
    (void)fb; (void)x; (void)cy; (void)px; (void)s; (void)a; (void)inv;
}
// 字宽按每字节半个字号估，够让截断和缩字号的循环走到。/ Width as half the size per byte, enough to drive the cut and
// shrink loops.
int ttf_text_width_px(int px, const char* s) { return (int)strlen(s) * px / 2; }
esp_err_t ttf_font_suspend_sd(bool suspend) { test_font_suspended = suspend; return ESP_OK; }

void tr_status_bar(uint8_t* fb) { (void)fb; }
void tr_header(uint8_t* fb, const char* crumb, const char* title) { (void)fb; (void)crumb; (void)title; }
void tr_tab_bar(uint8_t* fb, tr_tab_t active) { (void)fb; (void)active; }
int tr_tab_hit(uint16_t x, uint16_t y) {
    if (y < TR_TABS_Y || y >= TR_H || x >= TR_W) return -1;
    return x * TR_TAB_MAX / TR_W;
}
void tr_text(uint8_t* fb, int x, int y, int px, const char* s, enum EpdFontFlags a, bool bold) {
    (void)fb; (void)x; (void)y; (void)px; (void)s; (void)a; (void)bold;
}
void tr_text_dim(uint8_t* fb, int x, int y, int px, const char* s, enum EpdFontFlags a) {
    (void)fb; (void)x; (void)y; (void)px; (void)s; (void)a;
}
void tr_fit(char* text, int px, int max_w) {
    while (*text && ttf_text_width_px(px, text) > max_w) text[strlen(text) - 1] = 0;
}
int tr_message(uint8_t* fb, int x, int y1, int y2, int w, int px, const char* s, enum EpdFontFlags a, bool bold) {
    (void)fb; (void)x; (void)y2; (void)w; (void)px; (void)s; (void)a; (void)bold;
    return y1;
}
int tr_wrap(uint8_t* fb, int x, int y, int w, int px, int lh, const char* s, int max_lines) {
    (void)fb; (void)x; (void)w; (void)px; (void)lh; (void)s; (void)max_lines;
    return y;
}
void tr_item(uint8_t* fb, int y, int h, const char* l, const char* v, int right, bool bold, bool dim) {
    (void)fb; (void)y; (void)h; (void)l; (void)v; (void)right; (void)bold; (void)dim;
}
int tr_band(uint8_t* fb, int h) { (void)fb; return h / 4; }
void tr_buttons(uint8_t* fb, int y, const char* const* labels, const bool* filled, int n) {
    (void)fb; (void)y; (void)labels; (void)filled; (void)n;
}
void tr_pill(uint8_t* fb, EpdRect r, const char* label, bool filled, int px) {
    (void)fb; (void)r; (void)label; (void)filled; (void)px;
}
void tr_segment(uint8_t* fb, EpdRect r, const char* const* labels, int n, int active) {
    (void)fb; (void)r; (void)labels; (void)n; (void)active;
}
void tr_pager(uint8_t* fb, int y, int page, int pages) { (void)fb; (void)y; (void)page; (void)pages; }
// 界面文字不翻译，测试比的是中文原文。/ UI text stays untranslated; the test compares the Chinese source.
const char* tr_tr(const char* zh) { return zh; }
const app_desc_t* tr_nav_tab_app(int tab) { (void)tab; return NULL; }

/* ---- 刷屏 / Presenting ---- */

static const EpdWaveform test_waveform, test_follow_waveform;
const EpdWaveform* tr_board_waveform(void) { return &test_waveform; }
const EpdWaveform* tr_board_follow_waveform(void) { return &test_follow_waveform; }
void display_set_bulk_io(bool active) { (void)active; }
enum EpdDrawError update_display_area_with(EpdiyHighlevelState* hl, const EpdWaveform* w, enum EpdDrawMode m, EpdRect a) {
    (void)hl; (void)w; (void)m; (void)a;
    return EPD_DRAW_SUCCESS;
}
enum EpdDrawError update_display_white(EpdiyHighlevelState* hl) { (void)hl; return EPD_DRAW_SUCCESS; }
enum EpdDrawError update_display_full(EpdiyHighlevelState* hl) { (void)hl; return EPD_DRAW_SUCCESS; }
void guard_draw_result(EpdiyHighlevelState* hl, enum EpdDrawError e) { (void)hl; (void)e; }

/* ---- 存储 / Storage ---- */

uint64_t book_store_upload_free_bytes(const book_store_root_t* r) { (void)r; return 1000000; }
uint64_t book_store_upload_reserve(const book_store_root_t* r) { (void)r; return 0; }
esp_err_t book_store_upload_root(book_store_root_t* r) { strcpy(r->path, "/flash/books"); return ESP_OK; }
size_t book_store_file_limit(const book_store_root_t* r) { (void)r; return 1000000; }
void book_store_notify_changed(void) { ++test_store_changes; }
esp_err_t book_progress_forget(const char* path) { (void)path; return ESP_OK; }

/* ---- 传书服务 / Transfer service ---- */

bool read_pico_transfer_try_stop_if_idle(void) { return !test_busy; }
void read_pico_transfer_stop(void) { ++test_stop_count; }
void read_pico_transfer_get_status(read_pico_transfer_status_t* s) { *s = test_status; }
void read_pico_transfer_service_poll(void) {}
esp_err_t read_pico_transfer_get_current_wifi(char ssid[33], bool* configured, bool* session) {
    snprintf(ssid, 33, "%s", test_configured ? test_current_ssid : "");
    *configured = test_configured;
    if (session) *session = false;
    return ESP_OK;
}
// 开传书前字体须已暂停，文件变更回调要能用。/ Fonts must be suspended before transfer starts, and the file-change
// callback must work.
esp_err_t read_pico_transfer_start(const read_pico_transfer_cfg_t* c) {
    if (!test_font_suspended || !c->file_changed_cb || c->file_changed_cb("/flash/books/test.txt")) return ESP_FAIL;
    return ESP_OK;
}
esp_err_t read_pico_transfer_scan_wifi(read_pico_transfer_network_t out[READ_PICO_TRANSFER_SCAN_MAX], size_t* count) {
    *count = test_scan_error ? 0 : test_scan_count;
    for (size_t i = 0; i < *count; i++) {
        out[i] = (read_pico_transfer_network_t){.supported = true, .requires_password = true, .rssi = -40 - (int)i};
        snprintf(out[i].ssid, 33, "network%u", (unsigned)i);
    }
    if (*count) snprintf(out[0].ssid, 33, "中文家庭网络");
    return test_scan_error;
}

/* ---- 保存的 Wi-Fi 和联网 / Saved Wi-Fi and networking ---- */

int tr_wifi_list(tr_wifi_item_t* out, int max) {
    const int n = test_known_count < max ? test_known_count : max;
    memcpy(out, test_known, (size_t)n * sizeof(out[0]));
    return n;
}
bool tr_wifi_card_ok(void) { return true; }
bool tr_wifi_take(const char* ssid, char pass[65]) {
    ++test_take_count;
    for (int i = 0; i < test_known_count; i++)
        if (!strcmp(test_known[i].ssid, ssid)) { snprintf(pass, 65, "known-pass"); return true; }
    return false;
}
esp_err_t tr_wifi_use_once(const char* ssid, const char* pass) {
    ++test_use_once_count;
    snprintf(test_used_ssid, sizeof(test_used_ssid), "%s", ssid ? ssid : "");
    snprintf(test_used_pass, sizeof(test_used_pass), "%s", pass ? pass : "");
    return test_use_once_error;
}
esp_err_t tr_wifi_commit(const char* ssid, const char* pass) {
    (void)pass;
    ++test_commit_count;
    snprintf(test_committed_ssid, sizeof(test_committed_ssid), "%s", ssid);
    return ESP_OK;
}
esp_err_t tr_wifi_forget(const char* ssid) {
    ++test_forget_count;
    if (test_forget_error) return test_forget_error;
    for (int i = 0; i < test_known_count; i++) {
        if (strcmp(test_known[i].ssid, ssid)) continue;
        memmove(&test_known[i], &test_known[i + 1], (size_t)(test_known_count - i - 1) * sizeof(test_known[0]));
        --test_known_count;
        break;
    }
    return ESP_OK;
}
void tr_wifi_joined_current(void) {}
void tr_wifi_refresh_name(void) {}
void tr_net_idle_off(void) {}
bool tr_net_time_valid(void) { return false; }
esp_err_t tr_net_test(int timeout_ms, char* msg, size_t cap) { (void)timeout_ms; snprintf(msg, cap, "ok"); return ESP_OK; }
esp_err_t tr_net_try(const char* ssid, const char* pass, int timeout_ms, tr_net_fail_t* why) {
    (void)ssid; (void)pass; (void)timeout_ms;
    *why = TR_NET_FAIL_NONE;
    return ESP_OK;
}

/* ---- 二维码 / QR code ---- */

void ui_wifi_qr_clear(void) { test_qr_payload[0] = 0; }
bool ui_wifi_qr_prepare(const char* ssid, const char* pass) {
    (void)pass;
    ++test_qr_encodes;
    snprintf(test_qr_payload, sizeof(test_qr_payload), "%s", ssid);
    return !test_qr_failure;
}
bool ui_wifi_qr_prepare_url(const char* url) {
    ++test_qr_encodes;
    snprintf(test_qr_payload, sizeof(test_qr_payload), "%s", url);
    return !test_qr_failure;
}
void ui_wifi_qr_draw(uint8_t* fb, EpdRect r) { (void)fb; (void)r; }
