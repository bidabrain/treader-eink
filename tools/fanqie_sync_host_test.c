/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 中文：番茄账号和进度同步的数据和规则的主机测试（run_fanqie_host_test.sh，带泄漏检查）。
 * English: Host test for the Fanqie account and sync data and rules (run_fanqie_host_test.sh, with a leak check).
 * 冻结：只在电脑上跑，不放任何真实账号和书的内容。/ Frozen: host-only; no real account or book content.
 */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "esp_heap_caps.h"
#include "fanqie_sync.h"

static void put(const char* path, const char* text) {
    FILE* f = fopen(path, "wb");
    assert(f && fwrite(text, 1, strlen(text), f) == strlen(text));
    fclose(f);
}
static bool has(const char* path) { struct stat st; return stat(path, &st) == 0; }
static uint32_t size_of(const char* path) { struct stat st; assert(stat(path, &st) == 0); return (uint32_t)st.st_size; }

static void test_account(void) {
    fq_account_t a = {.cookie = "sessionid=x; sid_tt=y", .id = "12", .name = "名字", .expired = true}, b;
    char text[2048];
    const size_t n = fq_account_encode(&a, text, sizeof(text));
    assert(n && fq_account_decode(text, n, &b) && !strcmp(a.cookie, b.cookie) && !strcmp(b.name, "名字") && b.expired);
    assert(!fq_account_decode(text, n - 1, &b) && !b.cookie[0]);
    assert(!fq_account_encode(&a, text, 10));
    assert(!fq_account_decode("\n1\n2\n0\n", 7, &b));

    char jar[40] = "", v[16];
    fq_cookie_put(jar, sizeof(jar), "a=1; Path=/");
    fq_cookie_put(jar, sizeof(jar), "bb=2=2; Max-Age=100");
    fq_cookie_put(jar, sizeof(jar), "c=3");
    assert(!strcmp(jar, "a=1; bb=2=2; c=3") && fq_cookie_get(jar, "bb", v, sizeof(v)) && !strcmp(v, "2=2") && !fq_cookie_get(jar, "b", v, sizeof(v)));
    fq_cookie_put(jar, sizeof(jar), "a=9");
    fq_cookie_put(jar, sizeof(jar), "bb=; Path=/");
    assert(!strcmp(jar, "c=3; a=9"));
    fq_cookie_put(jar, sizeof(jar), "a=1; max-age=0");
    fq_cookie_put(jar, sizeof(jar), "long=0123456789012345678901234567890123456789");
    fq_cookie_put(jar, sizeof(jar), "ssid_ucp_v1=x");
    fq_cookie_put(jar, sizeof(jar), "novalue");
    assert(!strcmp(jar, "c=3"));
    fq_cookie_put(jar, sizeof(jar), "c=; ");
    assert(!jar[0]);
}

#define P(fn, s, ...) fn(s, strlen(s), ##__VA_ARGS__)
static void test_replies(void) {
    assert(P(fq_reply, "{\"code\":0}") == FQ_R_OK && P(fq_reply, "{\"code\":100}") == FQ_R_LIMITED);
    assert(P(fq_reply, "{\"code\":101119}") == FQ_R_EXPIRED && P(fq_reply, "{\"code\":-1,\"message\":\"请先登录\"}") == FQ_R_EXPIRED);
    assert(P(fq_reply, "{\"code\":5}") == FQ_R_BAD && P(fq_reply, "<html>") == FQ_R_BAD && P(fq_reply, "{}") == FQ_R_BAD);
    fq_cloud_t* c;
    assert(P(fq_parse_cloud, "{\"code\":0,\"data\":{\"book_shelf_info\":[{\"book_id\":\"71\",\"book_type\":0},{\"book_id\":\"72\",\"book_type\":1},"
                             "{\"book_id\":\"../3\",\"book_type\":0},{\"book_id\":\"73\",\"book_type\":0}]}}", &c) == 2);
    assert(!strcmp(c[0].id, "71") && !strcmp(c[1].id, "73"));
    assert(P(fq_parse_details, "{\"code\":0,\"data\":{\"detail_list\":[{\"book_id\":\"71\",\"book_name\":\"书一\",\"author\":\"甲\",\"serial_count\":\"15\",\"genre\":\"0\"},"
                               "{\"book_id\":\"73\",\"book_name\":\"漫画\",\"genre\":1},{\"book_id\":\"9\"}]}}", c, 2));
    assert(!strcmp(c[0].title, "书一") && c[0].chapters == 15 && !c[1].id[0]);
    heap_caps_free(c);
    assert(P(fq_parse_cloud, "{\"code\":0,\"data\":[]}", &c) == 0);
    heap_caps_free(c);
    // 坏回应不能当空书架。/ A bad reply is not an empty shelf.
    assert(P(fq_parse_cloud, "{\"code\":0,\"data\":null}", &c) == -1 && !c && P(fq_parse_cloud, "{\"code\":101119,\"data\":[]}", &c) == -1);
    fq_row_t* r;
    assert(P(fq_parse_rows, "{\"code\":0,\"data\":[{\"book_id\":\"7688747293457009688\",\"item_id\":\"7688747300818010648\",\"read_timestamp\":\"1798740506\"},{\"book_id\":\"1\"}]}", &r) == 1);
    assert(r[0].book == 7688747293457009688ull && r[0].item == 7688747300818010648ull && r[0].time == 1798740506);
    heap_caps_free(r);
    fq_account_t a = {0};
    assert(P(fq_parse_user, "{\"code\":0,\"data\":{\"id\":\"55\",\"name\":\"换\\n行\"}}", &a) && !strcmp(a.id, "55") && !strcmp(a.name, "换 行"));
    assert(!P(fq_parse_user, "{\"code\":-1,\"data\":{}}", &a));
    char token[8], url[40];
    assert(P(fq_parse_qr, "{\"data\":{\"token\":\"abc\",\"qrcode_index_url\":\"https://a.test/?t=abc\"}}", token, sizeof(token), url, sizeof(url)) && !strcmp(url, "https://a.test/?t=abc"));
    assert(!P(fq_parse_qr, "{\"data\":{\"token\":\"abcdefgh\",\"qrcode_index_url\":\"https://a.test\"}}", token, sizeof(token), url, sizeof(url)) && !token[0] && !url[0]);
    assert(P(fq_parse_qr_state, "{\"data\":{\"status\":\"confirmed\",\"redirect_url\":\"https://b\"}}", url, sizeof(url)) == FQ_QR_CONFIRMED && !strcmp(url, "https://b"));
    assert(P(fq_parse_qr_state, "{\"data\":{\"status\":\"new\"}}", url, sizeof(url)) == FQ_QR_WAIT && !url[0]);
    assert(P(fq_parse_qr_state, "oops", url, sizeof(url)) == FQ_QR_ERROR);
}

static void test_records(void) {
    // 没登录过：什么都不写。/ Without a login nothing is written.
    fq_time_mark(FQ_BOOKS_DIR "/a.txt", 5);
    fq_time_flush();
    assert(!has(FQ_DIR) && !fq_time_get(FQ_BOOKS_DIR "/a.txt"));
    fq_times_enable();
    assert(has(FQ_TIMES_PATH));
    fq_time_mark(FQ_BOOKS_DIR "/a.txt", 5);
    fq_time_mark(FQ_BOOKS_DIR "/b.epub", 6);
    fq_time_mark(FQ_CARD "/c.txt", 6);
    assert(fq_time_get(FQ_BOOKS_DIR "/a.txt") == 5 && !fq_time_get(FQ_BOOKS_DIR "/b.epub") && !fq_time_get(FQ_CARD "/c.txt"));
    fq_time_mark(FQ_BOOKS_DIR "/a.txt", 0);
    assert(!fq_time_get(FQ_BOOKS_DIR "/a.txt"));
    char p[64];
    for (uint32_t i = 1; i <= 200; i++) { snprintf(p, sizeof(p), FQ_BOOKS_DIR "/%u.txt", (unsigned)i); fq_time_mark(p, i); }
    assert(fq_time_get(FQ_BOOKS_DIR "/200.txt") == 200 && !fq_time_get(FQ_BOOKS_DIR "/1.txt"));
    fq_time_flush();

    fq_marks_t m;
    fq_marks_load(9, &m);
    assert(!m.n);
    for (uint64_t i = 1; i <= FQ_SHELF_MAX + 1; i++) fq_marks_set(&m, i, i * 10);
    fq_marks_set(&m, 5, 7);
    assert(m.n == FQ_SHELF_MAX && !fq_marks_get(&m, 1) && fq_marks_get(&m, 5) == 7 && fq_marks_get(&m, FQ_SHELF_MAX + 1));
    assert(fq_marks_save(9, &m));
    fq_marks_load(9, &m);
    assert(m.n == FQ_SHELF_MAX && fq_marks_get(&m, 5) == 7);
    fq_marks_load(8, &m);
    assert(!m.n);

    fq_cloud_t* c;
    assert(fq_cloud_load(&c) == -1 && !c);
    const fq_cloud_t two[2] = {{.id = "1", .title = "一", .chapters = 3}, {.id = "2"}};
    assert(fq_cloud_save(two, 2) && fq_cloud_load(&c) == 2 && !strcmp(c[0].title, "一"));
    heap_caps_free(c);
    put(FQ_CLOUD_PATH, "FQC1xx");
    assert(fq_cloud_load(&c) == -1 && !c);
    fq_account_forget();
    assert(!has(FQ_CLOUD_PATH) && !has(FQ_SYNC_PATH) && !has(FQ_TIMES_PATH) && !fq_time_get(FQ_BOOKS_DIR "/200.txt"));
}

#define TXT "t.txt"
static uint32_t pos(const char* text, const char* what) { const char* p = strstr(text, what); assert(p); return (uint32_t)(p - text); }

static void test_map(void) {
    put("c.json", "{\"code\":0,\"data\":{\"allItemIds\":[\"11\",\"12\"],\"volumeNameList\":[\"卷\"],\"chapterListWithVolume\":[["
                  "{\"itemId\":\"11\",\"needPay\":0,\"title\":\"第1章 开始\",\"volume_name\":\"卷\"},"
                  "{\"itemId\":\"12\",\"title\":\"第1章 重名\"},{\"itemId\":\"13\",\"title\":\"\\u7b2c3\\u7ae0 \\\"引号\\\"\"}],["
                  "{\"itemId\":\"14\",\"title\":\"第1章 重名\"},{\"itemId\":\"15\",\"title\":\"没有的\"},{\"itemId\":\"16\",\"title\":\"完\"},"
                  "{\"itemId\":\"17\",\"title\":\"新章\"}]]}}");
    // 开头有目录、正文里提到标题、标题重复一遍、空格不同。/ A leading table of contents, a title mentioned in the text, a
    // repeated heading and different spacing.
    const char* const text = "\xEF\xBB\xBF书名\n第1章 开始\n第1章 重名\n第3章 \"引号\"\n第1章 重名\n完\n\n"
                             "\xE3\x80\x80第1章\xE3\x80\x80开始\r\n正文甲\n完\n第1章 重名\n第1章重名\n正文乙\n第3章\"引号\"\n正文丙\n第1章 重名\n正文丁\n完\n正文戊";
    put(TXT, text);
    assert(fq_map_build("71", "c.json", TXT) == ESP_OK);
    fq_map_t m;
    assert(!fq_map_load("71", 1, &m) && !fq_map_load("../x", size_of(TXT), &m) && fq_map_load("71", size_of(TXT), &m) && m.n == 7);
    assert(fq_map_at(&m, 3) == -1 && fq_map_at(&m, pos(text, "正文甲")) == 0 && fq_map_at(&m, pos(text, "\xE3\x80\x80第1章")) == 0);
    assert(fq_map_at(&m, pos(text, "第1章 重名\n第1章重名")) == 1 && fq_map_at(&m, pos(text, "正文乙")) == 1);
    assert(fq_map_at(&m, pos(text, "正文丙")) == 2 && fq_map_at(&m, pos(text, "正文丁")) == 3 && fq_map_at(&m, pos(text, "正文戊")) == 5);
    assert(m.at[4].offset == FQ_NO_OFFSET && m.at[6].offset == FQ_NO_OFFSET);
    assert(fq_map_find(&m, 13) == 2 && fq_map_find(&m, 99) == -1 && fq_map_find(&m, 0) == -1);
    char line[72];
    fq_line_at(TXT, m.at[0].offset, line, sizeof(line));
    assert(!strcmp(line, "第1章\xE3\x80\x80开始"));
    fq_map_free(&m);

    put("bad.json", "{\"data\":{}}");
    assert(fq_map_build("71", "bad.json", TXT) == ESP_FAIL);
    put("bad.json", "{\"itemId\":\"1\",\"title\":\"断");
    assert(fq_map_build("71", "bad.json", TXT) != ESP_OK && fq_map_build("71", "none.json", TXT) != ESP_OK);
    assert(fq_map_build("71", "c.json", "none.txt") != ESP_OK && fq_map_build("x", "c.json", TXT) != ESP_OK);

    // 很长的书（超过固件目录上限）、标题跨读取块、中间插一段像标题的正文。/ A long book past the firmware's own chapter limit,
    // titles across read chunks, and stray title-like lines.
    enum { N = 6000 };
    static uint32_t at[N];
    FILE* c = fopen("c.json", "wb");
    FILE* t = fopen(TXT, "wb");
    fprintf(c, "{\"data\":{\"chapterListWithVolume\":[[");
    for (int i = 0; i < N; i++) {
        fprintf(c, "%s{\"itemId\":\"%d\",\"title\":\"第%d章 标题%d\"}", i ? "," : "", 1000 + i, i + 1, i * 7);
        at[i] = (uint32_t)ftell(t);
        fprintf(t, "第%d章 标题%d\n%.*s\n", i + 1, i * 7, i % 200, "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx");
        if (i % 50 == 9) fprintf(t, "第%d章 标题%d\n", i + 400, (i + 399) * 7);
    }
    fprintf(c, "]]}}");
    fclose(c);
    fclose(t);
    assert(fq_map_build("72", "c.json", TXT) == ESP_OK && fq_map_load("72", size_of(TXT), &m) && m.n == N);
    for (int i = 0; i < N; i++) assert(m.at[i].item == (uint64_t)(1000 + i) && m.at[i].offset == at[i]);
    fq_map_free(&m);
}

static void test_rules(void) {
    bool phone;
#define D(...) fq_decide(&(fq_sides_t){__VA_ARGS__}, &phone)
    assert(D(0) == FQ_DO_NOTHING);
    assert(D(.local = 5, .cloud = 5, .mark = 5) == FQ_DO_NOTHING && D(.local = 5, .cloud = 5) == FQ_DO_RECORD);
    assert(D(.local = 6, .cloud = 5, .mark = 5, .local_time = 1) == FQ_DO_UPLOAD);
    assert(D(.local = 6, .cloud = 5, .mark = 5) == FQ_DO_ASK && !phone);   // 不知道什么时候读的 / Unknown reading time
    assert(D(.local = 5, .cloud = 6, .mark = 5, .cloud_here = true, .local_time = 9, .cloud_time = 1) == FQ_DO_ASK && phone);
    assert(D(.local = 5, .cloud = 6, .mark = 5) == FQ_DO_MISSING);
    assert(D(.local = 6, .cloud = 7, .mark = 5, .cloud_here = true, .local_time = 9, .cloud_time = 8) == FQ_DO_ASK && !phone);
    assert(D(.local = 6, .cloud = 7, .cloud_here = true, .local_time = 8, .cloud_time = 9) == FQ_DO_ASK && phone);
    assert(D(.cloud = 7, .cloud_here = true) == FQ_DO_ASK && phone);
    assert(D(.local = 6, .local_time = 1) == FQ_DO_ASK && !phone);
    assert(D(.local = 6, .mark = 6) == FQ_DO_NOTHING && D(.local = 7, .mark = 6, .local_time = 1) == FQ_DO_UPLOAD);
}

int main(void) {
    mkdir(FQ_CARD, 0775);
    test_account();
    test_replies();
    test_records();
    test_map();
    test_rules();
    puts("fanqie sync: ok");
    return 0;
}
