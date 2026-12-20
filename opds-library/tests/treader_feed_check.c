/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：用 Treader 固件自己的 OPDS 解析器（main/book/opds.c）读服务器生成的每种页面：导航页要有子目录，书和漫画页
 * 要有能下载的格式，每页都要认出搜索模板，条数不超过 Treader 的上限。
 *
 * English: Run Treader's own OPDS parser (main/book/opds.c) over every kind of page the server makes: navigation
 * pages need sub-catalogs, book and comic pages need downloadable formats, every page needs the search template, and
 * no page exceeds Treader's entry limit.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "opds.h"

static char* slurp(const char* path, size_t* len) {
    FILE* f = fopen(path, "rb");
    if (!f) { perror(path); exit(1); }
    fseek(f, 0, SEEK_END);
    *len = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    char* buf = malloc(*len + 1);
    if (fread(buf, 1, *len, f) != *len) { perror(path); exit(1); }
    buf[*len] = 0;
    fclose(f);
    return buf;
}

int main(int argc, char** argv) {
    // 参数：文件 期望（nav / acq / any）……/ Arguments: file expectation (nav / acq / any) ...
    for (int i = 1; i + 1 < argc; i += 2) {
        size_t len;
        char* xml = slurp(argv[i], &len);
        opds_feed_t f;
        if (opds_parse(xml, len, "https://library.example/opds/x", &f) != ESP_OK) {
            fprintf(stderr, "%s: parse failed\n", argv[i]);
            return 1;
        }
        int nav = 0, acq = 0;
        for (int k = 0; k < f.count; ++k) {
            if (f.entries[k].nav[0]) nav++;
            if (f.entries[k].acq_count) acq++;
        }
        printf("%-40s title=\"%s\" entries=%d nav=%d acq=%d search=%s next=%s\n", argv[i], f.title, f.count, nav, acq,
               f.search_template ? "template" : (f.search[0] ? "description" : "none"), f.next[0] ? "yes" : "no");
        for (int k = 0; k < f.count && k < 3; ++k) {
            const opds_entry_t* e = &f.entries[k];
            printf("    - %s / %s", e->title, e->author);
            for (int a = 0; a < e->acq_count; ++a) printf(" [%s %s]", opds_fmt_name(e->acq[a].fmt), e->acq[a].href);
            if (e->nav[0]) printf(" -> %s", e->nav);
            printf("\n");
        }
        assert(!f.truncated);
        assert(f.search_template && strstr(f.search, "https://library.example/opds/search?q={searchTerms}"));
        if (!strcmp(argv[i + 1], "nav")) assert(f.count > 0 && nav == f.count);
        if (!strcmp(argv[i + 1], "acq")) assert(f.count > 0 && acq == f.count);
        opds_feed_free(&f);
        free(xml);
    }
    printf("treader parser: ok\n");
    return 0;
}
