/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：番茄小说数据和后台流程的主机测试：下载器和榜单站是脚本化的假服务器，查请求顺序、密码去向、取消和落盘结果。
 * English: Host test of the Fanqie data and job flow against a scripted downloader and rank site: request order, where
 * the password goes, cancelling and what lands on the card.
 *
 * 冻结：只在电脑上跑，只写当前目录下的 card/。/ Frozen: host-only, writing only card/ in the current folder.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "book_progress.h"
#include "fanqie.h"
#include "treader_net.h"

/* ---- 假的联网任务 / Fake network job ---- */

static char log_[8192], msg_[128];
static tr_net_phase_t phase_;
static esp_err_t fail_;
static bool cancelled_;
static int waits_, cancel_at_wait_, busy_left_, poll_, resized_;
static bool bad_pass_, in_dir_, site_down_, job_fails_, library_near_only_, cover_restricted_;
static int remote_total_ = 12;
static const char* book_text_ = "第一章\n正文正文\n";

static void put(const char* path, const char* text) {
    FILE* f = fopen(path, "wb");
    assert(f && fputs(text, f) >= 0 && fclose(f) == 0);
}
static bool has(const char* path) { struct stat st; return stat(path, &st) == 0; }
static int count(const char* what) {
    int n = 0;
    for (const char* p = log_; (p = strstr(p, what)); p += strlen(what)) n++;
    return n;
}

esp_err_t tr_net_start_work(void (*fn)(void*), void (*done)(void*), void* arg) {
    log_[0] = msg_[0] = 0;
    phase_ = TR_NET_IDLE;
    fail_ = ESP_OK;
    waits_ = poll_ = 0;
    fn(arg);
    assert(phase_ == TR_NET_DONE || phase_ == TR_NET_FAILED);
    done(arg);
    cancelled_ = false;
    cancel_at_wait_ = 0;
    return ESP_OK;
}
bool tr_net_busy(void) { return false; }
void tr_net_json_use_psram(void) {}
void tr_net_work_phase(tr_net_phase_t p, const char* m) { phase_ = p; snprintf(msg_, sizeof(msg_), "%s", m); }
void tr_net_work_progress(int c, int t) { (void)c; (void)t; }
void tr_net_work_fail(esp_err_t e, const char* m) { phase_ = TR_NET_FAILED; fail_ = e; snprintf(msg_, sizeof(msg_), "%s", m); }
void tr_net_work_clear_cause(void) {}
bool tr_net_work_cancelled(void) { return cancelled_; }
bool tr_net_work_wait(int ms) {
    (void)ms;
    if (++waits_ == cancel_at_wait_) cancelled_ = true;
    return !cancelled_;
}
int64_t esp_timer_get_time(void) { return 0; }
// 账号的流程在 fanqie_account_host_test.c。/ The account's flows are in fanqie_account_host_test.c.
bool book_progress_load(const char* path, uint32_t size, book_progress_t* out) { (void)path; (void)size; (void)out; return false; }
esp_err_t book_progress_save(const char* path, const book_progress_t* p) { (void)path; (void)p; return ESP_OK; }
esp_err_t book_progress_resize(const char* path, uint32_t a, uint32_t b) {
    assert(path && a != b);
    resized_++;
    return ESP_OK;
}

static const char* const DL = "http://dl.lan:8000/sub";

// 按地址给回应；NULL 是 status 里的错误码。/ The reply for an address; NULL with the error code in status.
static const char* serve(const char* url, const char* body, int* status) {
    *status = 200;
    const char* p = strncmp(url, DL, strlen(DL)) ? NULL : url + strlen(DL);
    if (!p) {
        *status = 404;
        if (strstr(url, "fanqienovel.com/page/")) {
            *status = 200;
            return "<script>{\"image\":[\"https://sig.test/fresh.jpg?x=1\"]}</script>";
        }
        return NULL;
    }
    if (bad_pass_) { *status = 401; return NULL; }
    if (!strncmp(p, "/api/search?q=", 14) && cover_restricted_)
        return "{\"items\":[{\"book_id\":\"71\",\"title\":\"x\",\"raw\":{\"thumb_url\":\"https://p3.test/novel-pic-r/k~t\"}}]}";
    if (!strncmp(p, "/api/search?q=", 14))
        return "{\"items\":[{\"book_id\":\"71\",\"title\":\"书/一\",\"author\":\"甲\",\"raw\":{\"abstract\":\"简介\",\"thumb_url\":"
               "\"https://p3.test/novel-pic/abc~tplv.image?sig=1\",\"serial_count\":\"15\",\"word_number\":\"250000\","
               "\"update_status\":\"0\",\"category\":\"都市\"}},{\"book_id\":\"../x\",\"title\":\"坏\"},"
               "{\"book_id\":72,\"title\":\"号不是字符串\"},{\"book_id\":\"73\",\"title\":\"\",\"raw\":{\"book_name\":\"书二\",\"update_status\":1}}]}";
    if (!strcmp(p, "/api/jobs") && body) {
        if (busy_left_ > 0) { busy_left_--; *status = 429; return NULL; }
        return "{\"id\":5}";
    }
    if (!strcmp(p, "/api/jobs?id=5")) {
        poll_++;
        if (job_fails_) return "{\"items\":[{\"id\":5,\"state\":\"failed\"}]}";
        if (poll_ == 1) return "{\"items\":[{\"id\":5,\"state\":\"running\",\"format_options\":[\"txt\",\"epub\"],\"book_name_options\":null}]}";
        if (poll_ == 2) return "{\"items\":[{\"id\":5,\"state\":\"running\",\"format_options\":null,\"book_name_options\":[\"a\"]}]}";
        if (poll_ == 3) { *status = 502; return NULL; }
        return "{\"items\":[{\"id\":5,\"state\":\"done\",\"title\":\"书/一\",\"progress\":{\"chapter_total\":12}}]}";
    }
    if (strstr(p, "/api/jobs/5/")) return "{\"ok\":true}";
    if (!strncmp(p, "/api/library?name=", 18)) {
        if (strstr(p, "start=true")) return "{\"running\":true,\"items\":[]}";
        if (in_dir_) return "{\"running\":false,\"items\":[{\"kind\":\"dir\",\"name\":\"书/一\",\"rel_path\":\"书 一\"}]}";
        if (library_near_only_) return "{\"running\":false,\"items\":[]}";
        return "{\"running\":false,\"items\":[{\"kind\":\"file\",\"ext\":\"txt\",\"name\":\"续书/一.txt\",\"rel_path\":\"near.txt\"},"
               "{\"kind\":\"file\",\"ext\":\"epub\",\"name\":\"书/一.epub\",\"rel_path\":\"a.epub\"},"
               "{\"kind\":\"file\",\"ext\":\"txt\",\"name\":\"书/一.txt\",\"rel_path\":\"d/书 一.txt\"}]}";
    }
    if (!strncmp(p, "/api/library?path=", 18))
        return "{\"items\":[{\"kind\":\"file\",\"ext\":\"txt\",\"name\":\"书/一.txt\",\"rel_path\":\"书 一/书.txt\"}]}";
    if (!strcmp(p, "/api/updates?start=true")) return "{\"running\":true}";
    if (!strcmp(p, "/api/updates?start=false")) {
        static char out[256];
        snprintf(out, sizeof(out), "{\"running\":false,\"updates\":[{\"book_id\":\"71\",\"local_total\":3,\"remote_total\":%d}],"
                                   "\"no_updates\":[]}", remote_total_);
        return out;
    }
    if (!strncmp(p, "/download/", 10)) return book_text_;
    *status = 404;
    return NULL;
}

static esp_err_t note(const tr_net_req_t* r) {
    const size_t n = strlen(log_);
    snprintf(log_ + n, sizeof(log_) - n, "%s %s%s\n", r->body ? "POST" : "GET", r->url, r->body ? r->body : "");
    // 密码只能去下载器，去了就一定带。/ The secret goes to the downloader and nowhere else.
    const bool dl = !strncmp(r->url, DL, strlen(DL));
    assert(dl == (r->secret != NULL));
    if (dl) assert(!strcmp(r->secret, "secret") && !strcmp(r->secret_name, "x-tomato-password"));
    return cancelled_ && !r->finish ? ESP_ERR_INVALID_STATE : ESP_OK;
}

static esp_err_t code(int status) {
    return status == 401 ? ESP_ERR_NOT_ALLOWED : status / 100 != 2 ? ESP_ERR_NOT_FOUND : ESP_OK;
}

esp_err_t tr_net_work_request(const tr_net_req_t* r, uint8_t** out, size_t* len, int* status) {
    int st = 0;
    if (out) *out = NULL;
    if (status) *status = 0;
    if (note(r)) return ESP_ERR_INVALID_STATE;
    const char* text = serve(r->url, r->body, &st);
    if (status) *status = st;
    if (!text) return code(st);
    if (len) *len = strlen(text);
    if (out) { *out = malloc(strlen(text) + 1); strcpy((char*)*out, text); }
    return ESP_OK;
}

esp_err_t tr_net_work_save(const tr_net_req_t* r, const char* path, bool image, void (*progress)(int, int)) {
    if (note(r)) return ESP_ERR_INVALID_STATE;
    if (progress) progress(1, 2);
    int st = 0;
    const char* text = NULL;
    if (image) text = strstr(r->url, "~300x400.jpeg") || strstr(r->url, "sig.test") ? "JPEG" : NULL;
    else if (strstr(r->url, "index.json"))
        text = site_down_ && strstr(r->url, "github.io") ? NULL :
               "{\"date\":\"2026-12-27\",\"types\":[{\"type\":\"all\",\"url\":\"api/all.json\"},"
               "{\"type\":\"都市\",\"channel\":\"male\",\"url\":\"api/lastest/a.json\"},"
               "{\"type\":\"古言\",\"channel\":\"female\",\"url\":\"api/lastest/b.json\"}]}";
    else if (strstr(r->url, "a.json"))
        text = "{\"categories\":[{\"books\":[{\"title\":\"书一\",\"author\":\"甲\",\"reads\":\"25.4万\",\"intro\":\"x\","
               "\"cover\":\"https://p3.test/novel-pic-r/k~t\",\"url\":\"https://fanqienovel.com/page/71?a=1\"},"
               "{\"title\":\"没号\",\"url\":\"\"}]}]}";
    else text = serve(r->url, NULL, &st);
    if (!text) return ESP_ERR_NOT_FOUND;
    put(path, text);
    return ESP_OK;
}

/* ---- 数据 / Data ---- */

static void test_data(void) {
    char u[FQ_URL_LEN];
#define TIDY(in, store) (strcpy(u, in), fq_url_tidy(u, sizeof(u), store))
    assert(TIDY("  dl.example.com:8000/x// ", false) && !strcmp(u, "https://dl.example.com:8000/x"));
    assert(TIDY("http://192.168.1.2", false) && !strcmp(u, "http://192.168.1.2"));
    assert(TIDY("", false) && !u[0]);
    assert(TIDY("https://", false) && !u[0]);
    assert(!TIDY("ftp://a", false) && !TIDY("http://a b", false) && !TIDY("https:///x", false));
    assert(TIDY("https://a.github.io/R/api/lastest/index.json", true) && !strcmp(u, "https://a.github.io/R"));
    char small[12] = "abcdef";
    assert(!fq_url_tidy(small, sizeof(small), false));

    // 默认地址和密码成对用；填了地址就绝不带默认密码。/ Defaults come as a pair; an entered address never gets the default
    // password.
    fq_server_t in = {0}, out;
    assert(fq_has_default() && fq_server_resolve(&in, &out) && !strcmp(out.url, "http://def.test") && !strcmp(out.pass, "pw"));
    assert(!strcmp(out.store, "https://who.github.io/Ranks"));
    strcpy(in.pass, "lonely");
    assert(fq_server_resolve(&in, &out) && !strcmp(out.pass, "pw"));
    in = (fq_server_t){.url = "http://mine"};
    assert(fq_server_resolve(&in, &out) && !strcmp(out.url, "http://mine") && !out.pass[0]);

    char text[400];
    in = (fq_server_t){.url = "http://mine", .pass = "p w", .store = ""};
    size_t n = fq_server_encode(&in, text, sizeof(text));
    assert(n && fq_server_decode(text, n, &out) && !memcmp(&in, &out, sizeof(in)));
    assert(!fq_server_decode(text, n - 1, &out) && !out.url[0] && !fq_server_encode(&in, text, 5));

    char s[8];
    fq_copy(s, sizeof(s), "番茄小说");
    assert(!strcmp(s, "番茄"));

    char b[FQ_URL_LEN + 64];
    assert(fq_store_base("https://o.github.io/R", 0, b, sizeof(b)) && !strcmp(b, "https://o.github.io/R"));
    assert(fq_store_base("https://o.github.io/R", 1, b, sizeof(b)) && !strcmp(b, "https://fastly.jsdelivr.net/gh/o/R@main"));
    assert(fq_store_base("https://o.github.io/R", 3, b, sizeof(b)) && !fq_store_base("https://o.github.io/R", 4, b, sizeof(b)));
    assert(!fq_store_base("https://rank.example.com", 1, b, sizeof(b)));
    assert(fq_cover_jpeg("https://p3.x/novel-pic/ab12~tplv.image?x=1", b, sizeof(b)) &&
           !strcmp(b, "https://p6-novel.byteimg.com/img/novel-pic/ab12~300x400.jpeg"));
    assert(fq_cover_jpeg("https://p3.x/novel-pic-r/ab", b, sizeof(b)) && !b[0]);
    assert(!fq_cover_jpeg("https://other/x.jpg", b, sizeof(b)) && !b[0]);

    // 坏内容不崩。/ Malformed input is harmless.
    fq_book_t bk[2];
    fq_job_t job;
    char rel[16], dir[16];
    static const char* const BAD[] = {"", "{", "[]", "null", "{\"items\":5}", "{\"items\":[1,null,{}]}"};
    for (size_t i = 0; i < sizeof(BAD) / sizeof(BAD[0]); i++) {
        assert(fq_parse_search(BAD[i], strlen(BAD[i]), bk, 2) <= 0);
        assert(!fq_parse_job(BAD[i], strlen(BAD[i]), &job));
        assert(!fq_parse_library(BAD[i], strlen(BAD[i]), "t", rel, sizeof(rel), dir, sizeof(dir)));
        assert(!fq_json_running(BAD[i], strlen(BAD[i])));
        fq_parse_updates(BAD[i], strlen(BAD[i]), NULL, 0, NULL);
    }
}

static void test_shelf(void) {
    fq_shelf_t b[2] = {{.id = "71", .title = "一\"引号", .author = "甲", .file = "一.txt", .chapters = 3, .remote = 5},
                       {.id = "72", .title = "二", .file = "二.txt", .chapters = 1, .remote = 1}}, r[4];
    assert(fq_shelf_load(r, 4) == 0);
    assert(fq_shelf_save(b, 2));
    // books/ 不在时不判断书丢没丢。/ Without books/ nothing is judged missing.
    assert(fq_shelf_load(r, 4) == 2 && !strcmp(r[0].title, b[0].title) && fq_pending(&r[0]) == 2 && !fq_pending(&r[1]));
    assert(fq_shelf_load(r, 1) == 1);
    mkdir(FQ_BOOKS_DIR, 0775);
    mkdir(FQ_COVER_DIR, 0775);
    put(FQ_BOOKS_DIR "/一.txt", "x");
    put(FQ_COVER_DIR "/一.txt.img", "x");
    put(FQ_COVER_DIR "/二.txt.img", "x");
    assert(fq_shelf_load(r, 4) == 1 && !strcmp(r[0].id, "71"));
    assert(has(FQ_COVER_DIR "/一.txt.img") && !has(FQ_COVER_DIR "/二.txt.img"));
    // 掉电停在换名中间：用 .tmp。/ Power lost mid-rename: the .tmp is used.
    assert(rename(FQ_SHELF_PATH, FQ_SHELF_PATH ".tmp") == 0 && fq_shelf_load(r, 4) == 1);
    put(FQ_SHELF_PATH, "{\"books\":[{\"id\":\"1\",\"file\":\"../../x\"},{\"id\":\"a\",\"file\":\"一.txt\"}]}");
    assert(fq_shelf_load(r, 4) == 0);
    char name[FQ_FILE_LEN];
    fq_file_name("一", "123456789", name, sizeof(name));
    assert(!strcmp(name, "一_456789.txt"));
    fq_file_name("..a/b:c?. ", "1", name, sizeof(name));
    assert(!strcmp(name, "_.a_b_c_.txt"));
    remove(FQ_SHELF_PATH);
    remove(FQ_SHELF_PATH ".tmp");
    remove(FQ_BOOKS_DIR "/一.txt");
}

/* ---- 流程 / Flow ---- */

static const fq_server_t SERVER = {.url = "http://dl.lan:8000/sub", .pass = "secret", .store = "https://who.github.io/Ranks"};

static void go(fq_op_t op, const char* text, const fq_book_t* book, const fq_cat_t* cat) {
    const fq_req_t r = {.op = op, .server = &SERVER, .text = text, .book = book, .cat = cat};
    assert(fq_start(&r) == ESP_OK);
}

static void test_flow(void) {
    fq_book_t* hits;
    go(FQ_SEARCH, "书 一&", NULL, NULL);
    assert(phase_ == TR_NET_DONE && count("q=%E4%B9%A6%20%E4%B8%80%26\n") == 1);
    assert(fq_take_hits(&hits) == 2 && !strcmp(hits[0].id, "71") && hits[0].chapters == 15 && hits[0].words == 250000);
    assert(hits[0].finished && !hits[1].finished && !strcmp(hits[1].title, "书二"));
    fq_book_t book = hits[0];
    free(hits);
    assert(fq_take_hits(&hits) == -1 && !hits);
    bad_pass_ = true;
    go(FQ_SEARCH, "x", NULL, NULL);
    assert(phase_ == TR_NET_FAILED && fail_ == ESP_ERR_NOT_ALLOWED && fq_take_hits(&hits) == -1);
    go(FQ_DOWNLOAD, NULL, &book, NULL);
    assert(fail_ == ESP_ERR_NOT_ALLOWED && count("/api/jobs") == 1);
    bad_pass_ = false;

    // 忙两次、问格式、问书名、断一次网，最后下好。/ Busy twice, a format question, a name question, one drop, then done.
    fq_shelf_t s[4];
    busy_left_ = 2;
    go(FQ_DOWNLOAD, NULL, &book, NULL);
    assert(phase_ == TR_NET_DONE && count("POST http://dl.lan:8000/sub/api/jobs{") == 3);
    assert(count("/format{\"value\":\"txt\"}") == 1 && count("/book_name{\"value\":null}") == 1 && !count("/cancel"));
    assert(count("/download/d/%E4%B9%A6%20%E4%B8%80.txt") == 1);
    assert(fq_shelf_load(s, 4) == 1 && !strcmp(s[0].file, "书_一.txt") && s[0].chapters == 12 && s[0].remote == 15);
    assert(has(FQ_BOOKS_DIR "/书_一.txt") && has(FQ_COVER_DIR "/书_一.txt.img") && !resized_);

    // 受限的封面走番茄网页；检查更新时顺带补缺的封面。/ A restricted cover comes through the Fanqie page; an update check
    // fills in missing covers.
    remove(FQ_COVER_DIR "/书_一.txt.img");
    cover_restricted_ = true;
    go(FQ_CHECK, NULL, NULL, NULL);
    cover_restricted_ = false;
    assert(has(FQ_COVER_DIR "/书_一.txt.img"));
    assert(count("fanqienovel.com/page/71") == 1 && count("sig.test/fresh.jpg?x=1") == 1);

    // 更新：服务器给的总数不比本机多时，仍以检查到的为准，不会一直显示有新章节。/ An update keeps the file name, moves the
    // progress and clears the pending count.
    put(FQ_BOOKS_DIR "/书_一.txt", "旧");
    remote_total_ = 20;
    go(FQ_CHECK, NULL, NULL, NULL);
    assert(phase_ == TR_NET_DONE && fq_shelf_load(s, 4) == 1 && s[0].remote == 20 && fq_pending(&s[0]) == 8);
    assert(!count("/api/search"));   // 扫到了、封面也有，不用再搜 / Scanned with a cover: no search needed
    in_dir_ = true;
    go(FQ_UPDATE, NULL, NULL, NULL);
    in_dir_ = false;
    assert(phase_ == TR_NET_DONE && resized_ == 1 && count("path=%E4%B9%A6%20%E4%B8%80&name=") == 1);
    assert(fq_shelf_load(s, 4) == 1 && !strcmp(s[0].file, "书_一.txt") && !fq_pending(&s[0]));
    // 页面看得到更新的是哪本、第几本。/ The page can see which book is updated and its number.
    char now[FQ_TITLE_LEN];
    int at = 0, total = 0;
    assert(fq_updating(now, sizeof(now), &at, &total) && !strcmp(now, s[0].title) && at == 1 && total == 1);
    go(FQ_UPDATE, NULL, NULL, NULL);
    assert(phase_ == TR_NET_DONE && !log_[0] && !fq_updating(now, sizeof(now), &at, &total));

    // 下载器没抓到的章节：数出来，检查更新时当场重下并换掉。/ Chapters the downloader could not fetch: counted, then
    // fetched again and replaced by an update check.
#define BAD "[本章下载失败]"
    put("t.txt", BAD "\n第一章\n\n\u3000\u3000" BAD "\r\n他说" BAD "\n" BAD "了\n第二章\n " BAD " ");
    assert(fq_count_missing("t.txt") == 3 && fq_count_missing("none.txt") == -1);
    {
        // 跨读取块。/ Across read chunks.
        FILE* f = fopen("t.txt", "wb");
        for (int i = 0; i < 9000; i++) fprintf(f, "%s\n%.*s\n", BAD, i % 97, "0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789");
        fclose(f);
        assert(fq_count_missing("t.txt") == 9000);
        remove("t.txt");
    }
    const char* const book_path = FQ_BOOKS_DIR "/书_一.txt";
    // 老书架没有 missing：检查时数一次；面板那份已经补好，直接换上。/ An old shelf has no count: the check counts once; the
    // server's copy is complete by now and replaces ours.
    put(book_path, "第一章\n正文\n第二章\n" BAD "\n");
    s[0].missing = -1;
    assert(fq_shelf_save(s, 1) && fq_shelf_load(s, 4) == 1 && s[0].missing == -1 && !fq_wants(&s[0]));
    // 有新章节的书不数，反正要整本重下。/ A book with new chapters is not counted, being downloaded whole anyway.
    remote_total_ = 22;
    go(FQ_CHECK, NULL, NULL, NULL);
    assert(phase_ == TR_NET_DONE && !count("/api/jobs{") && fq_shelf_load(s, 4) == 1 && s[0].missing == -1 && fq_pending(&s[0]));
    s[0].remote = 20;
    assert(fq_shelf_save(s, 1));
    remote_total_ = 20;
    resized_ = 0;
    go(FQ_CHECK, NULL, NULL, NULL);
    assert(phase_ == TR_NET_DONE && count("/api/jobs{") == 1 && resized_ == 1 && fq_count_missing(book_path) == 0);
    assert(fq_updating(now, sizeof(now), &at, &total) && total == 1 && strstr(msg_, "1"));
    assert(fq_shelf_load(s, 4) == 1 && s[0].missing == 0 && !fq_wants(&s[0]));
    // 补好以后再检查，不再重下。/ Once complete, another check downloads nothing.
    go(FQ_CHECK, NULL, NULL, NULL);
    assert(phase_ == TR_NET_DONE && !count("/api/jobs{") && !count("/download/"));
    // 还是抓不到：记着，按钮留着，下次再试。/ Still not fetched: remembered, so it can be tried again.
    put(book_path, "第一章\n正文\n第二章\n" BAD "\n");
    s[0].missing = 1;
    assert(fq_shelf_save(s, 1));
    book_text_ = "第一章\n正文正文\n第二章\n" BAD "\n";
    go(FQ_CHECK, NULL, NULL, NULL);
    assert(phase_ == TR_NET_DONE && fq_shelf_load(s, 4) == 1 && s[0].missing == 1 && fq_wants(&s[0]) && !fq_pending(&s[0]));
    // 服务器那份缺得更多：留着原来的。/ The server's copy misses more than ours: ours stays.
    book_text_ = "第一章\n" BAD "\n第二章\n" BAD "\n";
    go(FQ_UPDATE, "71", NULL, NULL);
    assert(phase_ == TR_NET_FAILED && fq_count_missing(book_path) == 1 && !has(FQ_NEW_PATH));
    // 多出来的缺章是新章节，照收。/ The extra missing ones are new chapters: taken.
    remote_total_ = 21;
    go(FQ_CHECK, NULL, NULL, NULL);
    assert(phase_ == TR_NET_DONE && fq_shelf_load(s, 4) == 1 && s[0].missing == 2 && s[0].chapters == 21);
    book_text_ = "第一章\n正文正文\n";
    go(FQ_UPDATE, NULL, NULL, NULL);
    assert(phase_ == TR_NET_DONE && fq_shelf_load(s, 4) == 1 && s[0].missing == 0 && !fq_wants(&s[0]) && !has(FQ_NEW_PATH));

    // 取消：只取消自己建的任务，已有的书不动。/ Cancelling withdraws our own job and leaves the existing book.
    cancel_at_wait_ = 1;
    go(FQ_UPDATE, "71", NULL, NULL);
    assert(phase_ == TR_NET_FAILED && fail_ == ESP_ERR_INVALID_STATE && count("/api/jobs/5/cancel") == 1);
    assert(has(FQ_BOOKS_DIR "/书_一.txt"));
    // 还在排队就取消：没有自己的任务，不发取消。/ Cancelled while queueing: there is no job of ours to cancel.
    busy_left_ = 99;
    cancel_at_wait_ = 2;
    go(FQ_UPDATE, "71", NULL, NULL);
    assert(fail_ == ESP_ERR_INVALID_STATE && !count("/cancel"));
    busy_left_ = 99;
    go(FQ_UPDATE, "71", NULL, NULL);
    assert(phase_ == TR_NET_FAILED && fail_ == ESP_ERR_TIMEOUT && count("/api/jobs{") == 30);
    busy_left_ = 0;
    job_fails_ = true;
    go(FQ_UPDATE, "71", NULL, NULL);
    assert(phase_ == TR_NET_FAILED && !count("/cancel"));
    job_fails_ = false;
    library_near_only_ = true;
    go(FQ_UPDATE, "71", NULL, NULL);
    assert(phase_ == TR_NET_FAILED && !count("/download/"));
    library_near_only_ = false;

    // 没有默认之外的地址也行：请求发给默认服务器由 test_data 覆盖。榜单：主站不通换镜像。/ Ranks: fall back to a mirror.
    fq_cat_t cats[4];
    fq_book_t ranks[4];
    char date[16];
    site_down_ = true;
    go(FQ_RANK, NULL, NULL, NULL);
    site_down_ = false;
    assert(phase_ == TR_NET_DONE && count("fastly.jsdelivr.net/gh/who/Ranks@main/api/lastest/index.json") == 1);
    assert(fq_index_load(cats, 4, date, sizeof(date)) == 2 && cats[0].male && !cats[1].male && !strcmp(date, "2026-12-27"));
    assert(fq_rank_load(&cats[0], ranks, 4) == -1);
    go(FQ_RANK, NULL, NULL, &cats[0]);
    assert(fq_rank_load(&cats[0], ranks, 4) == 1 && !strcmp(ranks[0].id, "71") && !strcmp(ranks[0].reads, "25.4万"));
    go(FQ_RANK, NULL, NULL, NULL);
    assert(fq_rank_load(&cats[0], ranks, 4) == -1);
}

int main(void) {
    mkdir(FQ_CARD, 0775);
    test_data();
    test_shelf();
    test_flow();
    puts("fanqie: ok");
    return 0;
}
