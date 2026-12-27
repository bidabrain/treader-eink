/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 中文：长按查词的渲染测试：真实排版、真实查词引擎和 sdcard/dict/ 里的字典，走阅读页的长按入口。
 * English: Render bench for long-press lookup: the real layout, the real engine and the dictionaries in sdcard/dict/,
 * entered through the reader's long press.
 * 冻结：只在电脑上跑。/ Frozen: host-only.
 */
#include "app_book.c"
#include "page_render.h"
#include "nvs.h"
#include <assert.h>
#include <unistd.h>

const char* hr_page = "lookup";
esp_err_t nvs_open(const char* ns, nvs_open_mode_t m, nvs_handle_t* h) { (void)ns; (void)m; (void)h; return ESP_FAIL; }
size_t book_chapter_count(void) { return 12; }
esp_err_t book_chapter_title(size_t i, char* out, size_t cap) { (void)i; snprintf(out, cap, "Chapter One"); return ESP_OK; }
// 目录一章一条。/ One contents entry per chapter.
size_t book_toc_count(void) { return book_chapter_count(); }
bool book_toc_separate(void) { return false; }
esp_err_t book_toc_title(size_t i, char* out, size_t cap) { return book_chapter_title(i, out, cap); }
size_t book_toc_chapter(size_t i) { return i; }
size_t book_toc_offset(size_t i) { (void)i; return 0; }
size_t book_toc_at(size_t chapter, size_t end) { (void)end; return chapter; }
uint32_t book_total_bytes(void) { return 1000000; }
uint32_t book_chapter_byte_offset(size_t i) { return (uint32_t)(i * 80000); }
static bool s_hr_card = true;
esp_err_t tr_board_sd_get_info(tr_sd_info_t* i) { memset(i, 0, sizeof(*i)); i->present = i->mounted = s_hr_card; return ESP_OK; }
static app_ctx_t s_ctx;

static const char EN[] =
    "The geese went south early that year, and the old man said it was a sign. He had been running the farm since his "
    "father died, and he knew the weather the way other people knew their neighbours.\n"
    "\xE2\x80\x9CThey know something,\xE2\x80\x9D he told her. She laughed, but that night the first snow fell, soft and "
    "persistent, and in the morning the fields were white as far as the river.\n"
    "Nobody spoke of it afterwards. The well-known road to the village disappeared under the drifts, and for eleven days "
    "they saw no one but the crows. On the twelfth a boy came through with letters, a sack of flour and the news that "
    "the bridge had gone.\nShe read the letters twice. Then she put them in the stove, one after another, and watched the "
    "paper curl. He did not ask what they had said, and she did not tell him; it was a beautiful evening, and the light "
    "lay long and blue across the snow.";
static const char ZH[] =
    "　　黑暗森林里没有风。他抬起头，看见窗外的雪已经停了，头发上落满了细小的冰晶。“你还记得吗？”她问，“那年冬天，我们在湖边走了一整夜。”\n"
    "　　他没有回答，只是把手里的书合上，书页间夹着一片早已干枯的银杏叶。远处传来钟声，一下，两下，三下，直到整座城市都安静下来。";
static const char KO[] =
    "어느 날 아침 그는 불안한 꿈에서 깨어났다. 사람들이 창밖에서 이야기하는 소리가 들렸다. 그는 아침을 먹었다. 그리고 천천히 "
    "학교에서는 배운 적이 없는 노래를 불렀다.\n창밖에서는 빗방울이 떨어지는 소리가 들려왔고, 그것이 그를 몹시 우울하게 만들었다.";

static void book(const char* text) {
    tr_dict_close();
    book_layout_free();
    s_view = READING;
    s_text = (char*)text;
    s_text_len = strlen(text);
    s_px = 34;
    s_page = 0;
    snprintf(s_path, sizeof(s_path), "/sdcard/books/a.epub");
    book_layout_set_style(160, 1, false, false, true);
    assert(book_layout_build(text, strlen(text), body_rect(), s_px));
}
static void press(const char* word) {
    const size_t off = (size_t)(strstr(s_text, word) - s_text);
    EpdRect r;
    assert(book_layout_range_rects(0, body_rect(), off, off + 1, &r, 1) == 1);
    long_press(&s_ctx, r.x + r.width / 2, r.y + r.height / 2);
    s_view = READING;
}
static void shot(const char* name) {
    s_ctx.fb = hr_fb;
    render(&s_ctx, hr_fb);
    // 弹框盖在正文上：正文画好留底，清掉记录，只再画一遍弹框，检查查的是弹框自己。/ The popup lies over the text: keep the drawn
    // page, clear the records and draw only the popup again so the checks cover the popup itself.
    const size_t n = (size_t)TR_W * TR_H / 2;
    uint8_t* saved = malloc(n);
    memcpy(saved, hr_fb, n);
    hr_begin();
    memcpy(hr_fb, saved, n);
    free(saved);
    draw_lookup(hr_fb);
    hr_allow_fit();
    hr_no_bar_check();
    hr_shot(name);
}

void hr_scenes(void) {
    char root[256];
    assert(getcwd(root, sizeof(root)));
    strcat(root, "/sdcard");
    symlink(root, "/sdcard");
    app_settings_set_dict_on(true);
    s_ctx.fb = hr_fb;
    dict_set_root("/sdcard/dict");
    for (int l = 1; l <= 3; ++l) app_settings_set_dict_target(l, APP_DICT_AUTO);
    app_settings_set_dict_target(DICT_LANG_EN, DICT_LANG_ZH);

    book(EN);
    press("eese");
    shot("en_geese");
    press("run");
    shot("en_running");
    tr_dict_turn(1);
    shot("en_running_page2");
    press("beautiful");
    shot("en_lower_half");
    app_settings_set_dict_target(DICT_LANG_EN, DICT_LANG_KO);
    press("river");
    shot("en_ko");
    app_settings_set_dict_target(DICT_LANG_EN, DICT_LANG_EN);
    press("river");
    shot("no_direction");

    book(ZH);
    press("黑暗");
    shot("zh_dark");
    press("湖边");
    shot("zh_missing_word");
    book(KO);
    press("먹었다");
    shot("ko_ate");

    // 一本字典也没有。/ No dictionary at all.
    dict_set_root("/nowhere");
    tr_dict_shutdown();
    dict_set_root("/nowhere");
    book(EN);
    press("river");
    shot("no_dictionary");
    tr_dict_shutdown();
    s_text = NULL;
}
