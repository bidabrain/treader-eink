/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 中文：重置清卡的主机测试：该清的清掉，用户的文件一个不少。
 * English: host test of the reset's card clearing: the device's data goes and every user file stays.
 * 冻结：只在电脑上跑。/ Frozen: host-only.
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "card_wipe.h"

static char s_root[256];

static const char* at(const char* rel) {
    static char path[1024];
    snprintf(path, sizeof(path), "%s/%s", s_root, rel);
    return path;
}

static void put(const char* rel) {
    char path[1024];
    snprintf(path, sizeof(path), "%s", at(rel));
    for (char* p = path + strlen(s_root) + 1; (p = strchr(p, '/')); p++) { *p = 0; mkdir(path, 0775); *p = '/'; }
    FILE* f = fopen(path, "w");
    assert(f);
    fputs("x", f);
    fclose(f);
}

static bool there(const char* rel) { struct stat st; return stat(at(rel), &st) == 0; }

int main(int argc, char** argv) {
    assert(argc == 2);
    snprintf(s_root, sizeof(s_root), "%s", argv[1]);
    // 空卡：没有可清的也算成功。/ An empty card: nothing to clear counts as done.
    assert(card_wipe_data(s_root));

    static const char* const KEEP[] = {
        "books/三体.epub", "books/.hidden", "comics/海贼王/第1话.cbz", "comics/one.cbz", "fonts/a.ttf", "ime/pinyin-v1.bin",
        "dict/en-zh/a.dict", "dict/en-zh/a.tdx", "wallpapers/a.jpg", "update/treader-full.bin", "README.txt",
        "other/.treader/mine.txt", "treader/totp/secrets.bin",
    };
    static const char* const GONE[] = {
        ".treader/progress.bin", ".treader/stats.bin", ".treader/covers/a.bin", ".treader/split/b/1.html",
        "comics/.treader/progress.txt", "comics/.treader/covers/c.bin", "treader/wifi/known.bin", "treader/opds/sources.bin", "treader/fanqie/server.bin",
    };
    for (size_t i = 0; i < sizeof(KEEP) / sizeof(KEEP[0]); i++) put(KEEP[i]);
    for (size_t i = 0; i < sizeof(GONE) / sizeof(GONE[0]); i++) put(GONE[i]);
    char name[320];
    for (int i = 0; i < 500; i++) { snprintf(name, sizeof(name), ".treader/covers/%04d.bin", i); put(name); }
    memset(name, 'n', sizeof(name));
    memcpy(name, ".treader/pages/", 15);
    name[15 + 250] = 0;
    put(name);

    assert(card_wipe_data(s_root));
    for (size_t i = 0; i < sizeof(KEEP) / sizeof(KEEP[0]); i++) assert(there(KEEP[i]));
    assert(!there(".treader") && !there("comics/.treader") && !there("treader/wifi") && !there("treader/opds") &&
           !there("treader/fanqie"));

    // treader/ 里没有别的东西时一起删掉。/ With nothing else in it, treader/ goes too.
    assert(remove(at("treader/totp/secrets.bin")) == 0 && remove(at("treader/totp")) == 0);
    put("treader/wifi/known.bin");
    assert(card_wipe_data(s_root) && !there("treader"));

    // 太深的删不掉要如实报告。/ Too deep to delete is reported.
    put(".treader/1/2/3/4/5/6/7/8/9/10/x");
    assert(!card_wipe_data(s_root));
    puts("card_wipe: ok");
    return 0;
}
