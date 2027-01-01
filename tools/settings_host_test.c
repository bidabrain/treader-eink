/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 中文：全新安装默认用纸书预设、老设备不变的测试；NVS 用内存里的表代替。每个场景另起进程，相当于重新开机。
 * English: New installs default to the Book preset and used devices keep their layout; NVS is an in-memory table kept in a
 * file, and each step is its own process, like a reboot.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nvs.h"
#include "nvs_flash.h"
#include "settings.h"

static struct { char key[16]; uint8_t value; } s_t[32];
static int s_n, s_ns;   // s_ns：命名空间是否存在 / Whether the namespace exists
esp_err_t nvs_flash_init(void) { return ESP_OK; }
esp_err_t nvs_flash_erase(void) { return ESP_OK; }
esp_err_t nvs_open(const char* ns, nvs_open_mode_t m, nvs_handle_t* h) {
    (void)ns;
    if (m == NVS_READWRITE) s_ns = 1;
    *h = 1;
    return s_ns ? ESP_OK : ESP_ERR_NVS_NOT_FOUND;
}
void nvs_close(nvs_handle_t h) { (void)h; }
esp_err_t nvs_commit(nvs_handle_t h) { (void)h; return ESP_OK; }
esp_err_t nvs_get_u8(nvs_handle_t h, const char* k, uint8_t* v) {
    (void)h;
    for (int i = 0; i < s_n; i++) if (!strcmp(s_t[i].key, k)) { *v = s_t[i].value; return ESP_OK; }
    return ESP_ERR_NVS_NOT_FOUND;
}
esp_err_t nvs_set_u8(nvs_handle_t h, const char* k, uint8_t v) {
    (void)h;
    int i = 0;
    while (i < s_n && strcmp(s_t[i].key, k)) i++;
    if (i == s_n) { assert(s_n < 32 && strlen(k) < 16); strcpy(s_t[s_n++].key, k); }
    s_t[i].value = v;
    return ESP_OK;
}
esp_err_t nvs_get_str(nvs_handle_t h, const char* k, char* v, size_t* n) { (void)h; (void)k; (void)v; (void)n; return ESP_ERR_NVS_NOT_FOUND; }
esp_err_t nvs_get_blob(nvs_handle_t h, const char* k, void* v, size_t* n) { (void)h; (void)k; (void)v; (void)n; return ESP_ERR_NVS_NOT_FOUND; }
esp_err_t nvs_get_used_entry_count(nvs_handle_t h, size_t* n) { (void)h; *n = (size_t)s_n; return ESP_OK; }

int main(int argc, char** argv) {
    assert(argc == 3);
    FILE* f = fopen(argv[2], "rb");
    if (f) { assert(fread(&s_n, sizeof(s_n), 1, f) == 1 && fread(&s_ns, sizeof(s_ns), 1, f) == 1 && fread(s_t, sizeof(s_t), 1, f) == 1); fclose(f); }
    const char* step = argv[1];
    if (!strcmp(step, "upgrade")) { nvs_set_u8(1, "lang", 0); s_ns = 1; }   // 老设备：只存过语言 / A used device with only a language saved
    if (!strcmp(step, "reset")) s_n = 0;                                    // 重置：键清空，命名空间还在 / Reset: keys gone, namespace left
    app_settings_init();
    const app_book_style_t s = app_settings_book_style();
    if (!strcmp(step, "fresh") || !strcmp(step, "reset")) assert(app_settings_book_paper());
    if (!strcmp(step, "still")) { assert(app_settings_book_paper()); nvs_set_u8(1, "lang", 0); }
    if (!strcmp(step, "upgrade") || !strcmp(step, "old")) assert(!app_settings_book_paper() && s.para == 1 && !s.title && !s.drop_cap && !s.indent);
    if (!strcmp(step, "change")) {
        app_book_style_t n = {.line = 2, .para = 0, .margin = 1, .indent = true, .title = 1, .drop_cap = false};
        assert(app_settings_book_paper());
        app_settings_set_book_style(&n);
        assert(!app_settings_book_paper());
    }
    if (!strcmp(step, "own")) assert(!app_settings_book_paper() && s.line == 2 && !s.para && s.indent && s.title == 1 && !s.drop_cap);
    // 改回和旧默认一模一样也要作数。/ Choosing exactly the old defaults counts too.
    if (!strcmp(step, "plain")) { app_settings_set_book_style(&s); assert(!app_settings_book_paper()); }
    f = fopen(argv[2], "wb");
    assert(f && fwrite(&s_n, sizeof(s_n), 1, f) == 1 && fwrite(&s_ns, sizeof(s_ns), 1, f) == 1 && fwrite(s_t, sizeof(s_t), 1, f) == 1);
    fclose(f);
    printf("settings %s: ok\n", step);
}
