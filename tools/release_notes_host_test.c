/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 中文：发布说明的取用测试；参数是 release_notes.py 的输出文件。/ English: Release note picking test; the argument is
 * release_notes.py output.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "notes.h"

int main(int argc, char** argv) {
    char out[16384];
    const char* body = "head\r\n<!--notes-zh-->\r\n### 更新 1\r\n\r\n- 甲 `a`。\r\n- **乙**。\r\n<!--notes-en-->\n### x\n- One.\n<!--notes-end-->\ntail";
    assert(tr_net_notes_pick(body, "zh", out, sizeof(out)) && !strcmp(out, "甲 a。\n\n乙。"));
    assert(tr_net_notes_pick(body, "en", out, sizeof(out)) == 4 && !strcmp(out, "One."));
    assert(!tr_net_notes_pick(body, "ko", out, sizeof(out)) && !out[0]);
    assert(!tr_net_notes_pick("old release", "zh", out, sizeof(out)));
    assert(!tr_net_notes_pick(NULL, "zh", out, sizeof(out)));
    assert(!tr_net_notes_pick("<!--notes-zh-->\n- cut", "zh", out, sizeof(out)));
    // 放不下时只留整条。/ Only whole entries when space runs out.
    for (size_t cap = 1; cap < 40; ++cap) {
        const size_t n = tr_net_notes_pick(body, "zh", out, cap);
        assert(n < cap && (!n || !strcmp(out, "甲 a。") || !strcmp(out, "甲 a。\n\n乙。")));
    }
    assert(argc == 2);
    FILE* f = fopen(argv[1], "rb");
    assert(f);
    static char text[65536];
    text[fread(text, 1, sizeof(text) - 1, f)] = 0;
    fclose(f);
    const size_t zh = tr_net_notes_pick(text, "zh", out, sizeof(out));
    assert(zh);
    const size_t en = tr_net_notes_pick(text, "en", out, sizeof(out));
    // 英文里不该混进中文句号。/ No Chinese full stop may leak into the English.
    assert(en && !strstr(out, "。"));
    printf("release notes: zh %zu, en %zu bytes\n", zh, en);
}
