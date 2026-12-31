/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：番茄小说页（只在番茄版里），从网上书源列表的“番茄小说”一行进来，书库筛选行的“番茄”直接到我的番茄书：搜索，我的番茄书（检查和下载更新），书城榜单
 * （男频 / 女频 › 分类 › 书名和简介 › 详情），下载到书库；登录番茄账号后有账号书架和同步进度；行右边的“设置”框进服务器设置。
 * 数据和联网在 main/fanqie/。
 *
 * English: The Fanqie page (Fanqie edition only), opened from the "Fanqie" row of the online source list, or straight
 * into my Fanqie books from "Fanqie" in the library's filter row: search, my Fanqie books (checking and downloading updates), the store's rank lists (male / female › category › titles and intros › details)
 * and downloads into the library; with a Fanqie login, the account shelf and progress sync; the row's "settings" box opens the server settings. Data and networking are in
 * main/fanqie/.
 *
 * 冻结：只在用户点了以后才联网；没登录番茄账号时，除了首页和设置里各一行入口，一切照旧；本机的书和账号书架是两份列表，不自动
 * 合并；书城和搜索结果只列文字，封面只给下载到书库的书取；开始联网前先放掉拼音词库，内存
 * 还不够就放掉别的可重建缓存；离开页面就停掉任务；默认服务器只显示“默认服务器”，不显示
 * 地址；设置加密存在 TF 卡上（和书源同一把钥匙），不进 NVS；整页的数据是进页时要的一块 PSRAM，离开时还回。
 * Frozen: goes online only on a tap; without a Fanqie login everything works as before, apart from one entry each on the
 * home view and in the settings; local books and the account shelf are two lists, never merged automatically; the store and search results list text only, with covers fetched just for books
 * downloaded into the library; the pinyin lexicon is dropped before going online, and other rebuildable caches when
 * memory is still short; leaving the page stops the job; the
 * default server shows only as "default server", never its address; settings are encrypted on the TF card (the same key as
 * the sources), never in NVS; the page's data is one PSRAM block taken on entry and returned on exit.
 */

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "app.h"
#include "book_cover.h"
#include "book_store.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "fanqie_sync.h"
#include "mem_reclaim.h"
#include "read_pico_wifi_vault.h"
#include "settings.h"
#include "tr_i18n.h"
#include "tr_kbd.h"
#include "tr_nav.h"
#include "tr_time.h"
#include "tr_ui.h"
#include "tr_wifi.h"
#include "treader_net.h"
#include "ttf_font.h"
#include "ui_wifi_qr.h"
#include "ui_kit.h"
#include "ui_menu.h"

#define TAG "fanqie_ui"
#define CONF_DIR FQ_CARD "/treader/fanqie"
#define CONF_PATH CONF_DIR "/server.bin"
#define CONF_MAGIC "RPFQ"
#define CONF_TEXT_MAX (sizeof(fq_server_t) + 8)
#define ACC_PATH CONF_DIR "/account.bin"
#define ACC_MAGIC "RPFA"
#define ACC_TEXT_MAX (sizeof(fq_account_t) + 8)

#define LIST_Y (TR_HEAD_BOTTOM + TR_S(50))
#define BTN_H TR_BUTTON_H
#define BTN_Y TR_BOTTOM_BUTTON_Y(false)
#define PAGER_Y (BTN_Y - TR_S(80))
#define ADD_Y (BTN_Y - TR_S(20) - BTN_H)   // 详情页的“加入账号书架” / "Add to account shelf" on the details view
#define ROW_H TR_S(112)
// 首页：灰字行右边的“账号书架”、搜索栏、我的番茄书、书城标题、频道、分类。/ Home: "account shelf" at the right of the gray
// line, search bar, my books, store title, channel, categories.
#define SEARCH_H TR_S(72)
#define MINE_Y (LIST_Y + SEARCH_H + TR_S(20))
#define STORE_Y (MINE_Y + TR_ITEM_H + TR_S(28))
// 选进度的一行：书名、本机读到哪、手机读到哪。/ A progress choice: the title, where this device is, where the phone is.
#define DIFF_H TR_S(196)
#define DIFF_LINE_Y(i) (TR_S(68) + (i) * TR_S(58))
#define QR_STEP_S 10   // 倒计时多久变一次，墨水屏不宜太勤 / How often the countdown changes; e-paper should not flash often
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

typedef enum { V_HOME, V_RESULTS, V_SHELF, V_CLOUD, V_DIFF, V_RANK, V_BOOK, V_FORM, V_EDIT, V_WAIT, V_ACCOUNT } view_t;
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
    fq_account_t acc;           // 没登录全空 / All empty when signed out
    fq_cloud_t* cloud;          // 账号书架的缓存 / The cached account shelf
    fq_diff_t* diffs;           // 等用户选的进度 / Progress awaiting a choice
} data_t;

static data_t* m;
static int s_cat_n, s_rank_n, s_hit_n, s_shelf_n;
static int s_cloud_n = -1, s_diff_n;   // s_cloud_n：-1 是还没取过 / -1: never fetched
static char s_date[16];
static int s_cat;               // 打开的分类 / The open category
static int s_page, s_chip_page;
static bool s_male = true;      // 本次开机内记住频道 / The channel is remembered for this boot
static view_t s_view, s_wait_from, s_book_from, s_acc_from;
static field_t s_field;
static bool s_open_form, s_open_shelf, s_from_settings, s_confirm_out;
static bool s_from_library;   // 从书库直接进了我的番茄书，返回也回书库 / Opened straight from the library; back returns there
static unsigned s_qr_seq;       // 画着的是第几张二维码 / The number of the QR code on screen
static int s_qr_left;
static bool s_qr_scanned;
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

// 读一个加密的小文件，解开的内容写进 text，返回长度，没有或解不开是 0。/ Read a small encrypted file into text; its length, 0
// when absent or unreadable.
static size_t read_sealed(const char* path, const char* magic, char* text, size_t cap) {
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    const size_t room = cap + WIFI_VAULT_SEAL_EXTRA + 1;
    uint8_t* box = heap_caps_malloc(room, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    uint8_t key[WIFI_VAULT_KEY_LEN];
    const size_t n = box ? fread(box, 1, room, f) : 0;
    fclose(f);
    size_t len = 0;
    if (!n || n >= room || !tr_wifi_secret_key(key, false) ||
        wifi_vault_unseal(key, magic, box, n, text, cap, &len) != WIFI_VAULT_OK)
        len = 0;
    wifi_vault_wipe(key, sizeof(key));
    heap_caps_free(box);
    return len;
}

static bool write_sealed(const char* path, const char* magic, const char* text, size_t len) {
    char tmp[96];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    const size_t room = len + WIFI_VAULT_SEAL_EXTRA;
    uint8_t* box = heap_caps_malloc(room, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    uint8_t key[WIFI_VAULT_KEY_LEN];
    size_t out = 0;
    bool ok = box && tr_wifi_secret_key(key, true) && wifi_vault_seal(key, magic, text, len, box, room, &out) == WIFI_VAULT_OK;
    wifi_vault_wipe(key, sizeof(key));
    if (ok) {
        mkdir(FQ_CARD "/treader", 0775);
        mkdir(CONF_DIR, 0775);
        FILE* f = fopen(tmp, "wb");
        ok = f && fwrite(box, 1, out, f) == out;
        if (f && fclose(f)) ok = false;
        if (ok) { unlink(path); ok = rename(tmp, path) == 0; }
        else unlink(tmp);
    }
    heap_caps_free(box);
    return ok;
}

static void load_server(void) {
    memset(&m->server, 0, sizeof(m->server));
    char text[CONF_TEXT_MAX];
    const size_t len = read_sealed(CONF_PATH, CONF_MAGIC, text, sizeof(text));
    if (len) fq_server_decode(text, len, &m->server);
    wifi_vault_wipe(text, sizeof(text));
}

static bool save_server(const fq_server_t* s) {
    // 全空就是用默认的，不留文件。/ All empty means the defaults: keep no file.
    if (!s->url[0] && !s->pass[0] && !s->store[0]) return unlink(CONF_PATH) == 0 || access(CONF_PATH, F_OK) != 0;
    char text[CONF_TEXT_MAX];
    const size_t len = fq_server_encode(s, text, sizeof(text));
    const bool ok = len && write_sealed(CONF_PATH, CONF_MAGIC, text, len);
    wifi_vault_wipe(text, sizeof(text));
    return ok;
}

/* ---- 番茄账号 / Fanqie account ---- */

static bool signed_in(void) { return m->acc.cookie[0] != 0; }

static bool save_account(void) {
    char* text = heap_caps_malloc(ACC_TEXT_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!text) return false;
    const size_t len = fq_account_encode(&m->acc, text, ACC_TEXT_MAX);
    const bool ok = len && write_sealed(ACC_PATH, ACC_MAGIC, text, len);
    wifi_vault_wipe(text, ACC_TEXT_MAX);
    heap_caps_free(text);
    return ok;
}

static void load_cloud(void) {
    heap_caps_free(m->cloud);
    m->cloud = NULL;
    s_cloud_n = signed_in() ? fq_cloud_load(&m->cloud) : -1;
}

static void drop_diffs(void) {
    heap_caps_free(m->diffs);
    m->diffs = NULL;
    s_diff_n = 0;
}

// 任务改过账号（登录、换了 Cookie、过期）就换上并存起来。/ Adopt and save the account when a job changed it.
static void take_account(void) {
    if (fq_take_account(&m->acc) && !save_account()) ESP_LOGW(TAG, "account not saved");
}

static void load_account(void) {
    memset(&m->acc, 0, sizeof(m->acc));
    char* text = heap_caps_malloc(ACC_TEXT_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (text) {
        const size_t len = read_sealed(ACC_PATH, ACC_MAGIC, text, ACC_TEXT_MAX);
        if (len) fq_account_decode(text, len, &m->acc);
        wifi_vault_wipe(text, ACC_TEXT_MAX);
        heap_caps_free(text);
    }
    take_account();   // 上次离开页面时任务还没完的结果 / What a job left behind after the page was closed
    load_cloud();
}

// 本机上的账号全部删掉；内存里的留到通知完番茄再擦。/ Delete the account from this device; the copy in memory is wiped once
// Fanqie has been told.
static void forget_account(void) {
    unlink(ACC_PATH);
    fq_account_forget();
    heap_caps_free(m->cloud);
    m->cloud = NULL;
    s_cloud_n = -1;
    drop_diffs();
}

static bool in_cloud(const char* id) {
    for (int i = 0; i < s_cloud_n; i++) if (!strcmp(m->cloud[i].id, id)) return true;
    return false;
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
    if (s_op == FQ_ADD) req.text = m->sel.id;
    if (signed_in() && (s_op == FQ_CHECK || s_op >= FQ_LOGIN)) req.account = &m->acc;
    if (s_op == FQ_RESOLVE) { req.diffs = m->diffs; req.diff_n = s_diff_n; }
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
    s_confirm_out = false;
    s_qr_seq = 0;
    book_cover_drop_pending();
    try_start();
    return APP_REDRAW_PAGE;
}

static app_redraw_t cancel_wait(void) {
    if (s_queued) {
        // 还没开始就不做了。/ Not started yet: just drop it.
        s_queued = false;
        if (s_op == FQ_LOGOUT) fq_wipe(&m->acc, sizeof(m->acc));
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

// 有要选的进度就打开选的那页。/ Open the choice view when there is progress to decide.
static void show_diffs(void) {
    drop_diffs();
    s_diff_n = fq_take_diffs(&m->diffs);
    if (!s_diff_n) return;
    s_page = 0;
    s_view = V_DIFF;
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
    ui_wifi_qr_clear();
    s_qr_seq = 0;
    if (s_op != FQ_LOGOUT) take_account();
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
        if (s_op == FQ_CHECK) show_diffs();
        break;
    case FQ_LOGIN:
        if (ok) { drop_diffs(); load_cloud(); }
        break;
    case FQ_LOGOUT:
        fq_wipe(&m->acc, sizeof(m->acc));
        break;
    case FQ_CLOUD:
        if (!ok) break;
        load_cloud();
        s_page = 0;
        s_view = V_CLOUD;
        break;
    case FQ_ADD:
        if (ok) load_cloud();
        break;
    case FQ_SYNC:
        show_diffs();
        break;
    case FQ_RESOLVE:
        if (!ok) break;
        drop_diffs();
        s_page = 0;
        s_view = V_SHELF;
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

static void sub_line_w(uint8_t* fb, const char* dim, int w) {
    char line[160];
    fq_copy(line, sizeof(line), s_msg[0] ? s_msg : dim);
    if (!line[0]) return;
    const int px = tr_fit_shrink(line, TR_S(26), w), y = TR_HEAD_BOTTOM + (TR_S(26) - px) / 2;
    if (s_msg[0]) tr_text(fb, TR_MARGIN, y, px, line, EPD_DRAW_ALIGN_LEFT, false);
    else tr_text_dim(fb, TR_MARGIN, y, px, line, EPD_DRAW_ALIGN_LEFT);
}

static void sub_line(uint8_t* fb, const char* dim) { sub_line_w(fb, dim, TR_W - 2 * TR_MARGIN); }

// 灰字那行右边的文字按钮，像书城的“刷新”。/ A text action at the right of the gray line, like the store's "refresh".
static int side_action_w(const char* label) { return ttf_text_width_px(TR_S(28), label); }
static void side_action(uint8_t* fb, const char* label) {
    tr_text(fb, TR_W - TR_MARGIN, TR_HEAD_BOTTOM - TR_S(2), TR_S(28), label, EPD_DRAW_ALIGN_RIGHT, false);
}
static bool side_action_hit(const char* label, int x, int y) {
    return y >= TR_HEAD_BOTTOM - TR_S(16) && y < LIST_Y && x >= TR_W - TR_MARGIN - side_action_w(label) - TR_S(30);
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
    sub_line_w(fb, T("书下载后在书库里看"), TR_W - 2 * TR_MARGIN - side_action_w(T("账号书架")) - TR_S(30));
    side_action(fb, T("账号书架"));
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

static int row_count(void) { return s_view == V_RANK ? s_rank_n : s_view == V_RESULTS ? s_hit_n :
    s_view == V_CLOUD ? (s_cloud_n > 0 ? s_cloud_n : 0) : s_view == V_DIFF ? s_diff_n : s_shelf_n; }
// 列表占到哪：榜单页没有底部按钮。/ Where the list ends: the rank page has no bottom buttons.
static int list_room(void) { return (s_view == V_RANK ? LOW_PAGER_Y - TR_S(10) : PAGER_Y) - LIST_Y; }
// 固定行高的列表，0 是按版面平分。/ The fixed row height of a list, 0 when rows share the room.
static int fixed_h(void) { return s_view == V_SHELF || s_view == V_CLOUD ? ROW_H : s_view == V_DIFF ? DIFF_H : 0; }
static int rows_per(void) {
    const int h = fixed_h(), n = list_room() / (h ? h : TEXT_ROW_MIN);
    return n > 0 ? n : 1;
}
static int row_h(void) { return fixed_h() ? fixed_h() : list_room() / rows_per(); }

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
    tr_header(fb, s_from_library ? T("书库") : T("番茄小说"), T("我的番茄书"));
    char line[96];
    snprintf(line, sizeof(line), T("%d 本"), s_shelf_n);
    // 登录了番茄账号才有“同步进度”。/ "Sync progress" exists only with a Fanqie login.
    const bool sync = signed_in() && s_shelf_n;
    sub_line_w(fb, line, TR_W - 2 * TR_MARGIN - (sync ? side_action_w(T("同步进度")) + TR_S(30) : 0));
    if (sync) side_action(fb, T("同步进度"));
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

/* ---- 账号书架 / Account shelf ---- */

static void draw_cloud(uint8_t* fb) {
    tr_header(fb, T("番茄小说"), T("番茄账号书架"));
    char line[160];
    int here = 0;
    for (int i = 0; i < s_cloud_n; i++) here += owned(m->cloud[i].id) != NULL;
    snprintf(line, sizeof(line), T("%d 本 · %d 本已在本机"), s_cloud_n > 0 ? s_cloud_n : 0, here);
    sub_line(fb, line);
    if (s_cloud_n <= 0) tr_text_dim(fb, TR_W / 2, LIST_Y + TR_S(120), TR_S(30), T("没有书"), EPD_DRAW_ALIGN_CENTER);
    const int per = rows_per(), first = s_page * per, n = row_count() - first < per ? row_count() - first : per;
    if (n > 0) tr_item_rules(fb, LIST_Y, ROW_H, n);
    for (int i = 0; i < n; i++) {
        const fq_cloud_t* b = &m->cloud[first + i];
        const int y = LIST_Y + i * ROW_H + (ROW_H - TR_S(34) - TR_S(26) - TR_S(12)) / 2, w = TR_W - 2 * TR_MARGIN;
        int at = snprintf(line, sizeof(line), "%s", b->author);
        if (b->chapters) {
            at += snprintf(line + at, sizeof(line) - at, "%s", at ? " · " : "");
            at += snprintf(line + at, sizeof(line) - at, T("%d 章"), b->chapters);
        }
        if (owned(b->id)) snprintf(line + at, sizeof(line) - at, "%s%s", at ? " · " : "", T("已在本机"));
        draw_text_fit(fb, TR_MARGIN, y, TR_S(34), w, b->title, false, false);
        draw_text_fit(fb, TR_MARGIN, y + TR_S(34) + TR_S(12), TR_S(26), w, line, true, false);
    }
    if (page_count() > 1) tr_pager(fb, PAGER_Y, s_page, page_count());
    two_buttons(fb, T("刷新"), false, NULL, false);
}

/* ---- 选进度 / Choosing progress ---- */

// 一边读到哪：选中的前面有黑块、黑字，没选的灰字。/ Where one side is: the chosen one has a black mark and black text, the
// other gray.
static void draw_side(uint8_t* fb, int y, const char* who, const char* where, uint32_t when, bool on) {
    char line[160], stamp[24] = "";
    const time_t at = (time_t)when;
    struct tm tm;
    if (when && localtime_r(&at, &tm)) strftime(stamp, sizeof(stamp), "%m-%d %H:%M", &tm);
    const int x = TR_MARGIN + TR_S(26), sw = stamp[0] ? ttf_text_width_px(TR_S(24), stamp) + TR_S(16) : 0;
    if (on) epd_fill_rect((EpdRect){TR_MARGIN, y + TR_S(2), TR_S(10), TR_S(30)}, UI_GRAY_BLACK, fb);
    snprintf(line, sizeof(line), "%s  %s", who, where[0] ? where : T("没有记录"));
    draw_text_fit(fb, x, y, TR_S(28), TR_W - TR_MARGIN - x - sw, line, !on, false);
    if (stamp[0]) tr_text_dim(fb, TR_W - TR_MARGIN, y + TR_S(3), TR_S(24), stamp, EPD_DRAW_ALIGN_RIGHT);
}

static void draw_diffs(uint8_t* fb) {
    tr_header(fb, T("我的番茄书"), T("选择进度"));
    sub_line(fb, T("两边读到的不一样，点要用的那一行"));
    const int per = rows_per(), first = s_page * per, n = s_diff_n - first < per ? s_diff_n - first : per;
    if (n > 0) tr_item_rules(fb, LIST_Y, DIFF_H, n);
    for (int i = 0; i < n; i++) {
        const fq_diff_t* d = &m->diffs[first + i];
        const int y = LIST_Y + i * DIFF_H;
        draw_text_fit(fb, TR_MARGIN, y + TR_S(16), TR_S(34), TR_W - 2 * TR_MARGIN, d->title, false, true);
        draw_side(fb, y + DIFF_LINE_Y(0), T("本机"), d->here, d->here_time, !d->phone);
        draw_side(fb, y + DIFF_LINE_Y(1), T("手机"), d->there, d->there_time, d->phone);
    }
    if (page_count() > 1) tr_pager(fb, PAGER_Y, s_page, page_count());
    two_buttons(fb, T("以后再选"), false, T("确定"), true);
}

static app_redraw_t diff_done(void) {
    const int moved = fq_apply_phone(&m->acc, m->diffs, s_diff_n, app_settings_book_px());
    if (moved < 0) {
        snprintf(s_msg, sizeof(s_msg), "%s", T("写 TF 卡失败"));
        return APP_REDRAW_PAGE;
    }
    for (int i = 0; i < s_diff_n; i++)
        if (!m->diffs[i].phone && m->diffs[i].here_item) return begin(FQ_RESOLVE);
    drop_diffs();
    s_page = 0;
    s_view = V_SHELF;
    snprintf(s_msg, sizeof(s_msg), T("%d 本换到了手机的进度"), moved);
    return APP_REDRAW_PAGE;
}

static app_redraw_t diff_touch(int x, int y) {
    const int btn = button_hit(x, y);
    if (btn == 1) return diff_done();
    if (btn == 0) { drop_diffs(); s_page = 0; s_msg[0] = 0; s_view = V_SHELF; return APP_REDRAW_PAGE; }
    if (page_count() > 1) {
        const int by = tr_pager_hit(PAGER_Y, (uint16_t)x, (uint16_t)y);
        if (by) {
            const int next = s_page + by;
            if (next < 0 || next >= page_count()) return APP_REDRAW_NONE;
            s_page = next;
            return APP_REDRAW_PAGE;
        }
    }
    const int row = y < LIST_Y ? -1 : (y - LIST_Y) / DIFF_H, i = s_page * rows_per() + row;
    if (row < 0 || row >= rows_per() || i >= s_diff_n) return APP_REDRAW_NONE;
    const int in = y - LIST_Y - row * DIFF_H;
    if (in < DIFF_LINE_Y(0) - TR_S(12)) return APP_REDRAW_NONE;
    const bool phone = in >= DIFF_LINE_Y(1) - TR_S(14);
    if (m->diffs[i].phone == phone) return APP_REDRAW_NONE;
    m->diffs[i].phone = phone;
    return APP_REDRAW_PAGE;
}

/* ---- 番茄账号 / The account view ---- */

static void draw_account(uint8_t* fb) {
    tr_header(fb, s_acc_from == V_FORM ? T("番茄小说设置") : T("番茄小说"), T("番茄账号"));
    sub_line(fb, !signed_in() ? T("未登录") : m->acc.expired ? T("登录过期了") : T("已登录"));
    int y = LIST_Y;
    if (signed_in()) {
        tr_item_rules(fb, y, TR_ITEM_H, 1);
        char name[sizeof(m->acc.name)];
        fq_copy(name, sizeof(name), m->acc.name);
        tr_fit(name, TR_ITEM_SUB_PX, TR_W - 2 * TR_MARGIN);
        tr_item(fb, y, TR_ITEM_H, T("昵称"), name, TR_W - TR_MARGIN, false, false);
        y += TR_ITEM_H + TR_S(24);
    }
    const int lines = (BTN_Y - TR_S(12) - y) / TR_S(42);
    tr_wrap(fb, TR_MARGIN, y, TR_W - 2 * TR_MARGIN, TR_S(28), TR_S(42),
            T("登录后可以看账号书架、把书加进去，并和番茄小说 App 同步读到第几章。只同步本机和账号书架上都有的书。"
              "登录信息加密存在 TF 卡上，只发给番茄；退出登录不影响本机的书。"), lines < 9 ? lines : 9);
    if (signed_in()) two_buttons(fb, s_confirm_out ? T("确定退出") : T("退出登录"), s_confirm_out, T("重新登录"), m->acc.expired);
    else two_buttons(fb, NULL, false, T("扫码登录"), true);
}

static app_redraw_t account_touch(int x, int y) {
    const int btn = button_hit(x, y);
    if (btn == 1) return begin(FQ_LOGIN);
    if (btn || !signed_in()) return APP_REDRAW_NONE;
    if (!s_confirm_out) { s_confirm_out = true; s_msg[0] = 0; return APP_REDRAW_PAGE; }
    forget_account();
    return begin(FQ_LOGOUT);
}

static app_redraw_t open_account(void) {
    s_acc_from = s_view;
    s_msg[0] = 0;
    s_confirm_out = false;
    s_view = V_ACCOUNT;
    return APP_REDRAW_PAGE;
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
    tr_header(fb, s_book_from == V_RESULTS ? T("搜索结果") : s_book_from == V_SHELF ? T("我的番茄书") :
              s_book_from == V_CLOUD ? T("番茄账号书架") : m->cats[s_cat].name,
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
    const bool addable = mine && signed_in() && s_cloud_n >= 0 && !in_cloud(b->id);
    if (mine && signed_in() && in_cloud(b->id)) draw_text_fit(fb, x, y, TR_S(26), w, T("已在账号书架"), true, false);
    if (mine && y < cover.y + cover.height) y = cover.y + cover.height;
    y += TR_S(28);
    const int lines = ((addable ? ADD_Y : BTN_Y) - TR_S(24) - y) / TR_S(42);
    if (lines > 0 && b->intro[0]) tr_wrap(fb, TR_MARGIN, y, TR_W - 2 * TR_MARGIN, TR_S(27), TR_S(42), b->intro, lines);
    if (addable) tr_pill(fb, (EpdRect){TR_MARGIN, ADD_Y, TR_W - 2 * TR_MARGIN, BTN_H}, T("加入账号书架"), false, TR_BUTTON_PX);
    if (!mine) two_buttons(fb, T("下载到书库"), true, NULL, false);
    else two_buttons(fb, T("开始阅读"), true, fq_wants(mine) ? T("下载更新") : NULL, false);
}

/* ---- 设置 / Settings ---- */

static void draw_form(uint8_t* fb) {
    tr_header(fb, T("网上书源"), T("番茄小说设置"));
    sub_line(fb, T("点一行修改"));
    static const char* const LABELS[4] = {N_("下载器地址"), N_("下载器密码"), N_("书城榜单地址"), N_("番茄账号")};
    const fq_server_t* f = &m->form;
    const char* fallback = fq_has_default() ? T("默认服务器") : T("未填写");
    const char* values[4] = {f->url[0] ? f->url : fallback, f->pass[0] ? "••••••" : f->url[0] ? T("没有密码") : fallback,
                             f->store[0] ? f->store : T("默认榜单"),
                             !signed_in() ? T("未登录") : m->acc.expired ? T("登录过期了") : m->acc.name};
    tr_item_rules(fb, LIST_Y, TR_ITEM_H, 4);
    for (int i = 0; i < 4; i++)
        tr_item(fb, LIST_Y + i * TR_ITEM_H, TR_ITEM_H, T(LABELS[i]),
                i == F_PASS ? values[i] : tr_tail_fit(values[i], TR_ITEM_SUB_PX, TR_W - 2 * TR_MARGIN), TR_W - TR_MARGIN, false,
                false);
    const int y = LIST_Y + 4 * TR_ITEM_H + TR_S(24), lines = (BTN_Y - TR_S(12) - y) / TR_S(38);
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

// 扫码登录：二维码、怎么扫、还剩多久。/ Signing in: the QR code, what to do and the time left.
static void draw_login(uint8_t* fb) {
    tr_header(fb, NULL, T("扫码登录"));
    const int w = TR_W - 2 * TR_MARGIN, text_h = 3 * TR_S(42) + TR_S(30), top = TR_HEAD_BOTTOM - TR_S(10);
    const int room = BTN_Y - TR_S(20) - top - text_h;
    const int side = room < w ? room : w, y = top;
    ui_wifi_qr_draw(fb, (EpdRect){(TR_W - side) / 2, y, side, side});
    const int at = y + side + TR_S(16);
    const int n = wrap_center(fb, at, TR_S(30), TR_S(42), w, s_qr_scanned ? T("已扫码，请在手机上点确认") :
                              T("用手机上的番茄小说 App 扫码，再点确认登录"), 2, false, false);
    char line[64];
    snprintf(line, sizeof(line), T("约 %d 秒后自动换一张"), s_qr_left);
    if (!s_qr_scanned) wrap_center(fb, at + n * TR_S(42), TR_S(26), TR_S(42), w, line, 1, false, true);
    two_buttons(fb, T("取消"), false, s_qr_scanned ? NULL : T("换一张"), false);
}

static void draw_wait(uint8_t* fb) {
    if (s_op == FQ_LOGIN && s_qr_seq) { draw_login(fb); return; }
    tr_net_status_t st = {0};
    if (s_run) tr_net_get_status(&st);
    static const struct { const char* title; tr_icon_t icon; } LOOKS[] = {
        [FQ_SEARCH] = {N_("搜索"), TR_ICON_SEARCH}, [FQ_DOWNLOAD] = {N_("下载"), TR_ICON_IMPORT},
        [FQ_CHECK] = {N_("检查更新"), TR_ICON_REFRESH}, [FQ_UPDATE] = {N_("下载更新"), TR_ICON_IMPORT},
        [FQ_RANK] = {N_("书城"), TR_ICON_BOOKS},
        [FQ_LOGIN] = {N_("扫码登录"), TR_ICON_CLOUD}, [FQ_LOGOUT] = {N_("退出登录"), TR_ICON_CLOUD},
        [FQ_CLOUD] = {N_("番茄账号书架"), TR_ICON_CLOUD}, [FQ_ADD] = {N_("加入账号书架"), TR_ICON_CLOUD},
        [FQ_SYNC] = {N_("同步进度"), TR_ICON_SYNC}, [FQ_RESOLVE] = {N_("同步进度"), TR_ICON_SYNC},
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
    const char* name = s_op == FQ_SEARCH ? m->terms : s_op == FQ_DOWNLOAD || s_op == FQ_ADD || (s_op == FQ_UPDATE && s_one) ? m->sel.title :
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
    case V_CLOUD: draw_cloud(fb); break;
    case V_DIFF: draw_diffs(fb); break;
    case V_ACCOUNT: draw_account(fb); break;
    case V_BOOK: draw_book(fb); break;
    case V_FORM: draw_form(fb); break;
    case V_EDIT: draw_edit(fb); break;
    case V_WAIT: draw_wait(fb); break;
    default: draw_home(fb); break;
    }
}

/* ---- 事件 / Events ---- */

static app_redraw_t leave(app_ctx_t* ctx) {
    if (s_from_library) { ctx->request_app = tr_nav_tab_app(TR_TAB_LIBRARY); return APP_REDRAW_NONE; }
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
    case V_RESULTS: case V_SHELF: case V_RANK: case V_CLOUD:
        if (s_view == V_SHELF && s_from_library) return leave(ctx);
        s_page = 0;
        s_view = V_HOME;
        return APP_REDRAW_PAGE;
    case V_DIFF:   // 不选就是下次再问 / Not choosing means being asked next time
        drop_diffs();
        s_page = 0;
        s_view = V_SHELF;
        return APP_REDRAW_PAGE;
    case V_ACCOUNT:
        s_view = s_acc_from;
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
    if (side_action_hit(T("账号书架"), x, y)) {
        if (!signed_in() || m->acc.expired) return open_account();
        if (s_cloud_n < 0) return begin(FQ_CLOUD);
        s_msg[0] = 0;
        s_page = 0;
        s_view = V_CLOUD;
        return APP_REDRAW_PAGE;
    }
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
    if (btn >= 0 && s_view == V_CLOUD) return btn ? APP_REDRAW_NONE : begin(FQ_CLOUD);
    if (s_view == V_SHELF && signed_in() && s_shelf_n && side_action_hit(T("同步进度"), x, y))
        return m->acc.expired ? open_account() : begin(FQ_SYNC);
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
    if (s_view == V_CLOUD) {
        const fq_cloud_t* c = &m->cloud[i];
        snprintf(b.id, sizeof(b.id), "%s", c->id);
        snprintf(b.title, sizeof(b.title), "%s", c->title);
        snprintf(b.author, sizeof(b.author), "%s", c->author);
        b.chapters = c->chapters;
        return open_book(&b);
    }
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
    const fq_shelf_t* mine = owned(m->sel.id);
    if (mine && y >= ADD_Y && y < ADD_Y + BTN_H && signed_in() && s_cloud_n >= 0 && !in_cloud(m->sel.id))
        return m->acc.expired ? open_account() : begin(FQ_ADD);
    if (btn < 0) return APP_REDRAW_NONE;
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
    if (y < LIST_Y || y >= LIST_Y + 4 * TR_ITEM_H) return APP_REDRAW_NONE;
    if (y >= LIST_Y + 3 * TR_ITEM_H) return open_account();
    open_edit((field_t)((y - LIST_Y) / TR_ITEM_H));
    return APP_REDRAW_PAGE;
}

static app_redraw_t on_touch(app_ctx_t* ctx, const tr_touch_t* touch) {
    const int x = touch->x, y = touch->y;
    if (tr_header_hit((uint16_t)x, (uint16_t)y)) return back(ctx);
    if (!m) return APP_REDRAW_NONE;
    switch (s_view) {
    case V_HOME: return home_touch(x, y);
    case V_RESULTS: case V_SHELF: case V_CLOUD: return list_touch(x, y);
    case V_DIFF: return diff_touch(x, y);
    case V_ACCOUNT: return account_touch(x, y);
    case V_RANK: return rank_touch(x, y);
    case V_BOOK: return book_touch(ctx, x, y);
    case V_FORM: return form_touch(ctx, x, y);
    case V_WAIT: {
        const int btn = button_hit(x, y);
        if (btn == 1 && s_op == FQ_LOGIN && s_qr_seq) {
            if (!s_qr_scanned) fq_login_renew();
            return APP_REDRAW_NONE;
        }
        return btn >= 0 ? cancel_wait() : APP_REDRAW_NONE;
    }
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
    // 登录时只有倒计时在变，它在按钮上面那一条。/ While signing in only the countdown moves, in the strip above the buttons.
    if (s_view == V_WAIT) return (EpdRect){0, BTN_Y - TR_S(20) - 3 * TR_S(42) - TR_S(14), TR_W, 3 * TR_S(42) + TR_S(14)};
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
    if (s_op == FQ_LOGIN) {
        // 换了一张、扫上了就重画；倒计时每十秒变一次。/ Redraw for a new code or a scan; the countdown changes every ten seconds.
        int left = 0;
        bool scanned = false;
        const unsigned seq = fq_login_qr(NULL, 0, &left, &scanned);
        left = (left + QR_STEP_S - 1) / QR_STEP_S * QR_STEP_S;
        if (seq && seq != s_qr_seq) {
            char url[600];
            fq_login_qr(url, sizeof(url), &left, &scanned);
            left = (left + QR_STEP_S - 1) / QR_STEP_S * QR_STEP_S;
            const bool ok = ui_wifi_qr_prepare_link(url);
            fq_wipe(url, sizeof(url));
            if (!ok) { tr_net_cancel(); return APP_REDRAW_NONE; }
        } else if (seq == s_qr_seq && scanned == s_qr_scanned && left == s_qr_left && seq) {
            return APP_REDRAW_NONE;
        }
        if (seq) {
            const bool only_time = seq == s_qr_seq && scanned == s_qr_scanned;
            s_qr_seq = seq;
            s_qr_left = left;
            s_qr_scanned = scanned;
            if (!only_time) return APP_REDRAW_PAGE;
            render(ctx, ctx->fb);
            return APP_REDRAW_AREA;
        }
        if (s_qr_seq) { s_qr_seq = 0; ui_wifi_qr_clear(); return APP_REDRAW_PAGE; }
    }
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
    s_open_shelf = s_from_library = false;
    s_from_settings = from_settings;
}

// 书库筛选行的“番茄”：直接到我的番茄书。/ "Fanqie" in the library's filter row: straight into my Fanqie books.
void app_fanqie_open_shelf(void) {
    s_open_form = s_from_settings = false;
    s_open_shelf = s_from_library = true;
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
    load_account();
    if (s_open_form) open_form();
    else if (s_open_shelf) s_view = V_SHELF;
    s_open_form = s_open_shelf = false;
}

static void page_on_exit(app_ctx_t* ctx) {
    (void)ctx;
    if (s_run) tr_net_cancel();
    s_run = s_queued = false;
    book_cover_drop_pending();
    ui_wifi_qr_clear();
    if (!m) return;
    tr_kbd_close(&m->kbd);
    heap_caps_free(m->cloud);
    drop_diffs();
    s_cloud_n = -1;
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
    s_cloud_n = -1;
    drop_diffs();
    ui_wifi_qr_clear();
    fq_wipe(&m->acc, sizeof(m->acc));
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
