/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：英文断词，见 hyphen_en.h。模式表是 tools/gen_hyphen_table.py 生成的 hyphen_en_table.h。
 * English: English hyphenation; see hyphen_en.h. The patterns are hyphen_en_table.h from tools/gen_hyphen_table.py.
 *
 * 冻结：只认 ASCII 字母组成的词；词首至少留两个字母、词尾至少三个；不分配内存。
 * Frozen: only words of ASCII letters; at least two letters before a break and three after; no allocation.
 */
#include "hyphen_en.h"

#include <string.h>

#include "hyphen_en_table.h"

#define LEFT_MIN 2
#define RIGHT_MIN 3

// 比较 key[0..n) 和模式去掉数字后的字母。/ Compare key[0..n) with a pattern's letters, digits skipped.
static int compare(const char* key, size_t n, const char* pattern) {
    size_t i = 0;
    for (; *pattern; ++pattern) {
        if (*pattern >= '0' && *pattern <= '9') continue;
        if (i == n) return -1;
        if (key[i] != *pattern) return (unsigned char)key[i] < (unsigned char)*pattern ? -1 : 1;
        ++i;
    }
    return i == n ? 0 : 1;
}

static const char* find(const char* key, size_t n) {
    size_t lo = 0, hi = HYPHEN_EN_PATTERNS;
    while (lo < hi) {
        const size_t mid = (lo + hi) / 2;
        const char* p = s_hyphen_pool + s_hyphen_offsets[mid];
        const int c = compare(key, n, p);
        if (!c) return p;
        if (c < 0) hi = mid;
        else lo = mid + 1;
    }
    return NULL;
}

// 例外词整词对上时直接用它的连字符。/ An exception word that matches whole gives its hyphens directly.
static bool exception(const char* lower, size_t len, bool* breaks) {
    for (size_t e = 0; e < HYPHEN_EN_EXCEPTIONS; ++e) {
        const char* x = s_hyphen_exceptions[e];
        size_t i = 0;
        bool same = true;
        for (const char* p = x; *p && same; ++p) {
            if (*p == '-') continue;
            same = i < len && lower[i] == *p;
            ++i;
        }
        if (!same || i != len) continue;
        i = 0;
        for (const char* p = x; *p; ++p) {
            if (*p == '-') breaks[i] = i >= LEFT_MIN && i + RIGHT_MIN <= len;
            else ++i;
        }
        return true;
    }
    return false;
}

size_t hyphen_en(const char* word, size_t len, bool* breaks) {
    if (!word || !breaks || len > HYPHEN_EN_WORD_MAX) return 0;
    memset(breaks, 0, len);
    if (len < LEFT_MIN + RIGHT_MIN) return 0;
    char s[HYPHEN_EN_WORD_MAX + 3];
    s[0] = '.';
    for (size_t i = 0; i < len; ++i) {
        char c = word[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (c < 'a' || c > 'z') return 0;
        s[i + 1] = c;
    }
    s[len + 1] = '.';
    const size_t n = len + 2;
    if (!exception(s + 1, len, breaks)) {
        // levels[k] 是 s[k-1] 和 s[k] 之间的分数，奇数能断。/ levels[k] scores the gap between s[k-1] and s[k]; odd
        // allows a break.
        uint8_t levels[HYPHEN_EN_WORD_MAX + 4] = {0};
        for (size_t i = 0; i < n; ++i) {
            for (size_t j = i + 1; j <= n && j - i <= HYPHEN_EN_LONGEST; ++j) {
                const char* p = find(s + i, j - i);
                if (!p) continue;
                size_t k = i;
                for (; *p; ++p) {
                    if (*p >= '0' && *p <= '9') { if (*p - '0' > levels[k]) levels[k] = (uint8_t)(*p - '0'); }
                    else ++k;
                }
            }
        }
        for (size_t m = LEFT_MIN; m + RIGHT_MIN <= len; ++m) breaks[m] = levels[m + 1] & 1;
    }
    size_t count = 0;
    for (size_t m = 0; m < len; ++m) count += breaks[m];
    return count;
}
