/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：番茄账号的联网部分：扫码登录、账号书架、加入书架、同步读到第几章。在 fanqie_net.c 的后台任务里跑，规则和数据在
 * fanqie_sync.c。接口的行为参考了 MoYiC6/fanqie-desktop 和 margbug01/MyDouyin 的公开说明。
 *
 * English: The networking of the Fanqie account: QR sign-in, the account shelf, adding to it and syncing the current
 * chapter. It runs inside fanqie_net.c's background job; rules and data are in fanqie_sync.c. Endpoint behaviour follows
 * what MoYiC6/fanqie-desktop and margbug01/MyDouyin document publicly.
 *
 * 冻结：Cookie 和登录口令只发给 fanqienovel.com，不写日志；云端书架没取完整就不动缓存、不上传；从不删除云端的书；
 * 被限流就停下，十分钟内不再发请求。
 * Frozen: cookies and login tokens go to fanqienovel.com alone and are never logged; an incomplete cloud shelf leaves the
 * cache alone and uploads nothing; cloud books are never deleted; rate limiting stops everything for ten minutes.
 */

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "book_progress.h"
#include "book_source_internal.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "fanqie_sync.h"
#include "tr_i18n.h"
#include "treader_net.h"

#define TAG "fanqie"
#define PSRAM (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define SITE "https://fanqienovel.com"
#define PASSPORT "passport_jssdk_version=3.0.16&passport_jssdk_type=normal&aid=2503&language=zh&account_sdk_source=web"
#define APP "aid=1967&iid=0&version_code=57700&update_version_code=57700"
#define NEXT "https%3A%2F%2Ffanqienovel.com%2F"
#define REPLY_MAX (1024 * 1024)
#define CATALOG_MAX (8u * 1024 * 1024)
#define DETAIL_BATCH 50
#define GAP_MS 300             // 两个请求之间歇一下 / A pause between requests
#define QR_LIVE_S 55           // 番茄的二维码约 57 秒失效 / Fanqie's code lasts about 57 seconds
#define QR_SCANNED_S 60        // 扫了以后等确认的时间 / Time to confirm after a scan
#define QR_POLL_MS 1500
#define QR_CODES_MAX 10        // 没人扫时最多换这么多张 / Codes shown before giving up
#define LIMIT_S 600
#define CLOCK_MIN 1735689600   // 2025-01-01：再早就是没对过时 / Any earlier and the clock was never set

struct fq_acc_work {
    fq_account_t acc;
    bool changed;
    char url[2048];
    char redirect[2048];
    char body[4096];
    fq_marks_t marks;
    int diff_n;
    fq_diff_t* diffs;
};

/* ---- 给页面看的 / For the page ---- */

static fq_account_t* s_account;    // 任务改过的账号 / The account as changed by the job
static fq_diff_t* s_diffs;
static int s_diff_n;
static time_t s_limited;

static struct { char url[600]; int64_t until; unsigned seq; } s_qr[2];
static int s_qr_slot = -1;
static bool s_scanned, s_renew;

static void show_qr(const char* url, unsigned seq) {
    const int slot = __atomic_load_n(&s_qr_slot, __ATOMIC_ACQUIRE) == 0 ? 1 : 0;
    fq_copy(s_qr[slot].url, sizeof(s_qr[slot].url), url);
    s_qr[slot].until = esp_timer_get_time() + QR_LIVE_S * 1000000LL;
    s_qr[slot].seq = seq;
    __atomic_store_n(&s_scanned, false, __ATOMIC_RELEASE);
    __atomic_store_n(&s_qr_slot, slot, __ATOMIC_RELEASE);
}

static void drop_qr(void) {
    __atomic_store_n(&s_qr_slot, -1, __ATOMIC_RELEASE);
    __atomic_store_n(&s_scanned, false, __ATOMIC_RELEASE);
}

unsigned fq_login_qr(char* url, size_t cap, int* left, bool* scanned) {
    const int slot = __atomic_load_n(&s_qr_slot, __ATOMIC_ACQUIRE);
    if (slot < 0) return 0;
    if (url) fq_copy(url, cap, s_qr[slot].url);
    const int64_t us = s_qr[slot].until - esp_timer_get_time();
    *left = us > 0 ? (int)((us + 999999) / 1000000) : 0;
    *scanned = __atomic_load_n(&s_scanned, __ATOMIC_ACQUIRE);
    return s_qr[slot].seq;
}

void fq_login_renew(void) { __atomic_store_n(&s_renew, true, __ATOMIC_RELEASE); }

bool fq_take_account(fq_account_t* out) {
    if (!s_account) return false;
    *out = *s_account;
    fq_wipe(s_account, sizeof(*s_account));
    heap_caps_free(s_account);
    s_account = NULL;
    return true;
}

int fq_take_diffs(fq_diff_t** out) {
    const int n = s_diffs ? s_diff_n : 0;
    *out = s_diffs;
    s_diffs = NULL;
    s_diff_n = 0;
    return n;
}

fq_acc_work_t* fq_acc_open(const fq_account_t* account, const fq_diff_t* diffs, int n) {
    fq_acc_work_t* a = heap_caps_calloc(1, sizeof(*a), PSRAM);
    if (!a) return NULL;
    if (n > 0) {
        a->diffs = heap_caps_malloc(sizeof(*diffs) * (size_t)n, PSRAM);
        if (!a->diffs) { heap_caps_free(a); return NULL; }
        memcpy(a->diffs, diffs, sizeof(*diffs) * (size_t)n);
        a->diff_n = n;
    }
    if (account) a->acc = *account;
    // 上次没取走的结果作废。/ Results nobody took last time are void.
    fq_diff_t* old;
    fq_take_diffs(&old);
    heap_caps_free(old);
    drop_qr();
    __atomic_store_n(&s_renew, false, __ATOMIC_RELEASE);
    return a;
}

void fq_acc_close(fq_acc_work_t* a) {
    if (!a) return;
    drop_qr();
    fq_wipe(s_qr, sizeof(s_qr));
    if (a->changed) {
        if (!s_account) s_account = heap_caps_malloc(sizeof(*s_account), PSRAM);
        if (s_account) *s_account = a->acc;
    }
    heap_caps_free(a->diffs);
    fq_wipe(a, sizeof(*a));
    heap_caps_free(a);
}

bool fq_acc_ready(const fq_acc_work_t* a) { return a && a->acc.cookie[0] && !a->acc.expired; }

/* ---- 请求 / Requests ---- */

static void on_cookie(void* arg, const char* value) {
    fq_acc_work_t* a = arg;
    char* before = heap_caps_malloc(FQ_COOKIE_LEN, PSRAM);
    if (before) memcpy(before, a->acc.cookie, FQ_COOKIE_LEN);
    fq_cookie_put(a->acc.cookie, sizeof(a->acc.cookie), value);
    // 内容没变就不用重新存。/ Unchanged content needs no saving.
    a->changed = a->changed || !before || strcmp(before, a->acc.cookie) != 0;
    if (before) fq_wipe(before, FQ_COOKIE_LEN);
    heap_caps_free(before);
}

// 请求 a->url，返回内容（用完 heap_caps_free），失败是 NULL。/ Request a->url; the body (heap_caps_free it), NULL on failure.
static char* web(fq_acc_work_t* a, const char* body, size_t* len, esp_err_t* err) {
    char csrf[96];
    const bool has = fq_cookie_get(a->acc.cookie, "passport_csrf_token", csrf, sizeof(csrf));
    const char* const headers[] = {
        "User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36",
        "Accept", "application/json, text/plain, */*",
        "Referer", SITE "/main/writer/login",
        "Origin", SITE,
        has ? "x-tt-passport-csrf-token" : NULL, csrf, NULL,
    };
    const tr_net_req_t req = {.url = a->url, .body = body, .max = REPLY_MAX, .site = "fanqienovel.com", .cookie = a->acc.cookie,
                              .headers = headers, .on_cookie = on_cookie, .arg = a};
    uint8_t* out = NULL;
    *err = tr_net_work_request(&req, &out, len, NULL);
    // 网站自己的 403 不是登录过期。/ The site's own 403 does not mean an expired login.
    if (*err == ESP_ERR_NOT_ALLOWED) *err = ESP_FAIL;
    fq_wipe(csrf, sizeof(csrf));
    return (char*)out;
}

// 账号接口：检查 code。登录过期记到账号上，返回 ESP_ERR_NOT_ALLOWED；限流是 ESP_ERR_NOT_FINISHED。
// An account endpoint, checking its code. An expired login is noted on the account and gives ESP_ERR_NOT_ALLOWED; rate
// limiting gives ESP_ERR_NOT_FINISHED.
static char* call(fq_acc_work_t* a, const char* path, const char* body, size_t* len, esp_err_t* err) {
    snprintf(a->url, sizeof(a->url), SITE "%s", path);
    char* out = web(a, body, len, err);
    if (!out) return NULL;
    switch (fq_reply(out, *len)) {
    case FQ_R_OK: return out;
    case FQ_R_EXPIRED:
        a->acc.expired = a->changed = true;
        *err = ESP_ERR_NOT_ALLOWED;
        break;
    case FQ_R_LIMITED:
        s_limited = time(NULL);
        *err = ESP_ERR_NOT_FINISHED;
        break;
    case FQ_R_BAD: *err = ESP_FAIL; break;
    }
    heap_caps_free(out);
    return NULL;
}

// 不看内容的提交。/ A submission whose reply body does not matter.
static esp_err_t post(fq_acc_work_t* a, const char* path) {
    size_t len;
    esp_err_t err;
    heap_caps_free(call(a, path, a->body, &len, &err));
    return err;
}

static bool limited(void) {
    const time_t now = time(NULL);
    return s_limited && now >= s_limited && now - s_limited < LIMIT_S;
}

static const char* reason(esp_err_t err, const char* fallback) {
    return tr_net_work_cancelled() ? T("已取消") :
           err == ESP_ERR_NOT_ALLOWED ? T("番茄登录过期了，请在设置里重新登录") :
           err == ESP_ERR_NOT_FINISHED ? T("番茄限制了请求，过十分钟再试") :
           err == ESP_ERR_NO_MEM ? T("内存不足") :
           err == ESP_ERR_INVALID_RESPONSE ? T("写 TF 卡失败") : fallback;
}

static void report(esp_err_t err, const char* fallback) {
    tr_net_work_fail(tr_net_work_cancelled() ? ESP_ERR_INVALID_STATE : err, reason(err, fallback));
}

/* ---- 登录 / Signing in ---- */

static bool signed_in(const fq_acc_work_t* a) {
    char v[96];
    const bool ok = fq_cookie_get(a->acc.cookie, "sessionid", v, sizeof(v)) || fq_cookie_get(a->acc.cookie, "sessionid_ss", v, sizeof(v));
    fq_wipe(v, sizeof(v));
    return ok;
}

// 等到手机确认：成功 ESP_OK；这张码不能用了是 ESP_ERR_TIMEOUT，要换一张。/ Wait for the phone: ESP_OK once confirmed,
// ESP_ERR_TIMEOUT when the code is spent and another is needed.
static esp_err_t wait_scan(fq_acc_work_t* a, const char* token) {
    int64_t until = esp_timer_get_time() + QR_LIVE_S * 1000000LL;
    int drops = 0;
    bool scanned = false;
    while (tr_net_work_wait(QR_POLL_MS)) {
        if (__atomic_exchange_n(&s_renew, false, __ATOMIC_ACQ_REL)) return ESP_ERR_TIMEOUT;
        if (esp_timer_get_time() > until) return ESP_ERR_TIMEOUT;
        snprintf(a->url, sizeof(a->url), "%s/passport/web/check_qrconnect/?%s&token=%s&next=%s", SITE, PASSPORT, token, NEXT);
        size_t len = 0;
        esp_err_t err;
        char* json = web(a, NULL, &len, &err);
        if (!json) {
            if (tr_net_work_cancelled() || ++drops >= 5) return err;
            tr_net_work_clear_cause();
            continue;
        }
        drops = 0;
        const fq_qr_state_t s = fq_parse_qr_state(json, len, a->redirect, sizeof(a->redirect));
        heap_caps_free(json);
        if (s == FQ_QR_EXPIRED) return ESP_ERR_TIMEOUT;
        if (s == FQ_QR_SCANNED && !scanned) {
            scanned = true;
            until = esp_timer_get_time() + QR_SCANNED_S * 1000000LL;
            __atomic_store_n(&s_scanned, true, __ATOMIC_RELEASE);
        }
        if (s != FQ_QR_CONFIRMED) continue;
        // 登录的 Cookie 有时在这个回应里，有时要跟着给的地址走一趟。/ The session cookies come with this reply or after
        // following the address it gives.
        if (!signed_in(a) && !strncmp(a->redirect, "https://", 8)) {
            snprintf(a->url, sizeof(a->url), "%s", a->redirect);
            heap_caps_free(web(a, NULL, &len, &err));
            tr_net_work_clear_cause();
        }
        return signed_in(a) ? ESP_OK : ESP_FAIL;
    }
    return ESP_ERR_INVALID_STATE;
}

static void run_login(fq_acc_work_t* a) {
    tr_net_work_phase(TR_NET_CHECKING, T("正在获取二维码"));
    char before[FQ_ID_LEN];
    snprintf(before, sizeof(before), "%s", a->acc.id);
    fq_wipe(&a->acc, sizeof(a->acc));
    esp_err_t err = ESP_ERR_TIMEOUT;
    for (unsigned i = 1; err == ESP_ERR_TIMEOUT && i <= QR_CODES_MAX && !tr_net_work_cancelled(); i++) {
        snprintf(a->url, sizeof(a->url), "%s/passport/web/get_qrcode/?%s&need_logo=false&next=%s", SITE, PASSPORT, NEXT);
        size_t len = 0;
        char* json = web(a, NULL, &len, &err);
        if (!json) break;
        char token[96];
        const bool ok = fq_parse_qr(json, len, token, sizeof(token), a->redirect, sizeof(s_qr[0].url));
        heap_caps_free(json);
        if (!ok) { err = ESP_FAIL; break; }
        show_qr(a->redirect, i);
        tr_net_work_phase(TR_NET_CHECKING, "");
        err = wait_scan(a, token);
        fq_wipe(token, sizeof(token));
    }
    drop_qr();
    if (err == ESP_OK) {
        tr_net_work_phase(TR_NET_CHECKING, T("正在登录"));
        size_t len = 0;
        char* json = call(a, "/api/user/info/v2", NULL, &len, &err);
        if (json && !fq_parse_user(json, len, &a->acc)) err = ESP_FAIL;
        heap_caps_free(json);
    }
    if (err != ESP_OK) {
        // 没成功：原来的账号不动。/ Not signed in: the previous account stays.
        a->changed = false;
        report(err, err == ESP_ERR_TIMEOUT ? T("二维码一直没有扫，已停止") : T("登录失败"));
        return;
    }
    // 换了账号：上一个账号的书架和同步记录都不能用了。/ Another account: the previous one's shelf and sync records are void.
    if (strcmp(before, a->acc.id)) fq_account_forget();
    fq_times_enable();
    a->acc.expired = false;
    a->changed = true;
    tr_net_work_phase(TR_NET_DONE, T("已登录"));
}

static void run_logout(fq_acc_work_t* a) {
    tr_net_work_phase(TR_NET_CHECKING, T("正在退出登录"));
    snprintf(a->url, sizeof(a->url), "%s/passport/web/logout/?%s&next=%s", SITE, PASSPORT, NEXT);
    size_t len;
    esp_err_t err;
    // 本机的已经删了，番茄那边通知不到也算退出。/ This device's copy is gone already, so a failed notice still counts.
    heap_caps_free(web(a, NULL, &len, &err));
    a->changed = false;
    tr_net_work_phase(TR_NET_DONE, T("已退出登录"));
}

/* ---- 账号书架 / Account shelf ---- */

static int fetch_ids(fq_acc_work_t* a, fq_cloud_t** out, esp_err_t* err) {
    size_t len = 0;
    *out = NULL;
    char* json = call(a, "/reading/bookapi/bookshelf/info/v:version/?" APP, NULL, &len, err);
    if (!json) return -1;
    const int n = fq_parse_cloud(json, len, out);
    heap_caps_free(json);
    if (n < 0) *err = ESP_FAIL;
    return n;
}

static void run_cloud(fq_acc_work_t* a) {
    tr_net_work_phase(TR_NET_CHECKING, T("正在获取账号书架"));
    esp_err_t err;
    fq_cloud_t* b;
    const int n = fetch_ids(a, &b, &err);
    for (int at = 0; err == ESP_OK && at < n; at += DETAIL_BATCH) {
        if (!tr_net_work_wait(GAP_MS)) { err = ESP_ERR_INVALID_STATE; break; }
        const int k = n - at < DETAIL_BATCH ? n - at : DETAIL_BATCH;
        size_t o = (size_t)snprintf(a->body, sizeof(a->body), "{\"books\":[");
        for (int i = 0; i < k; i++)
            o += (size_t)snprintf(a->body + o, sizeof(a->body) - o, "%s{\"book_id\":\"%s\",\"item_id\":\"0\"}", i ? "," : "", b[at + i].id);
        snprintf(a->body + o, sizeof(a->body) - o, "]}");
        size_t len = 0;
        char* json = call(a, "/api/bookshelf/multidetail", a->body, &len, &err);
        if (json && !fq_parse_details(json, len, b + at, k)) err = ESP_FAIL;
        heap_caps_free(json);
        tr_net_work_progress(at + k, n);
    }
    int kept = 0;
    for (int i = 0; err == ESP_OK && i < n; i++)
        if (b[i].id[0] && b[i].title[0]) b[kept++] = b[i];   // 下架的书没有书名 / Withdrawn books have no title
    if (err == ESP_OK && !fq_cloud_save(b, kept)) err = ESP_ERR_INVALID_RESPONSE;
    heap_caps_free(b);
    if (err != ESP_OK) { report(err, T("账号书架获取失败")); return; }
    tr_net_work_phase(TR_NET_DONE, "");
}

static void run_add(fq_acc_work_t* a, const char* id, const fq_shelf_t* shelf, int n) {
    tr_net_work_phase(TR_NET_CHECKING, T("正在加入账号书架"));
    esp_err_t err = fq_id(id) ? ESP_OK : ESP_ERR_INVALID_ARG;
    if (err == ESP_OK) {
        snprintf(a->body, sizeof(a->body), "{\"identify_data\":[{\"asterisked\":false,\"modify_time\":%lld,\"book_type\":0,\"book_id\":\"%s\"}],"
                 "\"add_book_source\":0}", (long long)time(NULL) * 1000, id);
        err = post(a, "/reading/bookapi/bookshelf/add/v:version?" APP);
    }
    if (err != ESP_OK) { report(err, T("加入账号书架失败")); return; }
    // 缓存里也补上，不用重新取整个书架。/ Add it to the cache too, sparing a refetch of the whole shelf.
    fq_cloud_t* old;
    const int had = fq_cloud_load(&old);
    bool known = had < 0 || had >= FQ_CLOUD_MAX;
    for (int i = 0; !known && i < had; i++) known = !strcmp(old[i].id, id);
    fq_cloud_t* all = known ? NULL : heap_caps_calloc((size_t)had + 1, sizeof(*all), PSRAM);
    for (int i = 0; all && i < n; i++) {
        if (strcmp(shelf[i].id, id)) continue;
        fq_copy(all[0].id, sizeof(all[0].id), id);
        fq_copy(all[0].title, sizeof(all[0].title), shelf[i].title);
        fq_copy(all[0].author, sizeof(all[0].author), shelf[i].author);
        all[0].chapters = shelf[i].remote > shelf[i].chapters ? shelf[i].remote : shelf[i].chapters;
        memcpy(all + 1, old, sizeof(*all) * (size_t)had);
        fq_cloud_save(all, had + 1);
        break;
    }
    heap_caps_free(all);
    heap_caps_free(old);
    tr_net_work_phase(TR_NET_DONE, T("已加入账号书架"));
}

/* ---- 同步 / Syncing ---- */

static void book_path(const char* file, char* out, size_t cap) { snprintf(out, cap, FQ_BOOKS_DIR "/%s", file); }

// 章内位置和文件位置互换：阅读页按自己分的章记进度，番茄的章要按文件位置查。/ Between a place in the reader's own
// chapters and a file position, which is what Fanqie's chapters are looked up by.
static bool to_file(const char* path, const book_progress_t* p, uint32_t* pos) {
    book_txt_t* t = heap_caps_calloc(1, sizeof(*t), PSRAM);
    if (!t) return false;
    const bool ok = book_txt_open(t, path) == ESP_OK && p->chapter < t->count;
    if (ok) {
        const uint32_t at = t->entries[p->chapter].offset, end = p->chapter + 1u < t->count ? t->entries[p->chapter + 1].offset : t->total;
        const uint64_t want = (uint64_t)(at ? at : t->bom) + p->byte_off;
        *pos = want < end ? (uint32_t)want : end ? end - 1 : 0;
    }
    if (t->file) fclose(t->file);
    heap_caps_free(t->entries);
    heap_caps_free(t);
    return ok;
}

static bool from_file(const char* path, uint32_t pos, uint16_t* chapter, uint32_t* byte_off) {
    book_txt_t* t = heap_caps_calloc(1, sizeof(*t), PSRAM);
    if (!t) return false;
    const bool ok = book_txt_open(t, path) == ESP_OK && t->count;
    if (ok) {
        size_t c = t->count - 1;
        while (c && t->entries[c].offset > pos) c--;
        const uint32_t at = t->entries[c].offset ? t->entries[c].offset : t->bom;
        *chapter = (uint16_t)c;
        *byte_off = pos > at ? pos - at : 0;
    }
    if (t->file) fclose(t->file);
    heap_caps_free(t->entries);
    heap_caps_free(t);
    return ok;
}

// 两个接口都要：网页和手机各看各的。/ Both endpoints are needed: the website and the phone each read their own.
static esp_err_t upload(fq_acc_work_t* a, const char* id, uint64_t item, int index, int total, uint32_t when) {
    snprintf(a->body, sizeof(a->body), "{\"book_id\":\"%s\",\"item_id\":\"%llu\",\"read_progress\":%d,\"index\":%d,\"read_timestamp\":\"%u\",\"genre_type\":0}",
             id, (unsigned long long)item, total > 0 ? (int)((int64_t)(index + 1) * 10000 / total) : 0, index, (unsigned)when);
    esp_err_t err = post(a, "/api/reader/book/update_progress");
    if (err != ESP_OK) return err;
    snprintf(a->body, sizeof(a->body), "{\"books\":[{\"book_id\":\"%s\",\"book_id_str\":\"%s\",\"book_type\":0,\"item_id\":\"%llu\",\"chapter_index\":%d,"
             "\"progress_rate\":\"0.0000\",\"para_index\":0,\"read_timestamp_ms\":%lld}],\"write_mode\":1}",
             id, id, (unsigned long long)item, index, (long long)when * 1000);
    return post(a, "/reading/bookapi/read_progress/upload/v1/?" APP);
}

// 读这本的对应；没有、书变了或云端的章节不在里面时，取番茄目录重新对一次。/ Load the book's match; without one, or when the
// book changed or the cloud's chapter is missing from it, fetch Fanqie's catalog and match again.
static esp_err_t load_map(fq_acc_work_t* a, const char* id, const char* path, uint32_t size, uint64_t cloud, fq_map_t* map) {
    if (fq_map_load(id, size, map) && (!cloud || fq_map_find(map, cloud) >= 0)) return ESP_OK;
    fq_map_free(map);
    if (!tr_net_work_wait(GAP_MS)) return ESP_ERR_INVALID_STATE;
    snprintf(a->url, sizeof(a->url), SITE "/api/reader/directory/detail?bookId=%s", id);
    const tr_net_req_t req = {.url = a->url, .max = CATALOG_MAX};
    esp_err_t err = tr_net_work_save(&req, FQ_CATALOG_PATH, false, NULL);
    if (err == ESP_OK) err = fq_map_build(id, FQ_CATALOG_PATH, path);
    remove(FQ_CATALOG_PATH);
    if (err == ESP_OK && !fq_map_load(id, size, map)) err = ESP_ERR_NO_MEM;
    return err;
}

typedef struct { int sent, asked, behind, failed; } sync_count_t;

static esp_err_t sync_book(fq_acc_work_t* a, const fq_shelf_t* b, const fq_row_t* row, sync_count_t* n) {
    char path[FQ_FILE_LEN + 32];
    book_path(b->file, path, sizeof(path));
    struct stat st;
    if (stat(path, &st) != 0) return ESP_OK;
    const uint32_t size = (uint32_t)st.st_size;
    const uint64_t book = fq_id(b->id);
    book_progress_t p = {0};
    const bool read = book_progress_load(path, size, &p);
    fq_sides_t s = {.cloud = row ? row->item : 0, .cloud_time = row ? row->time : 0, .mark = fq_marks_get(&a->marks, book)};
    if (!read && !s.cloud) return ESP_OK;
    fq_map_t map;
    esp_err_t err = load_map(a, b->id, path, size, s.cloud, &map);
    if (err != ESP_OK) return err;
    uint32_t pos = 0;
    const int here = read && to_file(path, &p, &pos) ? fq_map_at(&map, pos) : -1;
    const int there = fq_map_find(&map, s.cloud);
    s.local = here >= 0 ? map.at[here].item : 0;
    s.local_time = here >= 0 ? fq_time_get(path) : 0;
    s.cloud_here = there >= 0 && map.at[there].offset != FQ_NO_OFFSET;
    bool phone;
    switch (fq_decide(&s, &phone)) {
    case FQ_DO_NOTHING: break;
    case FQ_DO_RECORD: fq_marks_set(&a->marks, book, s.local); break;
    case FQ_DO_UPLOAD:
        if (!tr_net_work_wait(GAP_MS)) { err = ESP_ERR_INVALID_STATE; break; }
        err = upload(a, b->id, s.local, here, map.n, s.local_time);
        if (err == ESP_OK) { fq_marks_set(&a->marks, book, s.local); n->sent++; }
        break;
    case FQ_DO_MISSING: n->behind++; break;
    case FQ_DO_ASK: {
        fq_diff_t* d = &a->diffs[a->diff_n];
        *d = (fq_diff_t){.here_time = s.local_time, .there_time = s.cloud_time, .here_item = s.local, .there_item = s.cloud_here ? s.cloud : 0,
                         .here_index = here, .total = map.n, .file_size = size, .phone = phone};
        fq_copy(d->id, sizeof(d->id), b->id);
        fq_copy(d->title, sizeof(d->title), b->title);
        fq_copy(d->file, sizeof(d->file), b->file);
        if (here >= 0) fq_line_at(path, map.at[here].offset, d->here, sizeof(d->here));
        if (s.cloud_here) {
            fq_line_at(path, map.at[there].offset, d->there, sizeof(d->there));
            d->pct = (uint8_t)((int64_t)there * 100 / map.n);
            if (!from_file(path, map.at[there].offset, &d->chapter, &d->byte_off)) { err = ESP_ERR_NO_MEM; break; }
        }
        a->diff_n++;
        n->asked++;
        break;
    }
    }
    fq_map_free(&map);
    return err;
}

// 同步的主体；成功时 msg 是一句结果。/ The sync itself; on success msg is a one-line outcome.
static esp_err_t sync_all(fq_acc_work_t* a, const fq_shelf_t* shelf, int shelf_n, char* msg, size_t cap) {
    esp_err_t err;
    fq_cloud_t* cloud;
    const int cloud_n = fetch_ids(a, &cloud, &err);
    if (cloud_n < 0) return err;
    fq_row_t* rows = NULL;
    int rows_n = -1;
    size_t len = 0;
    char* json = call(a, "/api/reader/book/progress", NULL, &len, &err);
    if (json && (rows_n = fq_parse_rows(json, len, &rows)) < 0) err = ESP_FAIL;
    heap_caps_free(json);
    sync_count_t n = {0};
    int both = 0;
    if (err == ESP_OK) {
        fq_marks_load(fq_id(a->acc.id), &a->marks);
        a->diff_n = 0;
        a->diffs = heap_caps_calloc(FQ_SHELF_MAX, sizeof(*a->diffs), PSRAM);
        if (!a->diffs) err = ESP_ERR_NO_MEM;
    }
    for (int i = 0; err == ESP_OK && i < shelf_n && !tr_net_work_cancelled(); i++) {
        int c = 0;
        while (c < cloud_n && strcmp(cloud[c].id, shelf[i].id)) c++;
        if (c == cloud_n) continue;
        both++;
        const fq_row_t* row = NULL;
        for (int k = 0; !row && k < rows_n; k++) if (rows[k].book == fq_id(shelf[i].id)) row = &rows[k];
        tr_net_work_progress(i + 1, shelf_n);
        const esp_err_t e = sync_book(a, &shelf[i], row, &n);
        // 登录过期、限流、写不了卡：后面的也一样。/ An expired login, rate limiting or a bad card fails the rest too.
        if (e == ESP_ERR_NOT_ALLOWED || e == ESP_ERR_NOT_FINISHED || e == ESP_ERR_INVALID_RESPONSE) err = e;
        else if (e != ESP_OK) { ESP_LOGW(TAG, "sync one: %s", esp_err_to_name(e)); n.failed++; tr_net_work_clear_cause(); }
    }
    heap_caps_free(rows);
    heap_caps_free(cloud);
    // 已经传上去的要记住，哪怕后面失败了。/ What was uploaded is recorded even when a later step failed.
    if (a->diffs && !fq_marks_save(fq_id(a->acc.id), &a->marks) && err == ESP_OK) err = ESP_ERR_INVALID_RESPONSE;
    if (tr_net_work_cancelled()) err = ESP_ERR_INVALID_STATE;
    if (err != ESP_OK) return err;
    if (n.asked) {
        s_diffs = a->diffs;
        s_diff_n = a->diff_n;
        a->diffs = NULL;
    }
    if (!both) snprintf(msg, cap, "%s", T("没有同时在两边书架上的书"));
    else if (n.failed) snprintf(msg, cap, T("%d 本没同步成功"), n.failed);
    else if (n.behind) snprintf(msg, cap, T("%d 本手机读到的章节本机还没有，请先更新"), n.behind);
    else if (n.sent) snprintf(msg, cap, T("上传了 %d 本的进度"), n.sent);
    else if (n.asked) snprintf(msg, cap, T("%d 本的进度要你选"), n.asked);
    else snprintf(msg, cap, "%s", T("进度已经一致"));
    return ESP_OK;
}

static void run_sync(fq_acc_work_t* a, const fq_shelf_t* shelf, int n) {
    tr_net_work_phase(TR_NET_CHECKING, T("正在同步进度"));
    char msg[128];
    const esp_err_t err = sync_all(a, shelf, n, msg, sizeof(msg));
    if (err != ESP_OK) { report(err, T("同步进度失败")); return; }
    tr_net_work_phase(TR_NET_DONE, msg);
}

void fq_acc_sync_after(fq_acc_work_t* a, const fq_shelf_t* shelf, int n, char* msg, size_t cap) {
    if (!fq_acc_ready(a) || limited() || !n) return;
    tr_net_work_phase(TR_NET_CHECKING, T("正在同步进度"));
    char more[128];
    const esp_err_t err = sync_all(a, shelf, n, more, sizeof(more));
    if (err != ESP_OK) snprintf(more, sizeof(more), "%s", reason(err, T("同步进度失败")));
    tr_net_work_clear_cause();
    const size_t used = strlen(msg);
    if (used + strlen(more) + 4 < cap) snprintf(msg + used, cap - used, " · %s", more);
}

// 用户选了“用本机的”：按现在的时间传，不然手机会认为自己的更新。/ The user chose this device: upload with the current time,
// or the phone would consider its own newer.
static void run_resolve(fq_acc_work_t* a) {
    tr_net_work_phase(TR_NET_CHECKING, T("正在上传进度"));
    const time_t now = time(NULL);
    if (now < CLOCK_MIN) { tr_net_work_fail(ESP_ERR_NOT_SUPPORTED, T("时间还没校准，没有上传")); return; }
    const uint64_t account = fq_id(a->acc.id);
    fq_marks_load(account, &a->marks);
    esp_err_t err = ESP_OK;
    int sent = 0;
    for (int i = 0; err == ESP_OK && i < a->diff_n; i++) {
        const fq_diff_t* d = &a->diffs[i];
        if (d->phone || !d->here_item) continue;
        if (sent && !tr_net_work_wait(GAP_MS)) { err = ESP_ERR_INVALID_STATE; break; }
        err = upload(a, d->id, d->here_item, d->here_index, d->total, (uint32_t)now);
        if (err == ESP_OK) { fq_marks_set(&a->marks, fq_id(d->id), d->here_item); sent++; }
    }
    if (sent && !fq_marks_save(account, &a->marks) && err == ESP_OK) err = ESP_ERR_INVALID_RESPONSE;
    if (err != ESP_OK) { report(err, T("上传进度失败")); return; }
    char msg[96];
    snprintf(msg, sizeof(msg), T("上传了 %d 本的进度"), sent);
    tr_net_work_phase(TR_NET_DONE, msg);
}

int fq_apply_phone(const fq_account_t* account, const fq_diff_t* diffs, int n, int px) {
    fq_marks_t* m = heap_caps_calloc(1, sizeof(*m), PSRAM);
    if (!m) return -1;
    fq_marks_load(fq_id(account->id), m);
    int moved = 0;
    bool ok = true;
    for (int i = 0; i < n; i++) {
        const fq_diff_t* d = &diffs[i];
        if (!d->phone || !d->there_item) continue;
        char path[FQ_FILE_LEN + 32];
        book_path(d->file, path, sizeof(path));
        book_progress_t p = {.file_size = d->file_size, .px = (uint8_t)px};
        book_progress_load(path, d->file_size, &p);
        p.chapter = d->chapter;
        p.byte_off = d->byte_off;
        p.pct = d->pct;
        if (book_progress_save(path, &p) != ESP_OK) { ok = false; continue; }
        fq_time_mark(path, d->there_time);
        fq_marks_set(m, fq_id(d->id), d->there_item);
        moved++;
    }
    fq_time_flush();
    if (moved && !fq_marks_save(fq_id(account->id), m)) ok = false;
    heap_caps_free(m);
    return ok ? moved : -1;
}

void fq_acc_run(fq_acc_work_t* a, fq_op_t op, const char* book, const fq_shelf_t* shelf, int n) {
    if (op != FQ_LOGIN && op != FQ_LOGOUT) {
        if (!fq_acc_ready(a)) { report(ESP_ERR_NOT_ALLOWED, ""); return; }
        if (limited()) { report(ESP_ERR_NOT_FINISHED, ""); return; }
    }
    switch (op) {
    case FQ_LOGIN: run_login(a); break;
    case FQ_LOGOUT: run_logout(a); break;
    case FQ_CLOUD: run_cloud(a); break;
    case FQ_ADD: run_add(a, book, shelf, n); break;
    case FQ_SYNC: run_sync(a, shelf, n); break;
    case FQ_RESOLVE: run_resolve(a); break;
    default: tr_net_work_fail(ESP_ERR_INVALID_ARG, ""); break;
    }
}
