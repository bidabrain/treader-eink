/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 中文：文件管理页的渲染测试。/ English: Render bench for the file manager page.
 * 冻结：只在电脑上跑。/ Frozen: host-only.
 */
#include "app_tr_files.c"   // 按 -I 找：当前源码或 SRC_ROOT / Found via -I: current sources or SRC_ROOT
#include "page_render.h"

const char* hr_page = "files";

// 这页用到的书库查询，渲染时都当没在用。/ Library queries the page uses; nothing counts as in use when rendering.
bool app_book_path_is_open(const char* path) { (void)path; return false; }
bool book_progress_last_path(char* out, size_t cap) { (void)out; (void)cap; return false; }

static void shot(const char* name) {
    app_ctx_t ctx = {.fb = hr_fb};
    hr_no_bar_check();
    render(&ctx, hr_fb);
    hr_shot(name);
}

// 确认条压在页面上：先整页画好，再只记下确认条自己的文字（条下面压暗的页面不算压字）。
// The confirmation band over the page: draw the whole page, then record only the band's own text (the dimmed page
// under it does not count as overlap).
static void shot_band(const char* name) {
    static uint8_t keep[TR_W * TR_H / 2];
    app_ctx_t ctx = {.fb = hr_fb};
    render(&ctx, hr_fb);
    memcpy(keep, hr_fb, sizeof(keep));
    hr_begin();
    memcpy(hr_fb, keep, sizeof(keep));
    hr_no_bar_check();
    draw_ask(hr_fb, NULL);
    hr_shot(name);
}

static void add(const char* name, bool dir, uint32_t size) {
    entry_t* e = &s_entries[s_count++];
    snprintf(e->name, sizeof(e->name), "%s", name);
    e->dir = dir;
    e->size = size;
#ifndef HR_BASELINE
    char path[PATH_CAP];
    snprintf(path, sizeof(path), "%s/%s", s_dir, name);
    e->prot = is_protected(path);
#endif
}

void hr_scenes(void) {
    static entry_t entries[ENTRY_MAX];
    s_entries = entries;
    s_view = V_LIST;
    snprintf(s_dir, sizeof(s_dir), "%s", ROOT);
    s_count = 0;
    add("books", true, 0);
    add("comics", true, 0);
    add("fonts", true, 0);
    add("ime", true, 0);
    add("update", true, 0);
    add("wallpapers", true, 0);
    add("README.txt", false, 412);
    add(".treader", true, 0);
    add("treader", true, 0);
    shot("root");
    snprintf(s_dir, sizeof(s_dir), "%s/books", ROOT);
    s_count = 0;
    add("Classics", true, 0);
    add("A Tale of Two Cities - Charles Dickens (Illustrated Edition with Notes).epub", false, 2457600);
    add("三体全集（含三体、黑暗森林、死神永生）.txt", false, 6291456);
    add("해리 포터와 마법사의 돌.epub", false, 1048576);
    for (int i = 1; i <= 14; ++i) {
        char name[64];
        snprintf(name, sizeof(name), "Volume %02d.epub", i);
        add(name, false, 300000u + 1000u * (uint32_t)i);
    }
    s_page = 0;
    hr_allow_fit();   // 长文件名本来就会截断 / Long file names are cut on purpose
    shot("books");
    s_page = 1;
    shot("books_page2");
    s_page = 0;
    snprintf(s_msg, sizeof(s_msg), "%s", T("已删除"));
    hr_allow_fit();   // 长文件名本来就会截断 / Long file names are cut on purpose
    shot("books_message");
    s_msg[0] = 0;
    // 各种类型的图标。/ An icon for every type.
    snprintf(s_dir, sizeof(s_dir), "%s/downloads", ROOT);
    s_count = 0;
    add("NotoSerif.ttf", false, 9437184);
    add("One Piece 1001.cbz", false, 31457280);
    add("firmware.bin", false, 4250624);
    add("sunset.jpg", false, 734003);
    add("Dune.epub", false, 2097152);
    add("Vol. 3", false, 900);
    shot("types");
    snprintf(s_dir, sizeof(s_dir), "%s/books", ROOT);
    s_count = 0;
    shot("empty");
    s_list_err = true;
    shot("no_card");
    s_list_err = false;
    snprintf(s_item, sizeof(s_item), "%s/books/A Tale of Two Cities - Charles Dickens (Illustrated Edition).epub", ROOT);
    s_item_dir = false;
    memset(&s_item_st, 0, sizeof(s_item_st));
    s_item_st.st_size = 2457600;
    s_item_st.st_mtime = 1766200000;
    s_view = V_ITEM;
    shot("item_book");
    snprintf(s_item, sizeof(s_item), "%s/.treader", ROOT);
    s_item_dir = true;
    shot("item_system");
    snprintf(s_item, sizeof(s_item), "%s/books/Classics", ROOT);
    s_view = V_ASK;
    s_armed = false;
    shot_band("ask_folder");
    s_armed = true;
    shot_band("ask_armed");
    s_item_dir = false;
    snprintf(s_item, sizeof(s_item), "%s/books/Volume 01.epub", ROOT);
    s_view = V_EDIT;
    s_edit = EDIT_RENAME;
    // 和 tr_kbd_open 一样，只是不碰拼音词库。/ As tr_kbd_open does, without touching the pinyin lexicon.
    memset(&s_kbd, 0, sizeof(s_kbd));
    s_kbd.mode = s_kbd.letters = TR_KBD_ENGLISH;
    s_kbd.native = tr_lang() == TR_LANG_ZH ? TR_KBD_PINYIN : tr_lang() == TR_LANG_KO ? TR_KBD_HANGUL : TR_KBD_ENGLISH;
    s_kbd.go_label = T("确定");
    snprintf(s_kbd.text, sizeof(s_kbd.text), "%s", "Volume 01.epub");
    shot("rename");
}
