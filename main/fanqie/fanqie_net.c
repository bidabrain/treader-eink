/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：番茄小说的后台任务：在 treader_net 的联网任务里跑，搜索、下载、检查更新走 Tomato-Novel-Downloader 原版服务器，
 * 榜单和下载的书的封面直接取。每个任务一开始要好一块 PSRAM，结束时整块还回。
 *
 * English: Fanqie's background job, run inside treader_net's network job. Search, downloads and update checks go through an
 * unmodified Tomato-Novel-Downloader server; rank lists and downloaded books' covers are fetched directly. Each job takes one PSRAM block at
 * the start and returns it at the end.
 *
 * 冻结：密码只发给下载器自己；只取消这台设备建的服务器任务；书先写 .part，完整了才换掉旧文件。
 * Frozen: the password goes to the downloader alone; only server jobs created by this device are cancelled; a book is
 * written to .part and replaces the old file only when complete.
 */

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "book_progress.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "fanqie_sync.h"
#include "tr_i18n.h"
#include "treader_net.h"

#define TAG "fanqie"
#define PSRAM (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define JSON_MAX (512 * 1024)
#define RANK_MAX (256 * 1024)
#define BOOK_BYTES_MAX (200u * 1024 * 1024)
#define COVER_BYTES_MAX (1024u * 1024)
#define POLL_MS 2000
#define BUSY_TRIES 30          // 服务器在忙时等约 2 分钟 / About two minutes while the server is busy
#define JOB_POLLS 600          // 服务器生成一本最多等 20 分钟 / Up to 20 minutes for the server to build a book
#define SCAN_POLLS 60          // 扫描最多等 2 分钟 / Up to two minutes for a scan
#define COVER_FILL_MAX 10      // 检查更新时顺带补几张封面 / Covers filled in along an update check
#define SECRET_HEADER "x-tomato-password"

typedef struct {
    fq_op_t op;
    fq_server_t server;
    char text[128];
    fq_cat_t cat;
    bool has_cat;
    int shelf_n;
    fq_shelf_t shelf[FQ_SHELF_MAX];
    char esc[FQ_TITLE_LEN * 3 + 8];
    char rel[400], dir[400], rel_esc[1200];
    char url[1600];
    char thumb[FQ_COVER_LEN];
    fq_book_t book;
    fq_acc_work_t* acc;            // 没登录是 NULL / NULL without a login
} work_t;

static fq_book_t* s_hits;
static int s_hit_n = -1;

// 正在更新的书，给页面看：写进没在用的那一格，再换过去，页面不会读到写了一半的书名。
// The book being updated, for the page: written to the idle slot, then switched over, so the page never reads a
// half-written title.
static struct { char title[FQ_TITLE_LEN]; int at, total; } s_now[2];
static int s_now_slot = -1;

static void set_now(const char* title, int at, int total) {
    const int slot = __atomic_load_n(&s_now_slot, __ATOMIC_ACQUIRE) == 0 ? 1 : 0;
    fq_copy(s_now[slot].title, sizeof(s_now[slot].title), title);
    s_now[slot].at = at;
    s_now[slot].total = total;
    __atomic_store_n(&s_now_slot, slot, __ATOMIC_RELEASE);
}
bool fq_updating(char* title, size_t cap, int* at, int* total) {
    const int slot = __atomic_load_n(&s_now_slot, __ATOMIC_ACQUIRE);
    if (slot < 0) return false;
    fq_copy(title, cap, s_now[slot].title);
    *at = s_now[slot].at;
    *total = s_now[slot].total;
    return true;
}

/* ---- 下载器请求 / Downloader requests ---- */

// 请求下载器的一个接口，地址拼在 w->url。返回内容（用完 heap_caps_free），失败是 NULL。
// Call a downloader endpoint, its address built in w->url. Returns the body (heap_caps_free it) or NULL on failure.
static char* api(work_t* w, const char* path, const char* body, bool finish, size_t* len, int* status, esp_err_t* err) {
    snprintf(w->url, sizeof(w->url), "%s%s", w->server.url, path);
    const tr_net_req_t req = {.url = w->url, .body = body, .secret_name = SECRET_HEADER, .secret = w->server.pass,
                              .max = JSON_MAX, .finish = finish};
    uint8_t* out = NULL;
    int code = 0;
    const esp_err_t e = tr_net_work_request(&req, &out, len, &code);
    if (status) *status = code;
    if (err) *err = e;
    return (char*)out;
}

static void api_post(work_t* w, const char* path, const char* body, bool finish) {
    size_t len;
    heap_caps_free(api(w, path, body, finish, &len, NULL, NULL));
}

// 再等也没用的错误：密码不对、没有这个接口。/ Errors waiting will not fix: a wrong password, no such endpoint.
static bool hopeless(int status) { return status >= 400 && status < 500 && status != 429; }

static esp_err_t cancelled_or(esp_err_t err) { return tr_net_work_cancelled() ? ESP_ERR_INVALID_STATE : err; }

static void report(esp_err_t err, const char* fallback) {
    tr_net_work_fail(cancelled_or(err), tr_net_work_cancelled() ? T("已取消") :
                     err == ESP_ERR_NOT_ALLOWED ? T("下载器密码不对") :
                     err == ESP_ERR_TIMEOUT ? T("下载器正忙，过一会儿再试") :
                     err == ESP_ERR_NO_MEM ? T("内存不足") :
                     err == ESP_ERR_INVALID_RESPONSE ? T("写 TF 卡失败") : fallback);
}

/* ---- 封面 / Covers ---- */

static esp_err_t save_image(const char* url, const char* dest) {
    const tr_net_req_t req = {.url = url, .max = COVER_BYTES_MAX};
    return tr_net_work_save(&req, dest, true, NULL);
}

// 番茄网页开头的结构化数据里有带签名的 JPEG 封面，受限的图靠它取。/ The structured data at the start of a book's Fanqie
// page has a signed JPEG cover; restricted images come from there.
static bool page_cover(work_t* w, const char* id) {
    static const char KEY[] = "\"image\":[\"";
    snprintf(w->url, sizeof(w->url), "https://fanqienovel.com/page/%s", id);
    const tr_net_req_t req = {.url = w->url, .max = 16 * 1024, .head = true};
    uint8_t* html = NULL;
    if (tr_net_work_request(&req, &html, NULL, NULL) != ESP_OK) return false;
    const char* p = strstr((char*)html, KEY);
    p = p ? p + sizeof(KEY) - 1 : "";
    const size_t n = strcspn(p, "\"");
    const bool ok = n && p[n] && n < sizeof(w->url) && !strncmp(p, "https://", 8);
    if (ok) snprintf(w->url, sizeof(w->url), "%.*s", (int)n, p);
    heap_caps_free(html);
    return ok;
}

// 尽力取一张封面：不带签名的 JPEG、原地址、番茄网页给的地址依次试。失败只是显示文字封面。
// Best effort at a cover: the unsigned JPEG, the original address, then the one from the Fanqie page. A failure only means
// a text cover.
static bool fetch_cover(work_t* w, const char* id, const char* cover, const char* dest) {
    bool ok = false;
    if (cover[0]) {
        const bool fanqie = fq_cover_jpeg(cover, w->url, sizeof(w->url));
        ok = w->url[0] && save_image(w->url, dest) == ESP_OK;
        if (!ok && !tr_net_work_cancelled() && !(fanqie && w->url[0])) ok = save_image(cover, dest) == ESP_OK;
    }
    if (!ok && !tr_net_work_cancelled() && page_cover(w, id)) ok = save_image(w->url, dest) == ESP_OK;
    tr_net_work_clear_cause();   // 封面失败的原因别接到别的提示后面 / Keep a cover's cause off other messages
    return ok;
}

static bool cover_missing(const fq_shelf_t* b, char* dest, size_t cap) {
    struct stat st;
    return fq_cover_path(b->file, dest, cap) && stat(dest, &st) != 0;
}

static void book_cover(work_t* w, const fq_shelf_t* b, const char* cover) {
    char dest[240];
    if (!cover_missing(b, dest, sizeof(dest))) return;
    mkdir(FQ_COVER_DIR, 0775);
    fetch_cover(w, b->id, cover, dest);
}

/* ---- 搜索 / Search ---- */

// 搜一次，结果是 FQ_BOOK_MAX 本的数组（用完 heap_caps_free），本数写进 n。/ One search into an array of FQ_BOOK_MAX books
// (heap_caps_free it), the count in n.
static fq_book_t* search(work_t* w, const char* term, int* n, esp_err_t* err) {
    fq_escape(term, w->esc, sizeof(w->esc), false);
    char path[sizeof(w->esc) + 24];
    snprintf(path, sizeof(path), "/api/search?q=%s", w->esc);
    size_t len = 0;
    *n = -1;
    char* json = api(w, path, NULL, false, &len, NULL, err);
    if (!json) return NULL;
    fq_book_t* hits = heap_caps_malloc(FQ_BOOK_MAX * sizeof(*hits), PSRAM);
    if (hits) *n = fq_parse_search(json, len, hits, FQ_BOOK_MAX);
    heap_caps_free(json);
    *err = !hits ? ESP_ERR_NO_MEM : *n < 0 ? ESP_FAIL : ESP_OK;
    if (*err == ESP_OK) return hits;
    heap_caps_free(hits);
    return NULL;
}

static void run_search(work_t* w) {
    tr_net_work_phase(TR_NET_CHECKING, T("正在搜索"));
    int n;
    esp_err_t err;
    fq_book_t* hits = search(w, w->text, &n, &err);
    if (!hits) { report(err, T("搜索失败")); return; }
    s_hits = hits;
    s_hit_n = n;
    tr_net_work_phase(TR_NET_DONE, "");
}

/* ---- 下载 / Downloads ---- */

// 建下载任务，返回任务号；服务器同时只做一本，忙时等一会儿再试。/ Create the server job and return its id; the server
// builds one book at a time, so wait and retry while it is busy.
static int create_job(work_t* w, const char* id, esp_err_t* err) {
    char body[64];
    snprintf(body, sizeof(body), "{\"book_id\":\"%s\"}", id);
    for (int i = 0; i < BUSY_TRIES; i++) {
        size_t len = 0;
        int status = 0;
        char* json = api(w, "/api/jobs", body, false, &len, &status, err);
        if (json) {
            fq_job_t job;
            const bool ok = fq_parse_job(json, len, &job);
            heap_caps_free(json);
            *err = ok ? ESP_OK : ESP_FAIL;
            return ok ? job.id : -1;
        }
        if (status != 429) return -1;
        tr_net_work_clear_cause();
        tr_net_work_phase(TR_NET_CHECKING, T("下载器正忙，排队等待"));
        *err = ESP_ERR_TIMEOUT;
        if (!tr_net_work_wait(2 * POLL_MS)) return -1;
    }
    return -1;
}

// 等服务器生成好，顺便回答它的格式和书名问题。/ Wait for the server to finish, answering its format and name questions.
static esp_err_t wait_job(work_t* w, int id, fq_job_t* job) {
    char path[48];
    for (int i = 0; i < JOB_POLLS; i++) {
        if (!tr_net_work_wait(POLL_MS)) return ESP_ERR_INVALID_STATE;
        snprintf(path, sizeof(path), "/api/jobs?id=%d", id);
        size_t len = 0;
        int status = 0;
        esp_err_t err;
        char* json = api(w, path, NULL, false, &len, &status, &err);
        if (!json) {
            if (hopeless(status)) return err;
            tr_net_work_clear_cause();   // 断一下网接着等 / A short drop: keep waiting
            continue;
        }
        const bool ok = fq_parse_job(json, len, job);
        heap_caps_free(json);
        if (!ok || !strcmp(job->state, "failed") || !strcmp(job->state, "canceled") || !strcmp(job->state, "cancelled"))
            return ESP_FAIL;
        if (!strcmp(job->state, "done")) return ESP_OK;
        if (job->need_format) {
            snprintf(path, sizeof(path), "/api/jobs/%d/format", id);
            api_post(w, path, "{\"value\":\"txt\"}", false);
        }
        if (job->need_name) {
            snprintf(path, sizeof(path), "/api/jobs/%d/book_name", id);
            api_post(w, path, "{\"value\":null}", false);
        }
    }
    return ESP_ERR_TIMEOUT;
}

// 在服务器的书库里找到这本 TXT，相对地址写进 w->rel。/ Find the TXT in the server's library; its path goes to w->rel.
static esp_err_t find_file(work_t* w, const char* title) {
    char path[sizeof(w->esc) + 64];
    fq_escape(title, w->esc, sizeof(w->esc), false);
    for (int i = 0; i < SCAN_POLLS; i++) {
        if (i && !tr_net_work_wait(POLL_MS)) return ESP_ERR_INVALID_STATE;
        snprintf(path, sizeof(path), "/api/library?name=%s&start=%s", w->esc, i ? "false" : "true");
        size_t len = 0;
        int status = 0;
        esp_err_t err;
        char* json = api(w, path, NULL, false, &len, &status, &err);
        if (!json) {
            if (hopeless(status)) return err;
            tr_net_work_clear_cause();
            continue;
        }
        const bool running = fq_json_running(json, len);
        bool ok = !running && fq_parse_library(json, len, title, w->rel, sizeof(w->rel), w->dir, sizeof(w->dir));
        heap_caps_free(json);
        if (running) continue;
        if (ok) return ESP_OK;
        if (!w->dir[0]) return ESP_ERR_NOT_FOUND;
        // 放在以书名命名的文件夹里：进去再找一次。/ Kept in a folder named after the title: look inside once.
        fq_escape(w->dir, w->rel_esc, sizeof(w->rel_esc), false);
        const size_t cap = strlen(w->rel_esc) + strlen(w->esc) + 40;
        char* inner = heap_caps_malloc(cap, PSRAM);
        if (!inner) return ESP_ERR_NO_MEM;
        snprintf(inner, cap, "/api/library?path=%s&name=%s", w->rel_esc, w->esc);
        json = api(w, inner, NULL, false, &len, &status, &err);
        heap_caps_free(inner);
        if (!json) return err;
        ok = fq_parse_library(json, len, title, w->rel, sizeof(w->rel), NULL, 0);
        heap_caps_free(json);
        return ok ? ESP_OK : ESP_ERR_NOT_FOUND;
    }
    return ESP_ERR_TIMEOUT;
}

// 让服务器生成 TXT 并取回来；成功后更新 b。更新沿用原文件名，阅读进度跟着走。
// Have the server build the TXT and fetch it; b is updated on success. An update keeps the file name, so reading progress
// follows it.
// 下载器抓不到的章节只写一行“[本章下载失败]”，任务照样算完成；它每次建任务都会再抓这些章节，所以数下来记着，下次重下。先存到
// 旁边数过再换上：本来有正文的章节变成没下到（服务器清过缓存又抓不到），就留着原来的。
// A chapter the downloader cannot fetch is one line, "[本章下载失败]", and the job still counts as done; every new job tries
// those again, so they are counted and fetched again later. The file lands aside and is counted before it replaces the old
// one: when chapters that had text lost it (the server's cache was cleared and fetching fails), the old copy stays.
static esp_err_t fetch_book(work_t* w, fq_shelf_t* b) {
    tr_net_work_phase(TR_NET_CHECKING, T("下载器正在准备这本书"));
    esp_err_t err = ESP_FAIL;
    const int id = create_job(w, b->id, &err);
    if (id < 0) return cancelled_or(err);
    tr_net_work_phase(TR_NET_CHECKING, T("下载器正在准备这本书"));
    fq_job_t job = {0};
    err = wait_job(w, id, &job);
    if (err == ESP_ERR_INVALID_STATE || err == ESP_ERR_TIMEOUT) {
        // 不等了：把自己建的任务取消，免得占着服务器。/ Giving up: cancel our own job so it does not hold the server.
        char path[48];
        snprintf(path, sizeof(path), "/api/jobs/%d/cancel", id);
        api_post(w, path, "{}", true);
    }
    if (err != ESP_OK) return err;
    char title[FQ_TITLE_LEN];
    fq_copy(title, sizeof(title), job.title[0] ? job.title : b->title);
    err = find_file(w, title);
    if (err != ESP_OK) return err;

    char file[FQ_FILE_LEN], dest[FQ_FILE_LEN + 32];
    if (b->file[0]) fq_copy(file, sizeof(file), b->file);
    else fq_file_name(title, b->id, file, sizeof(file));
    mkdir(FQ_BOOKS_DIR, 0775);
    snprintf(dest, sizeof(dest), FQ_BOOKS_DIR "/%s", file);
    struct stat st;
    const uint32_t old_size = stat(dest, &st) == 0 ? (uint32_t)st.st_size : 0;
    int old_missing = old_size ? b->missing : 0;
    if (old_missing < 0 && (old_missing = fq_count_missing(dest)) < 0) return ESP_ERR_INVALID_RESPONSE;
    mkdir(FQ_CARD "/.treader", 0775);
    mkdir(FQ_DIR, 0775);
    fq_escape(w->rel, w->rel_esc, sizeof(w->rel_esc), true);
    snprintf(w->url, sizeof(w->url), "%s/download/%s", w->server.url, w->rel_esc);
    tr_net_work_progress(0, 0);
    tr_net_work_phase(TR_NET_DOWNLOADING, T("正在下载"));
    const tr_net_req_t req = {.url = w->url, .secret_name = SECRET_HEADER, .secret = w->server.pass, .max = BOOK_BYTES_MAX};
    err = tr_net_work_save(&req, FQ_NEW_PATH, false, tr_net_work_progress);
    if (err != ESP_OK) return err;
    const int missing = fq_count_missing(FQ_NEW_PATH);
    const int now = job.chapters > b->remote ? job.chapters : b->remote;
    const int added = now > b->chapters ? now - b->chapters : 0;
    if (old_size && missing > old_missing + added) {
        ESP_LOGW(TAG, "server copy misses %d chapters, ours %d: kept", missing, old_missing);
        remove(FQ_NEW_PATH);
        return ESP_FAIL;
    }
    if (missing >= 0) remove(dest);
    if (missing < 0 || rename(FQ_NEW_PATH, dest)) {
        remove(FQ_NEW_PATH);
        return ESP_ERR_INVALID_RESPONSE;
    }
    if (missing) ESP_LOGW(TAG, "%d chapters not fetched by the downloader", missing);
    b->missing = missing;
    if (old_size && stat(dest, &st) == 0 && (uint32_t)st.st_size != old_size)
        book_progress_resize(dest, old_size, (uint32_t)st.st_size);
    fq_copy(b->title, sizeof(b->title), title);
    fq_copy(b->file, sizeof(b->file), file);
    // 章节数以服务器这次给的为准，没给就用检查到的。/ The server's count for this build wins, else the checked one.
    if (job.chapters > b->chapters) b->chapters = (uint16_t)(job.chapters > UINT16_MAX ? UINT16_MAX : job.chapters);
    else if (b->remote > b->chapters) b->chapters = b->remote;
    if (b->remote < b->chapters) b->remote = b->chapters;
    return ESP_OK;
}

static void run_download(work_t* w) {
    const fq_book_t* book = &w->book;
    int at = 0;
    while (at < w->shelf_n && strcmp(w->shelf[at].id, book->id)) at++;
    fq_shelf_t* b = &w->shelf[at];
    if (at == w->shelf_n) {
        if (at == FQ_SHELF_MAX) {
            tr_net_work_fail(ESP_FAIL, T("番茄书架满了，先在书库里删几本"));
            return;
        }
        memset(b, 0, sizeof(*b));
        fq_copy(b->id, sizeof(b->id), book->id);
        fq_copy(b->title, sizeof(b->title), book->title);
        fq_copy(b->author, sizeof(b->author), book->author);
        b->remote = book->chapters;
    }
    const esp_err_t err = fetch_book(w, b);
    if (err != ESP_OK) { report(err, T("下载失败")); return; }
    if (at == w->shelf_n) w->shelf_n++;
    const bool saved = fq_shelf_save(w->shelf, w->shelf_n);
    book_cover(w, b, book->cover);
    char msg[96];
    if (b->missing) snprintf(msg, sizeof(msg), T("已下载到书库，有 %d 章没下到"), b->missing);
    else snprintf(msg, sizeof(msg), "%s", T("已下载到书库"));
    if (saved) tr_net_work_phase(TR_NET_DONE, msg);
    else tr_net_work_fail(ESP_FAIL, T("写 TF 卡失败"));
}

/* ---- 更新 / Updates ---- */

static bool wanted(const work_t* w, const fq_shelf_t* b, bool only_missing) {
    return w->text[0] ? !strcmp(b->id, w->text) : only_missing ? b->missing > 0 : fq_wants(b);
}

// 逐本重下要下的书（only_missing 只管没下全的）。书架写不了时已经报错，返回 false。/ Fetch the wanted books one by one
// (only_missing: just the incomplete ones). False when the shelf could not be written, already reported.
static bool update_books(work_t* w, bool only_missing, int* done, int* failed, esp_err_t* last) {
    int total = 0;
    *done = *failed = 0;
    *last = ESP_OK;
    for (int i = 0; i < w->shelf_n; i++) total += wanted(w, &w->shelf[i], only_missing);
    for (int i = 0; i < w->shelf_n && !tr_net_work_cancelled(); i++) {
        fq_shelf_t* b = &w->shelf[i];
        if (!wanted(w, b, only_missing)) continue;
        tr_net_work_clear_cause();
        set_now(b->title, *done + *failed + 1, total);
        const esp_err_t err = fetch_book(w, b);
        if (err == ESP_OK) {
            ++*done;
            if (!fq_shelf_save(w->shelf, w->shelf_n)) { tr_net_work_fail(ESP_FAIL, T("写 TF 卡失败")); return false; }
        } else {
            ++*failed;
            *last = err;
            // 密码不对、卡写不了，后面的也一样。/ A wrong password or a bad card fails the rest too.
            if (err == ESP_ERR_NOT_ALLOWED || err == ESP_ERR_INVALID_RESPONSE) break;
        }
    }
    return true;
}

static void run_check(work_t* w) {
    tr_net_work_phase(TR_NET_CHECKING, T("正在检查更新"));
    uint8_t found[FQ_SHELF_MAX] = {0};
    bool running = true;
    esp_err_t err = ESP_OK;
    for (int i = 0; running && i < SCAN_POLLS; i++) {
        if (i && !tr_net_work_wait(POLL_MS)) break;
        size_t len = 0;
        int status = 0;
        char* json = api(w, i ? "/api/updates?start=false" : "/api/updates?start=true", NULL, false, &len, &status, &err);
        if (!json) {
            if (!i || hopeless(status)) break;
            tr_net_work_clear_cause();
            continue;
        }
        running = fq_json_running(json, len);
        if (!running) fq_parse_updates(json, len, w->shelf, w->shelf_n, found);
        heap_caps_free(json);
    }
    if (tr_net_work_cancelled() || running) {
        report(err != ESP_OK ? err : ESP_ERR_TIMEOUT, T("检查更新失败"));
        return;
    }
    // 服务器上没有的书（清过缓存、别处下载的）按书名搜，用搜索结果的章节数；缺封面的也趁这次补。
    // Books the server does not hold (cleared cache, downloaded elsewhere) are searched by title for their chapter count;
    // missing covers are filled in on the same visit.
    int covers = 0;
    for (int i = 0; i < w->shelf_n && !tr_net_work_cancelled(); i++) {
        fq_shelf_t* b = &w->shelf[i];
        char dest[240];
        const bool want_cover = covers < COVER_FILL_MAX && cover_missing(b, dest, sizeof(dest));
        if (found[i] && !want_cover) continue;
        w->thumb[0] = 0;
        int n;
        fq_book_t* hits = search(w, b->title, &n, &err);
        for (int k = 0; hits && k < n; k++) {
            if (strcmp(hits[k].id, b->id)) continue;
            if (!found[i] && hits[k].chapters) b->remote = hits[k].chapters;
            snprintf(w->thumb, sizeof(w->thumb), "%s", hits[k].cover);
        }
        heap_caps_free(hits);
        tr_net_work_clear_cause();
        if (want_cover) { book_cover(w, b, w->thumb); covers++; }
    }
    // 以前下载的书没数过缺章，数一次记住。有新章节的不用数，反正要整本重下。/ Books downloaded earlier were never counted:
    // count once and remember. Those with new chapters are skipped, being downloaded whole anyway.
    for (int i = 0; i < w->shelf_n && !tr_net_work_cancelled(); i++) {
        char path[FQ_FILE_LEN + 32];
        snprintf(path, sizeof(path), FQ_BOOKS_DIR "/%s", w->shelf[i].file);
        if (w->shelf[i].missing < 0 && !fq_pending(&w->shelf[i])) w->shelf[i].missing = fq_count_missing(path);
    }
    if (tr_net_work_cancelled()) { report(ESP_FAIL, NULL); return; }
    if (!fq_shelf_save(w->shelf, w->shelf_n)) { tr_net_work_fail(ESP_FAIL, T("写 TF 卡失败")); return; }
    // 没下全的书当场让服务器再抓一次，取回来换上；服务器那份已经补好的也一样。/ Incomplete books: have the server fetch them
    // again now and replace ours; the same when the server's copy is already complete.
    int fixed, failed, pending = 0, still = 0;
    if (!update_books(w, true, &fixed, &failed, &err)) return;
    if (tr_net_work_cancelled()) { report(ESP_FAIL, NULL); return; }
    for (int i = 0; i < w->shelf_n; i++) {
        pending += fq_pending(&w->shelf[i]) > 0;
        still += w->shelf[i].missing > 0;
    }
    char msg[96];   // 状态里放得下的长度 / What the status holds
    if (still) snprintf(msg, sizeof(msg), T("%d 本还没下全，过一会儿再检查更新"), still);
    else if (fixed && !pending) snprintf(msg, sizeof(msg), T("补全了 %d 本"), fixed);
    else if (pending) snprintf(msg, sizeof(msg), T("%d 本有新章节"), pending);
    else snprintf(msg, sizeof(msg), "%s", T("都是最新的"));
    fq_acc_sync_after(w->acc, w->shelf, w->shelf_n, msg, sizeof(msg));   // 登录了才做 / Only with a login
    tr_net_work_phase(TR_NET_DONE, msg);
}

static void run_update(work_t* w) {
    int done, failed, left = 0;
    esp_err_t last;
    if (!update_books(w, false, &done, &failed, &last)) return;
    for (int i = 0; i < w->shelf_n; i++)
        if (w->shelf[i].missing > 0 && (!w->text[0] || !strcmp(w->shelf[i].id, w->text))) left += w->shelf[i].missing;
    char msg[96];
    if (!done && (failed || tr_net_work_cancelled())) { report(last, T("下载更新失败")); return; }
    if (failed) snprintf(msg, sizeof(msg), T("更新了 %d 本，%d 本没成功"), done, failed);
    else if (left) snprintf(msg, sizeof(msg), T("更新了 %d 本，还有 %d 章没下到"), done, left);
    else snprintf(msg, sizeof(msg), T("更新了 %d 本"), done);
    tr_net_work_phase(TR_NET_DONE, msg);
}

/* ---- 书城 / Store ---- */

static esp_err_t rank_file(work_t* w, const char* base, const char* rel, const char* dest) {
    if (strstr(rel, "://")) snprintf(w->url, sizeof(w->url), "%s", rel);
    else snprintf(w->url, sizeof(w->url), "%s/%s", base, rel[0] == '/' ? rel + 1 : rel);
    const tr_net_req_t req = {.url = w->url, .max = RANK_MAX};
    return tr_net_work_save(&req, dest, false, NULL);
}

static void run_rank(work_t* w) {
    mkdir(FQ_CARD "/.treader", 0775);
    mkdir(FQ_DIR, 0775);
    mkdir(FQ_STORE_DIR, 0775);
    tr_net_work_phase(TR_NET_CHECKING, T("正在获取榜单"));
    char base[FQ_URL_LEN + 64], path[96];
    esp_err_t err = ESP_FAIL;
    // 设置的地址不通就依次换镜像。/ Try the configured address, then the mirrors.
    for (int i = 0; !tr_net_work_cancelled() && fq_store_base(w->server.store, i, base, sizeof(base)); i++) {
        tr_net_work_clear_cause();
        if (w->has_cat) fq_rank_path(&w->cat, path, sizeof(path));
        err = w->has_cat ? rank_file(w, base, w->cat.url, path)
                         : rank_file(w, base, "api/lastest/index.json", FQ_INDEX_PATH);
        if (err == ESP_OK || err == ESP_ERR_INVALID_RESPONSE) break;
    }
    if (err != ESP_OK) { report(err, T("榜单获取失败")); return; }
    // 刷新分类列表就是要新的：旧榜单都删掉，点进哪个分类再取哪个。/ Refreshing the category list asks for new data: drop
    // the old lists and fetch each category when opened.
    if (!w->has_cat) fq_rank_drop();
    tr_net_work_phase(TR_NET_DONE, "");
}

/* ---- 启动 / Starting ---- */

static void run(void* arg) {
    work_t* w = arg;
    switch (w->op) {
    case FQ_SEARCH: run_search(w); break;
    case FQ_DOWNLOAD: run_download(w); break;
    case FQ_CHECK: run_check(w); break;
    case FQ_UPDATE: run_update(w); break;
    case FQ_RANK: run_rank(w); break;
    default: fq_acc_run(w->acc, w->op, w->text, w->shelf, w->shelf_n); break;
    }
}

static void done(void* arg) {
    work_t* w = arg;
    fq_wipe(&w->server, sizeof(w->server));
    fq_acc_close(w->acc);
    heap_caps_free(w);
}

esp_err_t fq_start(const fq_req_t* req) {
    if (tr_net_busy()) return ESP_ERR_INVALID_STATE;
    work_t* w = heap_caps_calloc(1, sizeof(*w), PSRAM);
    if (!w) return ESP_ERR_NO_MEM;
    w->op = req->op;
    if (req->book) w->book = *req->book;
    if (req->text) fq_copy(w->text, sizeof(w->text), req->text);
    if (req->cat) { w->cat = *req->cat; w->has_cat = true; }
    const bool account = req->op >= FQ_LOGIN;
    if (account || (req->op == FQ_CHECK && req->account && req->account->cookie[0])) {
        w->acc = fq_acc_open(req->account, req->diffs, req->diff_n);
        if (!w->acc) { heap_caps_free(w); return ESP_ERR_NO_MEM; }
    }
    const bool server = fq_server_resolve(req->server, &w->server);
    esp_err_t err = server || req->op == FQ_RANK || account ? ESP_OK : ESP_ERR_NOT_SUPPORTED;
    // 书架在任务开始前读好；任务跑着的时候页面不动它。/ The shelf is read before the job starts; the page leaves it alone
    // while the job runs.
    if (err == ESP_OK && (w->op == FQ_DOWNLOAD || w->op == FQ_CHECK || w->op == FQ_UPDATE || account)) {
        tr_net_json_use_psram();
        w->shelf_n = fq_shelf_load(w->shelf, FQ_SHELF_MAX);
    }
    if (err == ESP_OK && w->op == FQ_SEARCH) {
        heap_caps_free(s_hits);
        s_hits = NULL;
        s_hit_n = -1;
    }
    __atomic_store_n(&s_now_slot, -1, __ATOMIC_RELEASE);
    if (err == ESP_OK) err = tr_net_start_work(run, done, w);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "start %d: %s", (int)req->op, esp_err_to_name(err));
        done(w);
    }
    return err;
}

int fq_take_hits(fq_book_t** out) {
    const int n = s_hits ? s_hit_n : -1;
    *out = s_hits;
    s_hits = NULL;
    s_hit_n = -1;
    return n;
}
