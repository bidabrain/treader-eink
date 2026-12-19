/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：书的文字编码识别与解码，见 text_enc.h。
 * English: Book text encoding detection and decoding; see text_enc.h.
 *
 * 冻结：解码保留原文件的字节位置，坏字节换成 U+FFFD，至少前进一个字节；不读写文件。
 * Frozen: Decoding keeps source byte positions, replaces bad bytes with U+FFFD and always advances at least one byte;
 * no file I/O.
 */
#include "text_enc.h"

#include <stdlib.h>
#include <string.h>

#include "cp949_table.h"
#include "esp_heap_caps.h"
#include "gbk.h"

static size_t utf8_one(const unsigned char* s, size_t n, uint32_t* cp) {
    *cp = 0xfffd;
    if (!n) return 0;
    if (s[0] < 0x80) { *cp = s[0]; return 1; }
    size_t k = s[0] >= 0xc2 && s[0] <= 0xdf ? 2 : s[0] >= 0xe0 && s[0] <= 0xef ? 3 : s[0] >= 0xf0 && s[0] <= 0xf4 ? 4 : 0;
    if (!k || k > n) return 1;
    uint32_t c = s[0] & (0x7f >> k);
    for (size_t j = 1; j < k; ++j) { if ((s[j] & 0xc0) != 0x80) return 1; c = (c << 6) | (s[j] & 63); }
    if ((k == 2 && c < 0x80) || (k == 3 && c < 0x800) || (k == 4 && c < 0x10000) || (c >= 0xd800 && c <= 0xdfff) ||
        c > 0x10ffff) return 1;
    *cp = c;
    return k;
}

static uint32_t cp949_codepoint(unsigned char a, unsigned char b) {
    if (a < 0x81 || a > 0xfe || b < 0x41 || b > 0xfe) return 0xfffd;
    return s_cp949_table[(a - 0x81) * 190 + (b - 0x41)];
}

size_t text_enc_next(text_enc_t enc, const unsigned char* s, size_t n, uint32_t* cp) {
    *cp = 0xfffd;
    if (!n) return 0;
    switch (enc) {
    case TEXT_ENC_GBK:
        if (s[0] < 0x80) { *cp = s[0]; return 1; }
        if (s[0] < 0x81 || s[0] == 0xff || n < 2) return 1;
        // GB18030 的四字节字：吃掉四个字节，给一个替换符。/ GB18030 four-byte characters: consume four bytes, one
        // replacement character.
        if (s[1] >= 0x30 && s[1] <= 0x39) return n >= 4 && s[2] >= 0x81 && s[2] <= 0xfe && s[3] >= 0x30 && s[3] <= 0x39 ? 4 : 1;
        if (s[1] < 0x40 || s[1] == 0x7f || s[1] == 0xff) return 1;
        *cp = gbk_codepoint(s[0], s[1]);
        return 2;
    case TEXT_ENC_CP949:
        if (s[0] < 0x80) { *cp = s[0]; return 1; }
        if (n < 2 || (*cp = cp949_codepoint(s[0], s[1])) == 0xfffd) { *cp = 0xfffd; return 1; }
        return 2;
    case TEXT_ENC_UTF16LE:
    case TEXT_ENC_UTF16BE: {
        if (n < 2) return 1;
        const bool le = enc == TEXT_ENC_UTF16LE;
        const uint32_t u = le ? (uint32_t)(s[0] | s[1] << 8) : (uint32_t)(s[0] << 8 | s[1]);
        if (u < 0xd800 || u > 0xdfff) { *cp = u; return 2; }
        if (u > 0xdbff || n < 4) return 2;
        const uint32_t v = le ? (uint32_t)(s[2] | s[3] << 8) : (uint32_t)(s[2] << 8 | s[3]);
        if (v < 0xdc00 || v > 0xdfff) return 2;
        *cp = 0x10000 + ((u - 0xd800) << 10) + (v - 0xdc00);
        return 4;
    }
    default:
        return utf8_one(s, n, cp);
    }
}

static bool common_han(uint32_t cp) {
    size_t lo = 0, hi = sizeof(s_common_han) / sizeof(s_common_han[0]);
    while (lo < hi) {
        const size_t mid = (lo + hi) / 2;
        if (s_common_han[mid] == cp) return true;
        if (s_common_han[mid] < cp) lo = mid + 1;
        else hi = mid;
    }
    return false;
}

text_enc_t text_enc_guess_cjk(const unsigned char* s, size_t n) {
    size_t g_pairs = 0, g_common = 0, k_pairs = 0, k_hangul = 0;
    for (size_t i = 0; i < n;) {
        uint32_t cp;
        const size_t k = text_enc_next(TEXT_ENC_GBK, s + i, n - i, &cp);
        if (k == 2 && cp != 0xfffd) { g_pairs++; if (common_han(cp)) g_common++; }
        i += k;
    }
    for (size_t i = 0; i < n;) {
        uint32_t cp;
        const size_t k = text_enc_next(TEXT_ENC_CP949, s + i, n - i, &cp);
        if (k == 2) { k_pairs++; if (cp >= 0xac00 && cp <= 0xd7a3) k_hangul++; }
        i += k;
    }
    if (!k_pairs) return TEXT_ENC_GBK;
    const bool mostly_hangul = k_hangul * 10 >= k_pairs * 6;
    // 比例比较交叉相乘，免得除法。/ Compare the ratios by cross-multiplying instead of dividing.
    const bool beats_han = !g_pairs || (uint64_t)k_hangul * g_pairs > (uint64_t)g_common * k_pairs;
    return mostly_hangul && beats_han ? TEXT_ENC_CP949 : TEXT_ENC_GBK;
}

text_enc_t text_enc_detect(const unsigned char* s, size_t n, size_t* bom) {
    *bom = 0;
    if (n >= 3 && s[0] == 0xef && s[1] == 0xbb && s[2] == 0xbf) { *bom = 3; return TEXT_ENC_UTF8; }
    if (n >= 2 && s[0] == 0xff && s[1] == 0xfe) { *bom = 2; return TEXT_ENC_UTF16LE; }
    if (n >= 2 && s[0] == 0xfe && s[1] == 0xff) { *bom = 2; return TEXT_ENC_UTF16BE; }
    // 没有 BOM 的 UTF-16：拉丁字母和标点的高字节是零，集中在奇数位（小端）或偶数位（大端）。
    // UTF-16 without a BOM: Latin letters and punctuation have zero high bytes, gathered at odd (little-endian) or
    // even (big-endian) positions.
    const size_t m = (n < 4096 ? n : 4096) & ~(size_t)1;
    size_t even = 0, odd = 0;
    for (size_t i = 0; i < m; ++i) if (!s[i]) { if (i & 1) odd++; else even++; }
    if (m >= 16 && odd * 5 >= m / 2 && even * 4 <= odd) return TEXT_ENC_UTF16LE;
    if (m >= 16 && even * 5 >= m / 2 && odd * 4 <= even) return TEXT_ENC_UTF16BE;
    for (size_t i = 0; i < n;) {
        uint32_t cp;
        const size_t k = utf8_one(s + i, n - i, &cp);
        if (k == 1 && s[i] >= 0x80) {
            // 样本末尾被截断的半个 UTF-8 字不算错。/ A UTF-8 character cut off at the sample's end is not an error.
            const size_t want = s[i] >= 0xc2 && s[i] <= 0xdf ? 2 : s[i] >= 0xe0 && s[i] <= 0xef ? 3 : s[i] >= 0xf0 && s[i] <= 0xf4 ? 4 : 0;
            bool cut = want && i + want > n;
            for (size_t j = i + 1; cut && j < n; ++j) cut = (s[j] & 0xc0) == 0x80;
            if (cut) break;
            return text_enc_guess_cjk(s, n);
        }
        i += k;
    }
    return TEXT_ENC_UTF8;
}

static bool name_is(const char* name, size_t len, const char* want) {
    if (strlen(want) != len) return false;
    for (size_t i = 0; i < len; ++i) {
        char c = name[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (c != want[i]) return false;
    }
    return true;
}

bool text_enc_from_name(const char* name, size_t len, text_enc_t* enc) {
    static const char* const gbk[] = {"gbk", "gb2312", "gb18030", "gb_2312-80", "x-gbk", "cp936", "euc-cn", "windows-936"};
    static const char* const kr[] = {"euc-kr", "cp949", "ks_c_5601-1987", "ks_c_5601", "uhc", "windows-949", "x-windows-949"};
    static const char* const u8[] = {"utf-8", "utf8"};
    for (size_t i = 0; i < sizeof(gbk) / sizeof(gbk[0]); ++i) if (name_is(name, len, gbk[i])) { *enc = TEXT_ENC_GBK; return true; }
    for (size_t i = 0; i < sizeof(kr) / sizeof(kr[0]); ++i) if (name_is(name, len, kr[i])) { *enc = TEXT_ENC_CP949; return true; }
    for (size_t i = 0; i < sizeof(u8) / sizeof(u8[0]); ++i) if (name_is(name, len, u8[i])) { *enc = TEXT_ENC_UTF8; return true; }
    if (name_is(name, len, "utf-16") || name_is(name, len, "utf-16le")) { *enc = TEXT_ENC_UTF16LE; return true; }
    if (name_is(name, len, "utf-16be")) { *enc = TEXT_ENC_UTF16BE; return true; }
    return false;
}

size_t text_enc_put_utf8(uint32_t cp, char out[4]) {
    if (!cp || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) cp = 0xfffd;
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800) { out[0] = (char)(0xc0 | (cp >> 6)); out[1] = (char)(0x80 | (cp & 63)); return 2; }
    if (cp < 0x10000) {
        out[0] = (char)(0xe0 | (cp >> 12)); out[1] = (char)(0x80 | ((cp >> 6) & 63)); out[2] = (char)(0x80 | (cp & 63));
        return 3;
    }
    out[0] = (char)(0xf0 | (cp >> 18)); out[1] = (char)(0x80 | ((cp >> 12) & 63));
    out[2] = (char)(0x80 | ((cp >> 6) & 63)); out[3] = (char)(0x80 | (cp & 63));
    return 4;
}

char* text_enc_to_utf8(text_enc_t enc, const char* src, size_t n, size_t* out_len) {
    if (out_len) *out_len = 0;
    if (n > (SIZE_MAX - 1) / 3) return NULL;
    // 一个源字节最多变三个 UTF-8 字节（四字节的字至少占两个源字节）。/ One source byte becomes at most three UTF-8
    // bytes (four-byte characters take at least two source bytes).
    char* out = heap_caps_malloc(n * 3 + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!out) return NULL;
    size_t used = 0;
    const unsigned char* s = (const unsigned char*)src;
    for (size_t i = 0; i < n;) {
        uint32_t cp;
        const size_t k = text_enc_next(enc, s + i, n - i, &cp);
        // NUL 留着（HTML 解析器会处理）；其余照常编码。/ Keep NULs (the HTML parser handles them); encode the rest.
        if (!cp && k == (enc == TEXT_ENC_UTF16LE || enc == TEXT_ENC_UTF16BE ? 2u : 1u)) out[used++] = 0;
        else used += text_enc_put_utf8(cp, out + used);
        i += k;
    }
    out[used] = 0;
    if (out_len) *out_len = used;
    return out;
}
