/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：OPDS 1.x 目录解析，见 opds.h。一个只往前走的小 XML 扫描器：认标签、属性、实体、CDATA，去掉命名空间前缀。
 * English: OPDS 1.x catalog parsing; see opds.h. A small forward-only XML scanner: tags, attributes, entities, CDATA,
 * with namespace prefixes dropped.
 *
 * 冻结：只认能直接下载的 EPUB 和 TXT；不解析外部实体；一页最多 OPDS_ENTRY_MAX 条。
 * Frozen: only directly downloadable EPUB and TXT; no external entities; at most OPDS_ENTRY_MAX entries a page.
 */
#include "opds.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "esp_heap_caps.h"

/* ---- 文字 / Text ---- */

static void put_utf8(uint32_t cp, char* out, size_t cap, size_t* n) {
    char b[4];
    size_t k;
    if (cp < 0x80) { b[0] = (char)cp; k = 1; }
    else if (cp < 0x800) { b[0] = (char)(0xc0 | cp >> 6); b[1] = (char)(0x80 | (cp & 63)); k = 2; }
    else if (cp < 0x10000) {
        b[0] = (char)(0xe0 | cp >> 12); b[1] = (char)(0x80 | ((cp >> 6) & 63)); b[2] = (char)(0x80 | (cp & 63)); k = 3;
    } else {
        b[0] = (char)(0xf0 | cp >> 18); b[1] = (char)(0x80 | ((cp >> 12) & 63));
        b[2] = (char)(0x80 | ((cp >> 6) & 63)); b[3] = (char)(0x80 | (cp & 63)); k = 4;
    }
    if (*n + k >= cap) return;
    memcpy(out + *n, b, k);
    *n += k;
}

// 解一个实体（s 指向 &），返回用掉的字节；认不出就当普通字符。/ Decode one entity (s at &), returning the bytes used;
// an unknown one counts as a plain character.
static size_t entity(const char* s, const char* end, uint32_t* cp) {
    static const struct { const char* name; char c; } NAMED[] = {
        {"amp;", '&'}, {"lt;", '<'}, {"gt;", '>'}, {"quot;", '"'}, {"apos;", '\''}, {"nbsp;", ' '},
    };
    *cp = '&';
    const size_t room = (size_t)(end - s) - 1;
    for (size_t i = 0; i < sizeof(NAMED) / sizeof(NAMED[0]); ++i) {
        const size_t n = strlen(NAMED[i].name);
        if (room >= n && !memcmp(s + 1, NAMED[i].name, n)) { *cp = (uint8_t)NAMED[i].c; return n + 1; }
    }
    if (room >= 3 && s[1] == '#') {
        const bool hex = s[2] == 'x' || s[2] == 'X';
        uint32_t v = 0;
        const char* p = s + (hex ? 3 : 2);
        int digits = 0;
        for (; p < end && digits < 8; ++p, ++digits) {
            const char c = *p;
            if (c >= '0' && c <= '9') v = v * (hex ? 16 : 10) + (uint32_t)(c - '0');
            else if (hex && ((c | 0x20) >= 'a' && (c | 0x20) <= 'f')) v = v * 16 + (uint32_t)((c | 0x20) - 'a' + 10);
            else break;
        }
        if (digits && p < end && *p == ';' && v && v <= 0x10ffff && (v < 0xd800 || v > 0xdfff)) {
            *cp = v;
            return (size_t)(p - s) + 1;
        }
    }
    return 1;
}

// 追加一段文字（解实体，空白合成一个空格）。/ Append text (entities decoded, white space collapsed to one space).
static void append_text(char* out, size_t cap, const char* s, const char* end, bool raw) {
    size_t n = strlen(out);
    bool space = n == 0 || out[n - 1] == ' ';
    while (s < end) {
        uint32_t cp;
        size_t k = 1;
        if (*s == '&' && !raw) k = entity(s, end, &cp);
        else cp = (uint8_t)*s;
        if (cp == ' ' || cp == '\t' || cp == '\r' || cp == '\n') {
            if (!space && n + 1 < cap) { out[n++] = ' '; space = true; }
        } else if (cp < 0x80 || (*s != '&' || raw)) {
            if (n + 1 < cap) out[n++] = (char)cp;   // 原样的 UTF-8 字节 / Raw UTF-8 bytes
            space = false;
        } else {
            put_utf8(cp, out, cap, &n);
            space = false;
        }
        s += k;
    }
    // 截断时不留半个字。/ Never leave half a character when cut.
    if (n + 1 >= cap) {
        size_t lead = n;
        while (lead && ((uint8_t)out[lead - 1] & 0xc0) == 0x80) --lead;
        if (lead) {
            const uint8_t c = (uint8_t)out[lead - 1];
            const size_t need = c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : c >= 0xc0 ? 2 : 1;
            if (n - (lead - 1) < need) n = lead - 1;
        }
    }
    out[n] = 0;
}

static void trim(char* s) {
    size_t n = strlen(s);
    while (n && s[n - 1] == ' ') s[--n] = 0;
    size_t i = 0;
    while (s[i] == ' ') ++i;
    if (i) memmove(s, s + i, n - i + 1);
}

// 去掉文字里的 HTML 标签（转义过的 HTML 简介解开后用），段落类标签换成空格，再解一层实体。
// Strip HTML tags (for escaped HTML summaries once decoded), turning block tags into a space, then decode one more
// layer of entities.
static void strip_tags(char* s, size_t cap) {
    char* w = s;
    const char* tag = NULL;
    for (char* r = s; *r; ++r) {
        if (*r == '<') { tag = r + 1; continue; }
        if (tag) {
            if (*r != '>') continue;
            if (*tag == '/') ++tag;
            const char c = (char)(*tag | 0x20);
            // p、br、div、li、h1…、tr 之类分开文字。/ p, br, div, li, h1..., tr and the like separate text.
            if (c == 'p' || c == 'b' || c == 'd' || c == 'l' || c == 'h' || c == 't') {
                const char d = (char)(tag[1] | 0x20);
                const bool inline_b = c == 'b' && d != 'r';   // <b> 和 <blockquote> 之外的 b 开头 / <b>, not <br>
                if (!inline_b || d == 'l') *w++ = ' ';
            }
            tag = NULL;
            continue;
        }
        *w++ = *r;
    }
    *w = 0;
    char* copy = malloc(cap);
    if (!copy) return;
    memcpy(copy, s, (size_t)(w - s) + 1);
    s[0] = 0;
    append_text(s, cap, copy, copy + strlen(copy), false);
    free(copy);
    trim(s);
}

/* ---- XML 扫描 / XML scanning ---- */

typedef struct {
    const char* p;
    const char* end;
} scan_t;

typedef struct {
    const char* name;      // 去掉前缀的名字 / Name without prefix
    size_t name_len;
    const char* attrs;     // 属性区 / Attribute area
    const char* attrs_end;
    bool close, empty;
} tag_t;

typedef enum { TOK_END, TOK_TAG, TOK_TEXT } tok_t;

static bool name_char(char c) { return c && !strchr(" \t\r\n/>=\"'", c); }

// 下一个记号：标签或一段文字（CDATA 也当文字，raw 表示不解实体）。/ The next token: a tag or a text run (CDATA is
// text too, raw meaning no entity decoding).
static tok_t next_tok(scan_t* s, tag_t* t, const char** text, const char** text_end, bool* raw) {
    while (s->p < s->end) {
        if (*s->p != '<') {
            const char* q = memchr(s->p, '<', (size_t)(s->end - s->p));
            if (!q) q = s->end;
            *text = s->p;
            *text_end = q;
            *raw = false;
            s->p = q;
            return TOK_TEXT;
        }
        const size_t left = (size_t)(s->end - s->p);
        if (left >= 9 && !memcmp(s->p, "<![CDATA[", 9)) {
            const char* q = s->p + 9;
            const char* e = q;
            while (e + 3 <= s->end && memcmp(e, "]]>", 3)) ++e;
            if (e + 3 > s->end) e = s->end;
            *text = q;
            *text_end = e;
            *raw = true;
            s->p = e + 3 <= s->end ? e + 3 : s->end;
            return TOK_TEXT;
        }
        if (left >= 4 && !memcmp(s->p, "<!--", 4)) {
            const char* e = s->p + 4;
            while (e + 3 <= s->end && memcmp(e, "-->", 3)) ++e;
            s->p = e + 3 <= s->end ? e + 3 : s->end;
            continue;
        }
        if (left >= 2 && (s->p[1] == '?' || s->p[1] == '!')) {
            const char* e = memchr(s->p, '>', left);
            s->p = e ? e + 1 : s->end;
            continue;
        }
        const char* q = s->p + 1;
        t->close = q < s->end && *q == '/';
        if (t->close) ++q;
        const char* n0 = q;
        while (q < s->end && name_char(*q)) ++q;
        const char* colon = n0;
        for (const char* c = n0; c < q; ++c) if (*c == ':') colon = c + 1;
        t->name = colon;
        t->name_len = (size_t)(q - colon);
        // 属性值里可以有 >，按引号跳。/ Attribute values may hold >; skip by quotes.
        t->attrs = q;
        char quote = 0;
        while (q < s->end && (quote || *q != '>')) {
            if (quote) { if (*q == quote) quote = 0; }
            else if (*q == '"' || *q == '\'') quote = *q;
            ++q;
        }
        t->attrs_end = q;
        t->empty = q > t->attrs && q[-1] == '/';
        if (t->empty) t->attrs_end--;
        s->p = q < s->end ? q + 1 : s->end;
        if (!t->name_len) continue;
        return TOK_TAG;
    }
    return TOK_END;
}

static bool is(const tag_t* t, const char* name) {
    return t->name_len == strlen(name) && !strncasecmp(t->name, name, t->name_len);
}

// 取属性值（解实体）；没有返回 false。/ Get an attribute value with entities decoded; false when absent.
static bool attr(const tag_t* t, const char* name, char* out, size_t cap) {
    const size_t n = strlen(name);
    const char* p = t->attrs;
    while (p < t->attrs_end) {
        while (p < t->attrs_end && strchr(" \t\r\n", *p)) ++p;
        const char* k = p;
        while (p < t->attrs_end && name_char(*p)) ++p;
        const char* colon = k;
        for (const char* c = k; c < p; ++c) if (*c == ':') colon = c + 1;
        const size_t kn = (size_t)(p - colon);
        while (p < t->attrs_end && strchr(" \t\r\n", *p)) ++p;
        if (p >= t->attrs_end || *p != '=') { if (p == k) ++p; continue; }
        ++p;
        while (p < t->attrs_end && strchr(" \t\r\n", *p)) ++p;
        if (p >= t->attrs_end) break;
        const char q = *p;
        const char* v = p;
        const char* e;
        if (q == '"' || q == '\'') {
            v = p + 1;
            e = memchr(v, q, (size_t)(t->attrs_end - v));
            if (!e) e = t->attrs_end;
            p = e < t->attrs_end ? e + 1 : e;
        } else {
            e = v;
            while (e < t->attrs_end && !strchr(" \t\r\n", *e)) ++e;
            p = e;
        }
        if (kn == n && !strncasecmp(colon, name, n)) {
            out[0] = 0;
            append_text(out, cap, v, e, false);
            trim(out);
            return true;
        }
    }
    return false;
}

/* ---- 地址 / Addresses ---- */

static size_t scheme_len(const char* s) {
    size_t i = 0;
    while ((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= 'A' && s[i] <= 'Z') || (i && ((s[i] >= '0' && s[i] <= '9') ||
           s[i] == '+' || s[i] == '-' || s[i] == '.')))
        ++i;
    return i && s[i] == ':' ? i : 0;
}

// 去掉路径里的 . 和 ..（path 从第一个 / 开始，到 ? 或 # 前）。/ Remove . and .. from a path (from its first / up to
// any ? or #).
static void normalize(char* path) {
    char* tail = path + strcspn(path, "?#");
    char rest[OPDS_URL_MAX];
    snprintf(rest, sizeof(rest), "%s", tail);
    *tail = 0;
    char out[OPDS_URL_MAX];
    size_t n = 0;
    for (const char* p = path; *p;) {
        const char* seg = p + 1;   // p 指向 / / p points at /
        const char* e = strchr(seg, '/');
        const size_t len = e ? (size_t)(e - seg) : strlen(seg);
        if (len == 1 && seg[0] == '.') {
            if (!e && n + 1 < sizeof(out)) out[n++] = '/';
        } else if (len == 2 && seg[0] == '.' && seg[1] == '.') {
            while (n && out[n - 1] != '/') --n;
            if (n) --n;
            while (n && out[n - 1] != '/') --n;
            if (!n || !e) { if (n + 1 < sizeof(out) && (!n || out[n - 1] != '/')) out[n++] = '/'; }
        } else if (n + len + 1 < sizeof(out)) {
            if (!n || out[n - 1] != '/') out[n++] = '/';
            memcpy(out + n, seg, len);
            n += len;
            if (e && n + 1 < sizeof(out)) out[n++] = '/';
        }
        if (!e) break;
        p = e;
        if (!e[1]) break;
    }
    if (!n) out[n++] = '/';
    out[n] = 0;
    // 规整后不会变长。/ Tidying never makes it longer.
    const size_t rl = strlen(rest);
    if (n + rl >= OPDS_URL_MAX) return;
    memcpy(path, out, n);
    memcpy(path + n, rest, rl + 1);
}

bool opds_resolve(const char* base, const char* ref, char* out, size_t cap) {
    if (!base || !ref || !out || cap < 2) return false;
    char buf[OPDS_URL_MAX];
    if (scheme_len(ref)) {
        if (snprintf(out, cap, "%s", ref) >= (int)cap) return false;
        return true;
    }
    const size_t sl = scheme_len(base);
    if (!sl || strncmp(base + sl, "://", 3)) return false;
    const char* host = base + sl + 3;
    const char* path = host + strcspn(host, "/?#");
    const size_t origin = (size_t)(path - base);
    int n;
    if (ref[0] == '/' && ref[1] == '/') n = snprintf(buf, sizeof(buf), "%.*s%s", (int)sl + 1, base, ref);
    else if (ref[0] == '/') n = snprintf(buf, sizeof(buf), "%.*s%s", (int)origin, base, ref);
    else if (ref[0] == '?') n = snprintf(buf, sizeof(buf), "%.*s%s", (int)(origin + strcspn(path, "?#")), base, ref);
    else if (ref[0] == '#') n = snprintf(buf, sizeof(buf), "%.*s%s", (int)(origin + strcspn(path, "#")), base, ref);
    else if (!ref[0]) n = snprintf(buf, sizeof(buf), "%.*s", (int)(origin + strcspn(path, "#")), base);
    else {
        // 相对路径：接在基地址最后一个 / 后面。/ Relative path: after the base's last /.
        const size_t plen = strcspn(path, "?#");
        size_t dir = plen;
        while (dir && path[dir - 1] != '/') --dir;
        if (!dir) n = snprintf(buf, sizeof(buf), "%.*s/%s", (int)origin, base, ref);
        else n = snprintf(buf, sizeof(buf), "%.*s%s", (int)(origin + dir), base, ref);
    }
    if (n < 0 || n >= (int)sizeof(buf)) return false;
    // 路径部分规整一下。/ Tidy the path part.
    char* p = buf + scheme_len(buf) + 3;
    p += strcspn(p, "/?#");
    if (*p == '/') normalize(p);
    return snprintf(out, cap, "%s", buf) < (int)cap;
}

bool opds_search_url(const char* tmpl, const char* terms, char* out, size_t cap) {
    if (!tmpl || !terms || !out || !cap) return false;
    size_t n = 0;
    bool placed = false;
    for (const char* p = tmpl; *p;) {
        if (*p == '{') {
            const char* e = strchr(p, '}');
            if (!e) return false;
            const size_t len = (size_t)(e - p - 1);
            const bool st = (len == 11 || len == 12) && !strncmp(p + 1, "searchTerms", 11);
            if (st) {
                for (const unsigned char* t = (const unsigned char*)terms; *t; ++t) {
                    const bool keep = (*t >= 'A' && *t <= 'Z') || (*t >= 'a' && *t <= 'z') || (*t >= '0' && *t <= '9') ||
                                      strchr("-._~", *t);
                    if (n + 4 >= cap) return false;
                    if (keep) out[n++] = (char)*t;
                    else n += (size_t)snprintf(out + n, cap - n, "%%%02X", *t);
                }
                placed = true;
            }
            p = e + 1;
            continue;
        }
        if (n + 1 >= cap) return false;
        out[n++] = *p++;
    }
    out[n] = 0;
    return placed;
}

/* ---- 目录 / Catalogs ---- */

static uint8_t acq_format(const char* type) {
    if (!strncasecmp(type, "application/epub+zip", 20) || !strncasecmp(type, "application/kepub+zip", 21))
        return OPDS_FMT_EPUB;
    if (!strncasecmp(type, "text/plain", 10)) return OPDS_FMT_TXT;
    if (!strncasecmp(type, "application/x-mobipocket-ebook", 30)) return OPDS_FMT_MOBI;
    if (!strncasecmp(type, "application/x-mobi8-ebook", 25) || !strncasecmp(type, "application/vnd.amazon.mobi8-ebook", 34))
        return OPDS_FMT_AZW3;
    if (!strncasecmp(type, "application/vnd.comicbook+zip", 29) || !strncasecmp(type, "application/x-cbz", 17))
        return OPDS_FMT_CBZ;
    return 0;
}

const char* opds_fmt_name(uint8_t fmt) {
    return fmt == OPDS_FMT_TXT ? "TXT" : fmt == OPDS_FMT_AZW3 ? "AZW3" : fmt == OPDS_FMT_MOBI ? "MOBI" :
           fmt == OPDS_FMT_CBZ ? "CBZ" : "EPUB";
}

const char* opds_fmt_ext(uint8_t fmt) {
    return fmt == OPDS_FMT_TXT ? ".txt" : fmt == OPDS_FMT_AZW3 ? ".azw3" : fmt == OPDS_FMT_MOBI ? ".mobi" :
           fmt == OPDS_FMT_CBZ ? ".cbz" : ".epub";
}

static bool copy_trimmed(const char* p, size_t n, char* out, size_t cap) {
    while (n && (*p == ' ' || *p == '\t')) { ++p; --n; }
    while (n && (p[n - 1] == ' ' || p[n - 1] == '\t' || p[n - 1] == '-' || p[n - 1] == ':')) --n;
    if (!n || n >= cap) return false;
    memcpy(out, p, n);
    out[n] = 0;
    return true;
}

bool opds_comic_series(const char* entry, const char* feed, char* out, size_t cap) {
    if (!entry || !out || !cap) return false;
    out[0] = 0;
    // 条目标题以目录标题开头，后面跟着空格或就此结束。/ The entry title starts with the catalog title, followed by a
    // blank or nothing.
    const size_t fn = feed ? strlen(feed) : 0;
    if (fn && !strncmp(entry, feed, fn) && (entry[fn] == ' ' || entry[fn] == '\t' || !entry[fn]))
        return copy_trimmed(feed, fn, out, cap);
    // “X 第12话”：找最后一个“第”，后面是数字再接话、話、卷、回、集。/ "X 第12话": the last 第 followed by digits and
    // then 话, 話, 卷, 回 or 集.
    static const char di[] = "\xe7\xac\xac";   // 第
    static const char* const units[] = {"\xe8\xaf\x9d", "\xe8\xa9\xb1", "\xe5\x8d\xb7", "\xe5\x9b\x9e", "\xe9\x9b\x86"};
    const char* hit = NULL;
    for (const char* p = strstr(entry, di); p; p = strstr(p + 3, di)) hit = p;
    if (!hit || hit == entry) return false;
    const char* q = hit + 3;
    if (*q < '0' || *q > '9') return false;
    while (*q >= '0' && *q <= '9') ++q;
    for (size_t i = 0; i < sizeof(units) / sizeof(units[0]); ++i)
        if (!strncmp(q, units[i], 3)) return copy_trimmed(entry, (size_t)(hit - entry), out, cap);
    return false;
}

// 下载格式的先后：EPUB、AZW3、MOBI、TXT。/ Download format order: EPUB, AZW3, MOBI, TXT.
static int fmt_rank(uint8_t fmt) {
    return fmt == OPDS_FMT_EPUB ? 0 : fmt == OPDS_FMT_AZW3 ? 1 : fmt == OPDS_FMT_MOBI ? 2 : fmt == OPDS_FMT_TXT ? 3 : 4;
}

static bool acquisition_rel(const char* rel) {
    return !strcmp(rel, "http://opds-spec.org/acquisition") ||
           !strcmp(rel, "http://opds-spec.org/acquisition/open-access");
}

static bool atom_type(const char* type) {
    return strstr(type, "application/atom+xml") != NULL || strstr(type, "opds-catalog") != NULL;
}

// 收集文字的目标。/ Where text goes.
typedef enum { CAP_NONE, CAP_FEED_TITLE, CAP_TITLE, CAP_AUTHOR, CAP_SUMMARY } cap_t;

esp_err_t opds_parse(const char* xml, size_t len, const char* base, opds_feed_t* out) {
    if (!xml || !base || !out) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    out->entries = heap_caps_calloc(OPDS_ENTRY_MAX, sizeof(opds_entry_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!out->entries) return ESP_ERR_NO_MEM;
    scan_t s = {xml, xml + len};
    tag_t t;
    const char *text, *text_end;
    bool raw;
    bool feed = false, in_entry = false, in_author = false, html = false, skip = false;
    int depth = 0, cap_depth = -1;
    cap_t cap = CAP_NONE;
    opds_entry_t* e = NULL;
    char* value = heap_caps_malloc(OPDS_URL_MAX * 3, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!value) { opds_feed_free(out); return ESP_ERR_NO_MEM; }
    char* rel = value + OPDS_URL_MAX;
    char* type = value + 2 * OPDS_URL_MAX;
    for (tok_t k; (k = next_tok(&s, &t, &text, &text_end, &raw)) != TOK_END;) {
        if (k == TOK_TEXT) {
            if (cap == CAP_NONE) continue;
            char* dst = cap == CAP_FEED_TITLE ? out->title : !e ? NULL : cap == CAP_TITLE ? e->title :
                        cap == CAP_AUTHOR ? e->author : e->summary;
            size_t dcap = cap == CAP_FEED_TITLE ? sizeof(out->title) : cap == CAP_TITLE ? sizeof(e->title) :
                          cap == CAP_AUTHOR ? sizeof(e->author) : sizeof(e->summary);
            if (dst) append_text(dst, dcap, text, text_end, raw);
            continue;
        }
        if (t.close) {
            depth--;
            if (cap != CAP_NONE && depth == cap_depth) {
                if (cap == CAP_SUMMARY && e) { if (html) strip_tags(e->summary, sizeof(e->summary)); else trim(e->summary); }
                else if (cap == CAP_FEED_TITLE) trim(out->title);
                else if (e) trim(cap == CAP_TITLE ? e->title : e->author);
                cap = CAP_NONE;
                cap_depth = -1;
            }
            if (is(&t, "author")) in_author = false;
            if (is(&t, "entry") && in_entry) {
                in_entry = false;
                if (e && !skip && (e->acq_count || e->nav[0])) out->count++;
                e = NULL;
            }
            continue;
        }
        const int my_depth = depth;
        if (!t.empty) depth++;
        if (is(&t, "feed")) { feed = true; continue; }
        if (!feed) continue;
        if (cap == CAP_SUMMARY) continue;   // xhtml 简介里的子标签只要文字 / Only text from xhtml summary children
        if (is(&t, "entry") && !t.empty) {
            in_entry = true;
            skip = out->count >= OPDS_ENTRY_MAX;
            if (skip) { out->truncated = true; e = NULL; continue; }
            e = &out->entries[out->count];
            memset(e, 0, sizeof(*e));
            continue;
        }
        if (is(&t, "author") && !t.empty) { in_author = true; continue; }
        if (!t.empty && is(&t, "title")) {
            cap = in_entry ? CAP_TITLE : my_depth == 1 ? CAP_FEED_TITLE : CAP_NONE;
            if (cap != CAP_NONE) cap_depth = my_depth;
            continue;
        }
        if (!t.empty && in_entry && in_author && is(&t, "name")) { cap = CAP_AUTHOR; cap_depth = my_depth; continue; }
        if (!t.empty && in_entry && (is(&t, "summary") || is(&t, "content")) && e && !e->summary[0]) {
            html = attr(&t, "type", type, OPDS_URL_MAX) && (strstr(type, "html") != NULL);
            cap = CAP_SUMMARY;
            cap_depth = my_depth;
            continue;
        }
        if (!is(&t, "link")) continue;
        if (!attr(&t, "href", value, OPDS_URL_MAX)) continue;
        if (!attr(&t, "rel", rel, OPDS_URL_MAX)) rel[0] = 0;
        if (!attr(&t, "type", type, OPDS_URL_MAX)) type[0] = 0;
        char abs[OPDS_URL_MAX];
        if (!opds_resolve(base, value, abs, sizeof(abs))) continue;
        if (in_entry) {
            if (!e) continue;
            const uint8_t fmt = acq_format(type);
            if (acquisition_rel(rel)) {
                if (fmt && e->acq_count < OPDS_ACQ_MAX) {
                    bool dup = false;
                    for (int i = 0; i < e->acq_count; ++i) dup |= e->acq[i].fmt == fmt;
                    if (!dup) {
                        snprintf(e->acq[e->acq_count].href, OPDS_URL_MAX, "%s", abs);
                        e->acq[e->acq_count++].fmt = fmt;
                    }
                }
            } else if (atom_type(type) && strncmp(rel, "http://opds-spec.org/", 21) && strcmp(rel, "alternate") &&
                       !e->nav[0]) {
                snprintf(e->nav, OPDS_URL_MAX, "%s", abs);
            }
        } else if (!strcmp(rel, "next") && !out->next[0]) {
            snprintf(out->next, OPDS_URL_MAX, "%s", abs);
        } else if (!strcmp(rel, "search")) {
            const bool tmpl = strstr(abs, "{searchTerms") != NULL;
            // 模板优先于描述文件。/ A template wins over a description.
            if (tmpl && (atom_type(type) || !type[0])) { snprintf(out->search, OPDS_URL_MAX, "%s", abs); out->search_template = true; }
            else if (!out->search_template && strstr(type, "opensearchdescription")) snprintf(out->search, OPDS_URL_MAX, "%s", abs);
        }
    }
    heap_caps_free(value);
    if (!feed) { opds_feed_free(out); return ESP_ERR_INVALID_RESPONSE; }
    // 书有下载时就不当子目录。/ A book with downloads is not a sub-catalog.
    for (int i = 0; i < out->count; ++i) if (out->entries[i].acq_count) out->entries[i].nav[0] = 0;
    // 好用的格式排前面，详情页的两个按钮就是最好的两种。/ Better formats first, so the detail page's two buttons are
    // the best two.
    for (int i = 0; i < out->count; ++i) {
        opds_entry_t* x = &out->entries[i];
        for (int a = 1; a < x->acq_count; ++a)
            for (int b = a; b > 0 && fmt_rank(x->acq[b].fmt) < fmt_rank(x->acq[b - 1].fmt); --b) {
                const opds_acq_t t = x->acq[b];
                x->acq[b] = x->acq[b - 1];
                x->acq[b - 1] = t;
            }
    }
    for (int i = 0; i < out->count; ++i) if (!out->entries[i].title[0]) snprintf(out->entries[i].title, sizeof(out->entries[i].title), "?");
    return ESP_OK;
}

void opds_feed_free(opds_feed_t* feed) {
    if (!feed) return;
    heap_caps_free(feed->entries);
    feed->entries = NULL;
    feed->count = 0;
}

bool opds_search_template(const char* xml, size_t len, const char* base, char* out, size_t cap) {
    scan_t s = {xml, xml + len};
    tag_t t;
    const char *text, *text_end;
    bool raw;
    char type[96], tmpl[OPDS_URL_MAX];
    bool found = false;
    for (tok_t k; (k = next_tok(&s, &t, &text, &text_end, &raw)) != TOK_END;) {
        if (k != TOK_TAG || t.close || !is(&t, "Url")) continue;
        if (!attr(&t, "template", tmpl, sizeof(tmpl))) continue;
        if (!attr(&t, "type", type, sizeof(type))) type[0] = 0;
        // Atom 的最好，其次没写类型的。/ Atom is best, an untyped one next.
        const bool atom = atom_type(type);
        if (!atom && (found || type[0])) continue;
        if (!opds_resolve(base, tmpl, out, cap)) continue;
        found = true;
        if (atom) return true;
    }
    return found;
}

/* ---- 书源列表 / Source list ---- */

static bool clean_field(const char* s) {
    for (; *s; ++s) if (*s == '\t' || *s == '\n' || *s == '\r') return false;
    return true;
}

bool opds_source_valid(const opds_source_t* s) {
    if (!s || !s->name[0] || !s->url[0]) return false;
    if (strncasecmp(s->url, "http://", 7) && strncasecmp(s->url, "https://", 8)) return false;
    return clean_field(s->name) && clean_field(s->url) && clean_field(s->user) && clean_field(s->pass);
}

size_t opds_sources_encode(const opds_source_t* list, int count, char* out, size_t cap) {
    size_t n = 0;
    for (int i = 0; i < count; ++i) {
        if (!opds_source_valid(&list[i])) continue;
        const int k = snprintf(out + n, cap - n, "%s\t%s\t%s\t%s\n", list[i].name, list[i].url, list[i].user, list[i].pass);
        if (k < 0 || (size_t)k >= cap - n) return 0;
        n += (size_t)k;
    }
    if (n < cap) out[n] = 0;
    return n;
}

static void field(const char** p, const char* end, char* out, size_t cap) {
    const char* e = *p;
    while (e < end && *e != '\t' && *e != '\n') ++e;
    const size_t len = (size_t)(e - *p) < cap - 1 ? (size_t)(e - *p) : cap - 1;
    memcpy(out, *p, len);
    out[len] = 0;
    *p = e < end && *e == '\t' ? e + 1 : e;
}

int opds_sources_decode(const char* text, size_t len, opds_source_t* out, int max) {
    int n = 0;
    const char* end = text + len;
    for (const char* p = text; p < end && n < max;) {
        const char* line_end = memchr(p, '\n', (size_t)(end - p));
        if (!line_end) line_end = end;
        opds_source_t s;
        memset(&s, 0, sizeof(s));
        const char* q = p;
        field(&q, line_end, s.name, sizeof(s.name));
        field(&q, line_end, s.url, sizeof(s.url));
        field(&q, line_end, s.user, sizeof(s.user));
        field(&q, line_end, s.pass, sizeof(s.pass));
        if (opds_source_valid(&s)) out[n++] = s;
        p = line_end + 1;
    }
    return n;
}
