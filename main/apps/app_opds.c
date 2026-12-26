/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 网上书源（OPDS）：保存几个书源（名称、地址、可选的账号密码），一层层浏览目录、翻页、搜索，看书的简介，把 EPUB 或
 * TXT 下载进 TF 卡的 books/。从书库右上角或设置 › 内容来源进入。目录解析在 main/book/opds.c，联网走 treader_net 的
 * 后台任务。
 *
 * Online sources (OPDS): keep a few sources (name, address, optional account), browse catalogs level by level with
 * paging and search, read a book's summary and download EPUB or TXT into books/ on the TF card. Opened from the
 * library's top right or Settings › Content sources. Catalog parsing is main/book/opds.c; networking runs as a
 * treader_net background job.
 *
 * Metro 样式：页头写上一层（书源列表写进来的地方：书库、漫画或内容来源），点页头返回；书源、目录、表单都是不带
 * 分隔线和 › 的列表项，书源行右边一个小方框“编辑”；按钮在屏幕底部一排，一屏最多一个黑底。
 * Metro style: the header names the level above (the source list names where it was opened from: library, comics
 * or content sources) and a tap on it goes back; sources, catalogs and the form are list items with no dividers or
 * chevrons, each source row with a small "edit" box on the right; buttons are a row at the screen bottom with at
 * most one filled per screen.
 *
 * 漫画（CBZ）存到 comics/；认得出系列的（条目标题以所在目录标题开头，或形如“X 第12话”）存进 comics/<系列名>/，同一
 * 系列分几次下载也在一起。/ Comics (CBZ) go to comics/; those with a recognizable series (the entry title starts with
 * its catalog's title, or reads "X 第12话") go into comics/<series>/, so a series downloaded over several visits stays
 * together.
 *
 * 番茄版在列表第一行多一项“番茄小说”，点开是 app_fanqie.c，右边的“设置”是它的服务器设置；从漫画进来时没有这一行。
 * The Fanqie edition adds a "Fanqie" row at the top of the list that opens app_fanqie.c, with its server settings under
 * "settings" on the right; the row is absent when opened from comics.
 *
 * 冻结：书源列表（含密码）只以加密文件存在 TF 卡上（和保存的 Wi-Fi 同一把钥匙），不进 NVS；下载先写 .part，完整了才
 * 出现在书库；不覆盖同名书，换个名字存；目录不缓存，返回上一层重新读取。
 * Frozen: the source list (passwords included) exists only as an encrypted file on the TF card (the saved Wi-Fi key),
 * never in NVS; downloads go to a .part file and appear in the library only when complete; a book of the same name is
 * never overwritten but saved under another name; catalogs are not cached, so going back re-reads the parent.
 */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "app.h"
#include "book_store.h"
#include "comic_store.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "opds.h"
#include "mem_reclaim.h"
#include "read_pico_wifi_vault.h"
#include "tr_i18n.h"
#include "tr_kbd.h"
#include "tr_nav.h"
#include "tr_time.h"
#include "tr_ui.h"
#include "tr_wifi.h"
#include "treader_net.h"
#include "ttf_font.h"
#include "ui_kit.h"
#include "ui_menu.h"

#define TAG "opds"
#define SRC_DIR "/sdcard/treader/opds"
#define SRC_PATH SRC_DIR "/sources.bin"
#define SRC_MAGIC "RPOD"
#define SRC_TEXT_MAX (OPDS_SOURCE_MAX * (64 + OPDS_URL_MAX + 64 + 64 + 4))
// 一页目录最多读多少字节，下载的书最大多少。/ Most bytes read for one catalog page, and the largest book.
#define FEED_MAX (1024 * 1024)
#define BOOK_MAX (200u * 1024 * 1024)
#define COMIC_MAX (1024u * 1024 * 1024)   // 一话 CBZ 可以很大 / A comic CBZ can be large
#define DEPTH_MAX 8

#define LIST_Y (TR_HEAD_BOTTOM + TR_S(50))
#define SRC_ROW_H TR_ITEM_H
#define FEED_ROW_H TR_S(96)
#define FORM_ROW_H TR_S(96)
#define BTN_H TR_BUTTON_H
#define BTN_Y TR_BOTTOM_BUTTON_Y(false)
#define PAGER_Y (BTN_Y - TR_S(80))
#define EDIT_W TR_S(130)
#define EDIT_PX TR_S(24)

extern const app_desc_t app_tr_settings;
void app_tr_settings_open_source(void);

#ifdef TREADER_FANQIE
extern const app_desc_t app_fanqie;
void app_fanqie_open(bool settings, bool from_settings);
#endif

typedef enum { V_SOURCES, V_FORM, V_EDIT, V_FEED, V_BOOK, V_WAIT } view_t;
// 键盘在改什么：表单的四个字段，或者搜索词。/ What the keyboard edits: one of the four form fields, or search terms.
typedef enum { F_NAME, F_URL, F_USER, F_PASS, F_SEARCH } field_t;
// 在等哪种后台结果。/ Which background result is awaited.
typedef enum { W_NONE, W_FEED, W_SEARCH_DESC, W_SAVE } wait_t;

EXT_RAM_BSS_ATTR static opds_source_t s_src[OPDS_SOURCE_MAX];
EXT_RAM_BSS_ATTR static opds_source_t s_form;
EXT_RAM_BSS_ATTR static char s_stack[DEPTH_MAX][OPDS_URL_MAX];   // 走过的目录地址 / Catalog addresses walked
EXT_RAM_BSS_ATTR static char s_pending[OPDS_URL_MAX];            // 正在读的地址 / Address being read
EXT_RAM_BSS_ATTR static tr_kbd_t s_kbd;
static int s_src_n, s_cur, s_form_idx, s_depth, s_page, s_entry, s_src_page;
static bool s_src_err, s_armed, s_push, s_open_sources, s_open_comics;
// 从哪儿进来的，离开时回哪儿。/ Where the page was opened from, to return there.
static enum { FROM_LIBRARY, FROM_SETTINGS, FROM_COMICS } s_from;
static bool s_saved_comic;   // 刚下载的是漫画 / The last download was a comic
static view_t s_view, s_wait_from;
static field_t s_field;
static wait_t s_wait;
static opds_feed_t s_feed;
static char s_msg[160];
static char s_terms[TR_KBD_TEXT_MAX];
static char s_save_name[96];
static uint32_t s_net_rev;
static int64_t s_drawn_at;

/* ---- 小工具 / Helpers ---- */

// 复制并按 UTF-8 字边界截断。/ Copy, cut on a UTF-8 character boundary.
static void copy(char* out, size_t cap, const char* in) {
    size_t n = strlen(in);
    if (n >= cap) {
        n = cap - 1;
        while (n && ((unsigned char)in[n] & 0xc0) == 0x80) --n;
    }
    memcpy(out, in, n);
    out[n] = 0;
}

/* ---- 书源列表 / Source list ---- */

// 读卡上的书源。读不开（没钥匙、钥匙不对、坏文件）当空列表；没卡记下错误。/ Read the sources from the card. Unreadable
// (no key, wrong key, corrupt) counts as empty; no card is flagged.
static void load_sources(void) {
    s_src_n = 0;
    s_src_err = false;
    FILE* f = fopen(SRC_PATH, "rb");
    if (!f) {
        s_src_err = errno != ENOENT && !tr_wifi_card_ok();
        return;
    }
    const size_t cap = SRC_TEXT_MAX + WIFI_VAULT_SEAL_EXTRA;
    uint8_t* box = heap_caps_malloc(cap + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    char* text = heap_caps_malloc(SRC_TEXT_MAX + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    const size_t n = box ? fread(box, 1, cap + 1, f) : 0;
    fclose(f);
    uint8_t key[WIFI_VAULT_KEY_LEN];
    size_t plain = 0;
    if (box && text && n <= cap && tr_wifi_secret_key(key, false) &&
        wifi_vault_unseal(key, SRC_MAGIC, box, n, text, SRC_TEXT_MAX, &plain) == WIFI_VAULT_OK)
        s_src_n = opds_sources_decode(text, plain, s_src, OPDS_SOURCE_MAX);
    wifi_vault_wipe(key, sizeof(key));
    if (text) wifi_vault_wipe(text, SRC_TEXT_MAX + 1);
    heap_caps_free(text);
    heap_caps_free(box);
}

// 加密写回：先写 .tmp，再换掉正式文件。/ Encrypt and write back: .tmp first, then swap in.
static bool save_sources(void) {
    char* text = heap_caps_malloc(SRC_TEXT_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    uint8_t* box = heap_caps_malloc(SRC_TEXT_MAX + WIFI_VAULT_SEAL_EXTRA, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    uint8_t key[WIFI_VAULT_KEY_LEN];
    size_t len = 0, out = 0;
    bool ok = text && box;
    if (ok) {
        len = opds_sources_encode(s_src, s_src_n, text, SRC_TEXT_MAX);
        ok = (len || !s_src_n) && tr_wifi_secret_key(key, true) &&
             wifi_vault_seal(key, SRC_MAGIC, text, len, box, SRC_TEXT_MAX + WIFI_VAULT_SEAL_EXTRA, &out) == WIFI_VAULT_OK;
        wifi_vault_wipe(key, sizeof(key));
        wifi_vault_wipe(text, SRC_TEXT_MAX);
    }
    if (ok) {
        mkdir("/sdcard/treader", 0775);
        mkdir(SRC_DIR, 0775);
        FILE* f = fopen(SRC_PATH ".tmp", "wb");
        ok = f && fwrite(box, 1, out, f) == out;
        if (f && fclose(f)) ok = false;
        if (ok) {
            unlink(SRC_PATH);
            ok = rename(SRC_PATH ".tmp", SRC_PATH) == 0;
        } else {
            unlink(SRC_PATH ".tmp");
        }
    }
    heap_caps_free(text);
    heap_caps_free(box);
    if (!ok) ESP_LOGW(TAG, "save sources failed");
    return ok;
}

/* ---- 联网 / Networking ---- */

static const opds_source_t* cur_src(void) { return s_cur >= 0 && s_cur < s_src_n ? &s_src[s_cur] : &s_form; }

static void go_wait(wait_t w) {
    s_wait = w;
    if (s_view != V_WAIT) s_wait_from = s_view;
    s_view = V_WAIT;
    s_net_rev = 0;
    s_msg[0] = 0;
}

static bool start_failed(esp_err_t err) {
    if (err == ESP_OK) return false;
    snprintf(s_msg, sizeof(s_msg), "%s", err == ESP_ERR_INVALID_STATE ? T("后台联网还在进行，等它结束再操作。") :
                                         T("地址太长或账号不对，读不了"));
    return true;
}

// 联网前腾内存：目录一次可能要 1 MB 连续内存，TLS 也要几十 KB。/ Make room before going online: a catalog may take 1 MB in one
// block and TLS tens of KB more.
static void make_room(void) { mem_reclaim_room(FEED_MAX + 256 * 1024, "opds"); }

// 读一页目录；push 时成功后压进路径。/ Read one catalog page; with push it joins the path on success.
static bool start_feed(const char* url, bool push) {
    const opds_source_t* s = cur_src();
    make_room();
    if (start_failed(tr_net_start_fetch(url, s->user, s->pass, FEED_MAX))) return false;
    copy(s_pending, sizeof(s_pending), url);
    s_push = push;
    go_wait(W_FEED);
    return true;
}

static void start_search(void) {
    char url[OPDS_URL_MAX];
    if (s_feed.search_template) {
        if (!opds_search_url(s_feed.search, s_terms, url, sizeof(url))) {
            snprintf(s_msg, sizeof(s_msg), "%s", T("这个书源的搜索地址用不了"));
            return;
        }
        start_feed(url, true);
        return;
    }
    // 先读搜索描述，拿到模板再搜。/ Read the search description first, then search with its template.
    const opds_source_t* s = cur_src();
    make_room();
    if (start_failed(tr_net_start_fetch(s_feed.search, s->user, s->pass, 64 * 1024))) return;
    go_wait(W_SEARCH_DESC);
}

// 书名变成安全的文件名，太长就截。/ Turn a title into a safe file name, cut when long.
static void safe_name(const char* title, char* out, size_t cap) {
    size_t n = 0;
    for (const unsigned char* p = (const unsigned char*)title; *p && n + 1 < cap && n < 90; ++p)
        out[n++] = (*p < 0x20 || strchr("/\\:*?\"<>|", *p)) ? '_' : (char)*p;
    // 截在一个字中间时退到这个字前面。/ Cut inside a character: back up to its start.
    size_t lead = n;
    while (lead && ((unsigned char)out[lead - 1] & 0xc0) == 0x80) --lead;
    if (lead) {
        const unsigned char c = (unsigned char)out[lead - 1];
        const size_t need = c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : c >= 0xc0 ? 2 : 1;
        if (n - (lead - 1) < need) n = lead - 1;
    }
    while (n && (out[n - 1] == ' ' || out[n - 1] == '.')) --n;
    out[n] = 0;
    if (!n) snprintf(out, cap, "book");
}

static void start_save(int acq) {
    const opds_entry_t* e = &s_feed.entries[s_entry];
    book_store_root_t root;
    if (book_store_upload_root(&root) != ESP_OK || root.is_flash) {
        snprintf(s_msg, sizeof(s_msg), "%s", T("没有 TF 卡，存不了"));
        return;
    }
    const char* ext = opds_fmt_ext(e->acq[acq].fmt);
    // 书存书库，CBZ 存漫画文件夹（没有就建）。/ Books go to the library, CBZ to the comics folder (created if missing).
    const bool comic = e->acq[acq].fmt == OPDS_FMT_CBZ;
    if (comic) {
        mkdir(COMIC_ROOT, 0775);
        snprintf(root.path, sizeof(root.path), "%s", COMIC_ROOT);
        // 同一系列的话放进 comics/<系列名>/，漫画书架上就是一个系列；认不出系列的照旧平铺。
        // Episodes of one series go into comics/<series>/ so the comics shelf shows one series; unrecognized ones stay
        // flat as before.
        char series[160], folder[96];
        if (opds_comic_series(e->title, s_feed.title, series, sizeof(series))) {
            safe_name(series, folder, sizeof(folder));
            const size_t at = strlen(root.path);
            if (folder[0] != '.' && snprintf(root.path + at, sizeof(root.path) - at, "/%s", folder) < (int)(sizeof(root.path) - at))
                mkdir(root.path, 0775);
            else root.path[at] = 0;
        }
    }
    char base[96], path[BOOK_STORE_PATH_MAX];
    safe_name(e->title, base, sizeof(base));
    struct stat st;
    // 不覆盖同名书：加上 (2)、(3)……/ Never overwrite a book of the same name: add (2), (3)...
    for (int i = 1; i < 100; ++i) {
        if (i == 1) snprintf(path, sizeof(path), "%s/%s%s", root.path, base, ext);
        else snprintf(path, sizeof(path), "%s/%s (%d)%s", root.path, base, i, ext);
        if (stat(path, &st) != 0) break;
    }
    const size_t limit = book_store_file_limit(&root);
    const opds_source_t* s = cur_src();
    const size_t cap = comic ? COMIC_MAX : BOOK_MAX;
    make_room();
    if (start_failed(tr_net_start_save(e->acq[acq].href, s->user, s->pass, path, limit && limit < cap ? limit : cap)))
        return;
    s_saved_comic = comic;
    const char* slash = strrchr(path, '/');
    copy(s_save_name, sizeof(s_save_name), slash ? slash + 1 : path);
    go_wait(W_SAVE);
}

static void push_url(const char* url) {
    if (s_depth == DEPTH_MAX) {
        // 太深时丢掉最底下的一层（书源首页还在第 0 层）。/ Too deep: drop the lowest level above the source home.
        memmove(s_stack[1], s_stack[2], (DEPTH_MAX - 2) * OPDS_URL_MAX);
        s_depth--;
    }
    snprintf(s_stack[s_depth++], OPDS_URL_MAX, "%s", url);
}

// 后台任务结束：按在等的东西处理结果。/ The job ended: handle the result for what was awaited.
static void finish_wait(const tr_net_status_t* st) {
    const wait_t w = s_wait;
    s_wait = W_NONE;
    s_view = s_wait_from;
    if (st->phase != TR_NET_DONE) {
        if (st->error == ESP_ERR_INVALID_STATE) s_msg[0] = 0;   // 用户取消 / Cancelled by the user
        else snprintf(s_msg, sizeof(s_msg), "%s", st->message[0] ? st->message : T("读取书源失败"));
        return;
    }
    if (w == W_SAVE) {
        book_store_notify_changed();
        snprintf(s_msg, sizeof(s_msg), s_saved_comic ? T("已下载到漫画：%s") : T("已下载到书库：%s"), s_save_name);
        return;
    }
    uint8_t* data = NULL;
    size_t len = 0;
    char* final = heap_caps_malloc(OPDS_URL_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!final || !tr_net_take_fetch(&data, &len, final, OPDS_URL_MAX)) {
        heap_caps_free(final);
        snprintf(s_msg, sizeof(s_msg), "%s", T("读取书源失败"));
        return;
    }
    if (!final[0]) snprintf(final, OPDS_URL_MAX, "%s", w == W_FEED ? s_pending : s_feed.search);
    if (w == W_SEARCH_DESC) {
        char tmpl[OPDS_URL_MAX];
        if (opds_search_template((const char*)data, len, final, tmpl, sizeof(tmpl))) {
            // 记下模板，下次直接搜。/ Remember the template to search directly next time.
            snprintf(s_feed.search, sizeof(s_feed.search), "%s", tmpl);
            s_feed.search_template = true;
            start_search();
        } else {
            snprintf(s_msg, sizeof(s_msg), "%s", T("这个书源的搜索地址用不了"));
        }
    } else {
        opds_feed_t f;
        const esp_err_t err = opds_parse((const char*)data, len, final, &f);
        if (err == ESP_OK) {
            opds_feed_free(&s_feed);
            s_feed = f;
            if (s_push) push_url(s_pending);
            s_page = 0;
            s_view = V_FEED;
            s_msg[0] = 0;
            if (!s_feed.count) snprintf(s_msg, sizeof(s_msg), "%s", T("这一页没有能下载的书"));
        } else {
            snprintf(s_msg, sizeof(s_msg), "%s", err == ESP_ERR_NO_MEM ? T("内存不够，读不下这一页") :
                                                 T("这不是 OPDS 目录（只支持 OPDS 1 的 Atom 格式）"));
        }
    }
    heap_caps_free(data);
    heap_caps_free(final);
}

/* ---- 列表 / Lists ---- */

static int feed_per_page(void) { return (PAGER_Y - LIST_Y) / FEED_ROW_H; }
static int feed_pages(void) { return s_feed.count ? (s_feed.count + feed_per_page() - 1) / feed_per_page() : 1; }

static const char* host_of(const char* url, char* out, size_t cap) {
    const char* h = strstr(url, "://");
    h = h ? h + 3 : url;
    snprintf(out, cap, "%.*s", (int)strcspn(h, "/?#"), h);
    return out;
}

static void open_form(int idx) {
    s_form_idx = idx;
    if (idx >= 0) s_form = s_src[idx];
    else memset(&s_form, 0, sizeof(s_form));
    s_armed = false;
    s_msg[0] = 0;
    s_view = V_FORM;
}

static void open_edit(field_t f) {
    s_field = f;
    const char* init = f == F_NAME ? s_form.name : f == F_URL ? s_form.url : f == F_USER ? s_form.user :
                       f == F_PASS ? s_form.pass : s_terms;
    // 地址、账号、密码先用英文键盘；名字和搜索词用界面语言的。/ Address, user and password start in English; the name
    // and search terms in the UI language.
    const bool native = f == F_NAME || f == F_SEARCH;
    tr_kbd_open(&s_kbd, f == F_URL && !init[0] ? "https://" : init, native, f == F_SEARCH ? T("搜索") : T("确定"));
    s_view = V_EDIT;
}

static void finish_edit(void) {
    const char* t = s_kbd.text;
    switch (s_field) {
    case F_NAME: copy(s_form.name, sizeof(s_form.name), t); break;
    case F_URL: copy(s_form.url, sizeof(s_form.url), t); break;
    case F_USER: copy(s_form.user, sizeof(s_form.user), t); break;
    case F_PASS: copy(s_form.pass, sizeof(s_form.pass), t); break;
    case F_SEARCH: copy(s_terms, sizeof(s_terms), t); break;
    }
    tr_kbd_close(&s_kbd);
    if (s_field == F_SEARCH) {
        s_view = V_FEED;
        if (s_terms[0]) start_search();
        return;
    }
    s_view = V_FORM;
}

static void save_form(void) {
    if (!opds_source_valid(&s_form)) {
        snprintf(s_msg, sizeof(s_msg), "%s", T("名称和地址要填，地址以 http:// 或 https:// 开头"));
        return;
    }
    if (s_form_idx < 0) {
        if (s_src_n >= OPDS_SOURCE_MAX) {
            snprintf(s_msg, sizeof(s_msg), T("最多保存 %d 个书源"), OPDS_SOURCE_MAX);
            return;
        }
        s_src[s_src_n++] = s_form;
    } else {
        s_src[s_form_idx] = s_form;
    }
    if (!save_sources()) {
        load_sources();
        snprintf(s_msg, sizeof(s_msg), "%s", T("写 TF 卡失败"));
        s_view = V_SOURCES;
        return;
    }
    s_msg[0] = 0;
    s_view = V_SOURCES;
}

static void delete_form(void) {
    if (s_form_idx < 0 || s_form_idx >= s_src_n) return;
    memmove(&s_src[s_form_idx], &s_src[s_form_idx + 1], (size_t)(s_src_n - s_form_idx - 1) * sizeof(s_src[0]));
    s_src_n--;
    wifi_vault_wipe(&s_src[s_src_n], sizeof(s_src[0]));
    if (!save_sources()) {
        load_sources();
        snprintf(s_msg, sizeof(s_msg), "%s", T("写 TF 卡失败"));
    } else {
        s_msg[0] = 0;
    }
    s_view = V_SOURCES;
}

static void open_source(int i) {
    s_cur = i;
    s_depth = 0;
    s_msg[0] = 0;
    opds_feed_free(&s_feed);
    memset(&s_feed, 0, sizeof(s_feed));
    start_feed(s_src[i].url, true);
}

/* ---- 绘制 / Drawing ---- */

static void header(uint8_t* fb, const char* crumb, const char* title) {
    char c[96], t[200];
    copy(c, sizeof(c), crumb ? crumb : "");
    copy(t, sizeof(t), title);
    tr_header(fb, c, t);
}

// 目录的名字：有标题用标题，否则用书源名。/ A catalog's name: its title, else the source name.
static const char* feed_name(void) { return s_feed.title[0] ? s_feed.title : cur_src()->name; }

static void sub_line(uint8_t* fb, const char* dim) {
    char line[200];
    copy(line, sizeof(line), s_msg[0] ? s_msg : dim);
    const int px = tr_fit_shrink(line, TR_S(26), TR_W - 2 * TR_MARGIN), y = TR_HEAD_BOTTOM + (TR_S(26) - px) / 2;
    if (s_msg[0]) tr_text(fb, TR_MARGIN, y, px, line, EPD_DRAW_ALIGN_LEFT, false);
    else tr_text_dim(fb, TR_MARGIN, y, px, line, EPD_DRAW_ALIGN_LEFT);
}

// 底部一排两格（和 tr_buttons 一样的位置）；空的那格不画，按钮字放不下时缩小。/ Two slots at the bottom (where
// tr_buttons puts them); an empty slot is left out and a label that does not fit shrinks.
// 白底细框按钮，字前面一个线条图标（icon 为负不画）；图标加字放不下先去图标，再缩字。/ A white hairline button with
// a line icon before the label (none when icon is negative); when icon and label do not fit the icon goes first, then
// the label shrinks.
static void icon_button(uint8_t* fb, EpdRect r, int icon, const char* label, bool filled) {
    const int iw = TR_S(30), gap = TR_S(10), room = r.width - TR_S(24);
    int px = TR_BUTTON_PX;
    const bool show = icon >= 0 && !filled && iw + gap + ttf_text_width_px(px, label) <= room;
    if (!show) {
        while (px > 18 && ttf_text_width_px(px, label) > r.width - TR_S(16)) px--;
        tr_pill(fb, r, label, filled, px);
        return;
    }
    tr_pill(fb, r, "", false, px);
    const int w = iw + gap + ttf_text_width_px(px, label), x = r.x + (r.width - w) / 2, cy = r.y + r.height / 2;
    tr_icon_sized(fb, (tr_icon_t)icon, x + iw / 2, cy, 30, UI_GRAY_BLACK, UI_GRAY_WHITE);
    tr_text(fb, x + iw + gap, r.y + (r.height - px) / 2 - 2, px, label, EPD_DRAW_ALIGN_LEFT, false);
}

static void two_buttons_icons(uint8_t* fb, const char* left, bool left_filled, int left_icon, const char* right,
                              bool right_filled, int right_icon) {
    const int w = (TR_W - 2 * TR_MARGIN - TR_S(20)) / 2;
    const char* labels[2] = {left, right};
    const bool filled[2] = {left_filled, right_filled};
    const int icons[2] = {left_icon, right_icon};
    for (int i = 0; i < 2; ++i) {
        if (!labels[i]) continue;
        icon_button(fb, (EpdRect){TR_MARGIN + i * (w + TR_S(20)), BTN_Y, w, BTN_H}, icons[i], labels[i], filled[i]);
    }
}

static void two_buttons(uint8_t* fb, const char* left, bool left_filled, const char* right, bool right_filled) {
    two_buttons_icons(fb, left, left_filled, -1, right, right_filled, -1);
}

// 列表里排在书源前面的行数：番茄版有一行番茄小说。/ Rows above the sources: the Fanqie edition has one.
static int lead_rows(void) {
#ifdef TREADER_FANQIE
    return s_from != FROM_COMICS && !s_src_err;
#else
    return 0;
#endif
}

// 一页放得下就不分页，放不下留出翻页器。/ No paging when everything fits; otherwise leave room for the pager.
static int src_per_page(void) {
    const int all = (BTN_Y - TR_S(20) - LIST_Y) / SRC_ROW_H;
    return lead_rows() + s_src_n <= all ? all : (PAGER_Y - LIST_Y) / SRC_ROW_H;
}
static int src_pages(void) {
    const int n = lead_rows() + s_src_n, per = src_per_page();
    return n ? (n + per - 1) / per : 1;
}

// 书源列表的一行：名字和说明，右边一个小方框按钮。/ A row of the source list: name and note, a small boxed button on the
// right.
static void source_row(uint8_t* fb, int row, const char* name, const char* note, const char* button) {
    const int y = LIST_Y + row * SRC_ROW_H, bw = EDIT_W - TR_S(20), bh = TR_S(56);
    tr_item(fb, y, SRC_ROW_H, name, note, TR_W - TR_MARGIN - EDIT_W, false, false);
    tr_pill(fb, (EpdRect){TR_W - TR_MARGIN - bw, y + (SRC_ROW_H - bh) / 2, bw, bh}, button, false, EDIT_PX);
}

// 书源列表的上一层：从哪儿进来就写哪儿。/ The level above the source list: wherever it was opened from.
static const char* sources_crumb(void) {
    return s_from == FROM_SETTINGS ? T("内容来源") : s_from == FROM_COMICS ? T("漫画") : T("书库");
}

static void draw_sources(uint8_t* fb) {
    header(fb, sources_crumb(), T("网上书源"));
    sub_line(fb, T("OPDS 书源：Calibre、Kavita、Komga 等书库都能接"));
    const int lead = lead_rows();
    if (s_src_err) {
        tr_text_dim(fb, TR_W / 2, LIST_Y + TR_S(120), TR_S(30), T("没有 TF 卡"), EPD_DRAW_ALIGN_CENTER);
    } else if (!s_src_n) {
        tr_wrap(fb, TR_MARGIN, LIST_Y + lead * SRC_ROW_H + TR_S(60), TR_W - 2 * TR_MARGIN, TR_S(28), TR_S(42),
                T("还没有书源。点“添加书源”，填上 OPDS 目录地址；书库要账号的话也填上用户名和密码。"), 4);
    }
    if (s_src_page >= src_pages()) s_src_page = src_pages() - 1;
    const int per = src_per_page(), first = s_src_page * per, left = lead + s_src_n - first, rows = left < per ? left : per;
    if (rows) tr_item_rules(fb, LIST_Y, SRC_ROW_H, rows);
    for (int row = 0; row < rows; ++row) {
        const int i = first + row - lead;
#ifdef TREADER_FANQIE
        if (i < 0) { source_row(fb, row, T("番茄小说"), T("搜索、书城和更新"), T("设置")); continue; }
#endif
        char host[96];
        host_of(s_src[i].url, host, sizeof(host));
        source_row(fb, row, s_src[i].name, host, T("编辑"));
    }
    if (src_pages() > 1) tr_pager(fb, PAGER_Y, s_src_page, src_pages());
    two_buttons(fb, s_src_err ? NULL : T("添加书源"), true, NULL, false);
}

static void draw_form(uint8_t* fb) {
    header(fb, T("网上书源"), s_form_idx < 0 ? T("添加书源") : T("编辑书源"));
    sub_line(fb, T("点一行修改"));
    static const char* const LABELS[4] = {N_("名称"), N_("地址"), N_("用户名（可不填）"), N_("密码（可不填）")};
    const char* values[4] = {s_form.name, s_form.url, s_form.user, s_form.pass[0] ? "••••••" : ""};
    tr_item_rules(fb, LIST_Y, FORM_ROW_H, 4);
    for (int i = 0; i < 4; ++i) {
        // Metro 列表项：字段名，下面灰色的值；地址留结尾那段。/ Metro item: the field name with the gray value below;
        // the address keeps its end.
        const int y = LIST_Y + i * FORM_ROW_H;
        char v[OPDS_URL_MAX];
        copy(v, sizeof(v), values[i][0] ? values[i] : "—");
        const char* shown = i == F_URL ? tr_tail_fit(v, TR_ITEM_SUB_PX, TR_W - 2 * TR_MARGIN) : v;
        tr_item(fb, y, FORM_ROW_H, T(LABELS[i]), shown, TR_W - TR_MARGIN, false, false);
    }
    // 说明只用按钮上面剩下的行数。/ The note takes only the lines left above the buttons.
    const int note_y = LIST_Y + 4 * FORM_ROW_H + TR_S(24);
    int note_lines = (BTN_Y - TR_S(12) - note_y) / TR_S(36);
    if (note_lines > 3) note_lines = 3;
    if (note_lines > 0)
        tr_wrap(fb, TR_MARGIN, note_y, TR_W - 2 * TR_MARGIN, TR_S(24), TR_S(36), T("账号密码加密存在 TF 卡上，只发给这个书源。"),
                note_lines);
    if (s_form_idx < 0) two_buttons(fb, T("取消"), false, T("保存"), true);
    else two_buttons(fb, s_armed ? T("再点一次删除") : T("删除"), false, T("保存"), true);
}

static void draw_edit(uint8_t* fb) {
    // 页头写在改的是什么（搜索时是目录名，否则是表单），标题就是要填的内容。/ The header names what is being
    // edited (the catalog for a search, else the form); the title is what to type.
    static const char* const HINTS[5] = {N_("书源名称"), N_("OPDS 目录地址"), N_("用户名"), N_("密码"), N_("搜索书名或作者")};
    header(fb, s_field == F_SEARCH ? feed_name() : s_form_idx < 0 ? T("添加书源") : T("编辑书源"), T(HINTS[s_field]));
    // 输入框贴着页头，键盘放大后往上长时跟着往上让。/ The field sits under the header and moves up when the larger
    // keyboard grows upward.
    const int room = TR_KBD_TOP - TR_S(6);
    int fh = TR_S(80), fy = TR_HEAD_BOTTOM;
    if (fy + fh > room) {
        fh = TR_S(72);
        fy = room - fh;
    }
    // K 版输入框：圆角细框。/ K-style text field: a rounded hairline frame.
    const EpdRect f = {TR_MARGIN, fy, TR_W - 2 * TR_MARGIN, fh};
    tr_field(fb, f);
    const char* tail = tr_tail_fit(s_kbd.text, TR_S(34), f.width - TR_S(60));
    const int ty = f.y + (fh - TR_S(34)) / 2 - TR_S(2);
    tr_text(fb, f.x + TR_S(20), ty, TR_S(34), tail, EPD_DRAW_ALIGN_LEFT, false);
    epd_fill_rect((EpdRect){f.x + TR_S(22) + ttf_text_width_px(TR_S(34), tail), ty - TR_S(2), 3, TR_S(44)}, UI_GRAY_BLACK,
                  fb);
    tr_kbd_draw(fb, &s_kbd);
}

static void draw_feed(uint8_t* fb) {
    // 书源首页的上一层是书源列表；更深的目录写书源名。/ Above a source's home is the source list; deeper catalogs
    // name the source.
    header(fb, s_depth > 1 ? cur_src()->name : T("网上书源"), feed_name());
    char line[160];
    if (s_feed.truncated) snprintf(line, sizeof(line), T("%s · 这一页只列出前 %d 条"), cur_src()->name, OPDS_ENTRY_MAX);
    else copy(line, sizeof(line), cur_src()->name);
    sub_line(fb, line);
    const int first = s_page * feed_per_page();
    for (int i = 0; i < feed_per_page() && first + i < s_feed.count; ++i) {
        const opds_entry_t* e = &s_feed.entries[first + i];
        const int y = LIST_Y + i * FEED_ROW_H;
        char sub[128];
        if (e->acq_count) {
            char fmt[40] = "";
            for (int a = 0; a < e->acq_count; ++a) {
                if (a) strcat(fmt, " · ");
                strcat(fmt, opds_fmt_name(e->acq[a].fmt));
            }
            if (e->author[0]) snprintf(sub, sizeof(sub), "%.80s · %s", e->author, fmt);
            else copy(sub, sizeof(sub), fmt);
        } else {
            snprintf(sub, sizeof(sub), "%.120s", e->summary[0] ? e->summary : T("目录"));
        }
        // 书：书名一行，作者和格式在下面。子目录：浅灰底、粗体名字，下面文件夹图标加原来的目录说明，整行同一个入口。
        // A book: the title with author and formats below. A sub-catalog: a light gray row with the bold name, then a
        // folder icon and its own description below; the whole row is one entry.
        if (e->acq_count) {
            // 细线只画在书的上下，浅灰的子目录行自己分得开。/ Thin rules go around books only; the light gray catalog rows
            // stand apart on their own.
            if (!i || e[-1].acq_count) tr_item_rules(fb, y, FEED_ROW_H, 0);
            if (first + i + 1 == s_feed.count || i + 1 == feed_per_page()) tr_item_rules(fb, y + FEED_ROW_H, FEED_ROW_H, 0);
            tr_item(fb, y, FEED_ROW_H, e->title, sub, TR_W - TR_MARGIN, false, false);
            continue;
        }
        tr_surface(fb, (EpdRect){TR_MARGIN - TR_S(14), y + TR_S(4), TR_W - 2 * TR_MARGIN + 2 * TR_S(14),
                                 FEED_ROW_H - TR_S(8)});
        char name[160];
        copy(name, sizeof(name), e->title);
        tr_fit(name, TR_ITEM_PX, TR_W - 2 * TR_MARGIN);
        const int top = y + (FEED_ROW_H - TR_ITEM_PX - TR_ITEM_SUB_PX - TR_S(10)) / 2 - TR_S(2);
        tr_text_on(fb, TR_MARGIN, top, TR_ITEM_PX, name, EPD_DRAW_ALIGN_LEFT, true, UI_GRAY_BLACK, TR_GRAY_SURFACE);
        const int sy = top + TR_ITEM_PX + TR_S(10), iw = TR_S(28);
        tr_icon_sized(fb, TR_ICON_FOLDER, TR_MARGIN + iw / 2, sy + TR_ITEM_SUB_PX / 2 + TR_S(2), 28, TR_GRAY_SECONDARY,
                      TR_GRAY_SURFACE);
        tr_fit(sub, TR_ITEM_SUB_PX, TR_W - 2 * TR_MARGIN - iw - TR_S(10));
        tr_text_on(fb, TR_MARGIN + iw + TR_S(10), sy, TR_ITEM_SUB_PX, sub, EPD_DRAW_ALIGN_LEFT, false, TR_GRAY_SECONDARY,
                   TR_GRAY_SURFACE);
    }
    if (s_feed.next[0]) tr_pager_more(fb, PAGER_Y, s_page, feed_pages());
    else if (feed_pages() > 1) tr_pager(fb, PAGER_Y, s_page, feed_pages());
    two_buttons_icons(fb, s_feed.search[0] ? T("搜索") : NULL, false, TR_ICON_SEARCH, s_depth > 1 ? T("回到首页") : NULL,
                      false, TR_ICON_HOME);
}

static void draw_book(uint8_t* fb) {
    const opds_entry_t* e = &s_feed.entries[s_entry];
    header(fb, feed_name(), T("书的详情"));
    int y = TR_HEAD_BOTTOM - TR_S(20);
    if (s_msg[0]) {
        y += tr_wrap(fb, TR_MARGIN, y, TR_W - 2 * TR_MARGIN, TR_S(26), TR_S(38), s_msg, 2) * TR_S(38) + TR_S(10);
    }
    const int lines = tr_wrap(fb, TR_MARGIN, y + TR_S(20), TR_W - 2 * TR_MARGIN, TR_S(36), TR_S(50), e->title, 3);
    y += TR_S(20) + (lines > 0 ? lines : 1) * TR_S(50);
    if (e->author[0]) {
        char a[100];
        copy(a, sizeof(a), e->author);
        tr_fit(a, TR_S(28), TR_W - 2 * TR_MARGIN);
        tr_text_dim(fb, TR_MARGIN, y + TR_S(6), TR_S(28), a, EPD_DRAW_ALIGN_LEFT);
        y += TR_S(56);
    }
    y += TR_S(24);
    const int room = (BTN_Y - TR_S(30) - y) / TR_S(40);
    if (room > 0) tr_wrap(fb, TR_MARGIN, y, TR_W - 2 * TR_MARGIN, TR_S(26), TR_S(40),
                          e->summary[0] ? e->summary : T("没有简介"), room);
    const char* labels[2] = {NULL, NULL};
    char label[2][32];
    for (int i = 0; i < e->acq_count && i < 2; ++i) {
        snprintf(label[i], sizeof(label[i]), T("下载 %s"), opds_fmt_name(e->acq[i].fmt));
        labels[i] = label[i];
    }
    two_buttons(fb, labels[0], true, labels[1], false);
}

static void draw_wait(uint8_t* fb) {
    tr_net_status_t st;
    tr_net_get_status(&st);
    // 等待中只能取消，页头不写上一层。/ Waiting can only be cancelled, so the header names no level above.
    header(fb, NULL, s_wait == W_SAVE ? T("下载") : cur_src()->name);
    const int y = TR_H / 2 - TR_S(120);
    if (s_wait == W_SAVE) {
        char n[96];
        copy(n, sizeof(n), s_save_name);
        tr_fit(n, TR_S(30), TR_W - 2 * TR_MARGIN);
        tr_text(fb, TR_MARGIN, y - TR_S(70), TR_S(30), n, EPD_DRAW_ALIGN_LEFT, true);
    }
    tr_text(fb, TR_MARGIN, y, TR_S(32), st.message[0] ? st.message : T("连接 Wi-Fi"), EPD_DRAW_ALIGN_LEFT, false);
    if (s_wait == W_SAVE && st.phase == TR_NET_DOWNLOADING) {
        char line[64];
        if (st.total > 0) {
            const int pct = (int)((int64_t)st.current * 100 / st.total);
            tr_progress(fb, TR_MARGIN, y + TR_S(90), TR_W - 2 * TR_MARGIN, pct);
            snprintf(line, sizeof(line), "%d%% · %d KB / %d KB", pct, st.current / 1024, st.total / 1024);
        } else {
            snprintf(line, sizeof(line), "%d KB", st.current / 1024);
        }
        tr_text_dim(fb, TR_MARGIN, y + TR_S(130), TR_S(26), line, EPD_DRAW_ALIGN_LEFT);
    }
    tr_pill(fb, (EpdRect){TR_MARGIN, BTN_Y, TR_W - 2 * TR_MARGIN, BTN_H}, T("取消"), false, TR_BUTTON_PX);
}

static void render(app_ctx_t* ctx, uint8_t* fb) {
    (void)ctx;
    ui_clear_page(fb);
    tr_status_bar(fb);
    switch (s_view) {
    case V_FORM: draw_form(fb); break;
    case V_EDIT: draw_edit(fb); break;
    case V_FEED: draw_feed(fb); break;
    case V_BOOK: draw_book(fb); break;
    case V_WAIT: draw_wait(fb); break;
    default: draw_sources(fb); break;
    }
}

/* ---- 事件 / Events ---- */

static app_redraw_t leave(app_ctx_t* ctx) {
    if (s_from == FROM_SETTINGS) app_tr_settings_open_source();
    ctx->request_app = s_from == FROM_SETTINGS ? &app_tr_settings
                     : tr_nav_tab_app(s_from == FROM_COMICS ? TR_TAB_COMIC : TR_TAB_LIBRARY);
    return APP_REDRAW_NONE;
}

static app_redraw_t back(app_ctx_t* ctx) {
    switch (s_view) {
    case V_EDIT:
        tr_kbd_close(&s_kbd);
        s_view = s_field == F_SEARCH ? V_FEED : V_FORM;
        return APP_REDRAW_PAGE;
    case V_FORM: s_view = V_SOURCES; s_msg[0] = 0; return APP_REDRAW_PAGE;
    case V_BOOK: s_view = V_FEED; s_msg[0] = 0; return APP_REDRAW_PAGE;
    case V_WAIT: tr_net_cancel(); return APP_REDRAW_NONE;
    case V_FEED:
        s_msg[0] = 0;
        if (s_depth > 1) {
            // 回上一层：重新读它。/ Up one level: read it again.
            s_depth--;
            start_feed(s_stack[s_depth - 1], false);
            return APP_REDRAW_PAGE;
        }
        s_view = V_SOURCES;
        return APP_REDRAW_PAGE;
    default: return leave(ctx);
    }
}

static app_redraw_t sources_touch(app_ctx_t* ctx, int x, int y) {
    (void)ctx;
    if (y >= BTN_Y && y < BTN_Y + BTN_H) {
        if (tr_buttons_hit(BTN_Y, 2, (uint16_t)x, (uint16_t)y) != 0 || s_src_err) return APP_REDRAW_NONE;
        if (s_src_n >= OPDS_SOURCE_MAX) {
            snprintf(s_msg, sizeof(s_msg), T("最多保存 %d 个书源"), OPDS_SOURCE_MAX);
            return APP_REDRAW_PAGE;
        }
        open_form(-1);
        return APP_REDRAW_PAGE;
    }
    if (y < LIST_Y) return APP_REDRAW_NONE;
    if (src_pages() > 1) {
        const int by = tr_pager_hit(PAGER_Y, (uint16_t)x, (uint16_t)y), next = s_src_page + by;
        if (by) {
            if (next < 0 || next >= src_pages()) return APP_REDRAW_NONE;
            s_src_page = next;
            return APP_REDRAW_PAGE;
        }
    }
    const int at = (y - LIST_Y) / SRC_ROW_H, row = s_src_page * src_per_page() + at - lead_rows();
    if (at >= src_per_page() || row >= s_src_n) return APP_REDRAW_NONE;
    if (row < 0) {
#ifdef TREADER_FANQIE
        app_fanqie_open(x >= TR_W - TR_MARGIN - EDIT_W, s_from == FROM_SETTINGS);
        ctx->request_app = &app_fanqie;
#endif
        return APP_REDRAW_NONE;
    }
    if (x >= TR_W - TR_MARGIN - EDIT_W) open_form(row);
    else open_source(row);
    return APP_REDRAW_PAGE;
}

static app_redraw_t form_touch(int x, int y) {
    if (y >= BTN_Y && y < BTN_Y + BTN_H) {
        if (x >= TR_W / 2) { save_form(); return APP_REDRAW_PAGE; }
        if (s_form_idx < 0) { s_view = V_SOURCES; s_msg[0] = 0; return APP_REDRAW_PAGE; }
        if (!s_armed) { s_armed = true; return APP_REDRAW_PAGE; }
        delete_form();
        return APP_REDRAW_PAGE;
    }
    if (y < LIST_Y || y >= LIST_Y + 4 * FORM_ROW_H) return APP_REDRAW_NONE;
    s_armed = false;
    open_edit((field_t)((y - LIST_Y) / FORM_ROW_H));
    return APP_REDRAW_PAGE;
}

static app_redraw_t feed_touch(int x, int y) {
    if (y >= BTN_Y && y < BTN_Y + BTN_H) {
        if (x < TR_W / 2) {
            if (!s_feed.search[0]) return APP_REDRAW_NONE;
            open_edit(F_SEARCH);
            return APP_REDRAW_PAGE;
        }
        if (s_depth <= 1) return APP_REDRAW_NONE;
        s_depth = 1;
        start_feed(s_stack[0], false);
        return APP_REDRAW_PAGE;
    }
    const int pg = tr_pager_hit(PAGER_Y, x, y);
    if (pg && (feed_pages() > 1 || s_feed.next[0])) {
        const int next = s_page + pg;
        if (next < 0) return APP_REDRAW_NONE;
        if (next >= feed_pages()) {
            if (!s_feed.next[0]) return APP_REDRAW_NONE;
            // 本页看完了，读书源的下一页。/ This page is done; read the source's next page.
            char url[OPDS_URL_MAX];
            copy(url, sizeof(url), s_feed.next);
            start_feed(url, true);
            return APP_REDRAW_PAGE;
        }
        s_page = next;
        return APP_REDRAW_PAGE;
    }
    if (y < LIST_Y || y >= PAGER_Y - TR_S(10)) return APP_REDRAW_NONE;
    const int row = (y - LIST_Y) / FEED_ROW_H, i = s_page * feed_per_page() + row;
    if (row >= feed_per_page() || i >= s_feed.count) return APP_REDRAW_NONE;
    s_msg[0] = 0;
    const opds_entry_t* e = &s_feed.entries[i];
    if (e->acq_count) {
        s_entry = i;
        s_view = V_BOOK;
        return APP_REDRAW_PAGE;
    }
    char url[OPDS_URL_MAX];
    copy(url, sizeof(url), e->nav);
    start_feed(url, true);
    return APP_REDRAW_PAGE;
}

static app_redraw_t on_touch(app_ctx_t* ctx, const tr_touch_t* touch) {
    const int x = touch->x, y = touch->y;
    if (s_view == V_EDIT) {
        if (tr_header_hit((uint16_t)x, (uint16_t)y)) return back(ctx);
        const tr_kbd_result_t res = tr_kbd_touch(&s_kbd, x, y);
        if (res == TR_KBD_SUBMIT) {
            finish_edit();
            return APP_REDRAW_PAGE;
        }
        if (res != TR_KBD_CHANGED) return APP_REDRAW_NONE;
        render(ctx, ctx->fb);
        return APP_REDRAW_AREA;
    }
    if (tr_header_hit((uint16_t)x, (uint16_t)y)) return back(ctx);
    switch (s_view) {
    case V_SOURCES: return sources_touch(ctx, x, y);
    case V_FORM: return form_touch(x, y);
    case V_FEED: return feed_touch(x, y);
    case V_WAIT:
        if (y >= BTN_Y && y < BTN_Y + BTN_H) tr_net_cancel();
        return APP_REDRAW_NONE;
    case V_BOOK:
        if (y < BTN_Y || y >= BTN_Y + BTN_H) return APP_REDRAW_NONE;
        {
            const int acq = x < TR_W / 2 ? 0 : 1;
            if (acq >= s_feed.entries[s_entry].acq_count) return APP_REDRAW_NONE;
            start_save(acq);
        }
        return APP_REDRAW_PAGE;
    default: return APP_REDRAW_NONE;
    }
}

// 键盘打字只推键盘和输入框那块。/ Typing pushes only the keyboard and field area.
static EpdRect area_hint(app_ctx_t* ctx) {
    (void)ctx;
    return (EpdRect){0, TR_S(70), TR_W, TR_H - TR_S(70)};
}

static app_redraw_t on_key(app_ctx_t* ctx, int key) {
    if (key != UI_KEY_1) return APP_REDRAW_NONE;
    return back(ctx);
}

static app_redraw_t on_tick(app_ctx_t* ctx) {
    (void)ctx;
    tr_time_poll();
    if (s_wait == W_NONE) return APP_REDRAW_NONE;
    tr_net_status_t st;
    tr_net_get_status(&st);
    if (!tr_net_busy() && (st.phase == TR_NET_DONE || st.phase == TR_NET_FAILED)) {
        finish_wait(&st);
        return APP_REDRAW_PAGE;
    }
    // 阶段或进度变了就重画，下载中最多两秒一次。/ Redraw when the phase or progress changes, at most every two seconds
    // while downloading.
    if (st.revision == s_net_rev) return APP_REDRAW_NONE;
    const int64_t now = esp_timer_get_time();
    if (st.phase == TR_NET_DOWNLOADING && now - s_drawn_at < 2000 * 1000) return APP_REDRAW_NONE;
    s_net_rev = st.revision;
    s_drawn_at = now;
    return APP_REDRAW_PAGE;
}

void app_opds_open_sources(void) { s_open_sources = true; }
void app_opds_open_for_comics(void) { s_open_comics = true; }

static void on_enter(app_ctx_t* ctx) {
    (void)ctx;
    s_from = s_open_sources ? FROM_SETTINGS : s_open_comics ? FROM_COMICS : FROM_LIBRARY;
    s_open_sources = s_open_comics = false;
    s_view = V_SOURCES;
    s_wait = W_NONE;
    s_msg[0] = 0;
    s_cur = -1;
    s_src_page = 0;
    load_sources();
}

static void forget_all(void) {
    if (s_wait != W_NONE) tr_net_cancel();
    s_wait = W_NONE;
    opds_feed_free(&s_feed);
    memset(&s_feed, 0, sizeof(s_feed));
    tr_kbd_close(&s_kbd);
    wifi_vault_wipe(&s_form, sizeof(s_form));
    wifi_vault_wipe(s_src, sizeof(s_src));
    s_src_n = 0;
    // 没取走的目录内容也放掉。/ Drop any fetched catalog nobody took.
    uint8_t* data = NULL;
    size_t len = 0;
    if (tr_net_take_fetch(&data, &len, NULL, 0)) heap_caps_free(data);
}

static void page_on_exit(app_ctx_t* ctx) {
    (void)ctx;
    forget_all();
}

// 卡拔掉了：停下载，回到书源列表。/ The card went away: stop downloading and return to the source list.
static void on_media_lost(app_ctx_t* ctx) {
    (void)ctx;
    forget_all();
    s_view = V_SOURCES;
    s_src_err = true;
}

const app_desc_t app_opds = {
    .title = N_("网上书源"),
    .detail = N_("浏览 OPDS 书源，下载图书到书库"),
    .enter_full = true,
    .tab_nav = true,
    .render = render,
    .on_enter = on_enter,
    .on_exit = page_on_exit,
    .on_media_lost = on_media_lost,
    .on_touch = on_touch,
    .on_key = on_key,
    .on_tick = on_tick,
    .area_hint = area_hint,
};
