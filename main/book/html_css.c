/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：样式表子集的解析与匹配。规则存在 PSRAM，按（优先级，出现顺序）排好，匹配时从低到高叠加。
 * English: Parsing and matching for the style sheet subset. Rules live in PSRAM sorted by (specificity, order) and
 * are layered from low to high when matching.
 *
 * 冻结：只认头文件列出的属性；值看不懂就当没写；规则数有上限，超出的丢掉。
 * Frozen: only the properties the header lists; a value that cannot be read counts as absent; rules beyond the cap are
 * dropped.
 */
#include "html_css.h"
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "html_text.h"

#define PSRAM_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define RULES_MAX 2048u
#define COMPOUNDS_MAX 4

typedef struct {
    uint32_t tag, id, cls[2];
    uint8_t ncls;
    bool child;  // 和左边一个是子代关系（>），否则是后代 / Child (>) of the compound on its left, else descendant
} compound_t;

typedef struct {
    compound_t c[COMPOUNDS_MAX];
    uint8_t n;
    uint16_t spec;
    uint16_t order;
    css_decl_t decl;
} rule_t;

struct css_sheet {
    rule_t* rules;
    size_t count, cap;
    uint16_t next_order;
};

static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
static bool space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }
static bool ident_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
           (unsigned char)c >= 0x80;
}

uint32_t css_hash(const char* s, size_t n, bool fold) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; ++i) { h ^= (unsigned char)(fold ? lower(s[i]) : s[i]); h *= 16777619u; }
    return h ? h : 1;
}

size_t css_sheet_rules(const css_sheet_t* sheet) { return sheet ? sheet->count : 0; }

void css_sheet_free(css_sheet_t* sheet) {
    if (!sheet) return;
    free(sheet->rules);
    free(sheet);
}

/* ---- 值 / Values ---- */

// 读一个数字和单位；返回读到的单位长度，没数字返回 -1。/ Read a number and its unit; returns the unit length, -1
// without a number.
static int number(const char* s, size_t n, float* value, const char** unit) {
    size_t i = 0;
    bool neg = false;
    if (i < n && (s[i] == '-' || s[i] == '+')) neg = s[i++] == '-';
    float v = 0, scale = 0;
    bool digits = false;
    for (; i < n; ++i) {
        if (s[i] >= '0' && s[i] <= '9') {
            digits = true;
            if (scale) { v += (float)(s[i] - '0') * scale; scale /= 10; }
            else v = v * 10 + (float)(s[i] - '0');
        } else if (s[i] == '.' && !scale) scale = 0.1f;
        else break;
    }
    if (!digits) return -1;
    *value = neg ? -v : v;
    *unit = s + i;
    size_t u = i;
    while (u < n && (ident_char(s[u]) || s[u] == '%')) ++u;
    return (int)(u - i);
}

static bool unit_is(const char* unit, int len, const char* want) {
    if ((size_t)len != strlen(want)) return false;
    for (int i = 0; i < len; ++i) if (lower(unit[i]) != want[i]) return false;
    return true;
}

static int16_t clamp16(float v, int lo, int hi) {
    int x = (int)(v >= 0 ? v + 0.5f : v - 0.5f);
    return (int16_t)(x < lo ? lo : x > hi ? hi : x);
}

// 长度换成 em 的十分之一；% 和看不懂的单位返回 false。/ A length in tenths of an em; % and unknown units return false.
static bool length(const char* s, size_t n, int16_t* out) {
    float v; const char* unit;
    int u = number(s, n, &v, &unit);
    if (u < 0) return n >= 4 && unit_is(s, 4, "auto") ? (*out = 0, true) : false;
    float tenths;
    if (u == 0) { if (v != 0) return false; tenths = 0; }
    else if (unit_is(unit, u, "em") || unit_is(unit, u, "rem")) tenths = v * 10;
    else if (unit_is(unit, u, "px")) tenths = v * 10 / 16;
    else if (unit_is(unit, u, "pt")) tenths = v * 10 / 12;
    else if (unit_is(unit, u, "ex")) tenths = v * 5;
    else if (unit_is(unit, u, "ch")) tenths = v * 5;
    else return false;
    *out = clamp16(tenths, -200, 400);
    return true;
}

static bool keyword(const char* s, size_t n, const char* want) { return unit_is(s, (int)n, want); }

static bool font_size(const char* s, size_t n, uint16_t* pct) {
    static const struct { const char* name; uint16_t pct; } names[] = {
        {"xx-small", 60}, {"x-small", 75}, {"small", 89}, {"medium", 100}, {"large", 120},
        {"x-large", 150}, {"xx-large", 200}, {"smaller", 83}, {"larger", 120},
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
        if (keyword(s, n, names[i].name)) { *pct = names[i].pct; return true; }
    float v; const char* unit;
    int u = number(s, n, &v, &unit);
    if (u <= 0) return false;
    float p;
    if (unit_is(unit, u, "%")) p = v;
    else if (unit_is(unit, u, "em") || unit_is(unit, u, "rem")) p = v * 100;
    else if (unit_is(unit, u, "px")) p = v * 100 / 16;
    else if (unit_is(unit, u, "pt")) p = v * 100 / 12;
    else return false;
    *pct = (uint16_t)clamp16(p, 30, 300);
    return true;
}

/* ---- 声明 / Declarations ---- */

static void declaration(const char* name, size_t nn, const char* v, size_t vn, css_decl_t* d) {
    // 去掉 !important 和首尾空白。/ Drop !important and surrounding blanks.
    for (size_t i = 0; i < vn; ++i) if (v[i] == '!') { vn = i; break; }
    while (vn && space(v[vn - 1])) --vn;
    while (vn && space(*v)) { ++v; --vn; }
    if (!vn) return;
#define IS(x) keyword(name, nn, x)
#define VAL(x) keyword(v, vn, x)
    if (IS("font-size")) {
        if (font_size(v, vn, &d->size)) d->set |= CSS_SIZE;
    } else if (IS("font-weight")) {
        float w; const char* unit;
        if (VAL("bold") || VAL("bolder")) d->bold = true;
        else if (VAL("normal") || VAL("lighter")) d->bold = false;
        else if (number(v, vn, &w, &unit) == 0) d->bold = w >= 600;
        else return;
        d->set |= CSS_WEIGHT;
    } else if (IS("font-style")) {
        if (VAL("italic") || VAL("oblique")) d->italic = true;
        else if (VAL("normal")) d->italic = false;
        else return;
        d->set |= CSS_STYLE;
    } else if (IS("font")) {
        // 简写只取粗细和斜体关键字。/ From the shorthand take only weight and style keywords.
        for (size_t i = 0; i < vn;) {
            while (i < vn && space(v[i])) ++i;
            size_t s = i;
            while (i < vn && !space(v[i])) ++i;
            if (keyword(v + s, i - s, "bold")) { d->bold = true; d->set |= CSS_WEIGHT; }
            if (keyword(v + s, i - s, "italic")) { d->italic = true; d->set |= CSS_STYLE; }
        }
    } else if (IS("text-align")) {
        if (VAL("left") || VAL("start")) d->align = HTML_ALIGN_LEFT;
        else if (VAL("center")) d->align = HTML_ALIGN_CENTER;
        else if (VAL("right") || VAL("end")) d->align = HTML_ALIGN_RIGHT;
        else if (VAL("justify")) d->align = HTML_ALIGN_JUSTIFY;
        else return;
        d->set |= CSS_ALIGN;
    } else if (IS("text-indent")) {
        if (length(v, vn, &d->indent)) d->set |= CSS_INDENT;
    } else if (IS("margin-top")) {
        if (length(v, vn, &d->mt)) d->set |= CSS_MT;
    } else if (IS("margin-bottom")) {
        if (length(v, vn, &d->mb)) d->set |= CSS_MB;
    } else if (IS("margin-left") || IS("padding-left") || IS("margin-inline-start")) {
        int16_t x;
        if (!length(v, vn, &x)) return;
        // 内边距和外边距加在一起；后声明的同名属性覆盖，这里不细分。/ Padding and margin add up; later declarations of
        // the same property are not told apart here.
        d->ml = (d->set & CSS_ML) && IS("padding-left") ? (int16_t)(d->ml + x) : x;
        d->set |= CSS_ML;
    } else if (IS("margin")) {
        // 1 到 4 个值：上 右 下 左。/ One to four values: top right bottom left.
        int16_t vals[4]; int count = 0;
        for (size_t i = 0; i < vn && count < 4;) {
            while (i < vn && space(v[i])) ++i;
            size_t s = i;
            while (i < vn && !space(v[i])) ++i;
            if (i > s && !length(v + s, i - s, &vals[count++])) return;
        }
        if (!count) return;
        d->mt = vals[0];
        d->mb = vals[count >= 3 ? 2 : 0];
        d->ml = vals[count == 4 ? 3 : count >= 2 ? 1 : 0];
        d->set |= CSS_MT | CSS_MB | CSS_ML;
    } else if (IS("display")) {
        if (VAL("none")) d->display = CSS_DISPLAY_NONE;
        else if (VAL("block") || VAL("list-item") || VAL("table") || VAL("table-row") || VAL("flex")) d->display = CSS_DISPLAY_BLOCK;
        else if (VAL("inline") || VAL("inline-block")) d->display = CSS_DISPLAY_INLINE;
        else return;
        d->set |= CSS_DISPLAY;
    } else if (IS("page-break-before") || IS("break-before")) {
        d->page_break = VAL("always") || VAL("page") || VAL("left") || VAL("right") || VAL("recto") || VAL("verso");
        d->set |= CSS_BREAK;
    } else if (IS("vertical-align")) {
        if (VAL("super") || VAL("text-top") || VAL("top")) d->valign = CSS_VALIGN_SUPER;
        else if (VAL("sub") || VAL("text-bottom") || VAL("bottom")) d->valign = CSS_VALIGN_SUB;
        else if (VAL("baseline") || VAL("middle")) d->valign = CSS_VALIGN_BASE;
        else return;
        d->set |= CSS_VALIGN;
    } else if (IS("float")) {
        if (VAL("left")) d->floating = CSS_FLOAT_LEFT;
        else if (VAL("right")) d->floating = CSS_FLOAT_RIGHT;
        else if (VAL("none")) d->floating = CSS_FLOAT_NONE;
        else return;
        d->set |= CSS_FLOAT;
    } else if (IS("width") || IS("height")) {
        const bool w = IS("width");
        float pct; const char* unit;
        int16_t x;
        int u = number(v, vn, &pct, &unit);
        if (w && u > 0 && unit_is(unit, u, "%")) x = (int16_t)-clamp16(pct, 1, 100);
        else if (!length(v, vn, &x) || x <= 0) return;
        if (w) { d->width = x; d->set |= CSS_WIDTH; }
        else { d->height = x; d->set |= CSS_HEIGHT; }
    } else if (IS("white-space")) {
        d->pre = VAL("pre") || VAL("pre-wrap") || VAL("break-spaces");
        d->set |= CSS_PRE;
    }
#undef IS
#undef VAL
}

void css_parse_inline(const char* s, size_t n, css_decl_t* out) {
    size_t i = 0;
    while (i < n) {
        while (i < n && (space(s[i]) || s[i] == ';')) ++i;
        size_t name = i;
        while (i < n && s[i] != ':' && s[i] != ';') ++i;
        if (i >= n || s[i] != ':') { while (i < n && s[i] != ';') ++i; continue; }
        size_t name_end = i++;
        while (name_end > name && space(s[name_end - 1])) --name_end;
        size_t value = i;
        char quote = 0;
        for (; i < n; ++i) {
            if (quote) { if (s[i] == quote) quote = 0; }
            else if (s[i] == '"' || s[i] == '\'') quote = s[i];
            else if (s[i] == ';') break;
        }
        declaration(s + name, name_end - name, s + value, i - value, out);
    }
}

void css_merge(css_decl_t* dst, const css_decl_t* src) {
    const uint16_t s = src->set;
    if (s & CSS_SIZE) dst->size = src->size;   // 层叠里后来的覆盖；乘父字号在继承时做 / Later wins; parent scaling happens on inheritance
    if (s & CSS_WEIGHT) dst->bold = src->bold;
    if (s & CSS_STYLE) dst->italic = src->italic;
    if (s & CSS_ALIGN) dst->align = src->align;
    if (s & CSS_INDENT) dst->indent = src->indent;
    if (s & CSS_MT) dst->mt = src->mt;
    if (s & CSS_MB) dst->mb = src->mb;
    if (s & CSS_ML) dst->ml = src->ml;
    if (s & CSS_DISPLAY) dst->display = src->display;
    if (s & CSS_BREAK) dst->page_break = src->page_break;
    if (s & CSS_VALIGN) dst->valign = src->valign;
    if (s & CSS_PRE) dst->pre = src->pre;
    if (s & CSS_FLOAT) dst->floating = src->floating;
    if (s & CSS_WIDTH) dst->width = src->width;
    if (s & CSS_HEIGHT) dst->height = src->height;
    dst->set |= s;
}

/* ---- 选择器 / Selectors ---- */

// 解析一个选择器（逗号之间那段）；不支持的写法返回 false。/ Parse one selector (between commas); unsupported forms
// return false.
static bool selector(const char* s, size_t n, rule_t* r) {
    memset(r->c, 0, sizeof(r->c));
    r->n = 0;
    r->spec = 0;
    size_t i = 0;
    bool pending_child = false;
    while (i < n) {
        bool gap = false;
        while (i < n && space(s[i])) { ++i; gap = true; }
        if (i >= n) break;
        if (s[i] == '>') { pending_child = true; ++i; continue; }
        if (s[i] == '+' || s[i] == '~' || s[i] == '[' || s[i] == ':' || s[i] == '|') return false;
        (void)gap;
        if (r->n == COMPOUNDS_MAX) return false;
        compound_t* c = &r->c[r->n];
        c->child = pending_child && r->n > 0;
        pending_child = false;
        bool any = false;
        while (i < n && !space(s[i]) && s[i] != '>') {
            if (s[i] == '*') { ++i; any = true; continue; }
            char kind = 0;
            if (s[i] == '.' || s[i] == '#') kind = s[i++];
            else if (!ident_char(s[i])) return false;
            size_t start = i;
            while (i < n && ident_char(s[i])) ++i;
            if (i == start) return false;
            if (!kind) { if (c->tag) return false; c->tag = css_hash(s + start, i - start, true); r->spec += 1; }
            else if (kind == '#') { c->id = css_hash(s + start, i - start, false); r->spec += 100; }
            else { if (c->ncls == 2) return false; c->cls[c->ncls++] = css_hash(s + start, i - start, false); r->spec += 10; }
            any = true;
        }
        if (!any) return false;
        r->n++;
    }
    return r->n > 0 && !pending_child;
}

static bool compound_match(const compound_t* c, const css_elem_t* e) {
    if (c->tag && c->tag != e->tag) return false;
    if (c->id && c->id != e->id) return false;
    for (uint8_t k = 0; k < c->ncls; ++k) {
        bool found = false;
        for (uint8_t j = 0; j < e->ncls && !found; ++j) found = e->cls[j] == c->cls[k];
        if (!found) return false;
    }
    return true;
}

static bool rule_match(const rule_t* r, const css_elem_t* chain, size_t depth) {
    if (!depth || !compound_match(&r->c[r->n - 1], &chain[depth - 1])) return false;
    size_t pos = depth - 1;
    for (int k = r->n - 2; k >= 0; --k) {
        const bool child = r->c[k + 1].child;
        if (child) {
            if (!pos || !compound_match(&r->c[k], &chain[pos - 1])) return false;
            --pos;
        } else {
            size_t p = pos;
            while (p && !compound_match(&r->c[k], &chain[p - 1])) --p;
            if (!p) return false;
            pos = p - 1;
        }
    }
    return true;
}

void css_match(const css_sheet_t* sheet, const css_elem_t* chain, size_t depth, css_decl_t* out) {
    if (!sheet) return;
    for (size_t i = 0; i < sheet->count; ++i)
        if (rule_match(&sheet->rules[i], chain, depth)) css_merge(out, &sheet->rules[i].decl);
}

/* ---- 样式表 / Style sheets ---- */

static bool rule_before(const rule_t* a, const rule_t* b) {
    return a->spec != b->spec ? a->spec < b->spec : a->order < b->order;
}

static esp_err_t push_rule(css_sheet_t* sheet, const rule_t* rule) {
    if (sheet->count == RULES_MAX) return ESP_OK;
    if (sheet->count == sheet->cap) {
        size_t cap = sheet->cap ? sheet->cap * 2 : 32;
        rule_t* rules = heap_caps_realloc(sheet->rules, cap * sizeof(*rules), PSRAM_CAPS);
        if (!rules) return ESP_ERR_NO_MEM;
        sheet->rules = rules;
        sheet->cap = cap;
    }
    // 插入排序保持（优先级，顺序）有序。/ Insertion keeps (specificity, order) sorted.
    size_t at = sheet->count;
    while (at && rule_before(rule, &sheet->rules[at - 1])) --at;
    memmove(&sheet->rules[at + 1], &sheet->rules[at], (sheet->count - at) * sizeof(*rule));
    sheet->rules[at] = *rule;
    sheet->count++;
    return ESP_OK;
}

// 跳过一个配平的 {} 块；s[i] 是 '{'。/ Skip a balanced {} block starting at s[i] == '{'.
static size_t skip_block(const char* s, size_t n, size_t i) {
    int depth = 0;
    for (; i < n; ++i) {
        if (s[i] == '{') depth++;
        else if (s[i] == '}' && --depth == 0) return i + 1;
    }
    return n;
}

esp_err_t css_sheet_add(css_sheet_t** sheet_out, const char* css, size_t n) {
    if (!sheet_out || (!css && n)) return ESP_ERR_INVALID_ARG;
    if (!*sheet_out) {
        css_sheet_t* sheet = heap_caps_realloc(NULL, sizeof(*sheet), PSRAM_CAPS);
        if (!sheet) return ESP_ERR_NO_MEM;
        memset(sheet, 0, sizeof(*sheet));
        *sheet_out = sheet;
    }
    css_sheet_t* sheet = *sheet_out;
    // 先去掉注释，放进临时副本。/ Strip comments into a scratch copy first.
    char* text = heap_caps_realloc(NULL, n + 1, PSRAM_CAPS);
    if (!text) return ESP_ERR_NO_MEM;
    size_t len = 0;
    for (size_t i = 0; i < n;) {
        if (i + 1 < n && css[i] == '/' && css[i + 1] == '*') {
            i += 2;
            while (i + 1 < n && !(css[i] == '*' && css[i + 1] == '/')) ++i;
            i = i + 1 < n ? i + 2 : n;
            text[len++] = ' ';
        } else text[len++] = css[i++];
    }
    esp_err_t err = ESP_OK;
    for (size_t i = 0; i < len && err == ESP_OK;) {
        while (i < len && (space(text[i]) || text[i] == '}' || text[i] == ';')) ++i;
        if (i >= len) break;
        if (text[i] == '@') {
            // @ 规则：有块就跳过整个块，没有就跳到分号。/ @-rules: skip the whole block, or up to the semicolon.
            size_t j = i;
            while (j < len && text[j] != '{' && text[j] != ';') ++j;
            i = j < len && text[j] == '{' ? skip_block(text, len, j) : j + 1;
            continue;
        }
        size_t sel = i;
        while (i < len && text[i] != '{') ++i;
        if (i >= len) break;
        size_t sel_end = i;
        size_t body = i + 1;
        size_t end = skip_block(text, len, i);
        size_t body_end = end > body ? end - 1 : body;
        i = end;
        css_decl_t decl = {0};
        css_parse_inline(text + body, body_end - body, &decl);
        if (!decl.set) continue;
        const uint16_t order = sheet->next_order++;
        for (size_t s = sel; s < sel_end;) {
            size_t e = s;
            while (e < sel_end && text[e] != ',') ++e;
            rule_t rule;
            if (selector(text + s, e - s, &rule)) {
                rule.order = order;
                rule.decl = decl;
                err = push_rule(sheet, &rule);
                if (err != ESP_OK) break;
            }
            s = e + 1;
        }
    }
    free(text);
    return err;
}
