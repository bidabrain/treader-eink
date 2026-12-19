/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 中文：英文断词主机测试，对照 TeX 的常见结果。/ English: Host test for English hyphenation against well-known TeX results.
 */
#include "hyphen_en.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

// 把断点画成连字符再比。/ Render the break points as hyphens and compare.
static void expect(const char* word, const char* want) {
    bool b[HYPHEN_EN_WORD_MAX];
    char got[2 * HYPHEN_EN_WORD_MAX + 1];
    const size_t n = strlen(word);
    hyphen_en(word, n, b);
    size_t k = 0;
    for (size_t i = 0; i < n; ++i) { if (b[i]) got[k++] = '-'; got[k++] = word[i]; }
    got[k] = 0;
    if (strcmp(got, want)) { fprintf(stderr, "%s: got %s want %s\n", word, got, want); assert(0); }
}

int main(void) {
    expect("hyphenation", "hy-phen-ation");
    expect("computer", "com-puter");
    expect("algorithm", "al-go-rithm");
    expect("Typesetting", "Type-set-ting");
    expect("associate", "as-so-ciate");   // 例外词 / Exception word
    expect("project", "project");        // 例外词，词尾留三个 / Exception; three letters kept at the end
    expect("cat", "cat");
    expect("the", "the");
    bool b[64];
    assert(hyphen_en("don't", 5, b) == 0);
    assert(hyphen_en("caf\xc3\xa9", 5, b) == 0);
    char longest[HYPHEN_EN_WORD_MAX + 1];
    memset(longest, 'a', sizeof(longest));
    assert(hyphen_en(longest, sizeof(longest), b) == 0);
    puts("hyphen_en host tests passed");
    return 0;
}
