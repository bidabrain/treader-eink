/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：借鉴阅读演示的逐码点折行，建立 PSRAM 页表并绘制章节。
 * English: Adapt the reading demo's codepoint wrapping into PSRAM chapter pagination.
 *
 * 冻结：原文由调用方持有；字体测量和绘制必须由调用方串行化。
 * 为尽早进入阅读，支持分批分页；未加载图片绘制可点击占位及已读重复提示，不在绘图时读取资源或解码。
 * Frozen: Caller owns source text and serializes all font measurement and drawing.
 * Incremental pagination enables early reading; unloaded images show clickable placeholders and visited-chapter repeat hints; never read or decode resources while drawing.
 * Treader 修订：排版样式（行距、段距、首行缩进、行下虚线、忽略空行）由 book_layout_set_style 设定，分页、绘制和图片命中共用同一套行高与段距计算；
 * 改样式后调用方必须重新排版。/ Treader revision: the style (line and paragraph spacing, first-line indent, rules under
 * lines, skipped blank lines) comes from book_layout_set_style; pagination, drawing and image hits share one line-height and gap calculation;
 * callers must re-paginate after a style change.
 * Treader 2.0 修订（P4a）：折行不再逐字硬切。英文、韩文在空格处断，一个词放不下才按字切；中日文字之间都能断，但
 * 遵守避头尾（逗号句号、右括号右引号不出现在行首，左括号左引号不留在行尾）；行尾空格挂在行外不占宽。段落中间的行两端
 * 对齐：有中日文字时把多出来的宽度分到字间，纯英文、韩文行分到空格上，平均每处超过一个字宽就不对齐。
 * Treader 2.0 revision (P4a): lines no longer split at any character. English and Korean break at spaces and only
 * split a word that cannot fit; Chinese and Japanese can break between any characters but follow line-start and
 * line-end rules (commas, full stops, closing brackets and quotes never start a line; opening ones never end it);
 * trailing spaces hang outside the line. Lines inside a paragraph are justified: with CJK characters the spare width
 * goes between characters, on pure English or Korean lines it goes to the spaces, and a line needing more than one
 * character width per gap stays ragged.
 * 细调：韩文行和中文一样把多出的宽度分到字间（空格也分），英文行每个空格超过半个字宽就不对齐。
 * Refinement: Korean lines spread the spare width between characters like Chinese (spaces included); English lines
 * stay ragged beyond half a character per space.
 */
#include "book_layout.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "ttf_font.h"
#include "tr_i18n.h"

#define PAGE_MAX 4096u
#define PSRAM_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)

static const char* s_text;
static size_t s_len;
static size_t* s_pages;
static size_t s_count;
static size_t s_capacity;
static char* s_line;
static EpdRect s_rect;
static int s_px;
static size_t s_scan;
static int64_t s_used;
static bool s_complete;

static const blk_t* s_blocks;
static size_t s_block_count;

// 排版样式；默认就是原来的 1.5 倍行距、三分之一行段距。/ Style; the defaults are the old 1.5x line and 1/3-line gaps.
static int s_line_pct = 150;
static int s_para = 1;          // 0 无 1 小 2 大 / none, small, large
static bool s_indent;
static bool s_underline;
static bool s_skip_blank;

void book_layout_set_style(int line_pct, int para, bool indent, bool underline, bool skip_blank) {
    s_line_pct = line_pct < 110 ? 110 : line_pct > 220 ? 220 : line_pct;
    s_para = para < 0 ? 0 : para > 2 ? 2 : para;
    s_indent = indent;
    s_underline = underline;
    s_skip_blank = skip_blank;
}

static int text_line_height(int px) { return px * s_line_pct / 100; }

// 段后间距：标题始终留半行；正文按设置。/ Gap after a paragraph: headings keep half a line; body text follows the setting.
static int para_gap(int line_height, bool heading) {
    if (heading) return line_height / 2;
    return s_para == 0 ? 0 : s_para == 1 ? line_height / 3 : line_height * 2 / 3;
}

// 块表是有序字节区间，二分查找当前行样式。/ Blocks are ordered byte ranges; binary-search the line style.
static const blk_t* block_at(size_t off) {
    if (!s_block_count) return NULL;
    size_t lo = 0, hi = s_block_count;
    while (lo + 1 < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (s_blocks[mid].offset <= off) lo = mid;
        else hi = mid;
    }
    return &s_blocks[lo];
}
// 插图等比适配正文区域，不放大；整块换页，不切断图片。
// Fit illustrations proportionally without upscaling; move whole images across page boundaries.
static void image_size(const blk_t* block, int* width, int* height) {
    *width = block->image_width; *height = block->image_height;
    if (*width > s_rect.width) { *height = (int)((int64_t)*height * s_rect.width / *width); *width = s_rect.width; }
    if (*height > s_rect.height) { *width = (int)((int64_t)*width * s_rect.height / *height); *height = s_rect.height; }
    if (*width < 1) *width = 1;
    if (*height < 1) *height = 1;
}
static int row_height(const blk_t* block, int px) {
    if (block && block->image) { int width, height; image_size(block, &width, &height); return height; }
    if (block && block->image_src) return 2 * s_px < s_rect.height ? 2 * s_px : s_rect.height;
    return text_line_height(px);
}
static EpdRect placeholder_rect(EpdRect body, int top, int height) {
    int pad = body.width > 24 && height > 16 ? 8 : 0;
    return (EpdRect){body.x + pad, body.y + top + pad / 2, body.width - 2 * pad, height - pad};
}
static void draw_placeholder(uint8_t* fb, const blk_t* block, EpdRect rect) {
    for (int x = rect.x; x < rect.x + rect.width; ++x) {
        epd_draw_pixel(x, rect.y, 0, fb); epd_draw_pixel(x, rect.y + rect.height - 1, 0, fb);
    }
    for (int y = rect.y; y < rect.y + rect.height; ++y) {
        epd_draw_pixel(rect.x, y, 0, fb); epd_draw_pixel(rect.x + rect.width - 1, y, 0, fb);
    }
    int px = s_px < 32 ? s_px : 32;
    bool repeat = block->image_repeated && !block->image_title;
    const char* label = block->image_title ? T("标题图 · 点击查看") : repeat ? T("重复图片 · 点击查看") : T("点击查看图片");
    if (ttf_text_width_px(px, label) > rect.width - 16) return;
    int lines = repeat ? 2 : 1;
    int top = rect.y + (rect.height - lines * (px + 4)) / 2;
    ttf_draw_text_px(fb, rect.x + rect.width / 2, top + ttf_ascender_px(px), px,
                     label, EPD_DRAW_ALIGN_CENTER, 0, 15);
    if (repeat) {
        char origin[64]; snprintf(origin, sizeof(origin), T("已读最早：第 %u 节"), (unsigned)block->image_first_chapter + 1);
        int small = px < 24 ? px : 24;
        if (ttf_text_width_px(small, origin) <= rect.width - 16)
            ttf_draw_text_px(fb, rect.x + rect.width / 2, top + px + 4 + ttf_ascender_px(small), small,
                             origin, EPD_DRAW_ALIGN_CENTER, 0, 15);
    }
}
// 拒绝截断、过长编码、代理项和嵌入零字节。/ Reject truncation, overlong encodings, surrogates and embedded NUL.
static size_t codepoint_size(const char* text, size_t remaining) {
    if (!remaining) return 0;
    const unsigned char* p = (const unsigned char*)text;
    if (p[0] > 0 && p[0] < 0x80) return 1;
    size_t n = p[0] >= 0xc2 && p[0] <= 0xdf ? 2 :
               p[0] >= 0xe0 && p[0] <= 0xef ? 3 :
               p[0] >= 0xf0 && p[0] <= 0xf4 ? 4 : 0;
    if (!n || n > remaining) return 0;
    for (size_t i = 1; i < n; i++) if ((p[i] & 0xc0) != 0x80) return 0;
    if ((p[0] == 0xe0 && p[1] < 0xa0) || (p[0] == 0xed && p[1] >= 0xa0) ||
        (p[0] == 0xf0 && p[1] < 0x90) || (p[0] == 0xf4 && p[1] >= 0x90)) return 0;
    return n;
}

void book_layout_free(void) {
    free(s_pages);
    free(s_line);
    s_pages = NULL;
    s_line = NULL;
    s_text = NULL;
    s_count = s_capacity = s_len = 0;
    s_px = 0;
    s_scan = 0;
    s_used = 0;
    s_complete = false;
    s_blocks = NULL;
    s_block_count = 0;
}

static bool append_page(size_t off) {
    if (s_count == PAGE_MAX) return false;
    if (s_count == s_capacity) {
        size_t cap = s_capacity ? s_capacity * 2 : 16;
        size_t* pages = heap_caps_realloc(s_pages, cap * sizeof(*pages), PSRAM_CAPS);
        if (!pages) return false;
        s_pages = pages;
        s_capacity = cap;
    }
    s_pages[s_count++] = off;
    return true;
}

/* ---- 断行规则 / Line-break rules ---- */

static uint32_t decode(const char* p, size_t n) {
    const unsigned char* u = (const unsigned char*)p;
    if (n == 1) return u[0];
    if (n == 2) return (uint32_t)(u[0] & 0x1F) << 6 | (u[1] & 0x3F);
    if (n == 3) return (uint32_t)(u[0] & 0x0F) << 12 | (uint32_t)(u[1] & 0x3F) << 6 | (u[2] & 0x3F);
    return (uint32_t)(u[0] & 0x07) << 18 | (uint32_t)(u[1] & 0x3F) << 12 | (uint32_t)(u[2] & 0x3F) << 6 | (u[3] & 0x3F);
}

static bool is_space_cp(uint32_t c) { return c == ' ' || c == '\t' || c == 0x3000; }

// 中日文字（汉字、假名、全角符号），字与字之间都能断；韩文不算，按空格断。/ CJK characters (Han, kana, full-width
// forms), breakable between any two; Hangul is not, it breaks at spaces.
static bool is_cjk(uint32_t c) {
    if (c >= 0x1100 && c <= 0x11FF) return false;
    if (c >= 0x3130 && c <= 0x318F) return false;
    if (c >= 0xAC00 && c <= 0xD7AF) return false;
    return (c >= 0x2E80 && c <= 0x9FFF) || (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFE30 && c <= 0xFE4F) ||
           (c >= 0xFF00 && c <= 0xFFEF) || (c >= 0x20000 && c <= 0x3FFFF) || c == 0x2014 || c == 0x2026 ||
           c == 0x201C || c == 0x201D || c == 0x2018 || c == 0x2019;
}

// 不能出现在行首的标点。/ Punctuation that must not start a line.
static bool no_line_start(uint32_t c) {
    static const uint32_t list[] = {
        0xFF0C, 0x3002, 0x3001, 0xFF1B, 0xFF1A, 0xFF1F, 0xFF01, 0xFF09, 0x300D, 0x300F, 0x3011, 0x300B, 0x3009,
        0x3015, 0xFF3D, 0xFF5D, 0x201D, 0x2019, 0x2026, 0x2014, 0xFF5E, 0x00B7, 0x30FC, 0x3005, 0x30FB, 0xFF0E,
        0x3041, 0x3043, 0x3045, 0x3047, 0x3049, 0x3063, 0x3083, 0x3085, 0x3087, 0x308E, 0x30A1, 0x30A3, 0x30A5,
        0x30A7, 0x30A9, 0x30C3, 0x30E3, 0x30E5, 0x30E7, 0x30EE, 0x30F5, 0x30F6, 0x2030, 0x2103,
        ',', '.', ';', ':', '!', '?', ')', ']', '}', '%',
    };
    for (size_t i = 0; i < sizeof(list) / sizeof(list[0]); i++) if (list[i] == c) return true;
    return false;
}

// 不能留在行尾的标点。/ Punctuation that must not end a line.
static bool no_line_end(uint32_t c) {
    static const uint32_t list[] = {0xFF08, 0x300C, 0x300E, 0x3010, 0x300A, 0x3008, 0x3014, 0xFF3B, 0xFF5B,
                                    0x201C, 0x2018, '(', '[', '{', 0x00A5, 0xFFE5, '$', 0x00A3};
    for (size_t i = 0; i < sizeof(list) / sizeof(list[0]); i++) if (list[i] == c) return true;
    return false;
}

// a 和 b 之间能不能断行。/ Whether a line may break between a and b.
static bool can_break(uint32_t a, uint32_t b) {
    if (is_space_cp(b)) return false;              // 空格挂在行尾 / Spaces hang at the line end
    if (is_space_cp(a)) return true;               // 空格之后 / After spaces
    if (no_line_start(b) || no_line_end(a)) return false;
    if (a == '-' && b < 0x80 && b > ' ') return true;   // 英文连字符之后 / After an English hyphen
    return is_cjk(a) || is_cjk(b);
}

static bool is_hangul(uint32_t c) {
    return (c >= 0xAC00 && c <= 0xD7AF) || (c >= 0x1100 && c <= 0x11FF) || (c >= 0x3130 && c <= 0x318F);
}
// 方块字：中日文字和韩文；对齐时字与字之间都能加宽（韩文断行仍只在空格处）。/ Square scripts: CJK and Hangul;
// justification may widen between any two (Korean still breaks only at spaces).
static bool is_square(uint32_t c) { return is_cjk(c) || is_hangul(c); }

// 两字之间是不是一个对齐时能加宽的位置：空格后都算；方块字行里方块字前后也算。/ Whether the gap between a and b
// may widen when justifying: after any space; on a square-script line also beside square characters.
static bool stretch_gap(uint32_t a, uint32_t b, bool square_line) {
    if (is_space_cp(a) && !is_space_cp(b)) return true;
    return square_line && !is_space_cp(a) && !is_space_cp(b) && (is_square(a) || is_square(b));
}

// 段首空白：半角空格、制表符、全角空格、不换行空格。/ Leading blanks: space, tab, ideographic and no-break space.
static size_t blank_size(size_t at) {
    if (at >= s_len) return 0;
    const unsigned char* p = (const unsigned char*)s_text + at;
    if (p[0] == ' ' || p[0] == '\t') return 1;
    if (at + 2 < s_len && p[0] == 0xE3 && p[1] == 0x80 && p[2] == 0x80) return 3;
    if (at + 1 < s_len && p[0] == 0xC2 && p[1] == 0xA0) return 2;
    return 0;
}

// 折行时保留原文字节位置；CRLF 算一个段落边界。开了首行缩进时，段首先去掉原有空白，再统一空出两个字宽（indent 返回）。
// Preserve source offsets while wrapping; CRLF is one paragraph boundary. With first-line indent on, a paragraph's own
// leading blanks are dropped and a uniform two-character indent is returned in indent.
static bool take_line(size_t off, size_t* next, bool* paragraph_end, int* px, bool* heading, int* indent,
                      int* width_out, bool* justify) {
    const blk_t* block = block_at(off);
    *heading = block && block->heading;
    *px = s_px + (*heading ? 8 : 0);
    *indent = 0;
    *width_out = 0;
    *justify = false;
    size_t limit = block ? block->offset + block->len : s_len;
    size_t end = off;
    int64_t width = 0;
    s_line[0] = 0;
    *paragraph_end = false;
    if (block && (block->image || block->image_src)) {
        *heading = false;
        *next = limit + (limit < s_len && s_text[limit] == '\n');
        return *next > off;
    }
    const bool para_start = off == 0 || s_text[off - 1] == '\n' || s_text[off - 1] == '\r' || (block && block->offset == off);
    size_t text_from = off;
    if (s_indent && para_start && !*heading) {
        for (size_t n; end < limit && (n = blank_size(end));) end += n;
        text_from = end;
        // 空行不缩进。/ Blank lines get no indent.
        if (end < limit && s_text[end] != '\r' && s_text[end] != '\n') {
            *indent = 2 * ttf_text_width_px(*px, "中");
            if (*indent * 2 > s_rect.width) *indent = 0;
            width = *indent;
        }
    }
    // brk 是最近一个能断行的位置，brk_w 是它前面去掉行尾空格的宽度；trimmed 是当前去掉行尾空格的宽度。
    // brk is the latest allowed break and brk_w the width before it without trailing spaces; trimmed is the current
    // width without trailing spaces.
    size_t brk = 0;
    int64_t brk_w = 0, trimmed = width;
    uint32_t prev = 0;
    bool overflow = false;
    while (end < limit && s_text[end] != '\r' && s_text[end] != '\n') {
        size_t n = codepoint_size(s_text + end, s_len - end);
        if (!n) return false;
        const uint32_t cp = decode(s_text + end, n);
        if (end > text_from && can_break(prev, cp)) { brk = end; brk_w = trimmed; }
        // 字体逐字取整后累加 advance；单字测量避免反复扫描整行前缀。
        // Font advances are rounded per glyph and summed; measure each glyph once instead of every prefix.
        char glyph[5];
        memcpy(glyph, s_text + end, n);
        glyph[n] = 0;
        int64_t candidate = width + ttf_text_width_px(*px, glyph);
        if (candidate < 0) return false;
        if (candidate > s_rect.width && !is_space_cp(cp)) {
            if (end == text_from) return false;
            overflow = true;
            // 能在词间断就退回去；一个词就放不下才按字切。/ Back off to a word break; split inside a word only when
            // one word cannot fit.
            if (brk > text_from) { end = brk; trimmed = brk_w; }
            break;
        }
        // 放不下的空格挂在行外，不占宽。/ A space that does not fit hangs outside the line.
        if (candidate <= s_rect.width) width = candidate;
        if (!is_space_cp(cp)) trimmed = width;
        memcpy(s_line + end - text_from, glyph, n);
        s_line[end - text_from + n] = 0;
        end += n;
        prev = cp;
    }
    s_line[end - text_from] = 0;
    *next = end;
    *width_out = (int)(trimmed - *indent);
    *justify = overflow;
    if (end < s_len && (s_text[end] == '\r' || s_text[end] == '\n')) {
        *next = end + 1;
        if (s_text[end] == '\r' && *next < s_len && s_text[*next] == '\n') (*next)++;
        *paragraph_end = true;
    }
    return *next > off;
}

// 忽略空行时，只有空白的整段不占高度、不加段距，也不会成为页首。图片块不算空行。
// With blank lines skipped, a paragraph of only blanks takes no height or gap and never starts a page. Image blocks
// are not blank.
static bool skip_line(size_t off) {
    if (!s_skip_blank) return false;
    const blk_t* block = block_at(off);
    if (block && (block->image || block->image_src)) return false;
    if (!(off == 0 || s_text[off - 1] == '\n' || s_text[off - 1] == '\r' || (block && block->offset == off))) return false;
    const size_t limit = block ? block->offset + block->len : s_len;
    for (size_t n; off < limit && (n = blank_size(off));) off += n;
    return off >= limit || s_text[off] == '\r' || s_text[off] == '\n';
}

bool book_layout_build(const char* utf8, size_t len, EpdRect rect, int px) {
    return book_layout_build_blocks(utf8, len, NULL, 0, rect, px);
}

bool book_layout_build_blocks(const char* utf8, size_t len, const blk_t* blocks, size_t count, EpdRect rect, int px) {
    return book_layout_begin_blocks(utf8, len, blocks, count, rect, px) && book_layout_extend(PAGE_MAX);
}

bool book_layout_begin_blocks(const char* utf8, size_t len, const blk_t* blocks, size_t count, EpdRect rect, int px) {
    book_layout_free();
    if ((!utf8 && len) || len == SIZE_MAX || px <= 0 || px > INT_MAX / 3 ||
        rect.width <= 0 || rect.height <= 0 || rect.x < 0 || rect.y < 0 ||
        rect.x > INT_MAX - rect.width || rect.y > INT_MAX - rect.height) return false;
    int line_height = text_line_height(px);
    if (line_height > rect.height) return false;
    for (size_t off = 0; off < len;) {
        size_t n = codepoint_size(utf8 + off, len - off);
        if (!n) return false;
        off += n;
    }
    if (count) {
        if (!blocks || count > HTML_TEXT_MAX_BLOCKS) return false;
        size_t expected = 0;
        for (size_t i = 0; i < count; ++i) {
            const blk_t* b = &blocks[i];
            if (b->image && (!b->image_width || !b->image_height)) return false;
            if (b->offset != expected || b->offset >= len || !b->len || b->len > len - b->offset ||
                ((unsigned char)utf8[b->offset] & 0xc0) == 0x80) return false;
            size_t end = b->offset + b->len;
            if (i + 1 < count) {
                if (end >= len || utf8[end] != '\n') return false;
                expected = end + 1;
            } else if (end != len) return false;
        }
    }
    s_blocks = blocks;
    s_block_count = count;
    s_text = utf8;
    s_len = len;
    s_px = px;
    s_rect = rect;
    s_line = heap_caps_malloc(len + 1, PSRAM_CAPS);
    if (!s_line || !append_page(0)) goto fail;
    return book_layout_extend(2);
fail:
    book_layout_free();
    return false;
}

bool book_layout_extend(size_t pages) {
    if (!s_count) return false;
    if (!pages || s_complete) return true;
    size_t target = pages > PAGE_MAX - book_layout_page_count() ? PAGE_MAX : book_layout_page_count() + pages;
    while (s_scan < s_len) {
        size_t next;
        bool paragraph_end, heading;
        int line_px, indent;
        int line_w;
        bool justify;
        if (!take_line(s_scan, &next, &paragraph_end, &line_px, &heading, &indent, &line_w, &justify)) goto fail;
        if (skip_line(s_scan)) { s_scan = next; continue; }
        const blk_t* block = block_at(s_scan);
        int line_height = row_height(block, line_px);
        if (line_height > s_rect.height) goto fail;
        if (s_used + line_height > s_rect.height) {
            if (!append_page(s_scan)) goto fail;
            s_used = 0;
            if (book_layout_page_count() >= target) return true;
        }
        s_used += line_height;
        if (paragraph_end) s_used += para_gap(line_height, heading);
        s_scan = next;
    }
    s_complete = true;
    return true;
fail:
    book_layout_free();
    return false;
}

size_t book_layout_page_count(void) { return s_count ? s_count - !s_complete : 0; }
bool book_layout_complete(void) { return s_complete; }

size_t book_layout_page_start_offset(size_t page) {
    return page < s_count ? s_pages[page] : s_len;
}

size_t book_layout_page_for_offset(size_t off) {
    size_t lo = 0, hi = book_layout_page_count();
    while (lo + 1 < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (s_pages[mid] <= off) lo = mid;
        else hi = mid;
    }
    return lo;
}

// 画一行；extra 是两端对齐要补的宽度，分到能加宽的字间或空格上（太稀就不对齐）。
// Draw one line; extra is the width justification adds, spread over the gaps or spaces that may widen (left ragged
// when it would be too sparse).
static void draw_line(uint8_t* fb, int x, int baseline, int px, int extra) {
    size_t len = strlen(s_line);
    while (len && s_line[len - 1] == ' ') len--;   // 行尾空格不参与 / Trailing spaces take no part
    int gaps = 0;
    bool cjk_line = false;
    if (extra > 0) {
        for (size_t i = 0; i < len;) {
            const size_t n = codepoint_size(s_line + i, len - i);
            if (!n) break;
            if (is_square(decode(s_line + i, n))) { cjk_line = true; break; }
            i += n;
        }
        uint32_t prev = 0;
        for (size_t i = 0; i < len;) {
            const size_t n = codepoint_size(s_line + i, len - i);
            if (!n) break;
            const uint32_t cp = decode(s_line + i, n);
            if (i && stretch_gap(prev, cp, cjk_line)) gaps++;
            prev = cp;
            i += n;
        }
    }
    // 方块字行每处最多补一个字宽，英文每个空格最多半个字宽。/ At most one character per gap on square-script
    // lines, half a character per space in English.
    if (extra <= 0 || !gaps || extra > gaps * (cjk_line ? px : px / 2)) {
        ttf_draw_text_px(fb, x, baseline, px, s_line, EPD_DRAW_ALIGN_LEFT, 0, 15);
        return;
    }
    // 逐字画，每个能加宽的位置前补上分到的宽度，余数从前往后各多一像素。/ Draw glyph by glyph, adding each gap's
    // share before it; the remainder goes one pixel each to the first gaps.
    const int share = extra / gaps;
    int rem = extra % gaps;
    uint32_t prev = 0;
    for (size_t i = 0; i < len;) {
        const size_t n = codepoint_size(s_line + i, len - i);
        if (!n) break;
        const uint32_t cp = decode(s_line + i, n);
        if (i && stretch_gap(prev, cp, cjk_line)) { x += share + (rem > 0); if (rem > 0) rem--; }
        char glyph[5];
        memcpy(glyph, s_line + i, n);
        glyph[n] = 0;
        if (!is_space_cp(cp)) ttf_draw_text_px(fb, x, baseline, px, glyph, EPD_DRAW_ALIGN_LEFT, 0, 15);
        x += ttf_text_width_px(px, glyph);
        prev = cp;
        i += n;
    }
}

void book_layout_draw_page(uint8_t* fb, size_t page, EpdRect rect, int px) {
    if (!fb || page >= book_layout_page_count() || px != s_px || rect.width != s_rect.width ||
        rect.height != s_rect.height || rect.x < 0 || rect.y < 0 ||
        rect.x > INT_MAX - rect.width || rect.y > INT_MAX - rect.height) return;
    size_t off = s_pages[page];
    size_t end = page + 1 < s_count ? s_pages[page + 1] : s_len;
    int64_t used = 0;
    while (off < end) {
        size_t next;
        bool paragraph_end, heading;
        int line_px, indent;
        int line_w;
        bool justify;
        if (!take_line(off, &next, &paragraph_end, &line_px, &heading, &indent, &line_w, &justify)) return;
        if (skip_line(off)) { off = next; continue; }
        const blk_t* block = block_at(off);
        int line_height = row_height(block, line_px);
        int image_width = 0;
        if (block && block->image) image_size(block, &image_width, &line_height);
        if (used + line_height > rect.height) return;
        if (image_width) {
            int left = rect.x + (rect.width - image_width) / 2;
            for (int y = 0; y < line_height; ++y) for (int x = 0; x < image_width; ++x) {
                size_t src = (size_t)((int64_t)y * block->image_height / line_height) * block->image_width +
                             (size_t)((int64_t)x * block->image_width / image_width);
                epd_draw_pixel(left + x, rect.y + (int)used + y, block->image[src], fb);
            }
        } else if (block && block->image_src) {
            draw_placeholder(fb, block, placeholder_rect(rect, (int)used, line_height));
        } else if (s_line[0]) {
            draw_line(fb, rect.x + indent, rect.y + (int)used + ttf_ascender_px(line_px), line_px,
                      justify && !heading ? rect.width - indent - line_w : 0);
            if (s_underline && !heading) {
                // 行下虚线：落在字下方、行间空白的中间，整行宽。/ Dashed rule under the text, mid-way into the line gap.
                const int gap = line_height - line_px;
                const int y = rect.y + (int)used + line_px + (gap > 6 ? gap / 2 : 3);
                if (y < rect.y + rect.height)
                    for (int x = rect.x; x < rect.x + rect.width; ++x) if (x % 6 < 4) epd_draw_pixel(x, y, 0x80, fb);
            }
        }
        used += line_height;
        if (paragraph_end) used += para_gap(line_height, heading);
        off = next;
    }
}
size_t book_layout_image_at(size_t page, EpdRect rect, int x, int y, EpdRect* hit) {
    if (page >= book_layout_page_count() || rect.width != s_rect.width || rect.height != s_rect.height ||
        rect.x < 0 || rect.y < 0 || rect.x > INT_MAX - rect.width || rect.y > INT_MAX - rect.height ||
        x < rect.x || y < rect.y || x >= rect.x + rect.width || y >= rect.y + rect.height) return SIZE_MAX;
    size_t off = s_pages[page], end = page + 1 < s_count ? s_pages[page + 1] : s_len;
    int64_t used = 0;
    while (off < end) {
        size_t next; bool paragraph_end, heading; int px, indent;
        int line_w; bool justify;
        if (!take_line(off, &next, &paragraph_end, &px, &heading, &indent, &line_w, &justify)) return SIZE_MAX;
        if (skip_line(off)) { off = next; continue; }
        const blk_t* block = block_at(off);
        int height = row_height(block, px);
        if (used + height > rect.height) return SIZE_MAX;
        if (block && block->image_src && !block->image) {
            EpdRect area = placeholder_rect(rect, (int)used, height);
            if (x >= area.x && x < area.x + area.width && y >= area.y && y < area.y + area.height) {
                if (hit) *hit = area;
                return (size_t)(block - s_blocks);
            }
        }
        used += height;
        if (paragraph_end) used += para_gap(height, heading);
        off = next;
    }
    return SIZE_MAX;
}
