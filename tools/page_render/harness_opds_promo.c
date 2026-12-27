/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：OPDS 书库宣传片用的网上书源页。目录是 Treader OPDS书库 真正发出的 Atom（PROMO_FEEDS 目录里的 root / books /
 * comics / sea.xml，tools/promo/opds_demo.py 生成书库后用 curl 存下），用固件自己的 opds_parse 解析，再按顺序画：书源
 * 列表、书库首页、小说（两页）、一本书、下载中、下载完，漫画、一个系列（两页）、一话、下载完。前面还有从“设置 › 内容来源”
 * 添加书源的几步（空列表、新书源表单、名称和地址的键盘、填好的表单、存好的列表），以及从书库和漫画进来时的书源列表。
 * 没有 PROMO_FEEDS 就什么都不画。
 *
 * English: The online sources page for the OPDS library promo. The catalogs are the Atom feeds Treader OPDS书库
 * really serves (root / books / comics / sea.xml in PROMO_FEEDS, saved with curl after tools/promo/opds_demo.py
 * builds the library), parsed by the firmware's own opds_parse and drawn in order: the source list, the library
 * root, novels (two pages), one book, downloading, done, comics, one series (two pages), one episode, done. Before
 * them come the steps of adding the source from Settings › Content sources (the empty list, the new-source form, the
 * name and address keyboards, the filled form, the saved list) and the source lists opened from the library and the
 * comics. Without PROMO_FEEDS it draws nothing.
 *
 * 冻结：只在电脑上跑。/ Frozen: host-only.
 */
#include "app_opds.c"   // 按 -I 找：当前源码或 SRC_ROOT / Found via -I: current sources or SRC_ROOT
#include "page_render.h"

const char* hr_page = "opds_promo";

#define BASE "http://192.168.1.20:8080"

static tr_net_status_t s_fake;
void tr_net_get_status(tr_net_status_t* out) { *out = s_fake; }

static void shot(const char* name) {
    app_ctx_t ctx = {.fb = hr_fb};
    hr_no_bar_check();
    render(&ctx, hr_fb);
    hr_shot(name);
}

// 读一份存下的目录并解析；地址照真的书库填，相对链接才补得对。/ Read and parse a saved catalog, with the address
// the real library has so relative links resolve.
static bool feed(const char* dir, const char* file, const char* url, int depth) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", dir, file);
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    static char xml[256 * 1024];
    const size_t n = fread(xml, 1, sizeof(xml) - 1, f);
    fclose(f);
    xml[n] = 0;
    opds_feed_free(&s_feed);
    if (opds_parse(xml, n, url, &s_feed) != ESP_OK) return false;
    s_depth = depth;
    snprintf(s_stack[depth - 1], OPDS_URL_MAX, "%s", url);
    s_page = 0;
    s_view = V_FEED;
    return true;
}

static int find(const char* title) {
    for (int i = 0; i < s_feed.count; i++)
        if (strstr(s_feed.entries[i].title, title)) return i;
    return 0;
}

static void kbd(const char* text, field_t f) {
    // 和 tr_kbd_open 一样，只是不碰拼音词库。/ As tr_kbd_open does, without touching the pinyin lexicon.
    memset(&s_kbd, 0, sizeof(s_kbd));
    s_kbd.mode = s_kbd.letters = TR_KBD_ENGLISH;
    s_kbd.native = TR_KBD_PINYIN;
    s_kbd.go_label = T("确定");
    snprintf(s_kbd.text, sizeof(s_kbd.text), "%s", text);
    s_field = f;
    s_view = V_EDIT;
}

static void download(const char* prefix, const char* name, bool comic, uint32_t total) {
    s_wait = W_SAVE;
    snprintf(s_save_name, sizeof(s_save_name), "%s", name);
    s_fake = (tr_net_status_t){.phase = TR_NET_DOWNLOADING, .current = total * 3 / 10, .total = total};
    snprintf(s_fake.message, sizeof(s_fake.message), "%s", T("正在下载"));
    s_view = V_WAIT;
    char n[64];
    snprintf(n, sizeof(n), "%s_downloading", prefix);
    shot(n);
    s_fake.current = total * 8 / 10;
    snprintf(n, sizeof(n), "%s_downloading2", prefix);
    shot(n);
    s_wait = W_NONE;
    s_view = V_BOOK;
    snprintf(s_msg, sizeof(s_msg), comic ? T("已下载到漫画：%s") : T("已下载到书库：%s"), name);
    snprintf(n, sizeof(n), "%s_done", prefix);
    shot(n);
    s_msg[0] = 0;
}

void hr_scenes(void) {
    const char* dir = getenv("PROMO_FEEDS");
    if (!dir) return;
    // 从设置 › 内容来源添加书源。/ Adding the source from Settings › Content sources.
    s_from = FROM_SETTINGS;
    s_view = V_SOURCES;
    s_msg[0] = 0;
    s_src_n = 0;
    shot("set_empty");
    s_form_idx = -1;
    memset(&s_form, 0, sizeof(s_form));
    s_view = V_FORM;
    shot("set_form");
    kbd("Treader OPDS书库", F_NAME);
    shot("set_name");
    snprintf(s_form.name, sizeof(s_form.name), "%s", "Treader OPDS书库");
    s_view = V_FORM;
    shot("set_form_name");
    kbd("http://192.168.1.20:8080/opds", F_URL);
    shot("set_url");
    snprintf(s_form.url, sizeof(s_form.url), "%s", BASE "/opds");
    s_view = V_FORM;
    shot("set_form_done");
    s_src[0] = (opds_source_t){"Treader OPDS书库", BASE "/opds", "", ""};
    s_src_n = 1;
    s_view = V_SOURCES;
    shot("set_saved");

    // 书库和漫画右上角进来。/ Opened from the top right of the library and of the comics.
    s_src[1] = (opds_source_t){"Project Gutenberg", "https://www.gutenberg.org/ebooks.opds/", "", ""};
    s_src_n = 2;
    s_from = FROM_LIBRARY;
    shot("sources");
    s_from = FROM_COMICS;
    shot("sources_comic");
    s_from = FROM_LIBRARY;
    s_cur = 0;

    if (!feed(dir, "root.xml", BASE "/opds", 1)) return;
    shot("root");
    if (!feed(dir, "books.xml", BASE "/opds/books", 2)) return;
    shot("books");
    s_page = 1;
    shot("books2");
    s_entry = find("红楼梦");
    s_view = V_BOOK;
    shot("book");
    download("book", "红楼梦.epub", false, 1887436);

    s_from = FROM_COMICS;
    if (!feed(dir, "root.xml", BASE "/opds", 1)) return;
    shot("root_comic");
    if (!feed(dir, "comics.xml", BASE "/opds/comics", 2)) return;
    shot("comics");
    if (!feed(dir, "sea.xml", BASE "/opds/series?of=17", 3)) return;
    shot("series");
    s_page = 1;
    shot("series2");
    s_entry = s_feed.count - 1;
    s_view = V_BOOK;
    shot("episode");
    download("episode", "海边的少年 第008话.cbz", true, 1153433);
}
