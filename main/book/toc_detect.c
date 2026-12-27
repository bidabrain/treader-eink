/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：从正文认章节，规则见 toc_detect.h。
 * English: chapter detection from the text; the rules are in toc_detect.h.
 */
#include "toc_detect.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "esp_heap_caps.h"

#define PSRAM_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define TITLE_CAP 160          // 标题最多保留的字节 / Bytes kept of a title
#define PARA_CHARS 60          // 段落超过这么多字就不是标题 / A paragraph with more characters is no title
#define CAND_MAX 8192
#define POOL_MAX (512u * 1024u)
#define NEAR_BYTES 300         // 相邻两个编号近到这个程度就当印出来的目录 / Numbers this close belong to a printed contents page
#define DIGIT_GAP 6000         // 纯数字章节的最小平均间隔（页码约每 2000 字节一个）/ Least mean gap for bare digits (page numbers come about every 2000 bytes)
#define OTHER_GAP 1000
#define HEADING_GAP 1000       // 标题密到这个程度说明整本书都套了标题标签 / Headings this dense mean the whole text is tagged as headings
#define DEEPER_GAP (150u * 1024u) // 平均一项这么长就再往下一级标题找 / Go one heading level deeper when an entry averages this much

typedef enum { U_NONE, U_CHAPTER, U_VOLUME, U_SPECIAL, U_WORD, U_ROMAN, U_HAN, U_DIGIT, U_COUNT } unit_t;

typedef struct {
    uint32_t chapter, offset;
    uint32_t pos;       ///< 全书文字位置 / Position in the whole book's text
    uint32_t title;     ///< 标题在 pool 里的位置 / Title position in the pool
    uint32_t block;     ///< 块序号 / Block index
    uint16_t value;     ///< 编号 / Number
    uint8_t unit, level;
    bool bare;          ///< 只有编号没有名字 / A number without a name
    bool drop, keep;
} cand_t;

struct toc_detect {
    cand_t* c;
    size_t n, cap;
    char* pool;
    size_t pool_len, pool_cap;
    uint32_t text;      ///< 已经喂进的文字字节数 / Text bytes fed so far
    size_t found;
};

/* ---- 编号 / Numbers ---- */

static size_t utf8_len(const char* s) {
    const unsigned char c = (unsigned char)*s;
    size_t n = c < 0x80 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
    for (size_t i = 1; i < n; ++i) if (((unsigned char)s[i] & 0xc0) != 0x80) return i;
    return n;
}
// 是空白就返回它的长度（空格、不断行空格、全角空格）。/ The length of a blank (space, no-break, ideographic), else 0.
static size_t blank(const char* s) {
    if (*s == ' ' || *s == '\t' || *s == '\n') return 1;
    if (!strncmp(s, "\xc2\xa0", 2)) return 2;
    return strncmp(s, "\xe3\x80\x80", 3) ? 0 : 3;
}
static const char* skip_blank(const char* s) {
    for (size_t n; (n = blank(s)) != 0;) s += n;
    return s;
}
static bool ascii_alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static bool ascii_digit(char c) { return c >= '0' && c <= '9'; }

static const char* num_digits(const char* s, unsigned* v) {
    unsigned n = 0, count = 0;
    for (;;) {
        if (ascii_digit(*s)) { n = n * 10 + (unsigned)(*s - '0'); ++s; }
        // 全角 ０–９ / Fullwidth digits
        else if (!strncmp(s, "\xef\xbc", 2) && (unsigned char)s[2] >= 0x90 && (unsigned char)s[2] <= 0x99) {
            n = n * 10 + (unsigned)((unsigned char)s[2] - 0x90); s += 3;
        } else break;
        if (++count > 4) return NULL;
    }
    *v = n;
    return count && n ? s : NULL;
}
static const char* num_han(const char* s, unsigned* v) {
    static const char* const digit[] = {"零", "一", "二", "三", "四", "五", "六", "七", "八", "九"};
    unsigned total = 0, now = 0, plain = 0, count = 0;
    bool units = false;
    for (;;) {
        int d = -1;
        for (int i = 0; i < 10; ++i) if (!strncmp(s, digit[i], 3)) d = i;
        if (!strncmp(s, "〇", 3)) d = 0;
        if (!strncmp(s, "两", 3) || !strncmp(s, "兩", 3)) d = 2;
        const unsigned unit = !strncmp(s, "十", 3) ? 10 : !strncmp(s, "百", 3) ? 100 : !strncmp(s, "千", 3) ? 1000 : 0;
        if (d < 0 && !unit) break;
        if (unit) { total += (now ? now : 1) * unit; now = 0; units = true; }
        else { now = (unsigned)d; plain = plain * 10 + (unsigned)d; }
        s += 3;
        if (++count > 8 || plain > 9999) return NULL;
    }
    *v = units ? total + now : plain;
    return count && *v && *v < 10000 ? s : NULL;
}
static const char* num_roman(const char* s, unsigned* v) {
    static const struct { const char* s; unsigned v; } part[] = {
        {"C", 100}, {"XC", 90}, {"L", 50}, {"XL", 40}, {"X", 10}, {"IX", 9}, {"V", 5}, {"IV", 4}, {"I", 1}};
    // 每次取能取的最大一段；同一段最多三次，V、L 这些只一次。/ Take the largest piece that fits; at most three of a
    // kind, one for V, L and the subtractive pairs.
    unsigned n = 0;
    const char* at = s;
    for (size_t i = 0; i < sizeof(part) / sizeof(part[0]); ++i) {
        const size_t len = strlen(part[i].s);
        const int most = part[i].v == 100 || part[i].v == 10 || part[i].v == 1 ? 3 : 1;
        for (int k = 0; k < most && !strncasecmp(at, part[i].s, len); ++k) { n += part[i].v; at += len; }
    }
    if (at == s || ascii_alpha(*at) || ascii_digit(*at)) return NULL;
    *v = n;
    return at;
}
static const char* num_word(const char* s, unsigned* v) {
    static const char* const ones[] = {"one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten", "eleven",
        "twelve", "thirteen", "fourteen", "fifteen", "sixteen", "seventeen", "eighteen", "nineteen"};
    static const char* const tens[] = {"twenty", "thirty", "forty", "fifty", "sixty", "seventy", "eighty", "ninety"};
    size_t len = 0;
    while (ascii_alpha(s[len])) ++len;
    for (unsigned i = 0; i < 19; ++i)
        if (strlen(ones[i]) == len && !strncasecmp(s, ones[i], len)) { *v = i + 1; return s + len; }
    for (unsigned i = 0; i < 8; ++i) {
        if (strlen(tens[i]) != len || strncasecmp(s, tens[i], len)) continue;
        *v = (i + 2) * 10;
        const char* at = s + len;
        // 连着的 “-five” 或 “ five”。/ A following "-five" or " five".
        const char* next = !strncmp(at, "\xe2\x80\x91", 3) || !strncmp(at, "\xe2\x80\x90", 3) ? at + 3
                         : *at == '-' ? at + 1 : skip_blank(at);
        size_t n = 0;
        while (ascii_alpha(next[n])) ++n;
        for (unsigned k = 0; n && next != at && k < 9; ++k)
            if (strlen(ones[k]) == n && !strncasecmp(next, ones[k], n)) { *v += k + 1; return next + n; }
        return at;
    }
    return NULL;
}
static const char* num_any(const char* s, unsigned* v) {
    const char* e = num_digits(s, v);
    if (!e) e = num_word(s, v);
    return e ? e : num_roman(s, v);
}

/* ---- 一段文字是不是章节名 / Is this paragraph a chapter title ---- */

static const char* starts_any(const char* s, const char* const* list, size_t n) {
    for (size_t i = 0; i < n; ++i) if (!strncmp(s, list[i], strlen(list[i]))) return s + strlen(list[i]);
    return NULL;
}
static const char* skip_sep(const char* s, bool* found) {
    static const char* const seps[] = {".", ":", "-", ",", "：", "、", "．", "—", "–", "·"};
    *found = false;
    for (;;) {
        s = skip_blank(s);
        const char* e = starts_any(s, seps, sizeof(seps) / sizeof(seps[0]));
        if (!e) return s;
        *found = true;
        s = e;
    }
}
// 像正文句子：句号、分号，或以逗号收尾。/ Reads like a sentence: a full stop, a semicolon or a trailing comma.
static bool sentence(const char* s) {
    if (strstr(s, "。") || strstr(s, "；") || strstr(s, "; ")) return true;
    const size_t n = strlen(s);
    return n && (s[n - 1] == ',' || s[n - 1] == '.' || (n >= 3 && !strcmp(s + n - 3, "，")));
}
static unit_t classify(const char* s, bool styled, unsigned* v, bool* bare) {
    static const char* const special_en[] = {"prologue", "epilogue", "introduction", "foreword", "preface", "afterword"};
    static const char* const special_cjk[] = {"序章", "楔子", "序言", "前言", "引子", "尾声", "尾聲", "后记", "後記", "番外", "终章",
        "終章", "프롤로그", "에필로그", "서문", "머리말"};
    static const char* const zh_chapter[] = {"章", "节", "節", "回", "话", "話", "集", "篇"};
    static const char* const zh_volume[] = {"卷", "部"};
    static const char* const ko_chapter[] = {"장", "화", "회", "편"};
    static const char* const ko_volume[] = {"부", "권"};
#define ANY(s, list) starts_any(s, list, sizeof(list) / sizeof(list[0]))
    const char* e = NULL;
    unit_t unit = U_NONE;
    bool sep;
    *v = 0;
    *bare = false;
    for (size_t i = 0; i < sizeof(special_en) / sizeof(special_en[0]); ++i) if (!strcasecmp(s, special_en[i])) return U_SPECIAL;
    if ((e = ANY(s, special_cjk)) != NULL) {
        const char* rest = skip_sep(e, &sep);
        return !*e || ((sep || rest != e) && !sentence(rest)) ? U_SPECIAL : U_NONE;
    }
    if (!strncmp(s, "第", 3)) {
        const char* p = skip_blank(s + 3);
        if (!(e = num_digits(p, v))) e = num_han(p, v);
        if (!e) return U_NONE;
        p = skip_blank(e);
        if ((e = ANY(p, zh_chapter)) != NULL) unit = U_CHAPTER;
        else if ((e = ANY(p, zh_volume)) != NULL) unit = U_VOLUME;
        else return U_NONE;
    } else if (!strncmp(s, "卷", 3)) {
        const char* p = skip_blank(s + 3);
        if (!(e = num_digits(p, v))) e = num_han(p, v);
        if (!e) return U_NONE;
        unit = U_VOLUME;
    } else {
        const bool je = !strncmp(s, "제", 3);
        const char* p = num_digits(je ? skip_blank(s + 3) : s, v);
        if (p) {
            const char* q = skip_blank(p);
            if ((e = ANY(q, ko_chapter)) != NULL) unit = U_CHAPTER;
            else if ((e = ANY(q, ko_volume)) != NULL) unit = U_VOLUME;
            // 后面还粘着字的是正文（“3장의”）。/ With more glued on it is body text.
            if (unit && *e && !blank(e) && *e != '.' && *e != ':') { unit = U_NONE; e = NULL; }
        }
        if (!unit && je) return U_NONE;
    }
    if (!unit) {
        static const struct { const char* s; unit_t unit; } words[] = {
            {"chapter", U_CHAPTER}, {"part", U_VOLUME}, {"book", U_VOLUME}, {"volume", U_VOLUME}};
        for (size_t i = 0; i < sizeof(words) / sizeof(words[0]) && !unit; ++i) {
            const size_t n = strlen(words[i].s);
            if (strncasecmp(s, words[i].s, n) || !blank(s + n)) continue;
            e = num_any(skip_blank(s + n), v);
            if (!e) return U_NONE;
            unit = words[i].unit;
        }
        if (unit) {
            // 只隔空格的名字要大写开头，不然是正文（“Part one of the plan”）。/ A name after a mere blank must start
            // with a capital, or this is body text ("Part one of the plan").
            const char* rest = skip_sep(e, &sep);
            if (*rest && rest == e) return U_NONE;
            if (*rest >= 'a' && *rest <= 'z' && !sep) return U_NONE;
        }
    }
    if (unit) {
        const char* rest = skip_sep(e, &sep);
        *bare = !*rest;
        return sentence(rest) ? U_NONE : unit;
    }
    // 光一个编号：要有特殊样式。/ A number alone needs a special style.
    if (!styled) return U_NONE;
    if ((e = num_digits(s, v)) != NULL) unit = U_DIGIT;
    else if ((e = num_word(s, v)) != NULL) unit = U_WORD;
    else if (*s >= 'A' && *s <= 'Z' && (e = num_roman(s, v)) != NULL) unit = U_ROMAN;
    else if ((e = num_han(s, v)) != NULL) unit = U_HAN;
    else return U_NONE;
    const char* rest = skip_sep(e, &sep);
    *bare = !*rest;
    // “12. 名字”“一、名字”也算，要有分隔符。/ "12. Name" and "一、名字" count too, with a separator.
    return !*rest || (sep && !sentence(rest)) ? unit : U_NONE;
#undef ANY
}

/* ---- 收集候选 / Collecting candidates ---- */

toc_detect_t* toc_detect_new(void) { return heap_caps_calloc(1, sizeof(toc_detect_t), PSRAM_CAPS); }
void toc_detect_free(toc_detect_t* d) {
    if (!d) return;
    free(d->c);
    free(d->pool);
    free(d);
}
// 整段都是粗体或放大。/ The whole paragraph is bold or enlarged.
static bool emphasized(const char* text, const blk_t* b) {
    if (!b->runs || !b->run_count) return false;
    bool bold = true, large = true;
    uint32_t r = 0;
    bool in_run = false;
    for (size_t i = 0; i < b->len; ++i) {
        while (r < b->run_count && b->runs[r].at <= i) { ++r; in_run = true; }
        if (blank(text + i) || ((unsigned char)text[i] & 0xc0) == 0x80) continue;
        const html_run_t* run = in_run ? &b->runs[r - 1] : NULL;
        if (!run || !(run->flags & HTML_RUN_BOLD)) bold = false;
        if (!run || run->size < 115) large = false;
        if (!bold && !large) return false;
    }
    return true;
}
// 收成一行，空白合并；返回字数。/ Copy as one line with blanks collapsed; returns the character count.
static size_t one_line(const char* s, size_t len, char out[TITLE_CAP]) {
    size_t used = 0, chars = 0;
    bool gap = false;
    for (size_t i = 0; i < len;) {
        const size_t b = blank(s + i);
        if (b) { gap = used != 0; i += b; continue; }
        const size_t n = utf8_len(s + i);
        if (n > len - i || used + gap + n >= TITLE_CAP) return SIZE_MAX;
        if (gap) { out[used++] = ' '; ++chars; }
        gap = false;
        memcpy(out + used, s + i, n);
        used += n; i += n; ++chars;
    }
    out[used] = 0;
    return chars;
}
static bool pool_add(toc_detect_t* d, const char* s, uint32_t* at) {
    const size_t n = strlen(s) + 1;
    if (d->pool_len + n > d->pool_cap) {
        size_t cap = d->pool_cap ? d->pool_cap * 2 : 8192;
        char* p = cap > POOL_MAX ? NULL : heap_caps_realloc(d->pool, cap, PSRAM_CAPS);
        if (!p) return false;
        d->pool = p;
        d->pool_cap = cap;
    }
    memcpy(d->pool + d->pool_len, s, n);
    *at = (uint32_t)d->pool_len;
    d->pool_len += n;
    return true;
}
bool toc_detect_chapter(toc_detect_t* d, uint32_t chapter, const html_text_t* text) {
    for (size_t i = 0; i < text->count; ++i) {
        const blk_t* b = &text->blocks[i];
        if (b->image_src || !b->len || b->len > 1024 || (!b->level && (b->len >= TITLE_CAP || b->pre))) continue;
        const char* s = text->utf8 + b->offset;
        char title[TITLE_CAP];
        size_t chars = one_line(s, b->len, title);
        if (chars == SIZE_MAX) {
            if (!b->level) continue;
            // 特别长的标题截到放得下。/ An overlong heading is cut to fit.
            size_t n = TITLE_CAP - 1;
            while (n && ((unsigned char)s[n] & 0xc0) == 0x80) --n;
            chars = one_line(s, n, title);
        }
        if (!chars || (!b->level && (chars > PARA_CHARS || b->list))) continue;
        const bool styled = b->level || b->align == HTML_ALIGN_CENTER || emphasized(s, b);
        unsigned value;
        bool bare;
        const unit_t unit = classify(title, styled, &value, &bare);
        if (!unit && !b->level) continue;
        cand_t* last = d->n ? &d->c[d->n - 1] : NULL;
        // “Chapter 1”标题后面紧跟着名字标题：并成一条。/ A "Chapter 1" heading directly followed by its name: one entry.
        if (last && b->level && !unit && last->level && last->unit && last->bare && last->chapter == chapter && last->block + 1 == i) {
            char joined[TITLE_CAP];
            const char* head = d->pool + last->title;
            if (strlen(head) + strlen(title) + 2 <= sizeof(joined)) {
                strcpy(joined, head);
                strcat(joined, " ");
                strcat(joined, title);
                if (!pool_add(d, joined, &last->title)) return false;
                last->bare = false;
                continue;
            }
        }
        if (d->n == d->cap) {
            const size_t cap = d->cap ? d->cap * 2 : 128;
            cand_t* c = cap > CAND_MAX ? NULL : heap_caps_realloc(d->c, cap * sizeof(*c), PSRAM_CAPS);
            if (!c) return false;
            d->c = c;
            d->cap = cap;
        }
        cand_t c = {.chapter = chapter, .offset = (uint32_t)b->offset, .pos = d->text + (uint32_t)b->offset, .block = (uint32_t)i,
                    .value = (uint16_t)value, .unit = (uint8_t)unit, .level = b->level, .bare = bare};
        if (!pool_add(d, title, &c.title)) return false;
        d->c[d->n++] = c;
    }
    d->text += (uint32_t)text->len;
    return true;
}

/* ---- 判断 / Deciding ---- */

// 去掉印在正文里的目录，和一模一样重复的页眉。/ Drop a contents page printed in the text, and identical running heads.
static void thin(toc_detect_t* d, unit_t unit) {
    const cand_t* prev = NULL;
    bool prev_near = false;
    for (size_t i = 0; i < d->n; ++i) {
        cand_t* c = &d->c[i];
        if (c->unit != unit) continue;
        const cand_t* next = NULL;
        for (size_t k = i + 1; k < d->n && !next; ++k) if (d->c[k].unit == unit || unit == U_SPECIAL) next = &d->c[k];
        const bool near = next && next->pos - c->pos < NEAR_BYTES;
        // 目录的最后一行：离上一行近、编号接着。真正的第一章编号从头来，留着。/ The contents page's last line is close
        // to the one before and continues its numbers; a real chapter one starts over and stays.
        c->drop = near || (prev && prev_near && c->pos - prev->pos < NEAR_BYTES && c->value == prev->value + 1);
        prev = c;
        prev_near = near;
    }
    const cand_t* kept = NULL;
    for (size_t i = 0; i < d->n; ++i) {
        cand_t* c = &d->c[i];
        if (c->unit != unit || c->drop) continue;
        if (kept && c->value == kept->value && !strcmp(d->pool + c->title, d->pool + kept->title)) { c->drop = true; continue; }
        kept = c;
    }
}
// 一种编号能连成几章；mark 时把连上的（或全部）标为保留。/ How many chapters one kind of number chains into; with mark,
// keeps the chained ones (or all).
static size_t chain(toc_detect_t* d, unit_t unit, bool mark) {
    const bool named = unit == U_CHAPTER || unit == U_VOLUME;
    size_t total = 0, hits = 0;
    unsigned last = 0;
    uint32_t first_pos = 0, last_pos = 0;
    for (size_t i = 0; i < d->n; ++i) {
        cand_t* c = &d->c[i];
        if (c->unit != unit || c->drop) continue;
        ++total;
        const unsigned v = c->value;
        const bool ok = !last ? v <= 3 : (v > last && v <= last + 3) || (v == 1 && last >= 3);
        if (mark) c->keep = ok || named;
        if (!ok) continue;
        if (!hits) first_pos = c->pos;
        last_pos = c->pos;
        last = v;
        ++hits;
    }
    if (hits < 3 || hits * 10 < total * (named ? 6 : 5)) return 0;
    return (last_pos - first_pos) / (hits - 1) < (unit == U_DIGIT ? DIGIT_GAP : OTHER_GAP) ? 0 : hits;
}
size_t toc_detect_finish(toc_detect_t* d) {
    // 标题：从 h1 起，不够 3 个或平均太长就再带上下一级。/ Headings: from h1 down, adding a level while there are fewer
    // than 3 or each covers too much.
    size_t by_level[7] = {0}, headings = 0;
    int level = 0;
    for (size_t i = 0; i < d->n; ++i) by_level[d->c[i].level <= 6 ? d->c[i].level : 0]++;
    for (int l = 1, sum = 0; l <= 6; ++l) {
        if (!by_level[l]) continue;
        sum += (int)by_level[l];
        if (sum < 3) continue;
        if (d->text / (unsigned)sum < HEADING_GAP) break;
        headings = (size_t)sum;
        level = l;
        if (d->text / (unsigned)sum <= DEEPER_GAP) break;
    }
    unit_t best = U_NONE;
    size_t most = 0;
    for (int u = U_CHAPTER; u < U_COUNT; ++u) {
        thin(d, (unit_t)u);
        if (u == U_SPECIAL) continue;
        const size_t n = chain(d, (unit_t)u, false);
        if (n > most) { most = n; best = (unit_t)u; }
    }
    if (headings >= most && headings) {
        for (size_t i = 0; i < d->n; ++i) d->c[i].keep = d->c[i].level && d->c[i].level <= level;
    } else if (best) {
        (void)chain(d, best, true);
        // 分卷和序章、尾声跟着章节一起列；同一个名字出现两次（目录页里那次）留后一次。/ Volumes, prologues and epilogues
        // are listed along with the chapters; of a name seen twice (once on a contents page) the later stays.
        for (size_t i = 0; i < d->n; ++i) {
            cand_t* c = &d->c[i];
            if (c->unit == best || (c->unit != U_VOLUME && c->unit != U_SPECIAL) || c->drop) continue;
            c->keep = true;
            for (size_t k = i + 1; k < d->n && c->keep; ++k)
                if (d->c[k].unit == c->unit && !d->c[k].drop && !strcmp(d->pool + d->c[k].title, d->pool + c->title)) c->keep = false;
        }
    }
    d->found = 0;
    for (size_t i = 0; i < d->n; ++i) if (d->c[i].keep) d->c[d->found++] = d->c[i];
    if (d->found < 3) d->found = 0;
    return d->found;
}
void toc_detect_get(const toc_detect_t* d, size_t i, uint32_t* chapter, uint32_t* offset, const char** title) {
    *chapter = d->c[i].chapter;
    *offset = d->c[i].offset;
    *title = d->pool + d->c[i].title;
}
