/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：从发布说明里取一种语言的更新内容。格式由 tools/release_notes.py 写：<!--notes-zh--> 到下一个 <!--notes- 之间，
 * 每条一行，以“- ”开头；其他行（标题）不要。不碰网络，主机测试 tools/run_release_notes_host_test.sh。
 *
 * English: Picks one language's changes out of the release notes. tools/release_notes.py writes them: from <!--notes-zh--> to
 * the next <!--notes-, one entry a line starting with "- "; other lines (headings) are dropped. No networking; host test
 * tools/run_release_notes_host_test.sh.
 */
#include <stdio.h>
#include <string.h>

#include "notes.h"

size_t tr_net_notes_pick(const char* body, const char* lang, char* out, size_t cap) {
    if (!cap) return 0;
    out[0] = 0;
    char mark[32];
    snprintf(mark, sizeof(mark), "<!--notes-%s-->", lang);
    const char* p = body ? strstr(body, mark) : NULL;
    if (!p) return 0;
    p += strlen(mark);
    const char* end = strstr(p, "<!--notes-");
    if (!end) return 0;
    size_t n = 0;
    while (p < end) {
        const char* nl = memchr(p, '\n', (size_t)(end - p));
        const char* stop = nl ? nl : end;
        if (stop - p > 2 && p[0] == '-' && p[1] == ' ') {
            // 放不下整条就到此为止，不留半句。/ Stop when a whole entry does not fit; never keep half a sentence.
            if (n + (size_t)(stop - p) + 4 > cap) break;
            if (n) { out[n++] = '\n'; out[n++] = '\n'; }
            for (const char* q = p + 2; q < stop; ++q) {
                if (*q == '`' || *q == '\r') continue;
                if (*q == '*' && q + 1 < stop && q[1] == '*') { ++q; continue; }
                out[n++] = *q;
            }
        }
        p = nl ? nl + 1 : end;
    }
    out[n] = 0;
    return n;
}
