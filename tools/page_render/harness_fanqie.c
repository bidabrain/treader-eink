/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 中文：番茄小说页的渲染测试（run.sh 给它加番茄版的编译定义）。
 * English: Render bench for the Fanqie page (run.sh adds the Fanqie edition define).
 * 冻结：只在电脑上跑。/ Frozen: host-only.
 */
#include "app_fanqie.c"   // 按 -I 找：当前源码或 SRC_ROOT / Found via -I: current sources or SRC_ROOT
#include "page_render.h"

const char* hr_page = "fanqie";

static tr_net_status_t s_fake;
static bool s_busy;
void tr_net_get_status(tr_net_status_t* out) { *out = s_fake; }
bool tr_net_busy(void) { return s_busy; }
bool fq_updating(char* title, size_t cap, int* at, int* total) {
    fq_copy(title, cap, "重生之我在长安城里开了一家不打烊的面馆");
    *at = 2;
    *total = 5;
    return true;
}

static void shot(const char* name);
// 二维码画成随机点阵，大小按真的那张（85 格）。/ The QR code as a random pattern of the real one's size (85 modules).
void ui_wifi_qr_draw(uint8_t* fb, EpdRect a) {
    const int scale = a.width / 93, x0 = a.x + (a.width - 85 * scale) / 2, y0 = a.y + (a.height - 85 * scale) / 2;
    epd_fill_rect(a, 0xff, fb);
    unsigned r = 1;
    for (int i = 0; i < 85 * 85; i++) {
        r = r * 1103515245u + 12345u;
        if (r >> 30 & 1) epd_fill_rect((EpdRect){x0 + i % 85 * scale, y0 + i / 85 * scale, scale, scale}, 0, fb);
    }
}

// 从书库进来的，返回回书库；从首页进来的，返回回首页。/ Opened from the library, back goes there; from home, back goes home.
static const app_desc_t s_library_page;
const app_desc_t* tr_nav_tab_app(int tab) { return tab == TR_TAB_LIBRARY ? &s_library_page : NULL; }
static void check_back(void) {
    app_ctx_t ctx = {0};
    s_from_library = true;
    s_view = V_SHELF;
    back(&ctx);
    const bool library = ctx.request_app == &s_library_page;
    ctx.request_app = NULL;
    s_from_library = false;
    s_view = V_SHELF;
    back(&ctx);
    if (!library || ctx.request_app || s_view != V_HOME) { fprintf(stderr, "back failed\n"); exit(1); }
    printf("fanqie back ok\n");
}

static void account_scenes(const char* const* titles) {
    static fq_cloud_t cloud[38];
    static fq_diff_t diffs[5];
    s_view = V_ACCOUNT;
    s_acc_from = V_FORM;
    shot("account_out");
    snprintf(m->acc.cookie, sizeof(m->acc.cookie), "%s", "x=1");
    snprintf(m->acc.name, sizeof(m->acc.name), "%s", "用户名字也可能很长很长的读者");
    shot("account_in");
    s_confirm_out = true;
    m->acc.expired = true;
    shot("account_expired");
    s_confirm_out = m->acc.expired = false;
    for (int i = 0; i < 38; i++) {
        snprintf(cloud[i].id, sizeof(cloud[i].id), "%d", 101 + i);
        snprintf(cloud[i].title, sizeof(cloud[i].title), "%s", titles[i % 10]);
        snprintf(cloud[i].author, sizeof(cloud[i].author), "%s", "三九音域");
        cloud[i].chapters = 1520;
    }
    m->cloud = cloud;
    s_cloud_n = 38;
    s_page = 0;
    s_view = V_HOME;
    shot("home_in");
    s_view = V_CLOUD;
    shot("cloud");
    s_view = V_SHELF;
    shot("shelf_in");
    s_from_library = true;
    shot("shelf_from_library");
    s_from_library = false;
    snprintf(s_msg, sizeof(s_msg), T("%d 本手机读到的章节本机还没有，请先更新"), 2);
    shot("shelf_msg");
    s_msg[0] = 0;
    snprintf(m->sel.id, sizeof(m->sel.id), "%s", "100");
    s_book_from = V_SHELF;
    s_view = V_BOOK;
    shot("book_add");
    snprintf(m->sel.id, sizeof(m->sel.id), "%s", "101");
    s_book_from = V_CLOUD;
    shot("book_both");
    for (int i = 0; i < 5; i++) {
        fq_diff_t* d = &diffs[i];
        snprintf(d->title, sizeof(d->title), "%s", titles[i]);
        snprintf(d->here, sizeof(d->here), "%s", i == 1 ? "" : "第1024章 一个比较长的章节标题用来看省略");
        snprintf(d->there, sizeof(d->there), "%s", i == 3 ? "" : "第8章 山雨");
        d->here_time = i == 1 ? 0 : 1798700000u;
        d->there_time = i == 3 ? 0 : 1798740506u;
        d->phone = i % 2;
    }
    m->diffs = diffs;
    s_diff_n = 5;
    s_view = V_DIFF;
    shot("diff");
    s_view = V_WAIT;
    s_op = FQ_LOGIN;
    s_run = true;
    s_qr_seq = 1;
    s_qr_left = 50;
    s_qr_scanned = false;
    shot("login");
    s_qr_scanned = true;
    shot("login_scanned");
    s_qr_seq = 0;
    s_op = FQ_SYNC;
    s_fake = (tr_net_status_t){.phase = TR_NET_CHECKING};
    snprintf(s_fake.message, sizeof(s_fake.message), "%s", T("正在同步进度"));
    shot("wait_sync");
}

static void shot(const char* name) {
    app_ctx_t ctx = {.fb = hr_fb};
    hr_no_bar_check();
    render(&ctx, hr_fb);
    hr_shot(name);
}

static void kbd(const char* text, field_t f) {
    memset(&m->kbd, 0, sizeof(m->kbd));
    m->kbd.mode = m->kbd.letters = TR_KBD_ENGLISH;
    m->kbd.native = tr_lang() == TR_LANG_ZH ? TR_KBD_PINYIN : tr_lang() == TR_LANG_KO ? TR_KBD_HANGUL : TR_KBD_ENGLISH;
    m->kbd.go_label = f == F_SEARCH ? T("搜索") : T("确定");
    snprintf(m->kbd.text, sizeof(m->kbd.text), "%s", text);
    s_field = f;
    s_view = V_EDIT;
}

void hr_scenes(void) {
    static data_t data;
    static const char* const MALE[] = {"都市日常", "都市修真", "都市高武", "玄幻脑洞", "传统玄幻", "历史古代", "历史脑洞", "战神赘婿",
                                       "西方奇幻", "东方仙侠", "科幻末世", "都市种田", "都市脑洞", "悬疑脑洞", "抗战谍战", "游戏体育",
                                       "动漫衍生", "男频衍生"};
    static const char* const TITLES[] = {"十日终焉", "我不是戏神", "我在精神病院学斩神之一个很长很长的书名用来看省略", "开局地摊卖大力",
                                         "诡舍", "末日时在做什么", "天渊", "重生之都市修仙", "大明第一狂士", "全球高武"};
    m = &data;
    memset(m, 0, sizeof(*m));
    s_cat_n = -1;
    s_male = true;
    s_view = V_HOME;
    shot("home_new");
    for (s_cat_n = 0; s_cat_n < (int)(sizeof(MALE) / sizeof(MALE[0])); s_cat_n++) {
        snprintf(m->cats[s_cat_n].name, sizeof(m->cats[0].name), "%s", MALE[s_cat_n]);
        m->cats[s_cat_n].male = true;
    }
    snprintf(s_date, sizeof(s_date), "%s", "2026-12-27");
    m->acc.cookie[0] = 0;
    s_shelf_n = 4;
    for (int i = 0; i < s_shelf_n; i++) {
        fq_shelf_t* b = &m->shelf[i];
        snprintf(b->id, sizeof(b->id), "%d", 100 + i);
        snprintf(b->title, sizeof(b->title), "%s", TITLES[i]);
        snprintf(b->author, sizeof(b->author), "%s", "杀虫队队员");
        snprintf(b->file, sizeof(b->file), "%s.txt", TITLES[i]);
        b->chapters = 1200 + i;
        b->remote = b->chapters + (i == 1 ? 12 : 0);
        b->missing = i == 1 ? 2 : i == 2;
    }
    shot("home");
    s_chip_page = page_count() - 1;
    shot("home_last");
    s_chip_page = 0;

    for (int i = 0; i < FQ_BOOK_MAX; i++) {
        fq_book_t* b = &m->ranks[i];
        snprintf(b->id, sizeof(b->id), "%d", 102 + i);
        snprintf(b->title, sizeof(b->title), "%s", TITLES[(i + 2) % 10]);
        snprintf(b->author, sizeof(b->author), "%s", "三九音域");
        snprintf(b->reads, sizeof(b->reads), "%s", "25.4万");
        snprintf(b->category, sizeof(b->category), "%s", MALE[0]);
        snprintf(b->intro, sizeof(b->intro), "%s",
                 "你是否想过，在霓虹璀璨的都市之下，潜藏着来自古老神话的怪物？你是否想过，在那高悬于世人头顶的月亮之上，"
                 "伫立着守望人间的神明？你是否想过，在人潮汹涌的现代城市之中，存在代替神明行走人间的超凡之人？"
                 "人类统治的社会中，潜伏着无数诡异；在那些无人问津的生命禁区，居住着古老的神明。");
        m->hits[i] = *b;
        m->hits[i].chapters = 1520;
        m->hits[i].words = 3250000;
        m->hits[i].finished = i % 2;
    }
    s_rank_n = 19;
    s_hit_n = 12;
    s_cat = 0;
    s_page = 0;
    s_view = V_RANK;
    shot("rank");
    s_page = page_count() - 1;
    shot("rank_last");
    s_page = 0;
    snprintf(m->terms, sizeof(m->terms), "%s", "精神病院");
    s_view = V_RESULTS;
    shot("results");
    s_hit_n = 0;
    shot("results_none");
    s_hit_n = 12;
    s_view = V_SHELF;
    shot("shelf");
    s_shelf_n = 0;
    shot("shelf_empty");
    m->sel = m->hits[0];
    s_book_from = V_RESULTS;
    s_view = V_BOOK;
    shot("book");
    s_shelf_n = 4;
    m->sel = m->ranks[8];
    s_book_from = V_RANK;
    snprintf(s_msg, sizeof(s_msg), "%s", T("还没有下载器：回上一层点“设置”填地址"));
    shot("book_rank");
    snprintf(m->sel.id, sizeof(m->sel.id), "%s", "101");
    snprintf(s_msg, sizeof(s_msg), "%s", T("已下载到书库"));
    shot("book_mine");
    s_msg[0] = 0;

    s_view = V_FORM;
    shot("form_default");
    snprintf(m->form.url, sizeof(m->form.url), "%s", "https://fanqie.my-home-server.example.com:18423/novel");
    snprintf(m->form.pass, sizeof(m->form.pass), "%s", "secret");
    snprintf(s_msg, sizeof(s_msg), "%s", T("填了密码，也要填下载器地址"));
    shot("form");
    s_msg[0] = 0;
    kbd("https://fanqie.example.com", F_URL);
    shot("edit_url");
    kbd("shenjing", F_SEARCH);
    shot("search");

    s_view = V_WAIT;
    s_op = FQ_DOWNLOAD;
    s_run = false;
    shot("wait_queued");
    s_run = true;
    s_fake = (tr_net_status_t){.phase = TR_NET_CHECKING};
    snprintf(s_fake.message, sizeof(s_fake.message), "%s", T("下载器正在准备这本书"));
    shot("wait_building");
    snprintf(m->sel.title, sizeof(m->sel.title), "%s", m->hits[0].title);
    shot("wait_long");
    s_fake = (tr_net_status_t){.phase = TR_NET_DOWNLOADING, .current = 734003, .total = 2457600};
    snprintf(s_fake.message, sizeof(s_fake.message), "%s", T("正在下载"));
    shot("wait_saving");
    // 全部更新：写明正在下哪本、第几本。/ Updating all: which book, and its number.
    s_op = FQ_UPDATE;
    s_one = false;
    shot("wait_update");
    s_fake = (tr_net_status_t){.phase = TR_NET_CHECKING};
    snprintf(s_fake.message, sizeof(s_fake.message), "%s", T("下载器正在准备这本书"));
    shot("wait_update_building");
    s_op = FQ_SEARCH;
    s_fake = (tr_net_status_t){.phase = TR_NET_CHECKING};
    snprintf(s_fake.message, sizeof(s_fake.message), "%s", T("正在搜索"));
    shot("wait_search");
    check_back();
    account_scenes(TITLES);
}
