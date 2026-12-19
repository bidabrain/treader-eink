/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：两步式组字，见 hangul_ime.h。只存正在组的字母序列，每按一下从头重新组一遍：组出两个以上音节时，前面的
 * 上屏，序列里只留最后一个音节的字母，所以退格天然就是去掉最后一个字母。
 *
 * English: Two-set composition, see hangul_ime.h. Only the letter sequence being composed is kept and recomposed from
 * the start on every key: when it makes more than one syllable the earlier ones are committed and only the last
 * syllable's letters stay, so backspace is simply dropping the last letter.
 */
#include "hangul_ime.h"

#include <string.h>

// 兼容字母码位。/ Compatibility jamo code points.
#define J_FIRST 0x3131
#define V_FIRST 0x314F   // ㅏ；元音按字母表顺序就是中声顺序 / Vowels in order are the medial order
#define V_LAST 0x3163

// 小写键位 a..z → 字母；大写只有 QWERTOP 不同。/ Lower-case keys a..z → letters; upper case differs only on QWERTOP.
static const unsigned short KEYS[26] = {
    0x3141 /*a ㅁ*/, 0x3160 /*b ㅠ*/, 0x314A /*c ㅊ*/, 0x3147 /*d ㅇ*/, 0x3137 /*e ㄷ*/, 0x3139 /*f ㄹ*/,
    0x314E /*g ㅎ*/, 0x3157 /*h ㅗ*/, 0x3151 /*i ㅑ*/, 0x3153 /*j ㅓ*/, 0x314F /*k ㅏ*/, 0x3163 /*l ㅣ*/,
    0x3161 /*m ㅡ*/, 0x315C /*n ㅜ*/, 0x3150 /*o ㅐ*/, 0x3154 /*p ㅔ*/, 0x3142 /*q ㅂ*/, 0x3131 /*r ㄱ*/,
    0x3134 /*s ㄴ*/, 0x3145 /*t ㅅ*/, 0x3155 /*u ㅕ*/, 0x314D /*v ㅍ*/, 0x3148 /*w ㅈ*/, 0x314C /*x ㅌ*/,
    0x315B /*y ㅛ*/, 0x314B /*z ㅋ*/,
};

// 初声顺序（音节公式用）。/ Initial-consonant order (for the syllable formula).
static const unsigned short CHO[19] = {0x3131, 0x3132, 0x3134, 0x3137, 0x3138, 0x3139, 0x3141, 0x3142, 0x3143, 0x3145,
                                       0x3146, 0x3147, 0x3148, 0x3149, 0x314A, 0x314B, 0x314C, 0x314D, 0x314E};
// 收音顺序，0 是没有收音。/ Final-consonant order; 0 is no final.
static const unsigned short JONG[28] = {0,      0x3131, 0x3132, 0x3133, 0x3134, 0x3135, 0x3136, 0x3137, 0x3139, 0x313A,
                                        0x313B, 0x313C, 0x313D, 0x313E, 0x313F, 0x3140, 0x3141, 0x3142, 0x3144, 0x3145,
                                        0x3146, 0x3147, 0x3148, 0x314A, 0x314B, 0x314C, 0x314D, 0x314E};

typedef struct { unsigned short a, b, c; } combo_t;
// 复合元音。/ Compound vowels.
static const combo_t VCOMB[] = {
    {0x3157, 0x314F, 0x3158}, {0x3157, 0x3150, 0x3159}, {0x3157, 0x3163, 0x315A},   // ㅘ ㅙ ㅚ
    {0x315C, 0x3153, 0x315D}, {0x315C, 0x3154, 0x315E}, {0x315C, 0x3163, 0x315F},   // ㅝ ㅞ ㅟ
    {0x3161, 0x3163, 0x3162},                                                       // ㅢ
};
// 复合收音。/ Compound finals.
static const combo_t JCOMB[] = {
    {0x3131, 0x3145, 0x3133}, {0x3134, 0x3148, 0x3135}, {0x3134, 0x314E, 0x3136}, {0x3139, 0x3131, 0x313A},
    {0x3139, 0x3141, 0x313B}, {0x3139, 0x3142, 0x313C}, {0x3139, 0x3145, 0x313D}, {0x3139, 0x314C, 0x313E},
    {0x3139, 0x314D, 0x313F}, {0x3139, 0x314E, 0x3140}, {0x3142, 0x3145, 0x3144},
};

static bool is_vowel(unsigned short j) { return j >= V_FIRST && j <= V_LAST; }

static unsigned short combine(const combo_t* t, int n, unsigned short a, unsigned short b) {
    for (int i = 0; i < n; i++)
        if (t[i].a == a && t[i].b == b) return t[i].c;
    return 0;
}

static int index_of(const unsigned short* t, int n, unsigned short j) {
    for (int i = 0; i < n; i++)
        if (t[i] == j) return i;
    return -1;
}

static unsigned short key_jamo(char key) {
    switch (key) {
    case 'Q': return 0x3143;   // ㅃ
    case 'W': return 0x3149;   // ㅉ
    case 'E': return 0x3138;   // ㄸ
    case 'R': return 0x3132;   // ㄲ
    case 'T': return 0x3146;   // ㅆ
    case 'O': return 0x3152;   // ㅒ
    case 'P': return 0x3156;   // ㅖ
    default: break;
    }
    if (key >= 'A' && key <= 'Z') key = (char)(key - 'A' + 'a');
    return key >= 'a' && key <= 'z' ? KEYS[key - 'a'] : 0;
}

static size_t put_utf8(char* out, size_t cap, size_t at, unsigned cp) {
    char b[4];
    size_t n;
    if (cp < 0x800) { b[0] = (char)(0xC0 | cp >> 6); b[1] = (char)(0x80 | (cp & 0x3F)); n = 2; }
    else { b[0] = (char)(0xE0 | cp >> 12); b[1] = (char)(0x80 | (cp >> 6 & 0x3F)); b[2] = (char)(0x80 | (cp & 0x3F)); n = 3; }
    if (at + n < cap) { memcpy(out + at, b, n); at += n; out[at] = 0; }
    return at;
}

/* ---- 组字 / Composition ---- */

typedef struct {
    unsigned short cho, jung, jong;   // 0 是没有 / 0 is none
    int start;                        // 这个音节第一个字母在序列里的位置 / Index of its first letter in the sequence
} syl_t;

static unsigned syl_code(const syl_t* s) {
    if (s->cho && s->jung) {
        const int c = index_of(CHO, 19, s->cho), v = s->jung - V_FIRST, f = s->jong ? index_of(JONG, 28, s->jong) : 0;
        return 0xAC00u + (unsigned)((c * 21 + v) * 28 + f);
    }
    return s->cho ? s->cho : s->jung;
}

// 把序列组成音节，返回个数。/ Compose the sequence into syllables; returns the count.
static int compose(const unsigned short* seq, int n, syl_t* out) {
    int k = 0;
    syl_t cur = {0, 0, 0, 0};
    int jong_last = -1;   // 收音最后一个字母的位置 / Index of the final's last letter
    for (int i = 0; i < n; i++) {
        const unsigned short j = seq[i];
        const bool empty = !cur.cho && !cur.jung;
        if (!is_vowel(j)) {
            if (empty) { cur.cho = j; cur.start = i; continue; }
            if (cur.cho && cur.jung && !cur.jong && index_of(JONG, 28, j) > 0) { cur.jong = j; jong_last = i; continue; }
            if (cur.jong) {
                const unsigned short c = combine(JCOMB, 11, cur.jong, j);
                if (c) { cur.jong = c; jong_last = i; continue; }
            }
            out[k++] = cur;
            cur = (syl_t){j, 0, 0, i};
            continue;
        }
        if (cur.jong) {
            // 收音移到下一个音节：复合收音只移后一半。/ The final moves on: only the second half of a compound one.
            unsigned short moved = cur.jong;
            for (int t = 0; t < 11; t++)
                if (JCOMB[t].c == cur.jong) { cur.jong = JCOMB[t].a; moved = JCOMB[t].b; break; }
            if (moved == cur.jong) cur.jong = 0;
            out[k++] = cur;
            cur = (syl_t){moved, j, 0, jong_last};
            continue;
        }
        if (cur.jung) {
            const unsigned short c = combine(VCOMB, 7, cur.jung, j);
            if (c) { cur.jung = c; continue; }
            out[k++] = cur;
            cur = (syl_t){0, j, 0, i};
            continue;
        }
        if (empty) cur.start = i;
        cur.jung = j;
    }
    if (cur.cho || cur.jung) out[k++] = cur;
    return k;
}

void hangul_ime_reset(hangul_ime_t* h) { h->n = 0; }

bool hangul_ime_is_key(char key) { return key_jamo(key) != 0; }

bool hangul_ime_key(hangul_ime_t* h, char key, char* commit, size_t cap) {
    if (cap) commit[0] = 0;
    const unsigned short j = key_jamo(key);
    if (!j) return false;
    if (h->n == HANGUL_IME_SEQ_MAX) h->n = 0;   // 不会发生：每个音节组完就上屏 / Cannot happen: syllables commit when done
    h->seq[h->n++] = j;
    syl_t s[HANGUL_IME_SEQ_MAX];
    const int k = compose(h->seq, h->n, s);
    if (k > 1) {
        size_t at = 0;
        for (int i = 0; i < k - 1; i++) at = put_utf8(commit, cap, at, syl_code(&s[i]));
        const int from = s[k - 1].start;
        memmove(h->seq, h->seq + from, sizeof(h->seq[0]) * (size_t)(h->n - from));
        h->n -= from;
    }
    return true;
}

bool hangul_ime_backspace(hangul_ime_t* h) {
    if (!h->n) return false;
    h->n--;
    return true;
}

void hangul_ime_preedit(const hangul_ime_t* h, char* out, size_t cap) {
    if (cap) out[0] = 0;
    syl_t s[HANGUL_IME_SEQ_MAX];
    const int k = compose(h->seq, h->n, s);
    size_t at = 0;
    for (int i = 0; i < k; i++) at = put_utf8(out, cap, at, syl_code(&s[i]));
}

const char* hangul_ime_key_label(char key) {
    static char buf[4];
    const unsigned short j = key_jamo(key);
    if (!j) return NULL;
    buf[0] = 0;
    put_utf8(buf, sizeof(buf), 0, j);
    return buf;
}
