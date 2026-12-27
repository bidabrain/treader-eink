/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：单遍提取章节文字，折叠空白并保留非空块、标题和图片占位。
 * English: Extract chapter text in one pass, preserving nonempty blocks, headings and image placeholders.
 *
 * 冻结：不执行脚本、不加载资源；输出有界，失败释放全部临时分配。
 * Frozen: Never execute scripts or load resources; bound output and release temporary allocations on failure.
 * Treader 2.0 修订（P4b）：加一个元素栈，开元素时按浏览器默认样式、样式表、style 属性算出它的样式，块从栈顶取对齐、
 * 缩进、边距、列表符号，文字按栈顶的粗细、斜体、字号、上下标记成样式段；display:none 的内容不输出。外部样式表只经调用方
 * 的回调读取。/ Treader 2.0 revision (P4b): an element stack computes each element's style from browser defaults,
 * the style sheets and its style attribute when it opens; blocks take alignment, indent, margins and list markers
 * from the top of the stack and text is recorded as styled runs (weight, italic, size, super/subscript); content under
 * display:none is dropped. External style sheets are read only through the caller's callback.
 */
#include "html_text.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "html_css.h"
#include "tr_i18n.h"

#define PSRAM_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define STACK_MAX 32
#define SHEET_MAX_BYTES (512u * 1024u)

// 一个打开着的元素，样式已经算好（继承的和自己的）。/ An open element with its style computed (inherited and own).
typedef struct {
    uint32_t tag;
    bool block, hidden, pre;
    uint8_t level, align, flags, list_kind, floating;
    uint16_t size, counter;
    int16_t indent, ml, mb;
    uint32_t link;      // 所在链接的对象序号（从 1 起），0 是不在链接里 / The enclosing link's object number (from 1), 0 for none
    size_t blocks_at_open;
} elem_t;

typedef struct {
    html_text_t text;
    size_t text_cap, block_cap, start;
    bool active, space;
    blk_t cur;          // 正在写的块的属性 / Properties of the block being written
    bool plain;         // 写图片占位时不带样式 / Writing an image placeholder: no styling
    html_run_t* runs;
    size_t run_count, run_cap;
    bool run_open;      // 本块已有样式段 / This block already has a run
    uint16_t run_size;
    uint8_t run_flags;
    uint32_t run_link;
    uint16_t pending_top;
    bool pending_break, pending_rule;
    uint8_t pending_list;
    uint16_t pending_number;
    elem_t stack[STACK_MAX];
    css_elem_t chain[STACK_MAX];
    size_t depth;
    css_sheet_t* sheet;
    html_obj_t* objs;
    size_t obj_count, obj_cap;
    uint32_t obj_now;   // 下一个字是第几个对象（从 1 起），0 是普通字 / Object for the next character (from 1), 0 for text
    bool pending;       // 有一张图还不知道是行内还是单独成段 / An image not yet known to be inline or alone
    bool flushing;
    char* pending_src;
    int16_t pending_w, pending_h;
    html_css_loader_t loader;
    void* loader_ctx;
    html_anchor_t* anchors;   // 要找的锚点，可以没有 / Anchors to find, may be none
    size_t anchor_count;
} writer_t;

static const elem_t ROOT = {.size = 100};

static unsigned char lower(unsigned char c) {
    return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

static bool ascii_space(unsigned char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

static bool name_char(unsigned char c) {
    c = lower(c);
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == ':' || c == '-' || c == '_';
}

static bool name_equal(const char* name, const char* expected) {
    return strcmp(name, expected) == 0;
}

static const elem_t* top(const writer_t* w) { return w->depth ? &w->stack[w->depth - 1] : &ROOT; }

void html_text_free(html_text_t* text) {
    if (!text) return;
    free(text->utf8);
    html_blocks_free(text->blocks, text->count);
    *text = (html_text_t){0};
}

void html_blocks_free(blk_t* blocks, size_t count) {
    if (!blocks) return;
    for (size_t i = 0; i < count; ++i) {
        free(blocks[i].image_src);
        free(blocks[i].image);
        // 对象跟着指向它的样式段一起释放，每个对象只有一段指向它。/ Objects go with the run pointing at them; each
        // object has exactly one.
        for (uint32_t r = 0; blocks[i].runs && r < blocks[i].run_count; ++r) {
            html_obj_t* obj = blocks[i].runs[r].obj;
            if (obj) { free(obj->src); free(obj->pixels); obj->src = NULL; obj->pixels = NULL; }
        }
    }
    free(blocks);
}

static esp_err_t reserve_text(writer_t* w, size_t extra) {
    if (extra > HTML_TEXT_MAX_BYTES - w->text.len) return ESP_ERR_INVALID_SIZE;
    size_t need = w->text.len + extra + 1;
    if (need <= w->text_cap) return ESP_OK;
    size_t cap = w->text_cap ? w->text_cap : 256;
    while (cap < need) {
        if (cap > (HTML_TEXT_MAX_BYTES + 1) / 2) { cap = HTML_TEXT_MAX_BYTES + 1; break; }
        cap *= 2;
    }
    char* text = heap_caps_realloc(w->text.utf8, cap, PSRAM_CAPS);
    if (!text) return ESP_ERR_NO_MEM;
    w->text.utf8 = text;
    w->text_cap = cap;
    return ESP_OK;
}

static esp_err_t image_block(writer_t* w, char* src);

static esp_err_t finish_block_raw(writer_t* w) {
    w->space = false;
    if (!w->active) return ESP_OK;
    if (w->text.count == HTML_TEXT_MAX_BLOCKS) return ESP_ERR_INVALID_SIZE;
    if (w->text.count == w->block_cap) {
        size_t cap = w->block_cap ? w->block_cap * 2 : 32;
        if (cap > HTML_TEXT_MAX_BLOCKS) cap = HTML_TEXT_MAX_BLOCKS;
        blk_t* blocks = heap_caps_realloc(w->text.blocks, cap * sizeof(*blocks), PSRAM_CAPS);
        if (!blocks) return ESP_ERR_NO_MEM;
        w->text.blocks = blocks;
        w->block_cap = cap;
    }
    blk_t b = w->cur;
    b.offset = w->start;
    b.len = w->text.len - w->start;
    b.run_count = (uint32_t)(w->run_count - b.run_first);
    w->text.blocks[w->text.count++] = b;
    w->active = false;
    return ESP_OK;
}

// 先把待定的图片当单独成段的图片块放出去，再结束当前块。/ Flush a pending image as a standalone image block first,
// then end the current block.
static esp_err_t finish_block(writer_t* w) {
    if (w->pending && !w->flushing) {
        w->pending = false;
        char* src = w->pending_src;
        w->pending_src = NULL;
        esp_err_t err = image_block(w, src);
        if (err != ESP_OK) return err;
    }
    return finish_block_raw(w);
}

// 块开始：从栈顶和待用的块前属性取块的样子。/ A block starts: take its look from the stack top and pending
// before-block properties.
static void start_block(writer_t* w) {
    const elem_t* t = top(w);
    w->cur = (blk_t){0};
    if (!w->plain) {
        w->cur.level = t->level;
        w->cur.heading = t->level >= 1 && t->level <= 3;
        w->cur.align = t->align;
        w->cur.indent = t->indent;
        w->cur.pre = t->pre;
        w->cur.list = w->pending_list;
        w->cur.list_number = w->pending_number;
        w->pending_list = 0;
    }
    w->cur.margin_left = t->ml;
    w->cur.margin_top = w->pending_top;
    w->cur.page_break = w->pending_break;
    w->cur.rule_before = w->pending_rule;
    w->cur.run_first = (uint32_t)w->run_count;
    w->pending_top = 0;
    w->pending_break = w->pending_rule = false;
    w->run_open = false;
    w->run_size = 100;
    w->run_flags = 0;
    w->run_link = 0;
}

// 样式和上一段不同就记一段新的。/ Record a new run when the style differs from the previous one.
static esp_err_t mark_run(writer_t* w) {
    if (w->plain) return ESP_OK;
    const elem_t* t = top(w);
    const uint32_t link = w->obj_now ? 0 : t->link;
    const uint8_t flags = (uint8_t)(t->flags | (w->obj_now ? HTML_RUN_OBJECT : 0) | (link ? HTML_RUN_LINK : 0));
    // 对象指针先记成序号，attach_runs 再换成真指针。/ The object pointer holds its number until attach_runs fixes it.
    html_obj_t* const obj = (html_obj_t*)(uintptr_t)(w->obj_now ? w->obj_now : link);
    if (!w->obj_now && t->size == w->run_size && flags == w->run_flags && link == w->run_link) return ESP_OK;
    const uint32_t at = (uint32_t)(w->text.len - w->start);
    if (w->run_open && w->runs[w->run_count - 1].at == at) {
        w->runs[w->run_count - 1].size = t->size;
        w->runs[w->run_count - 1].flags = flags;
        w->runs[w->run_count - 1].obj = obj;
    } else {
        if (w->run_count == HTML_TEXT_MAX_RUNS) return ESP_OK;
        if (w->run_count == w->run_cap) {
            size_t cap = w->run_cap ? w->run_cap * 2 : 64;
            html_run_t* runs = heap_caps_realloc(w->runs, cap * sizeof(*runs), PSRAM_CAPS);
            if (!runs) return ESP_ERR_NO_MEM;
            w->runs = runs;
            w->run_cap = cap;
        }
        w->runs[w->run_count++] = (html_run_t){.at = at, .size = t->size, .flags = flags, .obj = obj};
        w->run_open = true;
    }
    w->run_size = t->size;
    w->run_flags = flags;
    w->run_link = link;
    return ESP_OK;
}

static esp_err_t emit(writer_t* w, uint32_t cp);

// 在正文里放一个图片对象（U+FFFC）。样式段满了就不放，引用随之释放。/ Put an image object (U+FFFC) into the text. When
// the run table is full it is dropped with its reference.
// 加一个对象，返回序号（从 1 起）；满了返回 0 并释放 src。/ Add an object and return its number (from 1); 0 when full,
// freeing src.
static esp_err_t add_object(writer_t* w, char* src, int16_t hint_w, int16_t hint_h, uint8_t place, uint32_t* number) {
    *number = 0;
    if (w->obj_count == HTML_TEXT_MAX_OBJECTS) { free(src); return ESP_OK; }
    if (w->obj_count == w->obj_cap) {
        size_t cap = w->obj_cap ? w->obj_cap * 2 : 8;
        html_obj_t* objs = heap_caps_realloc(w->objs, cap * sizeof(*objs), PSRAM_CAPS);
        if (!objs) { free(src); return ESP_ERR_NO_MEM; }
        w->objs = objs;
        w->obj_cap = cap;
    }
    w->objs[w->obj_count++] = (html_obj_t){.src = src, .hint_w = hint_w, .hint_h = hint_h, .place = place};
    *number = (uint32_t)w->obj_count;
    return ESP_OK;
}

static esp_err_t emit_object(writer_t* w, char* src, int16_t hint_w, int16_t hint_h, uint8_t place) {
    if (w->run_count + 2 > HTML_TEXT_MAX_RUNS) { free(src); return ESP_OK; }
    uint32_t number;
    esp_err_t add = add_object(w, src, hint_w, hint_h, place, &number);
    if (add != ESP_OK || !number) return add;
    w->obj_now = number;
    esp_err_t err = emit(w, 0xFFFC);
    w->obj_now = 0;
    return err;
}

static esp_err_t emit(writer_t* w, uint32_t cp) {
    const elem_t* t = top(w);
    if (t->hidden && !w->plain) return ESP_OK;
    if (t->pre && !w->plain) {
        // 预排格式：换行就是分块，空白原样保留。/ Preformatted: a newline ends the block and blanks stay.
        if (cp == '\n') return finish_block(w);
        if (cp == '\r') return ESP_OK;
        if (cp == '\t' || cp == '\f' || cp == 0xa0) cp = ' ';
    } else if (cp == 0xa0 || (cp < 128 && ascii_space((unsigned char)cp))) {
        if (w->active) w->space = true;
        return ESP_OK;
    }
    // 待定的图片后面跟着字：它是这一段开头的行内图。/ Text after a pending image: it is an inline image opening the
    // paragraph.
    if (w->pending && !w->flushing && !w->plain) {
        w->pending = false;
        char* src = w->pending_src;
        w->pending_src = NULL;
        esp_err_t err = emit_object(w, src, w->pending_w, w->pending_h, HTML_OBJ_INLINE);
        if (err != ESP_OK) return err;
    }
    char bytes[4];
    size_t n;
    if (cp < 0x80) { bytes[0] = (char)cp; n = 1; }
    else if (cp < 0x800) {
        bytes[0] = (char)(0xc0 | (cp >> 6)); bytes[1] = (char)(0x80 | (cp & 63)); n = 2;
    } else if (cp < 0x10000) {
        bytes[0] = (char)(0xe0 | (cp >> 12)); bytes[1] = (char)(0x80 | ((cp >> 6) & 63));
        bytes[2] = (char)(0x80 | (cp & 63)); n = 3;
    } else {
        bytes[0] = (char)(0xf0 | (cp >> 18)); bytes[1] = (char)(0x80 | ((cp >> 12) & 63));
        bytes[2] = (char)(0x80 | ((cp >> 6) & 63)); bytes[3] = (char)(0x80 | (cp & 63)); n = 4;
    }
    bool separator = !w->active && w->text.count > 0;
    esp_err_t err = reserve_text(w, n + (separator || w->space ? 1 : 0));
    if (err != ESP_OK) return err;
    if (!w->active) {
        if (separator) w->text.utf8[w->text.len++] = '\n';
        w->start = w->text.len;
        w->active = true;
        start_block(w);
    } else if (w->space) w->text.utf8[w->text.len++] = ' ';
    w->space = false;
    err = mark_run(w);
    if (err != ESP_OK) return err;
    memcpy(w->text.utf8 + w->text.len, bytes, n);
    w->text.len += n;
    return ESP_OK;
}

// 实体查找有固定上限；未知名称原样保留，非法数值替换为 U+FFFD。
// Bound entity lookahead; preserve unknown names and replace invalid numeric values with U+FFFD.
static size_t entity(const char* s, size_t len, uint32_t* cp) {
    size_t end = 1;
    while (end < len && end <= 32 && s[end] != ';' && !ascii_space((unsigned char)s[end]) && s[end] != '&' && s[end] != '<') end++;
    if (end >= len || end > 32 || s[end] != ';') return 0;
    static const struct { const char* name; uint32_t cp; } names[] = {
        {"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''}, {"nbsp", ' '},
    };
    if (end > 2 && s[1] == '#') {
        size_t i = 2;
        unsigned base = 10;
        if (i < end && (s[i] == 'x' || s[i] == 'X')) { base = 16; i++; }
        if (i == end) return 0;
        uint32_t value = 0;
        bool overflow = false;
        for (; i < end; i++) {
            unsigned char c = lower((unsigned char)s[i]);
            unsigned digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : 255;
            if (digit >= base) return 0;
            if (value > (0x10ffffu - digit) / base) overflow = true;
            else if (!overflow) value = value * base + digit;
        }
        *cp = overflow || !value || (value >= 0xd800 && value <= 0xdfff) ? 0xfffd : value;
        return end + 1;
    }
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (strlen(names[i].name) == end - 1 && memcmp(s + 1, names[i].name, end - 1) == 0) {
            *cp = names[i].cp;
            return end + 1;
        }
    }
    return 0;
}

static size_t utf8(const char* s, size_t len, uint32_t* cp) {
    const unsigned char* p = (const unsigned char*)s;
    if (p[0] && p[0] < 0x80) { *cp = p[0]; return 1; }
    size_t n = p[0] >= 0xc2 && p[0] <= 0xdf ? 2 : p[0] >= 0xe0 && p[0] <= 0xef ? 3 : p[0] >= 0xf0 && p[0] <= 0xf4 ? 4 : 0;
    if (!n || n > len) return 0;
    uint32_t value = p[0] & (0x7f >> n);
    for (size_t i = 1; i < n; i++) {
        if ((p[i] & 0xc0) != 0x80) return 0;
        value = (value << 6) | (p[i] & 63);
    }
    if ((n == 2 && value < 0x80) || (n == 3 && value < 0x800) || (n == 4 && value < 0x10000) ||
        value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) return 0;
    *cp = value;
    return n;
}

static bool in_list(const char* name, const char* const* list, size_t n) {
    for (size_t i = 0; i < n; i++) if (name_equal(name, list[i])) return true;
    return false;
}

static bool heading_tag(const char* name) { return name[0] == 'h' && name[1] >= '1' && name[1] <= '6' && !name[2]; }

// 默认是块的元素。/ Elements that are blocks by default.
static bool block_tag(const char* name) {
    static const char* const tags[] = {
        "p", "div", "li", "tr", "br", "hr", "blockquote", "ul", "ol", "dl", "dt", "dd", "pre", "section", "article",
        "aside", "header", "footer", "nav", "figure", "figcaption", "table", "center", "address", "main", "body",
    };
    return heading_tag(name) || in_list(name, tags, sizeof(tags) / sizeof(tags[0]));
}

// 不会有结束标签的元素，不进栈。/ Elements without end tags; never pushed.
static bool void_tag(const char* name) {
    static const char* const tags[] = {"br", "hr", "img", "meta", "link", "input", "col", "area", "base", "wbr",
                                       "source", "embed", "param", "image"};
    return in_list(name, tags, sizeof(tags) / sizeof(tags[0]));
}

static bool image_tag(const char* name) {
    const char* local = strrchr(name, ':');
    if (local) name = local + 1;
    return name_equal(name, "img") || name_equal(name, "image");
}

// 找一个属性的原始值（不解码实体）。/ Find an attribute's raw value (entities not decoded).
static bool attr_find(const char* attrs, size_t len, const char* want, const char** value, size_t* value_len) {
    const size_t want_len = strlen(want);
    size_t at = 0;
    while (at < len) {
        while (at < len && (ascii_space((unsigned char)attrs[at]) || attrs[at] == '/')) ++at;
        size_t start = at;
        while (at < len && name_char((unsigned char)attrs[at])) ++at;
        if (at == start) return false;
        size_t name_len = at - start;
        bool match = name_len == want_len;
        for (size_t i = 0; match && i < name_len; ++i) match = lower((unsigned char)attrs[start + i]) == want[i];
        while (at < len && ascii_space((unsigned char)attrs[at])) ++at;
        if (at == len || attrs[at] != '=') { if (match) { *value = attrs + at; *value_len = 0; return true; } continue; }
        ++at;
        while (at < len && ascii_space((unsigned char)attrs[at])) ++at;
        size_t vstart, vend;
        if (at < len && (attrs[at] == '\'' || attrs[at] == '"')) {
            char quote = attrs[at++];
            vstart = at;
            while (at < len && attrs[at] != quote) ++at;
            if (at == len) return false;
            vend = at++;
        } else {
            vstart = at;
            while (at < len && !ascii_space((unsigned char)attrs[at]) && attrs[at] != '>') ++at;
            vend = at;
        }
        if (match) { *value = attrs + vstart; *value_len = vend - vstart; return true; }
    }
    return false;
}

static bool attr_word(const char* value, size_t len, const char* word) {
    const size_t n = strlen(word);
    for (size_t i = 0; i < len;) {
        while (i < len && ascii_space((unsigned char)value[i])) ++i;
        size_t s = i;
        while (i < len && !ascii_space((unsigned char)value[i])) ++i;
        if (i - s == n) {
            bool same = true;
            for (size_t k = 0; same && k < n; ++k) same = lower((unsigned char)value[s + k]) == word[k];
            if (same) return true;
        }
    }
    return false;
}

// 只保留有界引用；资源解析由 EPUB 后端处理，不在 HTML 转换器内打开文件。
// Retain a bounded reference only; EPUB resolves resources without file access in the HTML converter.
static char* image_source(const char* attrs, size_t len) {
    size_t at = 0;
    while (at < len) {
        while (at < len && ascii_space((unsigned char)attrs[at])) ++at;
        size_t start = at;
        while (at < len && name_char((unsigned char)attrs[at])) ++at;
        if (at == start) break;
        size_t name_len = at - start;
        bool wanted = (name_len == 3 && !memcmp(attrs + start, "src", 3)) ||
                      (name_len == 4 && !memcmp(attrs + start, "href", 4)) ||
                      (name_len == 10 && !memcmp(attrs + start, "xlink:href", 10));
        while (at < len && ascii_space((unsigned char)attrs[at])) ++at;
        if (at == len || attrs[at++] != '=') break;
        while (at < len && ascii_space((unsigned char)attrs[at])) ++at;
        if (at == len || (attrs[at] != '\'' && attrs[at] != '"')) break;
        char quote = attrs[at++]; start = at;
        while (at < len && attrs[at] != quote) ++at;
        if (at == len) break;
        size_t end = at++;
        if (!wanted) continue;
        char value[512]; size_t used = 0;
        for (size_t i = start; i < end;) {
            uint32_t cp;
            size_t n = attrs[i] == '&' ? entity(attrs + i, end - i, &cp) : 0;
            if (!n) n = utf8(attrs + i, end - i, &cp);
            if (!n || cp < 32 || used + 4 >= sizeof(value)) return NULL;
            i += n;
            if (cp < 0x80) value[used++] = (char)cp;
            else if (cp < 0x800) { value[used++] = 0xc0 | (cp >> 6); value[used++] = 0x80 | (cp & 63); }
            else if (cp < 0x10000) { value[used++] = 0xe0 | (cp >> 12); value[used++] = 0x80 | ((cp >> 6) & 63); value[used++] = 0x80 | (cp & 63); }
            else { value[used++] = 0xf0 | (cp >> 18); value[used++] = 0x80 | ((cp >> 12) & 63); value[used++] = 0x80 | ((cp >> 6) & 63); value[used++] = 0x80 | (cp & 63); }
        }
        if (!used) return NULL;
        char* result = heap_caps_realloc(NULL, used + 1, PSRAM_CAPS);
        if (result) { memcpy(result, value, used); result[used] = 0; }
        return result;
    }
    return NULL;
}

/* ---- 样式 / Styles ---- */

// 浏览器默认样式，在样式表之前。/ Browser defaults, below the style sheets.
static void ua_style(const char* name, css_decl_t* d) {
    static const uint16_t heading_size[6] = {140, 125, 115, 105, 100, 100};
    if (heading_tag(name)) {
        d->size = heading_size[name[1] - '1'];
        d->bold = true;
        d->set |= CSS_SIZE | CSS_WEIGHT;
    } else if (name_equal(name, "b") || name_equal(name, "strong") || name_equal(name, "th") || name_equal(name, "dt")) {
        d->bold = true; d->set |= CSS_WEIGHT;
    } else if (name_equal(name, "i") || name_equal(name, "em") || name_equal(name, "cite") || name_equal(name, "var") ||
               name_equal(name, "dfn") || name_equal(name, "address")) {
        d->italic = true; d->set |= CSS_STYLE;
    } else if (name_equal(name, "sup")) {
        d->valign = CSS_VALIGN_SUPER; d->set |= CSS_VALIGN;
    } else if (name_equal(name, "sub")) {
        d->valign = CSS_VALIGN_SUB; d->set |= CSS_VALIGN;
    } else if (name_equal(name, "small")) {
        d->size = 85; d->set |= CSS_SIZE;
    } else if (name_equal(name, "big")) {
        d->size = 115; d->set |= CSS_SIZE;
    } else if (name_equal(name, "blockquote")) {
        d->ml = 20; d->mt = d->mb = 5; d->set |= CSS_ML | CSS_MT | CSS_MB;
    } else if (name_equal(name, "ul") || name_equal(name, "ol") || name_equal(name, "dd")) {
        d->ml = 20; d->set |= CSS_ML;
    } else if (name_equal(name, "pre")) {
        d->pre = true; d->set |= CSS_PRE;
    } else if (name_equal(name, "center")) {
        d->align = HTML_ALIGN_CENTER; d->set |= CSS_ALIGN;
    }
}

static int16_t scale16(int v, int pct, int lo, int hi) {
    v = v * pct / 100;
    return (int16_t)(v < lo ? lo : v > hi ? hi : v);
}

// 解析元素的 id / class 进匹配用的身份。/ Read an element's id and classes into its matching identity.
static void identity(const char* name, const char* attrs, size_t len, css_elem_t* e) {
    *e = (css_elem_t){.tag = css_hash(name, strlen(name), true)};
    const char* v; size_t n;
    if (attr_find(attrs, len, "id", &v, &n) && n) e->id = css_hash(v, n, false);
    if (attr_find(attrs, len, "class", &v, &n)) {
        for (size_t i = 0; i < n && e->ncls < 4;) {
            while (i < n && ascii_space((unsigned char)v[i])) ++i;
            size_t s = i;
            while (i < n && !ascii_space((unsigned char)v[i])) ++i;
            if (i > s) e->cls[e->ncls++] = css_hash(v + s, i - s, false);
        }
    }
}

// 打开一个元素：算样式；是块就先结束当前块并记下块前属性。返回这个元素是不是块。
// Open an element: compute its style; for a block, end the current block and record before-block properties first.
// Returns whether the element is a block.
static esp_err_t open_element(writer_t* w, const char* name, const char* attrs, size_t len, bool push, bool* is_block,
                              css_decl_t* decl_out) {
    const elem_t* parent = top(w);
    css_elem_t id;
    identity(name, attrs, len, &id);
    css_decl_t d = {0};
    ua_style(name, &d);
    if (w->sheet && w->depth < STACK_MAX) {
        w->chain[w->depth] = id;
        css_match(w->sheet, w->chain, w->depth + 1, &d);
    }
    const char* v; size_t n;
    if (attr_find(attrs, len, "style", &v, &n)) css_parse_inline(v, n, &d);
    if (!(d.set & CSS_ALIGN) && attr_find(attrs, len, "align", &v, &n)) {
        css_decl_t a = {0};
        char decl[32] = "text-align:";
        if (n < sizeof(decl) - 12) { memcpy(decl + 11, v, n); css_parse_inline(decl, 11 + n, &a); css_merge(&d, &a); }
    }
    elem_t e = *parent;
    e.tag = id.tag;
    // 带 href 的 <a>：里面的字都指向这个链接。/ <a href>: the text inside points at this link.
    if (push && !w->plain && name_equal(name, "a") && attr_find(attrs, len, "href", &v, &n) && n) {
        char* href = malloc(n + 1);
        if (!href) return ESP_ERR_NO_MEM;
        memcpy(href, v, n);
        href[n] = 0;
        uint32_t number;
        esp_err_t err = add_object(w, href, 0, 0, HTML_OBJ_LINK, &number);
        if (err != ESP_OK) return err;
        if (number) e.link = number;
    }
    e.block = d.set & CSS_DISPLAY ? d.display == CSS_DISPLAY_BLOCK : block_tag(name);
    // 浮动的元素不占文字流，不分块；里面的图片跟着浮动。/ Floated elements leave the text flow and never split blocks;
    // images inside float with them.
    e.floating = d.set & CSS_FLOAT ? d.floating : CSS_FLOAT_NONE;
    if (e.floating) e.block = false;
    e.hidden = parent->hidden || ((d.set & CSS_DISPLAY) && d.display == CSS_DISPLAY_NONE);
    if (d.set & CSS_SIZE) {
        int size = parent->size * d.size / 100;
        e.size = (uint16_t)(size < 50 ? 50 : size > 250 ? 250 : size);
    }
    if (d.set & CSS_WEIGHT) e.flags = (uint8_t)(d.bold ? e.flags | HTML_RUN_BOLD : e.flags & ~HTML_RUN_BOLD);
    if (d.set & CSS_STYLE) e.flags = (uint8_t)(d.italic ? e.flags | HTML_RUN_ITALIC : e.flags & ~HTML_RUN_ITALIC);
    if (d.set & CSS_VALIGN) {
        e.flags &= (uint8_t)~(HTML_RUN_SUP | HTML_RUN_SUB);
        if (d.valign == CSS_VALIGN_SUPER) e.flags |= HTML_RUN_SUP;
        else if (d.valign == CSS_VALIGN_SUB) e.flags |= HTML_RUN_SUB;
    }
    if (d.set & CSS_ALIGN) e.align = d.align;
    if (d.set & CSS_INDENT) e.indent = scale16(d.indent, e.size, -200, 200);
    if (d.set & CSS_ML) e.ml = scale16(parent->ml + d.ml * e.size / 100, 100, 0, 400);
    if (d.set & CSS_PRE) e.pre = d.pre;
    if (heading_tag(name)) e.level = (uint8_t)(name[1] - '0');
    e.mb = d.set & CSS_MB ? scale16(d.mb, e.size, 0, 400) : 0;
    e.list_kind = name_equal(name, "ol") ? HTML_LIST_NUMBER : name_equal(name, "ul") ? HTML_LIST_BULLET : 0;
    e.counter = 0;
    *is_block = e.block;
    if (e.block) {
        esp_err_t err = finish_block(w);
        if (err != ESP_OK) return err;
        if (!e.hidden) {
            if (d.set & CSS_MT) {
                int16_t mt = scale16(d.mt, e.size, 0, 400);
                if ((uint16_t)mt > w->pending_top) w->pending_top = (uint16_t)mt;
            }
            if ((d.set & CSS_BREAK) && d.page_break) w->pending_break = true;
            if (name_equal(name, "li")) {
                // 列表项的符号挂在它里面的第一个块上。/ A list item's marker goes on its first block.
                elem_t* list = NULL;
                for (size_t i = w->depth; i-- > 0 && !list;) if (w->stack[i].list_kind) list = &w->stack[i];
                w->pending_list = list && list->list_kind == HTML_LIST_NUMBER ? HTML_LIST_NUMBER : HTML_LIST_BULLET;
                w->pending_number = list ? ++list->counter : 0;
            }
        }
    }
    e.blocks_at_open = w->text.count;
    if (decl_out) *decl_out = d;
    if (push && w->depth < STACK_MAX) {
        w->chain[w->depth] = id;
        w->stack[w->depth++] = e;
    }
    return ESP_OK;
}

static esp_err_t pop_element(writer_t* w) {
    const elem_t e = w->stack[--w->depth];
    if (!e.block) return ESP_OK;
    esp_err_t err = finish_block(w);
    if (err == ESP_OK && w->text.count > e.blocks_at_open) {
        blk_t* last = &w->text.blocks[w->text.count - 1];
        if ((uint16_t)e.mb > last->margin_bottom) last->margin_bottom = (uint16_t)e.mb;
    }
    return err;
}

// 关闭元素：找到同名的打开元素，连同它里面没关的一起关掉；找不到就只按块处理。
// Close an element: find the open element of that name and close it with anything left open inside; when none is
// found treat it only as a block boundary.
static esp_err_t close_element(writer_t* w, const char* name) {
    const uint32_t tag = css_hash(name, strlen(name), true);
    size_t at = w->depth;
    while (at && w->stack[at - 1].tag != tag) --at;
    if (!at) return block_tag(name) ? finish_block(w) : ESP_OK;
    while (w->depth >= at) {
        esp_err_t err = pop_element(w);
        if (err != ESP_OK) return err;
    }
    if (name_equal(name, "td") || name_equal(name, "th")) { if (w->active) w->space = true; }
    return ESP_OK;
}

static esp_err_t add_sheet(writer_t* w, const char* css, size_t len) {
    if (len > SHEET_MAX_BYTES) return ESP_OK;
    return css_sheet_add(&w->sheet, css, len);
}

// <link rel=stylesheet href=...>：经回调读出来再解析。/ <link rel=stylesheet href=...>: read through the callback, then
// parse.
static esp_err_t link_sheet(writer_t* w, const char* attrs, size_t len) {
    const char* v; size_t n;
    if (!w->loader || !attr_find(attrs, len, "rel", &v, &n) || !attr_word(v, n, "stylesheet") ||
        attr_word(v, n, "alternate") || !attr_find(attrs, len, "href", &v, &n) || !n) return ESP_OK;
    char href[256];
    if (n >= sizeof(href)) return ESP_OK;
    memcpy(href, v, n);
    href[n] = 0;
    size_t css_len = 0;
    char* css = w->loader(w->loader_ctx, href, &css_len);
    if (!css) return ESP_OK;
    esp_err_t err = add_sheet(w, css, css_len);
    free(css);
    return err;
}

// 解析完把样式段搬到块表后面，同一块内存，块上的指针指进去。/ After parsing, move the runs behind the block table in
// the same allocation and point each block into them.
static esp_err_t attach_runs(writer_t* w) {
    if (!w->text.count || !w->run_count) return ESP_OK;
    const size_t head = w->text.count * sizeof(blk_t);
    const size_t run_bytes = w->run_count * sizeof(html_run_t);
    blk_t* blocks = heap_caps_realloc(w->text.blocks, head + run_bytes + w->obj_count * sizeof(html_obj_t), PSRAM_CAPS);
    if (!blocks) return ESP_ERR_NO_MEM;
    w->text.blocks = blocks;
    w->block_cap = w->text.count;
    html_run_t* runs = (html_run_t*)((char*)blocks + head);
    html_obj_t* objs = (html_obj_t*)((char*)runs + run_bytes);
    memcpy(runs, w->runs, run_bytes);
    if (w->obj_count) memcpy(objs, w->objs, w->obj_count * sizeof(html_obj_t));
    for (size_t r = 0; r < w->run_count; ++r)
        if (runs[r].obj) { runs[r].obj = &objs[(uintptr_t)runs[r].obj - 1]; runs[r].obj->place |= 0x80; }
    // 没有字指向的对象（比如空链接）这里就释放引用；有的去掉标记。/ Objects no text points at (empty links, say) free
    // their reference here; the rest drop the mark.
    for (size_t i = 0; i < w->obj_count; ++i) {
        if (objs[i].place & 0x80) objs[i].place &= 0x7f;
        else { free(objs[i].src); objs[i].src = NULL; }
    }
    w->obj_count = 0;   // 归块表了 / Now owned by the block table
    for (size_t i = 0; i < w->text.count; ++i)
        blocks[i].runs = blocks[i].run_count ? runs + blocks[i].run_first : NULL;
    return ESP_OK;
}

// 图片独立成块；后端可替换占位，原文字节位置保持稳定。src 归块表所有。
// Isolate the image in its own block so the backend can replace the placeholder without changing text offsets; the
// block table takes src.
static esp_err_t image_block(writer_t* w, char* src) {
    w->flushing = true;
    esp_err_t err = finish_block_raw(w);
    w->plain = true;
    const char* label = T("[图片]");
    for (size_t i = 0; err == ESP_OK && label[i];) {
        uint32_t cp;
        size_t n = utf8(label + i, strlen(label + i), &cp);
        err = emit(w, cp);
        i += n;
    }
    if (err == ESP_OK) err = finish_block_raw(w);
    w->plain = false;
    w->flushing = false;
    if (err != ESP_OK) { free(src); return err; }
    w->text.blocks[w->text.count - 1].image_src = src;
    return ESP_OK;
}

// HTML 的 width / height 属性（像素或百分比）换成提示。/ HTML width / height attributes (pixels or percent) as hints.
static int16_t size_attr(const char* attrs, size_t len, const char* name, bool allow_pct) {
    const char* v; size_t n;
    if (!attr_find(attrs, len, name, &v, &n) || !n) return 0;
    int value = 0;
    size_t i = 0;
    for (; i < n && v[i] >= '0' && v[i] <= '9' && value < 100000; ++i) value = value * 10 + (v[i] - '0');
    if (!value) return 0;
    if (i < n && v[i] == '%') return allow_pct ? (int16_t)-(value > 100 ? 100 : value) : 0;
    value = value * 10 / 16;
    return (int16_t)(value < 1 ? 1 : value > 4000 ? 4000 : value);
}

// 图片：设了 float（自己或直接的父元素）就是浮动对象；段里已经有字就是行内对象；否则先挂起，看后面跟不跟字。
// Images: a float (its own or the direct parent's) makes a floated object; text already in the paragraph makes an
// inline object; otherwise it waits to see whether text follows.
static esp_err_t image_tag_open(writer_t* w, const char* name, const char* attrs, size_t len) {
    const uint8_t parent_float = top(w)->floating;
    css_decl_t d = {0};
    bool is_block = false;
    esp_err_t err = open_element(w, name, attrs, len, false, &is_block, &d);
    if (err != ESP_OK) return err;
    uint8_t side = d.set & CSS_FLOAT ? d.floating : parent_float;
    int16_t hint_w = d.set & CSS_WIDTH ? d.width : size_attr(attrs, len, "width", true);
    int16_t hint_h = d.set & CSS_HEIGHT ? d.height : size_attr(attrs, len, "height", false);
    char* src = image_source(attrs, len);
    if (side != CSS_FLOAT_NONE && !is_block) {
        if (w->pending) { err = finish_block(w); if (err != ESP_OK) { free(src); return err; } }
        return emit_object(w, src, hint_w, hint_h, side == CSS_FLOAT_LEFT ? HTML_OBJ_LEFT : HTML_OBJ_RIGHT);
    }
    if (w->active && !is_block) return emit_object(w, src, hint_w, hint_h, HTML_OBJ_INLINE);
    err = finish_block(w);
    if (err != ESP_OK) { free(src); return err; }
    if (is_block) return image_block(w, src);
    w->pending = true;
    w->pending_src = src;
    w->pending_w = hint_w;
    w->pending_h = hint_h;
    return ESP_OK;
}

static size_t tag_end(const char* html, size_t len, size_t at) {
    char quote = 0;
    for (; at < len; at++) {
        char c = html[at];
        if (quote) { if (c == quote) quote = 0; }
        else if (c == '\'' || c == '"') quote = c;
        else if (c == '>') break;
    }
    return at;
}

// 找 </name（不分大小写）。/ Find </name ignoring case.
static size_t find_close(const char* html, size_t len, size_t at, const char* name) {
    const size_t n = strlen(name);
    for (; at + 2 + n <= len; ++at) {
        if (html[at] != '<' || html[at + 1] != '/') continue;
        bool same = true;
        for (size_t k = 0; same && k < n; ++k) same = lower((unsigned char)html[at + 2 + k]) == (unsigned char)name[k];
        if (same) return at;
    }
    return len;
}

// 标签的 id（<a> 还有 name）是不是要找的锚点；同一个 id 只记第一次。/ Whether a tag's id (or an <a>'s name) is a wanted
// anchor; only its first use counts.
static void match_anchors(html_anchor_t* anchors, size_t count, const char* name, const char* attrs, size_t len, size_t at) {
    const char* v; size_t n;
    for (int k = 0; k < 2; ++k) {
        if (k && !name_equal(name, "a")) return;
        if (!attr_find(attrs, len, k ? "name" : "id", &v, &n) || !n) continue;
        for (size_t i = 0; i < count; ++i)
            if (anchors[i].offset == SIZE_MAX && !strncmp(anchors[i].id, v, n) && !anchors[i].id[n]) anchors[i].offset = at;
    }
}

static esp_err_t parse(writer_t* w, const char* html, size_t len) {
    esp_err_t err = ESP_OK;
    char skip[16] = "";
    bool resume_head = false;
    size_t pos = len >= 3 && memcmp(html, "\xef\xbb\xbf", 3) == 0 ? 3 : 0;
    while (pos < len) {
        if ((!skip[0] || name_equal(skip, "head")) && len - pos >= 4 && memcmp(html + pos, "<!--", 4) == 0) {
            pos += 4;
            while (len - pos >= 3 && memcmp(html + pos, "-->", 3)) pos++;
            pos = len - pos >= 3 ? pos + 3 : len;
            continue;
        }
        if (html[pos] == '<') {
            size_t at = pos + 1;
            bool closing = at < len && html[at] == '/';
            if (closing) at++;
            size_t start = at;
            while (at < len && name_char((unsigned char)html[at])) at++;
            char name[16] = "";
            size_t name_len = at - start;
            if (name_len < sizeof(name)) {
                for (size_t i = 0; i < name_len; i++) name[i] = (char)lower((unsigned char)html[start + i]);
            }
            const bool open_area = !skip[0] || name_equal(skip, "head");
            // 样式表：<style> 的内容和 <link> 指向的文件都交给 CSS 解析。/ Style sheets: <style> contents and
            // <link> targets go to the CSS parser.
            if (open_area && !closing && (name_equal(name, "style") || name_equal(name, "link"))) {
                size_t end = tag_end(html, len, at);
                if (end == len) { err = ESP_ERR_INVALID_RESPONSE; goto done; }
                bool self_closing = end > at && html[end - 1] == '/';
                pos = end + 1;
                if (name_equal(name, "link")) {
                    err = link_sheet(w, html + at, end - at);
                } else if (!self_closing) {
                    size_t close = find_close(html, len, pos, "style");
                    err = add_sheet(w, html + pos, close - pos);
                    pos = close < len ? tag_end(html, len, close) + 1 : len;
                    if (pos > len) pos = len;
                }
                if (err != ESP_OK) goto done;
                continue;
            }
            bool head_child = name_equal(skip, "head") && !closing && name_equal(name, "script");
            if (skip[0] && !head_child && (!closing || !name_equal(name, skip))) { pos++; continue; }
            bool declaration = start < len && (html[start] == '!' || html[start] == '?');
            unsigned char initial = start < len ? lower((unsigned char)html[start]) : 0;
            if ((name_len && initial >= 'a' && initial <= 'z') || declaration) {
                size_t end = tag_end(html, len, at);
                if (end == len) { err = ESP_ERR_INVALID_RESPONSE; goto done; }
                bool self_closing = end > at && html[end - 1] == '/';
                pos = end + 1;
                if (skip[0]) {
                    if (head_child) {
                        if (!self_closing) { memcpy(skip, name, sizeof(skip)); resume_head = true; }
                    } else if (resume_head) {
                        memcpy(skip, "head", 5);
                        resume_head = false;
                    } else skip[0] = 0;
                    continue;
                }
                if (declaration) continue;
                if (!closing && w->anchor_count) match_anchors(w->anchors, w->anchor_count, name, html + at, end - at, w->text.len);
                if (!closing && !self_closing && (name_equal(name, "head") || name_equal(name, "script"))) {
                    memcpy(skip, name, sizeof(skip));
                } else if (!closing && image_tag(name)) {
                    if (top(w)->hidden) continue;
                    err = image_tag_open(w, name, html + at, end - at);
                } else if (closing) {
                    err = close_element(w, name);
                } else if (name_equal(name, "br")) {
                    if (!top(w)->hidden) err = finish_block(w);
                } else if (name_equal(name, "hr")) {
                    err = finish_block(w);
                    if (!top(w)->hidden) w->pending_rule = true;
                } else if (name_len < sizeof(name)) {
                    bool is_block;
                    const bool push = !self_closing && !void_tag(name);
                    err = open_element(w, name, html + at, end - at, push, &is_block, NULL);
                    if (err == ESP_OK && !push && is_block) err = finish_block(w);
                }
                if (err != ESP_OK) goto done;
                continue;
            }
        }
        if (skip[0]) { pos++; continue; }
        uint32_t cp;
        size_t n = html[pos] == '&' ? entity(html + pos, len - pos, &cp) : 0;
        if (!n) n = utf8(html + pos, len - pos, &cp);
        if (!n) { err = ESP_ERR_INVALID_RESPONSE; goto done; }
        err = emit(w, cp);
        if (err != ESP_OK) goto done;
        pos += n;
    }
    err = finish_block(w);
    if (err == ESP_OK) err = reserve_text(w, 0);
    if (err == ESP_OK) err = attach_runs(w);
done:
    return err;
}

esp_err_t html_to_blocks_styled(const char* html, size_t len, html_css_loader_t loader, void* ctx, html_text_t* out) {
    return html_to_blocks_anchored(html, len, loader, ctx, NULL, 0, out);
}

esp_err_t html_to_blocks_anchored(const char* html, size_t len, html_css_loader_t loader, void* ctx,
                                  html_anchor_t* anchors, size_t anchor_count, html_text_t* out) {
    if (!out) return ESP_ERR_INVALID_ARG;
    *out = (html_text_t){0};
    if (!html && len) return ESP_ERR_INVALID_ARG;
    if (len > HTML_TEXT_MAX_BYTES) return ESP_ERR_INVALID_SIZE;
    // 写入状态（含元素栈）放 PSRAM，不占调用方的任务栈。/ The writer state (with the element stack) lives in PSRAM,
    // not on the caller's task stack.
    writer_t* w = heap_caps_realloc(NULL, sizeof(*w), PSRAM_CAPS);
    if (!w) return ESP_ERR_NO_MEM;
    memset(w, 0, sizeof(*w));
    w->loader = loader;
    w->loader_ctx = ctx;
    w->anchors = anchors;
    w->anchor_count = anchor_count;
    for (size_t i = 0; i < anchor_count; ++i) anchors[i].offset = SIZE_MAX;
    esp_err_t err = parse(w, html, len);
    // 没交给块表的对象引用在这里释放。/ References of objects not handed to the block table are freed here.
    for (size_t i = 0; i < w->obj_count; ++i) free(w->objs[i].src);
    free(w->objs);
    free(w->pending_src);
    free(w->runs);
    css_sheet_free(w->sheet);
    if (err == ESP_OK) {
        w->text.utf8[w->text.len] = 0;
        // 记下的是标签出现时已有的文字长度：落在那个位置所在的块，正好在块尾就是下一块。
        // What was noted is the text length when the tag appeared: take the block holding it, or the next one when it
        // is at a block's end.
        for (size_t i = 0; i < anchor_count; ++i) {
            if (anchors[i].offset == SIZE_MAX || !w->text.count) continue;
            size_t lo = 0, hi = w->text.count - 1;
            while (lo < hi) {
                const size_t mid = lo + (hi - lo) / 2;
                if (w->text.blocks[mid].offset + w->text.blocks[mid].len > anchors[i].offset) hi = mid; else lo = mid + 1;
            }
            anchors[i].offset = w->text.blocks[lo].offset;
        }
        *out = w->text;
    } else html_text_free(&w->text);
    free(w);
    return err;
}

/* ---- 脚注片段 / Footnote fragments ---- */

// 一个标签：名字（小写）、属性区间、结束位置（'>' 之后）。/ One tag: name (lower case), attribute span and the end
// (after '>').
typedef struct {
    char name[16];
    bool closing, self_closing;
    size_t attrs, attrs_len, start, end;
} tag_t;

// 从 pos 起找下一个元素标签，跳过注释和声明。/ Find the next element tag from pos, skipping comments and declarations.
static bool next_tag(const char* html, size_t len, size_t pos, tag_t* t) {
    while (pos < len) {
        const char* lt = memchr(html + pos, '<', len - pos);
        if (!lt) return false;
        size_t at = (size_t)(lt - html);
        if (len - at >= 4 && memcmp(html + at, "<!--", 4) == 0) {
            pos = at + 4;
            while (len - pos >= 3 && memcmp(html + pos, "-->", 3)) pos++;
            pos = len - pos >= 3 ? pos + 3 : len;
            continue;
        }
        memset(t, 0, sizeof(*t));
        t->start = at++;
        t->closing = at < len && html[at] == '/';
        if (t->closing) at++;
        const size_t name_start = at;
        while (at < len && name_char((unsigned char)html[at])) at++;
        const size_t end = tag_end(html, len, at);
        if (end == len) return false;
        pos = end + 1;
        const size_t n = at - name_start;
        if (!n || n >= sizeof(t->name) || lower((unsigned char)html[name_start]) < 'a' ||
            lower((unsigned char)html[name_start]) > 'z') continue;
        for (size_t i = 0; i < n; ++i) t->name[i] = (char)lower((unsigned char)html[name_start + i]);
        t->attrs = at;
        t->attrs_len = end - at;
        t->self_closing = end > at && html[end - 1] == '/';
        t->end = end + 1;
        return true;
    }
    return false;
}

static bool attr_is(const char* html, const tag_t* t, const char* name, const char* want) {
    const char* v; size_t n;
    return attr_find(html + t->attrs, t->attrs_len, name, &v, &n) && n == strlen(want) && !memcmp(v, want, n);
}

void html_find_anchors(const char* html, size_t len, html_anchor_t* anchors, size_t anchor_count) {
    for (size_t i = 0; i < anchor_count; ++i) anchors[i].offset = SIZE_MAX;
    tag_t t;
    for (size_t pos = 0; next_tag(html, len, pos, &t); pos = t.end)
        if (!t.closing) match_anchors(anchors, anchor_count, t.name, html + t.attrs, t.attrs_len, t.start);
}

// 从 open 那个标签起找和它配对的结束标签，返回结束标签之后的位置。/ Find the end tag matching the one at open and return
// the position after it.
static size_t element_end(const char* html, size_t len, const tag_t* open) {
    if (open->self_closing || void_tag(open->name)) return open->end;
    size_t depth = 1, pos = open->end;
    tag_t t;
    while (next_tag(html, len, pos, &t)) {
        pos = t.end;
        if (!name_equal(t.name, open->name) || t.self_closing) continue;
        if (!t.closing) depth++;
        else if (--depth == 0) return t.end;
    }
    return len;
}

esp_err_t html_fragment_text(const char* html, size_t len, const char* id, char* out, size_t cap) {
    if (!html || !id || !*id || !out || !cap) return ESP_ERR_INVALID_ARG;
    out[0] = 0;
    // 记着包着当前位置的块元素，找到的是行内或空元素时取最近的那个。/ Track the block elements around the current
    // position; an inline or empty match takes the nearest one.
    tag_t blocks[STACK_MAX];
    size_t depth = 0, pos = 0;
    tag_t t, found;
    bool hit = false;
    while (!hit && next_tag(html, len, pos, &t)) {
        pos = t.end;
        if (t.closing) {
            for (size_t i = depth; i-- > 0;)
                if (name_equal(blocks[i].name, t.name)) { depth = i; break; }
            continue;
        }
        if (attr_is(html, &t, "id", id) || (name_equal(t.name, "a") && attr_is(html, &t, "name", id))) {
            found = t;
            hit = true;
            break;
        }
        if (block_tag(t.name) && !t.self_closing && !void_tag(t.name) && !name_equal(t.name, "body")) {
            if (depth == STACK_MAX) memmove(blocks, blocks + 1, sizeof(blocks[0]) * --depth);
            blocks[depth++] = t;
        }
    }
    if (!hit) return ESP_ERR_NOT_FOUND;
    size_t from = found.start, to = element_end(html, len, &found);
    // 行内的或者里面没字的：取包着它的块；没有就从它起取到下一个块开头。/ Inline or holding no text: take the block
    // around it, or from it to the next block start.
    bool empty = true;
    for (size_t i = found.end; i < to && empty; ++i) {
        if (html[i] == '<') { i = tag_end(html, len, i); continue; }
        if (!ascii_space((unsigned char)html[i])) empty = false;
    }
    if (!block_tag(found.name) || empty) {
        if (depth) {
            from = blocks[depth - 1].start;
            to = element_end(html, len, &blocks[depth - 1]);
        } else {
            size_t scan = found.end;
            to = len;
            while (next_tag(html, len, scan, &t)) {
                if (block_tag(t.name)) { to = t.start; break; }
                scan = t.end;
            }
        }
    }
    // 片段最多看 16 KB。/ Look at no more than 16 KB of the fragment.
    if (to - from > 16384) to = from + 16384;
    html_text_t text = {0};
    esp_err_t err = html_to_blocks(html + from, to - from, &text);
    if (err != ESP_OK) return err;
    size_t n = text.len < cap - 1 ? text.len : cap - 1;
    while (n && n < text.len && ((unsigned char)text.utf8[n] & 0xc0) == 0x80) n--;
    if (n) memcpy(out, text.utf8, n);
    out[n] = 0;
    html_text_free(&text);
    return n ? ESP_OK : ESP_ERR_NOT_FOUND;
}

esp_err_t html_to_blocks(const char* html, size_t len, html_text_t* out) {
    return html_to_blocks_styled(html, len, NULL, NULL, out);
}
