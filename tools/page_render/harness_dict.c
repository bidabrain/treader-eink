/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 中文：字典设置页的渲染测试。/ English: Render bench for the dictionary settings page.
 * 冻结：只在电脑上跑。/ Frozen: host-only.
 */
#include "app_dict.c"
#include "page_render.h"
#include "nvs.h"
#include <assert.h>
#include <stdlib.h>
#include <unistd.h>

const char* hr_page = "dict";
esp_err_t nvs_open(const char* ns, nvs_open_mode_t m, nvs_handle_t* h) { (void)ns; (void)m; (void)h; return ESP_FAIL; }
static bool s_hr_card = true;
esp_err_t tr_board_sd_get_info(tr_sd_info_t* i) { memset(i, 0, sizeof(*i)); i->present = i->mounted = s_hr_card; return ESP_OK; }
static app_ctx_t s_ctx;
static void shot(view_t v, const char* name) {
    s_view = v;
    s_ctx.fb = hr_fb;
    render(&s_ctx, hr_fb);
    hr_allow_fit();
    hr_shot(name);
}
void hr_scenes(void) {
    char root[256];
    assert(getcwd(root, sizeof(root)));
    strcat(root, "/sdcard");
    symlink(root, "/sdcard");
    for (int l = 1; l <= 3; ++l) app_settings_set_dict_target((dict_lang_t)l, APP_DICT_AUTO);
    dict_set_root("/nowhere");
    app_settings_set_dict_on(true);
    load(true);
    shot(V_MAIN, "main_empty");
    shot(V_LIST, "list_empty");
    dict_set_root("/sdcard/dict");
    app_settings_set_dict_on(false);
    load(true);
    shot(V_MAIN, "main_off");
    app_settings_set_dict_on(true);
    shot(V_MAIN, "main_on");
    s_lang = DICT_LANG_EN;
    shot(V_LANG, "english");
    shot(V_LIST, "list");
    s_item = 1;
    shot(V_FIX, "direction");
    // 同一方向两本：下面多出“先用哪一本”。/ Two dictionaries of one direction: the order rows appear.
    char dir[] = "/tmp/hrdictXXXXXX", cmd[600];
    assert(mkdtemp(dir));
    snprintf(cmd, sizeof(cmd), "cp -r /sdcard/dict/en-ko %s/a && cp -r /sdcard/dict/en-ko %s/b", dir, dir);
    assert(system(cmd) == 0);
    dict_set_root(dir);
    load(true);
    app_settings_set_dict_target(DICT_LANG_EN, DICT_LANG_KO);
    shot(V_LANG, "english_two");
    tr_dict_shutdown();
}
