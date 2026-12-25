/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 中文：用随卡附带的四本字典和现造的小字典测查词：取词、词形还原、索引重建、方向判断、坏文件。
 * English: Test lookup with the four bundled dictionaries and small made-up ones: word picking, inflections, index
 * rebuilding, direction detection and broken files.
 * 冻结：只在电脑上跑。/ Frozen: host-only.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "dict.h"

#define E DICT_LANG_EN
#define Z DICT_LANG_ZH
#define K DICT_LANG_KO
static int fails;
static void expect(dict_lang_t from, dict_lang_t to, const char* text, const char* press, const char* span,
                   const char* head, const char* part) {
    const size_t off = (size_t)(strstr(text, press) - text);
    dict_result_t r;
    const esp_err_t e = dict_lookup_at(from, to, text, strlen(text), off, &r);
    const bool ok = (head ? e == ESP_OK && !strcmp(r.word, head) : e == ESP_ERR_NOT_FOUND) &&
                    r.end - r.start == strlen(span) && !memcmp(text + r.start, span, strlen(span)) &&
                    (!part || (r.text && strstr(r.text, part)));
    if (!ok) {
        ++fails;
        printf("FAIL %s @%s: err %d span '%.*s' word '%s'\n%s\n", text, press, e, (int)(r.end - r.start), text + r.start,
               r.word, r.text ? r.text : "-");
    }
    dict_result_clear(&r);
}
static void show(dict_lang_t from, dict_lang_t to, const char* w) {
    dict_result_t r;
    if (dict_lookup_at(from, to, w, strlen(w), 0, &r) == ESP_OK) {
        printf("---- %s → %s [%s]\n", w, r.word, r.source);
        for (size_t i = 0; i < r.len && i < 900; ++i) {
            const char c = r.text[i];
            if (c > 0 && c < 6) printf("{%c}", " BGNPH"[(int)c]); else putchar(c);
        }
        puts("");
    }
    dict_result_clear(&r);
}
static void write_file(const char* path, const void* d, size_t n) {
    FILE* f = fopen(path, "wb");
    assert(f && fwrite(d, 1, n, f) == n && !fclose(f));
}
static void make(const char* name, const char* const (*pairs)[2], int n, const char* types) {
    char p[256], idx[4096], data[8192];
    size_t in = 0, dn = 0;
    for (int i = 0; i < n; ++i) {
        const size_t w = strlen(pairs[i][0]) + 1, d = strlen(pairs[i][1]);
        memcpy(idx + in, pairs[i][0], w); in += w;
        const uint8_t t[8] = {0, 0, (uint8_t)(dn >> 8), (uint8_t)dn, 0, 0, (uint8_t)(d >> 8), (uint8_t)d};
        memcpy(idx + in, t, 8); in += 8;
        memcpy(data + dn, pairs[i][1], d); dn += d;
    }
    snprintf(p, sizeof(p), "build/dict-test/%s", name); mkdir(p, 0775);
    snprintf(p, sizeof(p), "build/dict-test/%s/%s.idx", name, name); write_file(p, idx, in);
    snprintf(p, sizeof(p), "build/dict-test/%s/%s.dict", name, name); write_file(p, data, dn);
    snprintf(p, sizeof(p), "build/dict-test/%s/%s.ifo", name, name);
    char ifo[200];
    write_file(p, ifo, (size_t)snprintf(ifo, sizeof(ifo), "StarDict's dict ifo file\nbookname=%s\nsametypesequence=%s\n",
                                        name, types));
}
static int find(const char* name) {
    for (int i = 0; i < dict_count(); ++i) if (!strcmp(dict_item(i)->name, name)) return i;
    printf("missing %s\n", name);
    abort();
}
static void index_all(void) { for (int i = 0; !dict_index_step(NULL, NULL); ++i) assert(i < 100000); }

static void words(void) {
    expect(E, Z, "He went home.", "ent", "went", "go", NULL);
    expect(E, Z, "Two geese", "ese", "geese", "goose", "鹅");
    expect(E, Z, "Beautiful!", "eau", "Beautiful", "beautiful", "漂亮");
    expect(E, Z, "the dog\xE2\x80\x99s tail", "dog", "dog\xE2\x80\x99s", "dog", NULL);
    expect(E, Z, "win\xC2\xAD" "dow", "win", "win\xC2\xAD" "dow", "window", NULL);
    expect(E, Z, "a zzqx-window", "dow", "window", "window", NULL);
    expect(E, Z, "zzqxv", "z", "zzqxv", NULL, NULL);
    expect(E, K, "waters", "wat", "waters", "water", "물");
    expect(Z, E, "黑暗森林里", "黑", "黑暗", "黑暗", "dark");
    expect(Z, E, "他的头发", "头", "头发", "头发", "hair");
    expect(Z, E, "你好，世界", "世", "世界", "世界", "world");
    expect(K, E, "밥을 먹었다.", "먹", "먹었다", "먹다", "eat");
    expect(K, E, "그 사람들이 왔다", "사", "사람들이", "사람", "person");
    expect(K, E, "학교에서는", "교", "학교에서는", "학교", "school");
}

// 数 malloc：查几百次词、来回换字典、收起再打开，占用都要回到原处。/ Count allocations: after hundreds of lookups, switching
// dictionaries and closing, usage must return to where it was.
#include <malloc.h>
static void memory(void) {
    dict_release();
    const size_t start = mallinfo2().uordblks;
    dict_result_t r;
    assert(dict_lookup_at(E, Z, "goose", 5, 0, &r) == ESP_OK);
    const size_t open = mallinfo2().uordblks;
    for (int i = 0; i < 300; ++i) {
        dict_lookup_at(E, Z, i % 3 ? "running" : "zzqxv", 5 + (i % 3 ? 2 : 0), 0, &r);
        if (i % 50 == 0) dict_lookup_at(K, E, "먹었다", 9, 0, &r);
    }
    assert(dict_lookup_at(E, Z, "goose", 5, 0, &r) == ESP_OK);
    const size_t after = mallinfo2().uordblks;
    dict_release();
    const size_t end = mallinfo2().uordblks;
    printf("memory: open %zu KB, after 300 lookups %+ld B, after release %+ld B\n", (open - start) / 1024,
           (long)(after - open), (long)(end - start));
    if (after != open || end != start) ++fails;
}

int main(void) {
    dict_set_root("sdcard/dict");
    assert(dict_scan() == 4);
    for (int i = 0; i < 4; ++i) assert(dict_item(i)->state == DICT_READY);
    words();
    memory();
    show(E, Z, "goose"); show(E, K, "water"); show(K, E, "먹었다"); show(Z, E, "的"); show(Z, E, "头发"); show(E, Z, "saw");

    // 去掉索引让它自己建：方向和随卡附带的一致，查词结果不变。/ Drop the indexes and let it build them: directions match the
    // bundled ones and lookups agree.
    dict_set_root("build/dict-test/real");
    assert(dict_scan() == 4);
    for (int i = 0; i < 4; ++i) assert(dict_item(i)->state == DICT_NEED_INDEX);
    index_all();
    for (int i = 0; i < 4; ++i) {
        const dict_info_t* d = dict_item(i);
        const char* n = strrchr(d->path, '/') + 1;
        const dict_lang_t from = *n == 'e' ? E : *n == 'z' ? Z : K, to = n[3] == 'e' ? E : n[3] == 'z' ? Z : K;
        if (d->state != DICT_READY || d->from != from || d->to != to) {
            ++fails;
            printf("FAIL direction %s state %d %d>%d\n", n, d->state, d->from, d->to);
        }
    }
    words();

    // 小字典：纯文本、按字节排序、乱序、半截。/ Small ones: plain text, bytewise order, unsorted, truncated.
    dict_set_root("build/dict-test");
    static const char* const BYTES[][2] = {{"Apple", "[n] 苹果 <x>\n公司"}, {"Zoo", "动物园"}, {"apple", "苹果"}, {"zoo", "动物园"}};
    static const char* const MESS[][2] = {{"zoo", "a"}, {"apple", "b"}, {"bee", "c"}, {"Ant", "d"}};
    static const char* const SECOND[][2] = {{"apple", "第二本"}, {"look", "看"}, {"look up", "查阅"}};
    make("a-bytes", BYTES, 4, "m");
    make("b-mess", MESS, 4, "m");
    make("c-second", SECOND, 3, "m");
    make("d-cut", SECOND, 3, "m");
    write_file("build/dict-test/d-cut/d-cut.idx", "look\0\0\0", 7);
    dict_scan();
    index_all();
    assert(dict_item(find("a-bytes"))->state == DICT_READY && dict_item(find("a-bytes"))->to == Z);
    assert(dict_item(find("b-mess"))->state == DICT_BAD && dict_item(find("d-cut"))->state == DICT_BAD);
    // 真字典也在这个文件夹下，先用优先标记避开。/ The real ones are below this folder too; the preferred mark puts ours first.
    assert(dict_set_preferred(find("a-bytes")) == ESP_OK);
    expect(E, Z, "Apple", "A", "Apple", "Apple", "<x>");
    assert(dict_set_preferred(find("c-second")) == ESP_OK);
    assert(!dict_item(find("a-bytes"))->preferred);
    expect(E, Z, "apple", "a", "apple", "apple", "第二本");
    dict_scan();
    assert(dict_item(dict_first(E, Z))->preferred);
    // 自己加长、缩短。/ Growing and shrinking the selection.
    const char* t = "look up, now";
    size_t end = dict_span_resize(t, strlen(t), 0, 4, 1);
    assert(end == 7 && dict_span_resize(t, strlen(t), 0, 7, 1) == 7 && dict_span_resize(t, strlen(t), 0, 7, -1) == 4);
    dict_result_t r;
    assert(dict_lookup_span(E, Z, t, strlen(t), 0, end, &r) == ESP_OK && strstr(r.text, "查阅"));
    dict_result_clear(&r);
    const char* z = "黑暗森林";
    assert(dict_span_resize(z, 12, 0, 6, 1) == 9 && dict_span_resize(z, 12, 0, 6, -1) == 3 && dict_span_resize(z, 12, 0, 3, -1) == 3);
    // 改方向存进索引，重新扫描还在。/ A corrected direction survives a rescan.
    assert(dict_set_direction(find("c-second"), E, K) == ESP_OK);
    dict_scan();
    assert(dict_item(find("c-second"))->to == K);
    dict_close();
    printf(fails ? "dict: %d failed\n" : "dict: ok\n", fails);
    return fails != 0;
}
