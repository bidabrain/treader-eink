/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：番茄账号任务的主机测试：番茄网站是脚本化的假服务器，查登录、书架、加入、同步和出错时的行为，带泄漏检查。
 * English: Host test of the Fanqie account jobs against a scripted Fanqie website: signing in, the shelf, adding,
 * syncing and failures, with a leak check.
 *
 * 冻结：只在电脑上跑，只写当前目录下的 card/；账号、书名和口令都是编的。
 * Frozen: host-only, writing only card/ in the current folder; accounts, titles and tokens are made up.
 */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "book_progress.h"
#include "esp_heap_caps.h"
#include "fanqie_sync.h"
#include "treader_net.h"

static char log_[512 * 1024], msg_[96];
static tr_net_phase_t phase_;
static esp_err_t fail_;
static bool cancelled_;
static int64_t now_us_ = 1000000;
static int code_, scan_at_, confirm_at_, polls_, cancel_at_poll_, renew_at_poll_, qr_n_, set_expired_;
static bool redirect_login_, details_fail_, write_fail_, old_check_;
static const char* user_ = "55";
static char shelf_json_[512], rows_json_[512];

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
    polls_ = qr_n_ = 0;
    fn(arg);
    assert(phase_ == TR_NET_DONE || phase_ == TR_NET_FAILED);
    done(arg);
    cancelled_ = false;
    return ESP_OK;
}
bool tr_net_busy(void) { return false; }
void tr_net_json_use_psram(void) {}
void tr_net_work_phase(tr_net_phase_t p, const char* m) { phase_ = p; assert(strlen(m) < sizeof(msg_)); strcpy(msg_, m); }
void tr_net_work_progress(int c, int t) { (void)c; (void)t; }
void tr_net_work_fail(esp_err_t e, const char* m) { phase_ = TR_NET_FAILED; fail_ = e; snprintf(msg_, sizeof(msg_), "%s", m); }
void tr_net_work_clear_cause(void) {}
bool tr_net_work_cancelled(void) { return cancelled_; }
bool tr_net_work_wait(int ms) { now_us_ += ms * 1000LL; return !cancelled_; }
int64_t esp_timer_get_time(void) { return now_us_; }

/* ---- 假的阅读进度 / Fake reading progress ---- */

static struct { char path[128]; book_progress_t p; } pro_[4];
bool book_progress_load(const char* path, uint32_t size, book_progress_t* out) {
    for (int i = 0; i < 4; i++) if (!strcmp(pro_[i].path, path) && pro_[i].p.file_size == size) { *out = pro_[i].p; return true; }
    return false;
}
esp_err_t book_progress_save(const char* path, const book_progress_t* p) {
    int i = 0;
    while (pro_[i].path[0] && strcmp(pro_[i].path, path)) assert(++i < 4);
    snprintf(pro_[i].path, sizeof(pro_[i].path), "%s", path);
    pro_[i].p = *p;
    return ESP_OK;
}
esp_err_t book_progress_resize(const char* path, uint32_t a, uint32_t b) { (void)path; (void)a; (void)b; return ESP_OK; }

/* ---- 假的番茄网站 / Fake Fanqie website ---- */

#define SITE "https://fanqienovel.com"
static const char* serve(const tr_net_req_t* r) {
    const char* p = r->url + strlen(SITE);
    if (!strncmp(p, "/passport/web/get_qrcode/", 25)) {
        r->on_cookie(r->arg, "passport_csrf_token=csrf1; Path=/");
        static char out[256];
        snprintf(out, sizeof(out), "{\"data\":{\"token\":\"tok%d\",\"qrcode_index_url\":\"https://scan.test/?token=tok%d\",\"qrcode\":\"x\"}}", qr_n_ + 1, qr_n_ + 1);
        qr_n_++;
        return out;
    }
    if (!strncmp(p, "/passport/web/check_qrconnect/", 30)) {
        polls_++;
        char url[600];
        int left;
        bool scanned;
        const unsigned seq = fq_login_qr(url, sizeof(url), &left, &scanned);
        char want[32];
        snprintf(want, sizeof(want), "&token=tok%d&", qr_n_);
        assert((int)seq == qr_n_ && strstr(url, "scan.test") && strstr(p, want) && left <= 55);
        assert(r->headers[8] && !strcmp(r->headers[8], "x-tt-passport-csrf-token") && !strcmp(r->headers[9], "csrf1"));
        if (polls_ == cancel_at_poll_) cancelled_ = true;
        if (polls_ == renew_at_poll_) fq_login_renew();
        if (confirm_at_ && polls_ >= confirm_at_) {
            assert(scanned || !scan_at_);
            if (redirect_login_) return "{\"data\":{\"status\":\"confirmed\",\"redirect_url\":\"" SITE "/go?ticket=t\"}}";
            r->on_cookie(r->arg, "sessionid=s1; HttpOnly");
            return "{\"data\":{\"status\":\"confirmed\"}}";
        }
        return scan_at_ && polls_ >= scan_at_ ? "{\"data\":{\"status\":\"scanned\"}}" : "{\"data\":{\"status\":\"new\"}}";
    }
    if (!strncmp(p, "/go?ticket=t", 12)) { r->on_cookie(r->arg, "sessionid=s2"); return ""; }
    if (!strncmp(p, "/passport/web/logout/", 21)) return "{}";
    // 以下都要登录。/ Everything below needs the login.
    assert(strstr(r->cookie, "sessionid=s"));
    static char out[128];
    if (set_expired_) return "{\"code\":-1,\"message\":\"请先登录\"}";
    if (code_) { snprintf(out, sizeof(out), "{\"code\":%d}", code_); return out; }
    if (!strcmp(p, "/api/user/info/v2")) { snprintf(out, sizeof(out), "{\"code\":0,\"data\":{\"id\":\"%s\",\"name\":\"读者\"}}", user_); return out; }
    if (!strncmp(p, "/reading/bookapi/bookshelf/info/", 32)) return shelf_json_;
    if (!strcmp(p, "/api/bookshelf/multidetail"))
        return details_fail_ ? "{\"code\":7}" : "{\"code\":0,\"data\":{\"detail_list\":[{\"book_id\":\"71\",\"book_name\":\"书一\",\"author\":\"甲\",\"serial_count\":4},"
                                                "{\"book_id\":\"72\",\"book_name\":\"书二\"}]}}";
    if (!strcmp(p, "/api/reader/book/progress")) return rows_json_;
    if (!strncmp(p, "/reading/bookapi/bookshelf/add/", 31) || !strcmp(p, "/api/reader/book/update_progress")) return "{\"code\":0}";
    if (!strncmp(p, "/reading/bookapi/read_progress/upload/", 38)) return write_fail_ ? "{\"code\":9}" : "{\"code\":0}";
    assert(!"unexpected address");
    return NULL;
}

static void note(const tr_net_req_t* r) {
    const size_t n = strlen(log_);
    assert((size_t)snprintf(log_ + n, sizeof(log_) - n, "%s %s %s\n", r->body ? "POST" : "GET", r->url, r->body ? r->body : "") < sizeof(log_) - n);
}

esp_err_t tr_net_work_request(const tr_net_req_t* r, uint8_t** out, size_t* len, int* status) {
    *out = NULL;
    if (status) *status = 200;
    if (cancelled_ && !r->finish) return ESP_ERR_INVALID_STATE;
    if (!r->site) {
        // 检查更新走的下载器：没有新章节。/ The downloader during an update check: nothing new.
        assert(old_check_ && !r->cookie);
        if (strncmp(r->url, "http://dl", 9)) return ESP_ERR_NOT_FOUND;   // 补封面 / Filling in covers
        const char* t = strstr(r->url, "/api/updates") ? "{\"running\":false,\"updates\":[],\"no_updates\":[]}" : "{\"items\":[]}";
        *len = strlen(t);
        *out = (uint8_t*)strdup(t);
        return ESP_OK;
    }
    assert(!strcmp(r->site, "fanqienovel.com") && !strncmp(r->url, SITE "/", strlen(SITE) + 1) && !r->secret);
    note(r);
    const char* t = serve(r);
    *len = strlen(t);
    *out = (uint8_t*)strdup(t);
    return ESP_OK;
}

esp_err_t tr_net_work_save(const tr_net_req_t* r, const char* path, bool image, void (*progress)(int, int)) {
    (void)progress;
    if (image) return ESP_ERR_NOT_FOUND;
    // 目录是公开的，不带账号。/ The catalog is public and carries no account.
    assert(!r->site && !r->cookie && strstr(r->url, "/api/reader/directory/detail?bookId="));
    note(r);
    put(path, "{\"code\":0,\"data\":{\"chapterListWithVolume\":[[{\"itemId\":\"101\",\"title\":\"第1章 一\"},{\"itemId\":\"102\",\"title\":\"第2章 二\"},"
              "{\"itemId\":\"103\",\"title\":\"番外 三\"},{\"itemId\":\"104\",\"title\":\"第4章 还没下载\"}]]}}");
    return ESP_OK;
}

/* ---- 用例 / Cases ---- */

static fq_account_t acc_;
static const fq_server_t SERVER = {.url = "http://dl.test"};

static void go_with(fq_op_t op, const char* text, const fq_diff_t* d, int n) {
    const fq_req_t r = {.op = op, .server = &SERVER, .text = text, .account = &acc_, .diffs = d, .diff_n = n};
    assert(fq_start(&r) == ESP_OK);
}
static void go(fq_op_t op) { go_with(op, NULL, NULL, 0); }

static void test_login(void) {
    fq_account_t got;
    // 第一张没人扫，过期自动换；第二张扫了再确认。/ Nobody scans the first code, so it is replaced; the second is scanned, then
    // confirmed.
    scan_at_ = 40;
    confirm_at_ = 42;
    go(FQ_LOGIN);
    assert(phase_ == TR_NET_DONE && qr_n_ == 2 && fq_take_account(&got) && !fq_take_account(&acc_));
    assert(strstr(got.cookie, "sessionid=s1") && !strcmp(got.id, "55") && !strcmp(got.name, "读者") && !got.expired);
    int left;
    bool scanned;
    assert(!fq_login_qr(NULL, 0, &left, &scanned) && has(FQ_TIMES_PATH));
    // 没人扫就停，原来的账号不动。/ Nobody scans: it stops and the previous account stays.
    scan_at_ = confirm_at_ = 0;
    acc_ = got;
    go(FQ_LOGIN);
    assert(phase_ == TR_NET_FAILED && qr_n_ == 10 && !fq_take_account(&got));
    cancel_at_poll_ = 3;
    go(FQ_LOGIN);
    assert(phase_ == TR_NET_FAILED && fail_ == ESP_ERR_INVALID_STATE && !fq_take_account(&got));
    cancel_at_poll_ = 0;
    // 手动换一张；Cookie 在跳转后才来；同一个账号重新登录，记录留着。/ A manual replacement; the cookie arrives after the
    // redirect; the same account signing in again keeps its records.
    fq_marks_t m = {.n = 1, .at = {{71, 101}}};
    assert(fq_marks_save(55, &m));
    renew_at_poll_ = 2;
    confirm_at_ = 4;
    redirect_login_ = true;
    go(FQ_LOGIN);
    assert(phase_ == TR_NET_DONE && qr_n_ == 2 && fq_take_account(&got) && strstr(got.cookie, "sessionid=s2") && has(FQ_SYNC_PATH));
    acc_ = got;
    user_ = "56";
    go(FQ_LOGIN);
    assert(phase_ == TR_NET_DONE && fq_take_account(&got) && !strcmp(got.id, "56") && !has(FQ_SYNC_PATH) && has(FQ_TIMES_PATH));
    renew_at_poll_ = confirm_at_ = 0;
    acc_ = got;
}

static void test_cloud(void) {
    fq_cloud_t* c;
    strcpy(shelf_json_, "{\"code\":0,\"data\":[{\"book_id\":\"71\",\"book_type\":0},{\"book_id\":\"72\",\"book_type\":0},{\"book_id\":\"79\",\"book_type\":0}]}");
    go(FQ_CLOUD);
    assert(phase_ == TR_NET_DONE && fq_cloud_load(&c) == 2 && !strcmp(c[1].title, "书二"));
    heap_caps_free(c);
    // 没取完整：缓存不动。/ An incomplete fetch leaves the cache.
    details_fail_ = true;
    go(FQ_CLOUD);
    details_fail_ = false;
    assert(phase_ == TR_NET_FAILED && fq_cloud_load(&c) == 2);
    heap_caps_free(c);
    strcpy(shelf_json_, "{\"code\":0,\"data\":null}");
    go(FQ_CLOUD);
    assert(phase_ == TR_NET_FAILED && fq_cloud_load(&c) == 2);
    heap_caps_free(c);

    const fq_shelf_t local[] = {{.id = "71", .title = "书一", .file = "一.txt", .chapters = 3, .remote = 3},
                                {.id = "80", .title = "只在本机", .file = "二.txt", .chapters = 2, .remote = 5}};
    put(FQ_BOOKS_DIR "/一.txt", "第1章 一\n甲甲甲\n第2章 二\n乙乙乙\n番外 三\n丙丙丙\n");
    put(FQ_BOOKS_DIR "/二.txt", "第1章 一\n甲\n");
    assert(fq_shelf_save(local, 2));
    go_with(FQ_ADD, "80", NULL, 0);
    assert(phase_ == TR_NET_DONE && count("\"book_id\":\"80\"") == 1 && fq_cloud_load(&c) == 3 && !strcmp(c[0].id, "80") && c[0].chapters == 5);
    heap_caps_free(c);
    go_with(FQ_ADD, "80", NULL, 0);
    assert(fq_cloud_load(&c) == 3);
    heap_caps_free(c);
    go_with(FQ_ADD, "8\"0", NULL, 0);
    assert(phase_ == TR_NET_FAILED && !log_[0]);
}

static void rows(uint64_t item, unsigned t) {
    snprintf(rows_json_, sizeof(rows_json_), "{\"code\":0,\"data\":[{\"book_id\":\"71\",\"item_id\":\"%llu\",\"read_timestamp\":\"%u\"}]}", (unsigned long long)item, t);
}
static uint32_t size_of(const char* path) { struct stat st; assert(stat(path, &st) == 0); return (uint32_t)st.st_size; }

static void test_sync(void) {
    const char* const path = FQ_BOOKS_DIR "/一.txt";
    const uint32_t size = size_of(path);
    fq_diff_t* d;
    strcpy(shelf_json_, "{\"code\":0,\"data\":[{\"book_id\":\"71\",\"book_type\":0}]}");
    strcpy(rows_json_, "{\"code\":0,\"data\":[]}");
    go(FQ_SYNC);   // 两边都没读过 / Read on neither side
    assert(phase_ == TR_NET_DONE && !count("directory") && !fq_take_diffs(&d) && !d);

    // 第一次、两边不同：问，默认较新的；本机没开过就是手机的。/ The first time and different: ask, the newer by default; the phone
    // when never opened here.
    rows(102, 2000000000u);
    go(FQ_SYNC);
    assert(phase_ == TR_NET_DONE && count("directory") == 1 && !count("POST") && !has(FQ_CATALOG_PATH) && fq_take_diffs(&d) == 1);
    assert(d[0].phone && !d[0].here[0] && !strcmp(d[0].there, "第2章 二") && d[0].there_item == 102 && d[0].total == 4);
    // 选手机的：不联网就改好进度。/ Choosing the phone moves the progress without networking.
    assert(fq_apply_phone(&acc_, d, 1, 40) == 1);
    heap_caps_free(d);
    book_progress_t p;
    assert(book_progress_load(path, size, &p) && p.px == 40 && p.chapter == 1 && !p.byte_off && p.pct == 25 && fq_time_get(path) == 2000000000u);
    go(FQ_SYNC);
    assert(phase_ == TR_NET_DONE && !count("POST") && !count("directory") && !fq_take_diffs(&d));

    // 本机往后读到番外（固件目录里没有这一章，靠位置认出来）：直接上传，用真实阅读时间。/ Reading on here into the extra
    // chapter (absent from the firmware's own list, found by position): uploaded with the real reading time.
    p.byte_off = (uint32_t)strlen("第2章 二\n乙乙乙\n番外 三\n丙");
    book_progress_save(path, &p);
    fq_time_mark(path, 1900000000u);
    write_fail_ = true;
    go(FQ_SYNC);
    write_fail_ = false;
    assert(phase_ == TR_NET_DONE && strstr(msg_, "1") && !fq_take_diffs(&d));
    go(FQ_SYNC);
    assert(phase_ == TR_NET_DONE && count("\"item_id\":\"103\"") == 2 && count("\"read_progress\":7500,\"index\":2,\"read_timestamp\":\"1900000000\"") == 1);
    assert(count("\"chapter_index\":2") == 1 && count("\"read_timestamp_ms\":1900000000000") == 1);
    // 记住了：云端还没变也不再传。/ Remembered: not sent again though the cloud has not moved.
    rows(103, 1900000000u);
    go(FQ_SYNC);
    assert(!count("POST"));

    // 手机读到本机还没有的章节：不问、不传，提示先更新。/ The phone is at a chapter this copy lacks: no question, no upload.
    rows(104, 2000000001u);
    go(FQ_SYNC);
    assert(phase_ == TR_NET_DONE && !count("POST") && !fq_take_diffs(&d) && strstr(msg_, "1"));

    // 手机往回翻：问，选本机的就用现在的时间传。/ The phone went back: ask; this device's side uploads with the current time.
    rows(101, 2000000002u);
    go(FQ_SYNC);
    assert(fq_take_diffs(&d) == 1 && d[0].phone && !strcmp(d[0].here, "番外 三") && !strcmp(d[0].there, "第1章 一"));
    d[0].phone = false;
    assert(fq_apply_phone(&acc_, d, 1, 40) == 0);
    const long before = (long)time(NULL);
    go_with(FQ_RESOLVE, NULL, d, 1);
    heap_caps_free(d);
    assert(phase_ == TR_NET_DONE && count("POST") == 2 && count("\"item_id\":\"103\"") == 2);
    const char* t = strstr(log_, "\"read_timestamp\":\"");
    assert(t && atol(t + 18) >= before);

    // 不在账号书架上的书不同步。/ A book not on the account shelf is left out.
    strcpy(shelf_json_, "{\"code\":0,\"data\":[]}");
    go(FQ_SYNC);
    assert(phase_ == TR_NET_DONE && !count("POST") && !fq_take_diffs(&d));
    strcpy(shelf_json_, "{\"code\":0,\"data\":[{\"book_id\":\"71\",\"book_type\":0}]}");

    // 检查更新顺带同步；没登录就一个账号请求都没有。/ An update check syncs along; without a login there is no account request.
    old_check_ = true;
    rows(101, 2000000003u);
    go(FQ_CHECK);
    assert(phase_ == TR_NET_DONE && count("bookshelf/info") == 1 && strstr(msg_, " · ") && fq_take_diffs(&d) == 1);
    heap_caps_free(d);
    const fq_req_t plain = {.op = FQ_CHECK, .server = &SERVER};
    assert(fq_start(&plain) == ESP_OK && phase_ == TR_NET_DONE && !log_[0] && !strstr(msg_, " · "));

    // 登录过期：记在账号上，之后不再发请求。/ An expired login is noted on the account and stops further requests.
    fq_account_t got;
    set_expired_ = true;
    go(FQ_SYNC);
    set_expired_ = false;
    assert(phase_ == TR_NET_FAILED && fail_ == ESP_ERR_NOT_ALLOWED && fq_take_account(&got) && got.expired);
    const fq_account_t good = acc_;
    acc_ = got;
    go(FQ_SYNC);
    assert(phase_ == TR_NET_FAILED && !log_[0]);
    acc_ = good;
    go(FQ_LOGOUT);
    assert(phase_ == TR_NET_DONE && count("logout") == 1 && !fq_take_account(&got));

    // 被限流：马上停，十分钟内不再碰。/ Rate limited: stop at once and stay away for ten minutes.
    code_ = 100;
    go(FQ_SYNC);
    code_ = 0;
    assert(phase_ == TR_NET_FAILED && count("GET") == 1);
    go(FQ_SYNC);
    assert(phase_ == TR_NET_FAILED && !log_[0]);
}

int main(void) {
    mkdir(FQ_CARD, 0775);
    mkdir(FQ_BOOKS_DIR, 0775);
    test_login();
    test_cloud();
    test_sync();
    puts("fanqie account: ok");
    return 0;
}
