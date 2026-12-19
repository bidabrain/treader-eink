/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 中文：网上书源页的渲染测试。/ English: Render bench for the online sources page.
 * 冻结：只在电脑上跑。/ Frozen: host-only.
 */
#include "app_opds.c"   // 按 -I 找：当前源码或 SRC_ROOT / Found via -I: current sources or SRC_ROOT
#include "page_render.h"

const char* hr_page = "opds";

// 下载中的状态，等待页要画。/ The downloading status the wait view draws.
static tr_net_status_t s_fake;
void tr_net_get_status(tr_net_status_t* out) { *out = s_fake; }

static void shot(const char* name) {
    app_ctx_t ctx = {.fb = hr_fb};
    hr_no_bar_check();
    render(&ctx, hr_fb);
    hr_shot(name);
}

static opds_entry_t* add(const char* title, const char* author, const char* nav, int fmts) {
    opds_entry_t* e = &s_feed.entries[s_feed.count++];
    memset(e, 0, sizeof(*e));
    snprintf(e->title, sizeof(e->title), "%s", title);
    snprintf(e->author, sizeof(e->author), "%s", author);
    if (nav) snprintf(e->nav, sizeof(e->nav), "%s", nav);
    // 和解析后一样按 EPUB、AZW3、MOBI、TXT 排。/ Ordered EPUB, AZW3, MOBI, TXT, as after parsing.
    if (fmts & 1) e->acq[e->acq_count++].fmt = OPDS_FMT_EPUB;
    if (fmts & 4) e->acq[e->acq_count++].fmt = OPDS_FMT_AZW3;
    if (fmts & 8) e->acq[e->acq_count++].fmt = OPDS_FMT_MOBI;
    if (fmts & 2) e->acq[e->acq_count++].fmt = OPDS_FMT_TXT;
    return e;
}

static void kbd(const char* text, field_t f) {
    // 和 tr_kbd_open 一样，只是不碰拼音词库。/ As tr_kbd_open does, without touching the pinyin lexicon.
    memset(&s_kbd, 0, sizeof(s_kbd));
    s_kbd.mode = s_kbd.letters = TR_KBD_ENGLISH;
    s_kbd.native = tr_lang() == TR_LANG_ZH ? TR_KBD_PINYIN : tr_lang() == TR_LANG_KO ? TR_KBD_HANGUL : TR_KBD_ENGLISH;
    s_kbd.go_label = f == F_SEARCH ? T("搜索") : T("确定");
    snprintf(s_kbd.text, sizeof(s_kbd.text), "%s", text);
    s_field = f;
    s_view = V_EDIT;
}

void hr_scenes(void) {
    static opds_entry_t entries[OPDS_ENTRY_MAX];
    s_view = V_SOURCES;
    s_msg[0] = 0;
    s_src_n = 0;
    shot("sources_empty");
    s_src[0] = (opds_source_t){"Calibre 书库", "http://192.168.1.20:8080/opds", "reader", "secret"};
    s_src[1] = (opds_source_t){"Project Gutenberg", "https://www.gutenberg.org/ebooks.opds/", "", ""};
    s_src[2] = (opds_source_t){"Kavita — Home Server with a Very Long Name", "https://kavita.example.net/api/opds/0123456789abcdef", "", ""};
    s_src_n = 3;
    shot("sources");
    open_form(0);
    shot("form_edit");
    s_armed = true;
    shot("form_armed");
    open_form(-1);
    snprintf(s_form.url, sizeof(s_form.url), "%s", "https://");
    snprintf(s_msg, sizeof(s_msg), "%s", T("名称和地址要填，地址以 http:// 或 https:// 开头"));
    shot("form_new");
    s_msg[0] = 0;
    kbd("http://192.168.1.20:8080/opds", F_URL);
    shot("edit_url");

    s_cur = 0;
    s_depth = 2;
    s_feed.entries = entries;
    s_feed.count = 0;
    snprintf(s_feed.title, sizeof(s_feed.title), "%s", "Calibre Library — New books");
    snprintf(s_feed.search, sizeof(s_feed.search), "%s", "http://h/search/{searchTerms}");
    s_feed.search_template = true;
    snprintf(s_feed.next, sizeof(s_feed.next), "%s", "http://h/new?page=2");
    add("By Author", "", "http://h/a", 0);
    add("A Tale of Two Cities", "Charles Dickens", NULL, 3);
    add("三体全集（含三体、黑暗森林、死神永生）", "刘慈欣", NULL, 1);
    add("해리 포터와 마법사의 돌", "J. K. 롤링", NULL, 1);
    add("Pride and Prejudice: An Annotated Edition with a Very Long Subtitle", "Jane Austen", NULL, 2);
    add("Moby-Dick; or, The Whale", "Herman Melville", NULL, 1 | 4 | 8);
    add("The Adventures of Sherlock Holmes", "Arthur Conan Doyle", NULL, 1);
    add("Frankenstein", "Mary Wollstonecraft Shelley", NULL, 4 | 8);
    add("Dracula", "Bram Stoker", NULL, 1);
    s_page = 0;
    s_view = V_FEED;
    shot("feed");
    s_page = 1;
    shot("feed_page2");
    s_page = 0;
    kbd("dickens", F_SEARCH);
    shot("search");

    s_entry = 1;
    snprintf(entries[1].summary, sizeof(entries[1].summary), "%s",
             "A Tale of Two Cities is a historical novel set in London and Paris before and during the French "
             "Revolution. The novel tells the story of the French Doctor Manette, his 18-year-long imprisonment in "
             "the Bastille in Paris, and his release to live in London with his daughter Lucie.");
    s_view = V_BOOK;
    shot("book");
    snprintf(s_msg, sizeof(s_msg), T("已下载到书库：%s"), "A Tale of Two Cities.epub");
    shot("book_done");
    s_msg[0] = 0;
    s_entry = 7;
    shot("book_kindle");
    s_entry = 1;

    s_wait = W_SAVE;
    snprintf(s_save_name, sizeof(s_save_name), "%s", "A Tale of Two Cities.epub");
    s_fake = (tr_net_status_t){.phase = TR_NET_DOWNLOADING, .current = 734003, .total = 2457600};
    snprintf(s_fake.message, sizeof(s_fake.message), "%s", T("正在下载"));
    s_view = V_WAIT;
    shot("downloading");
    s_wait = W_FEED;
    s_fake = (tr_net_status_t){.phase = TR_NET_CHECKING};
    snprintf(s_fake.message, sizeof(s_fake.message), "%s", T("正在读取书源"));
    shot("loading");
}
