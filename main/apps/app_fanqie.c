/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：番茄小说页（只在番茄版里），从网上书源列表的“番茄小说”一行进来：搜索，我的番茄书（检查和下载更新），书城榜单
 * （男频 / 女频 › 分类 › 书名和简介 › 详情），下载到书库；行右边的“设置”框进服务器设置。数据和联网在 main/fanqie/。
 *
 * English: The Fanqie page (Fanqie edition only), opened from the "Fanqie" row of the online source list: search, my
 * Fanqie books (checking and downloading updates), the store's rank lists (male / female › category › titles and intros › details)
 * and downloads into the library; the row's "settings" box opens the server settings. Data and networking are in
 * main/fanqie/.
 *
 * 冻结：只在用户点了以后才联网；书城和搜索结果只列文字，封面只给下载到书库的书取；开始联网前先放掉拼音词库，内存
 * 还不够就放掉别的可重建缓存；离开页面就停掉任务；默认服务器只显示“默认服务器”，不显示
 * 地址；设置加密存在 TF 卡上（和书源同一把钥匙），不进 NVS；整页的数据是进页时要的一块 PSRAM，离开时还回。
 * Frozen: goes online only on a tap; the store and search results list text only, with covers fetched just for books
 * downloaded into the library; the pinyin lexicon is dropped before going online, and other rebuildable caches when
 * memory is still short; leaving the page stops the job; the
 * default server shows only as "default server", never its address; settings are encrypted on the TF card (the same key as
 * the sources), never in NVS; the page's data is one PSRAM block taken on entry and returned on exit.
 */

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "app.h"
#include "book_cover.h"
#include "book_store.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "fanqie.h"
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

#define TAG "fanqie_ui"
#define CONF_DIR FQ_CARD "/treader/fanqie"
#define CONF_PATH CONF_DIR "/server.bin"
#define CONF_MAGIC "RPFQ"
#define CONF_TEXT_MAX (sizeof(fq_server_t) + 8)

#define LIST_Y (TR_HEAD_BOTTOM + TR_S(50))
#define BTN_H TR_BUTTON_H
#define BTN_Y TR_BOTTOM_BUTTON_Y(false)
#define PAGER_Y (BTN_Y - TR_S(80))
#define ROW_H TR_S(112)
// 首页：搜索栏、我的番茄书、书城标题、频道、分类。/ Home: search bar, my books, store title, channel, categories.
#define SEARCH_H TR_S(72)
#define MINE_Y (LIST_Y + SEARCH_H + TR_S(20))
#define STORE_Y (MINE_Y + TR_ITEM_H + TR_S(28))
#define CHANNEL_Y (STORE_Y + TR_S(56))
#define CHANNEL_H TR_S(60)
#define CHIPS_Y (CHANNEL_Y + CHANNEL_H + TR_S(20))
#define CHIP_H TR_S(56)
#define CHIP_GAP TR_S(12)
// 榜单页没有底部按钮，翻页器贴着屏幕底。/ The rank page has no buttons, so its pager sits at the screen bottom.
#define LOW_PAGER_Y (TR_H - TR_S(96))
// 文字行最矮多高：书名、作者一行、两行简介。/ The least height of a text row: title, author line and two intro lines.
#define TEXT_ROW_MIN TR_S(160)
#define INTRO_LH TR_S(36)
// 联网和解析要有的连续内存；不够就先回收。/ The contiguous memory networking and parsing want; reclaim when short.
#define JOB_ROOM (1024 * 1024)

extern const app_desc_t app_opds;
void app_opds_open_sources(void);

typedef enum { V_HOME, V_RESULTS, V_SHELF, V_RANK, V_BOOK, V_FORM, V_EDIT, V_WAIT } view_t;
typedef enum { F_URL, F_PASS, F_STORE, F_SEARCH } field_t;

// 整页的数据，进页时一次要好。/ All of the page's data, allocated once on entry.
typedef struct {
    fq_server_t server, form;
    fq_cat_t cats[FQ_CAT_MAX];
    fq_book_t ranks[FQ_BOOK_MAX];
    fq_book_t hits[FQ_BOOK_MAX];
    fq_shelf_t shelf[FQ_SHELF_MAX];
    fq_book_t sel;              // 详情页这本 / The book on the details view
    tr_kbd_t kbd;
    char terms[TR_KBD_TEXT_MAX];
} data_t;

static data_t* m;
static int s_cat_n, s_rank_n, s_hit_n, s_shelf_n;
static char s_date[16];
static int s_cat;               // 打开的分类 / The open category
static int s_page, s_chip_page;
static bool s_male = true;      // 本次开机内记住频道 / The channel is remembered for this boot
static view_t s_view, s_wait_from, s_book_from;
static field_t s_field;
static bool s_open_form, s_from_settings;
static char s_msg[128];

// s_run 是任务跑着，s_queued 是等后台空出来再开始。/ s_run while the job runs, s_queued while waiting for the background to
// free up.
static bool s_run, s_queued;
static fq_op_t s_op;
static uint32_t s_seq;
static bool s_one;              // 只更新详情页这本 / Update only the book on the details view
static uint32_t s_net_rev;
static int64_t s_drawn_at;

/* ---- 设置文件 / Settings file ---- */

static void load_server(void) {
    memset(&m->server, 0, sizeof(m->server));
    FILE* f = fopen(CONF_PATH, "rb");
    if (!f) return;
    uint8_t box[CONF_TEXT_MAX + WIFI_VAULT_SEAL_EXTRA + 1], key[WIFI_VAULT_KEY_LEN];
    char text[CONF_TEXT_MAX];
    const size_t n = fread(box, 1, sizeof(box), f);
    fclose(f);
    size_t len = 0;
    if (n < sizeof(box) && tr_wifi_secret_key(key, false) &&
        wifi_vault_unseal(key, CONF_MAGIC, box, n, text, sizeof(text), &len) == WIFI_VAULT_OK)
        fq_server_decode(text, len, &m->server);
    wifi_vault_wipe(key, sizeof(key));
    wifi_vault_wipe(text, sizeof(text));
}

static bool save_server(const fq_server_t* s) {
    // 全空就是用默认的，不留文件。/ All empty means the defaults: keep no file.
    if (!s->url[0] && !s->pass[0] && !s->store[0]) return unlink(CONF_PATH) == 0 || access(CONF_PATH, F_OK) != 0;
    char text[CONF_TEXT_MAX];
    uint8_t box[CONF_TEXT_MAX + WIFI_VAULT_SEAL_EXTRA], key[WIFI_VAULT_KEY_LEN];
    size_t out = 0;
    const size_t len = fq_server_encode(s, text, sizeof(text));
    bool ok = len && tr_wifi_secret_key(key, true) &&
              wifi_vault_seal(key, CONF_MAGIC, text, len, box, sizeof(box), &out) == WIFI_VAULT_OK;
    wifi_vault_wipe(key, sizeof(key));
    wifi_vault_wipe(text, sizeof(text));
    if (!ok) return false;
    mkdir(FQ_CARD "/treader", 0775);
    mkdir(CONF_DIR, 0775);
    FILE* f = fopen(CONF_PATH ".tmp", "wb");
    ok = f && fwrite(box, 1, out, f) == out;
    if (f && fclose(f)) ok = false;
    if (!ok) { unlink(CONF_PATH ".tmp"); return false; }
    unlink(CONF_PATH);
    return rename(CONF_PATH ".tmp", CONF_PATH) == 0;
}

/* ---- 数据 / Data ---- */

static void load_shelf(void) { s_shelf_n = fq_shelf_load(m->shelf, FQ_SHELF_MAX); }

static const fq_shelf_t* owned(const char* id) {
    for (int i = 0; i < s_shelf_n; i++) if (!strcmp(m->shelf[i].id, id)) return &m->shelf[i];
    return NULL;
}

static int pending_books(void) {
    int n = 0;
    for (int i = 0; i < s_shelf_n; i++) n += fq_wants(&m->shelf[i]);
    return n;
}

// 本机这本有几章、有几章新的、几章没下到。/ Chapters in the local copy, new ones, and ones not fetched.
static void mine_line(const fq_shelf_t* b, char* out, size_t cap) {
    const int fresh = fq_pending(b);
    if (b->missing > 0 && fresh) snprintf(out, cap, T("%d 章 · 有 %d 章新的 · %d 章没下到"), b->chapters, fresh, b->missing);
    else if (b->missing > 0) snprintf(out, cap, T("%d 章 · %d 章没下到"), b->chapters, b->missing);
    else if (fresh) snprintf(out, cap, T("%d 章 · 有 %d 章新的"), b->chapters, fresh);
    else snprintf(out, cap, T("%d 章"), b->chapters);
}

/* ---- 任务 / Jobs ---- */

// 任务前后各记一次内存，长期用下来看有没有越用越少。/ Log memory before and after each job, to show whether it shrinks
// over long use.
static void log_mem(const char* when) {
    ESP_LOGI(TAG, "job %d %s: psram free %u largest %u, internal largest %u", (int)s_op, when,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
}

// 后台空着就真正开始排着的任务。/ Actually start the queued job once the background is free.
static void try_start(void) {
    if (tr_net_busy()) return;
    s_queued = false;
    mem_reclaim_room(JOB_ROOM, "fanqie");
    log_mem("start");
    fq_req_t req = {.op = s_op, .server = &m->server};
    if (s_op == FQ_SEARCH) req.text = m->terms;
    if (s_op == FQ_DOWNLOAD) req.book = &m->sel;
    if (s_op == FQ_UPDATE && s_one) req.text = m->sel.id;
    if (s_op == FQ_RANK && s_cat >= 0) req.cat = &m->cats[s_cat];
    const esp_err_t err = fq_start(&req);
    if (err == ESP_OK) {
        s_run = true;
        s_seq = tr_net_seq();
        return;
    }
    s_view = s_wait_from;
    snprintf(s_msg, sizeof(s_msg), "%s", err == ESP_ERR_NOT_SUPPORTED ? T("还没有下载器：回上一层点“设置”填地址") : T("内存不足"));
}

static app_redraw_t begin(fq_op_t op) {
    s_op = op;
    s_wait_from = s_view;
    s_view = V_WAIT;
    s_msg[0] = 0;
    s_net_rev = 0;
    s_queued = true;
    book_cover_drop_pending();
    try_start();
    return APP_REDRAW_PAGE;
}

static app_redraw_t cancel_wait(void) {
    if (s_queued) {
        // 还没开始就不做了。/ Not started yet: just drop it.
        s_queued = false;
        s_view = s_wait_from;
        return APP_REDRAW_PAGE;
    }
    tr_net_cancel();
    return APP_REDRAW_NONE;
}

static void load_index(void) {
    s_cat_n = fq_index_load(m->cats, FQ_CAT_MAX, s_date, sizeof(s_date));
    s_chip_page = 0;
}

static app_redraw_t show_rank(void) {
    s_rank_n = fq_rank_load(&m->cats[s_cat], m->ranks, FQ_BOOK_MAX);
    s_page = 0;
    s_view = V_RANK;
    return APP_REDRAW_PAGE;
}

// 前台任务结束。/ The foreground job ended.
static void finish(const tr_net_status_t* st) {
    s_run = false;
    s_view = s_wait_from;
    const bool ok = st->phase == TR_NET_DONE;
    // 自己取消的不提示。/ Say nothing about the user's own cancel.
    snprintf(s_msg, sizeof(s_msg), "%s", st->error == ESP_ERR_INVALID_STATE ? "" : st->message);
    switch (s_op) {
    case FQ_SEARCH: {
        fq_book_t* hits;
        const int n = fq_take_hits(&hits);
        if (ok && n >= 0) {
            memcpy(m->hits, hits, (size_t)n * sizeof(*hits));
            s_hit_n = n;
            s_page = 0;
            s_view = V_RESULTS;
        }
        heap_caps_free(hits);
        break;
    }
    case FQ_DOWNLOAD: case FQ_UPDATE: case FQ_CHECK:
        // 失败前也可能已经更新了几本；检查更新也会重下没下全的书。/ Some books may have been updated before a failure; a check
        // fetches incomplete books again too.
        load_shelf();
        book_store_notify_changed();
        break;
    case FQ_RANK:
        if (!ok) break;
        if (s_cat < 0) load_index();
        else show_rank();
        break;
    default: break;
    }
}

/* ---- 绘制小件 / Drawing helpers ---- */

static void sub_line(uint8_t* fb, const char* dim) {
    char line[160];
    fq_copy(line, sizeof(line), s_msg[0] ? s_msg : dim);
    if (!line[0]) return;
    const int px = tr_fit_shrink(line, TR_S(26), TR_W - 2 * TR_MARGIN), y = TR_HEAD_BOTTOM + (TR_S(26) - px) / 2;
    if (s_msg[0]) tr_text(fb, TR_MARGIN, y, px, line, EPD_DRAW_ALIGN_LEFT, false);
    else tr_text_dim(fb, TR_MARGIN, y, px, line, EPD_DRAW_ALIGN_LEFT);
}

static void two_buttons(uint8_t* fb, const char* left, bool left_filled, const char* right, bool right_filled) {
    const int w = (TR_W - 2 * TR_MARGIN - TR_S(20)) / 2;
    const char* labels[2] = {left, right};
    const bool filled[2] = {left_filled, right_filled};
    for (int i = 0; i < 2; ++i) {
        if (!labels[i]) continue;
        int px = TR_BUTTON_PX;
        while (px > 18 && ttf_text_width_px(px, labels[i]) > w - TR_S(16)) px--;
        tr_pill(fb, (EpdRect){TR_MARGIN + i * (w + TR_S(20)), BTN_Y, w, BTN_H}, labels[i], filled[i], px);
    }
}

// 底部按钮命中哪一格，没点中 -1。/ Which bottom button was hit, or -1.
static int button_hit(int x, int y) { return y < BTN_Y || y >= BTN_Y + BTN_H ? -1 : x < TR_W / 2 ? 0 : 1; }

static void draw_text_fit(uint8_t* fb, int x, int y, int px, int w, const char* text, bool dim, bool bold) {
    char line[160];
    fq_copy(line, sizeof(line), text);
    tr_fit(line, px, w);
    if (dim) tr_text_dim(fb, x, y, px, line, EPD_DRAW_ALIGN_LEFT);
    else tr_text(fb, x, y, px, line, EPD_DRAW_ALIGN_LEFT, bold);
}

/* ---- 首页 / Home ---- */

// 排分类按钮：返回这个频道第 k 个在哪、在第几页；放不下分页，底下留出翻页器。/ Lay out the category buttons: the rect
// and page of the channel's k-th one; when they do not fit they are paged with room for the pager.
static int chips(EpdRect* rects, int* idx, int* page, int* pages) {
    int bottom = TR_H - TR_S(30), n = 0, p = 0;
    for (int pass = 0; pass < 2; pass++) {
        int x = TR_MARGIN, y = CHIPS_Y;
        n = p = 0;
        for (int i = 0; i < s_cat_n; i++) {
            if (m->cats[i].male != s_male) continue;
            const int w = ttf_text_width_px(TR_S(28), m->cats[i].name) + TR_S(40);
            if (x + w > TR_W - TR_MARGIN) { x = TR_MARGIN; y += CHIP_H + CHIP_GAP; }
            if (y + CHIP_H > bottom) { x = TR_MARGIN; y = CHIPS_Y; p++; }
            rects[n] = (EpdRect){x, y, w, CHIP_H};
            page[n] = p;
            idx[n++] = i;
            x += w + CHIP_GAP;
        }
        if (!p) break;
        bottom = LOW_PAGER_Y - TR_S(10);
    }
    *pages = p + 1;
    return n;
}

static void draw_home(uint8_t* fb) {
    tr_header(fb, T("网上书源"), T("番茄小说"));
    sub_line(fb, T("书下载后在书库里看"));
    const EpdRect bar = {TR_MARGIN, LIST_Y, TR_W - 2 * TR_MARGIN, SEARCH_H};
    tr_field(fb, bar);
    tr_icon(fb, TR_ICON_SEARCH, bar.x + TR_S(40), bar.y + bar.height / 2, false);
    draw_text_fit(fb, bar.x + TR_S(76), bar.y + (bar.height - TR_S(30)) / 2 - TR_S(2), TR_S(30), bar.width - TR_S(96),
                  T("搜索书名或作者"), true, false);
    char line[96];
    int fresh = 0, partial = 0;
    for (int i = 0; i < s_shelf_n; i++) {
        fresh += fq_pending(&m->shelf[i]) > 0;
        partial += m->shelf[i].missing > 0;
    }
    if (!s_shelf_n) snprintf(line, sizeof(line), "%s", T("还没有下载过"));
    else if (fresh) snprintf(line, sizeof(line), T("%d 本 · %d 本有新章节"), s_shelf_n, fresh);
    else if (partial) snprintf(line, sizeof(line), T("%d 本 · %d 本没下全"), s_shelf_n, partial);
    else snprintf(line, sizeof(line), T("%d 本"), s_shelf_n);
    tr_item_rules(fb, MINE_Y, TR_ITEM_H, 1);
    tr_item(fb, MINE_Y, TR_ITEM_H, T("我的番茄书"), line, TR_W - TR_MARGIN - TR_S(30), false, false);
    tr_chevron_small(fb, TR_W - TR_MARGIN - TR_S(6), MINE_Y + TR_ITEM_H / 2, TR_S(8), TR_GRAY_SECONDARY);

    // 书城标题一行：名字、榜单日期、右边“刷新”。/ The store's title row: name, rank date and "refresh" on the right.
    tr_text(fb, TR_MARGIN, STORE_Y, TR_S(36), T("书城"), EPD_DRAW_ALIGN_LEFT, true);
    tr_text(fb, TR_W - TR_MARGIN, STORE_Y + TR_S(4), TR_S(28), T("刷新"), EPD_DRAW_ALIGN_RIGHT, false);
    if (s_cat_n > 0 && s_date[0])
        tr_text_dim(fb, TR_MARGIN + ttf_text_width_px(TR_S(36), T("书城")) + TR_S(30), STORE_Y + TR_S(8), TR_S(24), s_date,
                    EPD_DRAW_ALIGN_LEFT);
    if (s_cat_n <= 0) {
        tr_wrap(fb, TR_MARGIN, CHANNEL_Y + TR_S(10), TR_W - 2 * TR_MARGIN, TR_S(28), TR_S(42),
                T("点“刷新”获取榜单分类。取过的榜单存在 TF 卡上，再看不用联网。"), 4);
        return;
    }
    const char* labels[2] = {T("男频"), T("女频")};
    tr_segment(fb, (EpdRect){TR_MARGIN, CHANNEL_Y, TR_W - 2 * TR_MARGIN, CHANNEL_H}, labels, 2, s_male ? 0 : 1);
    EpdRect rects[FQ_CAT_MAX];
    int idx[FQ_CAT_MAX], page[FQ_CAT_MAX], pages;
    const int n = chips(rects, idx, page, &pages);
    for (int k = 0; k < n; k++)
        if (page[k] == s_chip_page) tr_pill(fb, rects[k], m->cats[idx[k]].name, false, TR_S(28));
    if (pages > 1) tr_pager(fb, LOW_PAGER_Y, s_chip_page, pages);
}

/* ---- 列表 / Lists ---- */

static int row_count(void) { return s_view == V_RANK ? s_rank_n : s_view == V_RESULTS ? s_hit_n : s_shelf_n; }
// 列表占到哪：榜单页没有底部按钮。/ Where the list ends: the rank page has no bottom buttons.
static int list_room(void) { return (s_view == V_RANK ? LOW_PAGER_Y - TR_S(10) : PAGER_Y) - LIST_Y; }
static int rows_per(void) {
    const int n = list_room() / (s_view == V_SHELF ? ROW_H : TEXT_ROW_MIN);
    return n > 0 ? n : 1;
}
static int row_h(void) { return s_view == V_SHELF ? ROW_H : list_room() / rows_per(); }

static int page_count(void) {
    if (s_view == V_HOME) {
        EpdRect rects[FQ_CAT_MAX];
        int idx[FQ_CAT_MAX], page[FQ_CAT_MAX], pages;
        chips(rects, idx, page, &pages);
        return pages;
    }
    const int n = row_count(), per = rows_per();
    return n > 0 ? (n + per - 1) / per : 1;
}

// 书架一行：左边小封面，右边书名和一行灰字。/ A shelf row: a small cover, then the title over a gray line.
static void draw_row(uint8_t* fb, int y, const char* cover, const char* title, const char* sub) {
    const int ch = ROW_H - TR_S(16), cw = ch * 3 / 4, x = TR_MARGIN + cw + TR_S(20), w = TR_W - TR_MARGIN - x;
    tr_book_mini_cover(fb, (EpdRect){TR_MARGIN, y + TR_S(8), cw, ch}, cover, title, false);
    const int top = y + (ROW_H - TR_S(34) - TR_S(26) - TR_S(12)) / 2;
    draw_text_fit(fb, x, top, TR_S(34), w, title, false, false);
    draw_text_fit(fb, x, top + TR_S(34) + TR_S(12), TR_S(26), w, sub, true, false);
}

// 榜单和搜索结果：每本书名、一行灰字、下面几行简介，不要封面。/ Rank lists and search results: each book's title, a gray
// line and a few lines of its intro, without covers.
static void draw_books(uint8_t* fb, const fq_book_t* books, bool ranked) {
    const int per = rows_per(), h = row_h(), first = s_page * per, w = TR_W - 2 * TR_MARGIN;
    const int n = row_count() - first < per ? row_count() - first : per;
    if (n > 0) tr_item_rules(fb, LIST_Y, h, n);
    for (int i = 0; i < n; i++) {
        const fq_book_t* b = &books[first + i];
        const int y = LIST_Y + i * h + TR_S(14);
        char line[160];
        if (ranked) snprintf(line, sizeof(line), "%d. %s", first + i + 1, b->title);
        else fq_copy(line, sizeof(line), b->title);
        draw_text_fit(fb, TR_MARGIN, y, TR_S(34), w, line, false, true);
        int at = snprintf(line, sizeof(line), "%s", b->author);
        if (!ranked && b->category[0]) at += snprintf(line + at, sizeof(line) - at, "%s%s", at ? " · " : "", b->category);
        const char* dot = at ? " · " : "";
        if (owned(b->id)) {
            snprintf(line + at, sizeof(line) - at, "%s%s", dot, T("已在书库"));
        } else if (b->reads[0]) {
            at += snprintf(line + at, sizeof(line) - at, "%s", dot);
            snprintf(line + at, sizeof(line) - at, T("在读 %s"), b->reads);
        } else if (b->chapters) {
            snprintf(line + at, sizeof(line) - at, "%s%s", dot, b->finished ? T("完结") : T("连载中"));
        }
        draw_text_fit(fb, TR_MARGIN, y + TR_S(44), TR_S(24), w, line, true, false);
        // 简介里的换行当空格，免得一行只有几个字。/ Line breaks in the intro become spaces so no line holds just a few words.
        char intro[sizeof(b->intro)];
        fq_copy(intro, sizeof(intro), b->intro);
        for (char* p = intro; *p; p++) if (*p == '\n' || *p == '\r' || *p == '\t') *p = ' ';
        const int lines = (h - TR_S(14) - TR_S(78) - TR_S(4)) / INTRO_LH;
        if (intro[0] && lines > 0) tr_wrap(fb, TR_MARGIN, y + TR_S(78), w, TR_S(25), INTRO_LH, intro, lines);
    }
}

static void draw_results(uint8_t* fb) {
    tr_header(fb, T("番茄小说"), T("搜索结果"));
    sub_line(fb, m->terms);
    if (!s_hit_n) tr_text_dim(fb, TR_W / 2, LIST_Y + TR_S(120), TR_S(30), T("没有找到"), EPD_DRAW_ALIGN_CENTER);
    draw_books(fb, m->hits, false);
    if (page_count() > 1) tr_pager(fb, PAGER_Y, s_page, page_count());
    two_buttons(fb, T("重新搜索"), false, NULL, false);
}

static void draw_shelf(uint8_t* fb) {
    tr_header(fb, T("番茄小说"), T("我的番茄书"));
    char line[96];
    snprintf(line, sizeof(line), T("%d 本"), s_shelf_n);
    sub_line(fb, line);
    if (!s_shelf_n)
        tr_wrap(fb, TR_MARGIN, LIST_Y + TR_S(60), TR_W - 2 * TR_MARGIN, TR_S(28), TR_S(42),
                T("还没有下载过番茄小说。搜索或在书城里找一本，下载后会列在这里。"), 3);
    const int per = rows_per(), first = s_page * per, n = s_shelf_n - first < per ? s_shelf_n - first : per;
    if (n > 0) tr_item_rules(fb, LIST_Y, ROW_H, n);
    for (int i = 0; i < n; i++) {
        const fq_shelf_t* b = &m->shelf[first + i];
        char path[FQ_FILE_LEN + 32];
        snprintf(path, sizeof(path), FQ_BOOKS_DIR "/%s", b->file);
        mine_line(b, line, sizeof(line));
        draw_row(fb, LIST_Y + i * ROW_H, path, b->title, line);
    }
    if (page_count() > 1) tr_pager(fb, PAGER_Y, s_page, page_count());
    if (s_shelf_n) two_buttons(fb, T("检查更新"), !pending_books(), pending_books() ? T("下载更新") : NULL, true);
}

/* ---- 榜单 / Rank list ---- */

static void draw_rank(uint8_t* fb) {
    tr_header(fb, T("番茄小说"), m->cats[s_cat].name);
    char line[160];
    snprintf(line, sizeof(line), "%s · %s", m->cats[s_cat].male ? T("男频") : T("女频"), s_date);
    sub_line(fb, line);
    if (s_rank_n <= 0) tr_text_dim(fb, TR_W / 2, LIST_Y + TR_S(120), TR_S(30), T("没有书"), EPD_DRAW_ALIGN_CENTER);
    draw_books(fb, m->ranks, true);
    if (page_count() > 1) tr_pager(fb, LOW_PAGER_Y, s_page, page_count());
}

/* ---- 详情 / Details ---- */

static void draw_book(uint8_t* fb) {
    const fq_book_t* b = &m->sel;
    const fq_shelf_t* mine = owned(b->id);
    tr_header(fb, s_book_from == V_RESULTS ? T("搜索结果") : s_book_from == V_SHELF ? T("我的番茄书") : m->cats[s_cat].name,
              T("书的详情"));
    sub_line(fb, "");
    char path[FQ_FILE_LEN + 32], line[160];
    // 只有下载到书库的书有封面；没下载的文字占满一行。/ Only books in the library have a cover; for others the text takes the
    // full width.
    const EpdRect cover = {TR_MARGIN, LIST_Y, 210, 280};
    if (mine) {
        snprintf(path, sizeof(path), FQ_BOOKS_DIR "/%s", mine->file);
        tr_book_cover(fb, cover, path, b->title, b->author, "TXT", false);
    }
    const int x = mine ? cover.x + cover.width + 28 : TR_MARGIN, w = TR_W - TR_MARGIN - x;
    int y = LIST_Y + tr_wrap(fb, x, LIST_Y, w, TR_S(36), TR_S(48), b->title, 3) * TR_S(48) + TR_S(10);
    if (b->author[0]) { draw_text_fit(fb, x, y, TR_S(28), w, b->author, false, false); y += TR_S(44); }
    if (b->category[0]) { draw_text_fit(fb, x, y, TR_S(26), w, b->category, true, false); y += TR_S(40); }
    line[0] = 0;
    if (mine) mine_line(mine, line, sizeof(line));
    else if (b->chapters) snprintf(line, sizeof(line), "%s · ", b->finished ? T("完结") : T("连载中"));
    if (!mine && b->chapters) {
        const size_t at = strlen(line);
        snprintf(line + at, sizeof(line) - at, T("%d 章"), b->chapters);
    }
    // 一行放不下就把最后一段（几章没下到）挪到下一行。/ When it does not fit, the last part (chapters not fetched) moves to the
    // next line.
    char* tail = NULL;
    if (mine && ttf_text_width_px(TR_S(26), line) > w)
        for (char* p = line; (p = strstr(p, " · ")); p++) tail = p;
    if (tail) *tail = 0;
    if (line[0]) { draw_text_fit(fb, x, y, TR_S(26), w, line, true, false); y += TR_S(40); }
    if (tail) { draw_text_fit(fb, x, y, TR_S(26), w, tail + strlen(" · "), true, false); y += TR_S(40); }
    if (b->words >= 10000) snprintf(line, sizeof(line), T("%d 万字"), (int)(b->words / 10000));
    else if (b->reads[0]) snprintf(line, sizeof(line), T("在读 %s"), b->reads);
    else line[0] = 0;
    if (line[0]) { draw_text_fit(fb, x, y, TR_S(26), w, line, true, false); y += TR_S(40); }
    if (mine && y < cover.y + cover.height) y = cover.y + cover.height;
    y += TR_S(28);
    const int lines = (BTN_Y - TR_S(24) - y) / TR_S(42);
    if (lines > 0 && b->intro[0]) tr_wrap(fb, TR_MARGIN, y, TR_W - 2 * TR_MARGIN, TR_S(27), TR_S(42), b->intro, lines);
    if (!mine) two_buttons(fb, T("下载到书库"), true, NULL, false);
    else two_buttons(fb, T("开始阅读"), true, fq_wants(mine) ? T("下载更新") : NULL, false);
}

/* ---- 设置 / Settings ---- */

static void draw_form(uint8_t* fb) {
    tr_header(fb, T("网上书源"), T("番茄小说设置"));
    sub_line(fb, T("点一行修改"));
    static const char* const LABELS[3] = {N_("下载器地址"), N_("下载器密码"), N_("书城榜单地址")};
    const fq_server_t* f = &m->form;
    const char* fallback = fq_has_default() ? T("默认服务器") : T("未填写");
    const char* values[3] = {f->url[0] ? f->url : fallback, f->pass[0] ? "••••••" : f->url[0] ? T("没有密码") : fallback,
                             f->store[0] ? f->store : T("默认榜单")};
    tr_item_rules(fb, LIST_Y, TR_ITEM_H, 3);
    for (int i = 0; i < 3; i++)
        tr_item(fb, LIST_Y + i * TR_ITEM_H, TR_ITEM_H, T(LABELS[i]),
                i == F_PASS ? values[i] : tr_tail_fit(values[i], TR_ITEM_SUB_PX, TR_W - 2 * TR_MARGIN), TR_W - TR_MARGIN, false,
                false);
    const int y = LIST_Y + 3 * TR_ITEM_H + TR_S(24), lines = (BTN_Y - TR_S(12) - y) / TR_S(38);
    if (lines > 0)
        tr_wrap(fb, TR_MARGIN, y, TR_W - 2 * TR_MARGIN, TR_S(26), TR_S(38),
                T("下载器是自己部署的 Tomato-Novel-Downloader，填网页版的地址和密码；留空用默认的。"
                  "密码加密存在 TF 卡上，只发给这个地址。"), lines < 6 ? lines : 6);
    two_buttons(fb, T("恢复默认"), false, T("保存"), true);
}

static void draw_edit(uint8_t* fb) {
    static const char* const HINTS[4] = {N_("下载器地址"), N_("下载器密码"), N_("书城榜单地址"), N_("搜索书名或作者")};
    tr_header(fb, s_field == F_SEARCH ? T("番茄小说") : T("番茄小说设置"), T(HINTS[s_field]));
    const int room = TR_KBD_TOP - TR_S(6);
    int fh = TR_S(80), fy = TR_HEAD_BOTTOM;
    if (fy + fh > room) { fh = TR_S(72); fy = room - fh; }
    const EpdRect f = {TR_MARGIN, fy, TR_W - 2 * TR_MARGIN, fh};
    tr_field(fb, f);
    const char* tail = tr_tail_fit(m->kbd.text, TR_S(34), f.width - TR_S(60));
    const int ty = f.y + (fh - TR_S(34)) / 2 - TR_S(2);
    tr_text(fb, f.x + TR_S(20), ty, TR_S(34), tail, EPD_DRAW_ALIGN_LEFT, false);
    epd_fill_rect((EpdRect){f.x + TR_S(22) + ttf_text_width_px(TR_S(34), tail), ty - TR_S(2), 3, TR_S(44)}, UI_GRAY_BLACK,
                  fb);
    tr_kbd_draw(fb, &m->kbd);
}

static void open_form(void) {
    m->form = m->server;
    s_msg[0] = 0;
    s_view = V_FORM;
}

static void open_edit(field_t f) {
    s_field = f;
    s_wait_from = s_view;   // 编辑完回到哪 / Where to return after editing
    const char* init = f == F_URL ? m->form.url : f == F_PASS ? m->form.pass : f == F_STORE ? m->form.store : m->terms;
    const bool url = f == F_URL || f == F_STORE;
    tr_kbd_open(&m->kbd, url && !init[0] ? "https://" : init, f == F_SEARCH, f == F_SEARCH ? T("搜索") : T("确定"));
    s_msg[0] = 0;
    s_view = V_EDIT;
}

static app_redraw_t finish_edit(void) {
    char text[TR_KBD_TEXT_MAX];
    fq_copy(text, sizeof(text), m->kbd.text);
    tr_kbd_close(&m->kbd);
    s_view = s_wait_from;
    app_redraw_t out = APP_REDRAW_PAGE;
    if (s_field == F_SEARCH) {
        fq_copy(m->terms, sizeof(m->terms), text);
        if (m->terms[0]) out = begin(FQ_SEARCH);
    } else if (s_field == F_PASS) {
        fq_copy(m->form.pass, sizeof(m->form.pass), text);
    } else {
        char url[FQ_URL_LEN];
        fq_copy(url, sizeof(url), text);
        if (!fq_url_tidy(url, sizeof(url), s_field == F_STORE))
            snprintf(s_msg, sizeof(s_msg), "%s", T("地址不对，要以 http:// 或 https:// 开头"));
        else snprintf(s_field == F_URL ? m->form.url : m->form.store, FQ_URL_LEN, "%s", url);
    }
    wifi_vault_wipe(text, sizeof(text));
    return out;
}

static app_redraw_t save_form(app_ctx_t* ctx);

/* ---- 等待 / Waiting ---- */

// 居中换行，英文在空格处断，最多 max 行，放不下的截断；返回行数；fb 为 NULL 时只数行。/ Wrap centered text, breaking English at spaces, into at
// most max lines and cutting the rest; returns the lines drawn. With a NULL fb it
// only counts them.
static int wrap_center(uint8_t* fb, int y, int px, int line_h, int w, const char* text, int max, bool bold, bool dim) {
    int n = 0;
    while (*text && n < max) {
        char line[256];
        size_t len = 0, space = 0;
        while (text[len] && len + 5 < sizeof(line)) {
            size_t next = len + 1;
            while (((unsigned char)text[next] & 0xC0) == 0x80) next++;
            memcpy(line, text, next);
            line[next] = 0;
            if (ttf_text_width_px(px, line) > w) break;
            if (text[len] == ' ') space = len;
            len = next;
        }
        if (n == max - 1 && text[len]) {
            fq_copy(line, sizeof(line), text);
            tr_fit(line, px, w);
            len = strlen(text);
        } else {
            if (text[len] && text[len] != ' ' && space) len = space;
            if (!len) break;
            memcpy(line, text, len);
            line[len] = 0;
        }
        const int at = y + n++ * line_h;
        if (!fb) {}
        else if (dim) tr_text_dim(fb, TR_W / 2, at, px, line, EPD_DRAW_ALIGN_CENTER);
        else tr_text(fb, TR_W / 2, at, px, line, EPD_DRAW_ALIGN_CENTER, bold);
        text += len;
        while (*text == ' ') text++;
    }
    return n;
}

// 等待页居中的一块：灰底圆角块里一个大图标，下面写在找或在下什么、进行到哪一步，下载时接着是进度条。从 y 画起，返回下沿；
// fb 为 NULL 时只量高度。
// The centered block of the waiting page: a large icon on a gray rounded tile, then what is being searched or
// downloaded, the current step and, while downloading, the progress bar. Drawn from y, returning its bottom; with a
// NULL fb it only measures.
static int wait_body(uint8_t* fb, int y, int box, tr_icon_t icon, const char* name, const tr_net_status_t* st, bool fetching) {
    const int w = TR_W - 2 * TR_MARGIN;
    if (fb) {
        ui_fill_round_rect(fb, (EpdRect){(TR_W - box) / 2, y, box, box}, box / 4, TR_GRAY_SURFACE);
        tr_icon_sized(fb, icon, TR_W / 2, y + box / 2, box >= TR_S(150) ? 96 : 64, UI_GRAY_BLACK, TR_GRAY_SURFACE);
    }
    y += box + TR_S(40);
    y += wrap_center(fb, y, TR_S(40), TR_S(54), w, name, 2, true, false) * TR_S(54) + TR_S(14);
    y += wrap_center(fb, y, TR_S(30), TR_S(42), w,
                     !s_run ? T("等后台联网结束") : st->message[0] ? st->message : T("连接 Wi-Fi"), 2, false, false) * TR_S(42);
    if (st->phase == TR_NET_DOWNLOADING && st->current > 0) {
        char line[64];
        y += TR_S(30);
        if (st->total > 0) {
            const int pct = (int)((int64_t)st->current * 100 / st->total);
            if (fb) tr_progress(fb, TR_MARGIN + TR_S(40), y, w - TR_S(80), pct);
            y += TR_S(30);
            snprintf(line, sizeof(line), "%d%% · %d KB / %d KB", pct, st->current / 1024, st->total / 1024);
        } else {
            snprintf(line, sizeof(line), "%d KB", st->current / 1024);
        }
        y += wrap_center(fb, y, TR_S(26), TR_S(38), w, line, 1, false, true) * TR_S(38);
    } else if (fetching) {
        y += TR_S(22);
        y += wrap_center(fb, y, TR_S(26), TR_S(38), w, T("下载器要先抓完整本书，长的要等几分钟。取消就不下了。"), 4, false, true) * TR_S(38);
    }
    return y;
}

static void draw_wait(uint8_t* fb) {
    tr_net_status_t st = {0};
    if (s_run) tr_net_get_status(&st);
    static const struct { const char* title; tr_icon_t icon; } LOOKS[] = {
        [FQ_SEARCH] = {N_("搜索"), TR_ICON_SEARCH}, [FQ_DOWNLOAD] = {N_("下载"), TR_ICON_IMPORT},
        [FQ_CHECK] = {N_("检查更新"), TR_ICON_REFRESH}, [FQ_UPDATE] = {N_("下载更新"), TR_ICON_IMPORT},
        [FQ_RANK] = {N_("书城"), TR_ICON_BOOKS},
    };
    const char* title = T(LOOKS[s_op].title);
    // 更新好几本时，写明正在下哪本、第几本。/ Updating several books: say which one is being fetched and its number.
    char now[FQ_TITLE_LEN] = "", head[64];
    int at = 0, total = 0;
    // 检查更新查完接着重下没下全的书时也一样。/ Likewise when a check goes on to fetch incomplete books again.
    const bool several = (s_op == FQ_CHECK || (s_op == FQ_UPDATE && !s_one)) && s_run && fq_updating(now, sizeof(now), &at, &total);
    const bool fetching = s_op == FQ_DOWNLOAD || s_op == FQ_UPDATE || several;
    if (several && total > 1) {
        snprintf(head, sizeof(head), "%s · %d/%d", title, at, total);
        tr_header(fb, NULL, head);
    } else tr_header(fb, NULL, title);
    const char* name = s_op == FQ_SEARCH ? m->terms : s_op == FQ_DOWNLOAD || (s_op == FQ_UPDATE && s_one) ? m->sel.title :
                       s_op == FQ_RANK && s_cat >= 0 ? m->cats[s_cat].name : title;
    if (now[0]) name = now;
    if (!name[0]) name = title;
    // 在页头和按钮之间居中（略偏上）；显示大小放大后放不下就缩小图标块。/ Centered between the header and the button, slightly
    // high; the icon tile shrinks when the enlarged text needs the room.
    const int top = LIST_Y - TR_S(30), room = BTN_Y - TR_S(20) - top;
    int box = TR_S(176), h;
    while ((h = wait_body(NULL, 0, box, LOOKS[s_op].icon, name, &st, fetching)) > room && box > TR_S(90)) box -= TR_S(20);
    wait_body(fb, top + (room > h ? (room - h) * 2 / 5 : 0), box, LOOKS[s_op].icon, name, &st, fetching);
    tr_pill(fb, (EpdRect){TR_MARGIN, BTN_Y, TR_W - 2 * TR_MARGIN, BTN_H}, T("取消"), false, TR_BUTTON_PX);
}

static void render(app_ctx_t* ctx, uint8_t* fb) {
    (void)ctx;
    ui_clear_page(fb);
    tr_status_bar(fb);
    if (!m) {
        tr_header(fb, T("网上书源"), T("番茄小说"));
        tr_text(fb, TR_MARGIN, LIST_Y, TR_S(30), T("内存不足"), EPD_DRAW_ALIGN_LEFT, false);
        return;
    }
    switch (s_view) {
    case V_RESULTS: draw_results(fb); break;
    case V_SHELF: draw_shelf(fb); break;
    case V_RANK: draw_rank(fb); break;
    case V_BOOK: draw_book(fb); break;
    case V_FORM: draw_form(fb); break;
    case V_EDIT: draw_edit(fb); break;
    case V_WAIT: draw_wait(fb); break;
    default: draw_home(fb); break;
    }
}

/* ---- 事件 / Events ---- */

static app_redraw_t leave(app_ctx_t* ctx) {
    if (s_from_settings) app_opds_open_sources();
    ctx->request_app = &app_opds;
    return APP_REDRAW_NONE;
}

static app_redraw_t save_form(app_ctx_t* ctx) {
    if (m->form.pass[0] && !m->form.url[0]) {
        snprintf(s_msg, sizeof(s_msg), "%s", T("填了密码，也要填下载器地址"));
        return APP_REDRAW_PAGE;
    }
    if (!save_server(&m->form)) {
        snprintf(s_msg, sizeof(s_msg), "%s", T("写 TF 卡失败"));
        return APP_REDRAW_PAGE;
    }
    return leave(ctx);
}

static app_redraw_t back(app_ctx_t* ctx) {
    if (!m) return leave(ctx);
    if (s_view == V_WAIT) return cancel_wait();
    s_msg[0] = 0;
    switch (s_view) {
    case V_EDIT:
        tr_kbd_close(&m->kbd);
        s_view = s_wait_from;
        return APP_REDRAW_PAGE;
    case V_BOOK:
        s_view = s_book_from;
        // 删过、下过之后页数可能变了。/ The page count may have changed since.
        if (s_page >= page_count()) s_page = page_count() - 1;
        return APP_REDRAW_PAGE;
    case V_RESULTS: case V_SHELF: case V_RANK:
        s_page = 0;
        s_view = V_HOME;
        return APP_REDRAW_PAGE;
    default: return leave(ctx);
    }
}

static app_redraw_t turn(int by) {
    if (!m || s_view > V_RANK) return APP_REDRAW_NONE;
    int* at = s_view == V_HOME ? &s_chip_page : &s_page;
    const int next = *at + by;
    if (next < 0 || next >= page_count()) return APP_REDRAW_NONE;
    *at = next;
    book_cover_drop_pending();
    return APP_REDRAW_PAGE;
}

static app_redraw_t open_book(const fq_book_t* b) {
    m->sel = *b;
    s_book_from = s_view;
    s_msg[0] = 0;
    s_view = V_BOOK;
    return APP_REDRAW_PAGE;
}

static app_redraw_t home_touch(int x, int y) {
    if (y >= LIST_Y && y < LIST_Y + SEARCH_H) { open_edit(F_SEARCH); return APP_REDRAW_PAGE; }
    if (y >= MINE_Y && y < MINE_Y + TR_ITEM_H) { s_msg[0] = 0; s_page = 0; s_view = V_SHELF; return APP_REDRAW_PAGE; }
    if (y >= STORE_Y - TR_S(14) && y < CHANNEL_Y && x > TR_W - TR_MARGIN - TR_S(180)) { s_cat = -1; return begin(FQ_RANK); }
    if (s_cat_n <= 0) return APP_REDRAW_NONE;
    const int ch = tr_segment_hit((EpdRect){TR_MARGIN, CHANNEL_Y, TR_W - 2 * TR_MARGIN, CHANNEL_H}, 2, (uint16_t)x, (uint16_t)y);
    if (ch >= 0) {
        if (s_male == (ch == 0)) return APP_REDRAW_NONE;
        s_male = ch == 0;
        s_chip_page = 0;
        return APP_REDRAW_PAGE;
    }
    EpdRect rects[FQ_CAT_MAX];
    int idx[FQ_CAT_MAX], page[FQ_CAT_MAX], pages;
    const int n = chips(rects, idx, page, &pages);
    for (int k = 0; k < n; k++) {
        if (page[k] != s_chip_page || !ui_rect_hit(rects[k], x, y)) continue;
        s_cat = idx[k];
        s_msg[0] = 0;
        char path[96];
        fq_rank_path(&m->cats[s_cat], path, sizeof(path));
        return access(path, F_OK) == 0 ? show_rank() : begin(FQ_RANK);
    }
    return pages > 1 ? turn(tr_pager_hit(LOW_PAGER_Y, (uint16_t)x, (uint16_t)y)) : APP_REDRAW_NONE;
}

static app_redraw_t list_touch(int x, int y) {
    const int btn = button_hit(x, y);
    if (btn >= 0 && s_view == V_RESULTS) {
        if (btn) return APP_REDRAW_NONE;
        s_view = V_HOME;       // 改完回首页，搜到了再进结果 / Back home after editing; results open when found
        open_edit(F_SEARCH);
        return APP_REDRAW_PAGE;
    }
    if (btn >= 0) {
        if (!s_shelf_n || (btn && !pending_books())) return APP_REDRAW_NONE;
        s_one = false;
        return begin(btn ? FQ_UPDATE : FQ_CHECK);
    }
    if (page_count() > 1) {
        const int by = tr_pager_hit(PAGER_Y, (uint16_t)x, (uint16_t)y);
        if (by) return turn(by);
    }
    if (y < LIST_Y) return APP_REDRAW_NONE;
    const int row = (y - LIST_Y) / row_h(), i = s_page * rows_per() + row;
    if (row >= rows_per() || i >= row_count()) return APP_REDRAW_NONE;
    if (s_view == V_RESULTS) return open_book(&m->hits[i]);
    // 书架上的书只记了书名作者，凑成详情页要的样子。/ Shelf books keep only a title and author; shape them for the details.
    fq_book_t b = {0};
    snprintf(b.id, sizeof(b.id), "%s", m->shelf[i].id);
    snprintf(b.title, sizeof(b.title), "%s", m->shelf[i].title);
    snprintf(b.author, sizeof(b.author), "%s", m->shelf[i].author);
    return open_book(&b);
}

static app_redraw_t rank_touch(int x, int y) {
    if (page_count() > 1) {
        const int by = tr_pager_hit(LOW_PAGER_Y, (uint16_t)x, (uint16_t)y);
        if (by) return turn(by);
    }
    const int row = y < LIST_Y ? -1 : (y - LIST_Y) / row_h(), i = s_page * rows_per() + row;
    if (row >= 0 && row < rows_per() && i < s_rank_n) return open_book(&m->ranks[i]);
    return APP_REDRAW_NONE;
}

static app_redraw_t book_touch(app_ctx_t* ctx, int x, int y) {
    const int btn = button_hit(x, y);
    if (btn < 0) return APP_REDRAW_NONE;
    const fq_shelf_t* mine = owned(m->sel.id);
    if (!mine) return btn ? APP_REDRAW_NONE : begin(FQ_DOWNLOAD);
    if (btn) {
        if (!fq_wants(mine)) return APP_REDRAW_NONE;
        s_one = true;
        return begin(FQ_UPDATE);
    }
    char path[BOOK_STORE_PATH_MAX];
    snprintf(path, sizeof(path), FQ_BOOKS_DIR "/%s", mine->file);
    tr_nav_open_book(ctx, path);
    return APP_REDRAW_NONE;
}

static app_redraw_t form_touch(app_ctx_t* ctx, int x, int y) {
    const int btn = button_hit(x, y);
    if (btn == 1) return save_form(ctx);
    if (btn == 0) {
        wifi_vault_wipe(&m->form, sizeof(m->form));
        s_msg[0] = 0;
        return APP_REDRAW_PAGE;
    }
    if (y < LIST_Y || y >= LIST_Y + 3 * TR_ITEM_H) return APP_REDRAW_NONE;
    open_edit((field_t)((y - LIST_Y) / TR_ITEM_H));
    return APP_REDRAW_PAGE;
}

static app_redraw_t on_touch(app_ctx_t* ctx, const tr_touch_t* touch) {
    const int x = touch->x, y = touch->y;
    if (tr_header_hit((uint16_t)x, (uint16_t)y)) return back(ctx);
    if (!m) return APP_REDRAW_NONE;
    switch (s_view) {
    case V_HOME: return home_touch(x, y);
    case V_RESULTS: case V_SHELF: return list_touch(x, y);
    case V_RANK: return rank_touch(x, y);
    case V_BOOK: return book_touch(ctx, x, y);
    case V_FORM: return form_touch(ctx, x, y);
    case V_WAIT: return button_hit(x, y) >= 0 ? cancel_wait() : APP_REDRAW_NONE;
    default: break;
    }
    const tr_kbd_result_t res = tr_kbd_touch(&m->kbd, touch->x, touch->y);
    if (res == TR_KBD_SUBMIT) return finish_edit();
    if (res != TR_KBD_CHANGED) return APP_REDRAW_NONE;
    render(ctx, ctx->fb);
    return APP_REDRAW_AREA;
}

// 键盘打字只推键盘和输入框那块。/ Typing pushes only the keyboard and field area.
static EpdRect area_hint(app_ctx_t* ctx) {
    (void)ctx;
    return (EpdRect){0, TR_S(70), TR_W, TR_H - TR_S(70)};
}

static app_redraw_t on_key(app_ctx_t* ctx, int key) { return key == UI_KEY_1 ? back(ctx) : APP_REDRAW_NONE; }

static app_redraw_t on_page(app_ctx_t* ctx, int by) {
    (void)ctx;
    return turn(by);
}

static app_redraw_t on_tick(app_ctx_t* ctx) {
    tr_time_poll();
    if (!m) return APP_REDRAW_NONE;
    if (s_queued) {
        if (tr_net_busy()) return APP_REDRAW_NONE;
        try_start();
        return APP_REDRAW_PAGE;
    }
    if (s_run && !tr_net_busy()) {
        tr_net_status_t st;
        tr_net_get_status(&st);
        if (tr_net_seq() != s_seq) memset(&st, 0, sizeof(st));   // 状态已经是别的任务的 / The status is another job's
        finish(&st);
        log_mem("end");
        return APP_REDRAW_PAGE;
    }
    if (s_view != V_WAIT && s_view != V_EDIT && !(ctx->touch && ctx->touch->touched) && book_cover_tick())
        return APP_REDRAW_PAGE;
    if (!s_run) return APP_REDRAW_NONE;
    // 阶段变了就重画，下载中最多两秒一次。/ Redraw when the phase changes, at most every two seconds while downloading.
    tr_net_status_t st;
    tr_net_get_status(&st);
    const int64_t now = esp_timer_get_time();
    if (st.revision == s_net_rev || (st.phase == TR_NET_DOWNLOADING && now - s_drawn_at < 2000 * 1000)) return APP_REDRAW_NONE;
    s_net_rev = st.revision;
    s_drawn_at = now;
    return APP_REDRAW_PAGE;
}

void app_fanqie_open(bool settings, bool from_settings) {
    s_open_form = settings;
    s_from_settings = from_settings;
}

static void on_enter(app_ctx_t* ctx) {
    (void)ctx;
    tr_net_json_use_psram();
    s_msg[0] = 0;
    s_run = s_queued = false;
    s_cat = -1;
    s_page = s_hit_n = s_rank_n = 0;
    s_view = V_HOME;
    book_cover_drop_pending();
    m = heap_caps_calloc(1, sizeof(*m), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!m) { ESP_LOGW(TAG, "no memory"); return; }
    load_server();
    load_shelf();
    load_index();
    if (s_open_form) open_form();
    s_open_form = false;
}

static void page_on_exit(app_ctx_t* ctx) {
    (void)ctx;
    if (s_run) tr_net_cancel();
    s_run = s_queued = false;
    book_cover_drop_pending();
    if (!m) return;
    tr_kbd_close(&m->kbd);
    wifi_vault_wipe(m, sizeof(*m));
    heap_caps_free(m);
    m = NULL;
}

// 卡拔掉了：停任务，回到首页，卡上的东西都当没有。/ The card went away: stop the job, go home, treat the card's data as
// gone.
static void on_media_lost(app_ctx_t* ctx) {
    (void)ctx;
    if (s_run) tr_net_cancel();
    s_run = s_queued = false;
    if (!m) return;
    s_view = V_HOME;
    s_shelf_n = 0;
    s_cat_n = -1;
    snprintf(s_msg, sizeof(s_msg), "%s", T("没有 TF 卡"));
}

const app_desc_t app_fanqie = {
    .title = N_("番茄小说"),
    .detail = N_("搜索、下载番茄小说到书库"),
    .enter_full = true,
    .tab_nav = true,
    .render = render,
    .on_enter = on_enter,
    .on_exit = page_on_exit,
    .on_media_lost = on_media_lost,
    .on_touch = on_touch,
    .on_key = on_key,
    .on_page = on_page,
    .on_tick = on_tick,
    .area_hint = area_hint,
};
