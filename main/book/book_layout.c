/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：借鉴阅读演示的逐码点折行，建立 PSRAM 页表并绘制章节。
 * English: Adapt the reading demo's codepoint wrapping into PSRAM chapter pagination.
 *
 * Treader 2.0 修订（英文行的疏密）：没有中日韩文字的英文段落里，弯引号、弯撇号用字体的窄字形，don’t 不在撇号处换行；
 * 词间空格最多压窄到 75%，差一点的词留在本行；整词挪走会空出行宽 5% 以上才在词里断开。做法参照 KOReader，代码自写。
 * Treader 2.0 revision (English line density): in English paragraphs without CJK or Korean text, curly quotes and
 * apostrophes use the font's narrow glyphs and don’t never breaks at its apostrophe; spaces may shrink to 75% so a word
 * that nearly fits stays; a word splits only when moving it whole would leave over 5% of the line empty. The behaviour
 * follows KOReader; the code is our own.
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
 * Treader 2.0 修订（P4b）：块和样式段来自 html_text 的样式：粗体（有字重轴的字体用真粗体，否则错开一像素描粗）、斜体
 * （画字时倾斜）、字号、上下标；块的对齐（居中、靠右、靠左、两端）、左缩进、首行缩进（设置里“缩进两字”时统一两字，“按原文”
 * 时用样式表的值）、上下边距（和段距合并取大，页首不算）、列表符号、分隔线和块前分页。一行的行高按这行最大的字号算。
 * 分页、绘制和点图共用 take_row，位置不会对不上。不再复制每行文字，省掉和正文一样大的行缓冲。
 * Treader 2.0 revision (P4b): blocks and runs carry html_text styles: bold (real bold on fonts with a weight axis,
 * otherwise drawn again 1 px over), italic (slanted while drawing), size and super/subscript; block alignment
 * (center, right, left, justify), left inset, first-line indent (two characters when the setting says so, the style
 * sheet's value when it follows the source), top and bottom margins (collapsed with the paragraph gap, larger wins,
 * dropped at a page top), list markers, rules and page breaks before blocks. A line is as tall as its largest size.
 * Pagination, drawing and hit tests share take_row, so positions always agree. Lines are no longer copied, which
 * drops a line buffer as large as the text.
 * Treader 2.0 修订（P4c）：正文里的图片对象（U+FFFC 加对象样式段，像素在排版前由调用方解好）：不超过两行高的行内图
 * 缩到一个字高画在行里；靠左、靠右的浮动图（不超过半个正文宽）放在行首那一侧，旁边的行变窄绕开，到图底为止，下一张
 * 浮动图先让到上一张下面；这页放不下就整行挪到下一页页首；更大的图单独占一行居中；没解出的浮动图不占地方，没解出的
 * 行内图画一个框。韩文行对齐改成先加宽词间空格，没有空格才在音节之间加宽。
 * Treader 2.0 revision (P4c): image objects in the text (U+FFFC with an object run, pixels decoded by the caller
 * before layout): inline images up to two lines tall shrink to one character and sit in the line; left and right
 * floats (at most half the body wide) go to that side at a row start and the rows beside them narrow until the image
 * bottom, a second float clearing below the first; one that does not fit moves with its row to the next page top;
 * larger images take a centered row of their own; undecoded floats take no room and undecoded inline images draw a
 * box. Korean lines now justify by widening the spaces between words, between syllables only without spaces.
 * Treader 2.0 修订（P4d）：book_layout_object_at 走一遍绘制但不画，找点中的链接或图片对象；链接的字四周放宽半个字。
 * Treader 2.0 revision (P4d): book_layout_object_at walks the drawing without painting to find the tapped link or
 * image object; link glyphs get half a character of slack around them.
 * Treader 2.0 修订（P4e）：book_layout_key / copy_pages / adopt 让调用方把排完的页起点存起来，下次同样的排版直接用。
 * Treader 2.0 revision (P4e): book_layout_key / copy_pages / adopt let the caller store finished page starts and
 * reuse them for the same layout.
 * Treader 2.0 修订（英文断词）：行尾放不下的英文单词（纯 ASCII 字母，前后不挨着别的字母）先按 hyphen_en 的断点在词里
 * 断开，行尾画一个连字符，断不开再退回按词断；预排格式、标题和居中、靠右的块不断词。下一行从词的后半截开始，不再断它。
 * Treader 2.0 revision (English hyphenation): an English word (only ASCII letters, not touching other letters) that
 * does not fit at a line end is first split at a hyphen_en break with a hyphen drawn at the line end, falling back to
 * the word break; preformatted, heading and centered or right-aligned blocks are not hyphenated. The next line starts
 * with the rest of the word, which is not split again.
 * Treader 2.0 修订（英文行的疏密）：没有中日韩文字的英文段落里，弯引号、弯撇号用字体的窄字形，don’t 不在撇号处换行；
 * 词间空格最多压窄到 75%，差一点的词留在本行；整词挪走会空出行宽 5% 以上才在词里断开，也可以整个关掉
 * （book_layout_set_hyphenate）。做法参照 KOReader，代码自写。
 * Treader 2.0 revision (English line density): in English paragraphs without CJK or Korean text, curly quotes and
 * apostrophes use the font's narrow glyphs and don’t never breaks at its apostrophe; spaces may shrink to 75% so a word
 * that nearly fits stays; a word splits only when moving it whole would leave over 5% of the line empty, or never when
 * book_layout_set_hyphenate turns it off. The behaviour follows KOReader; the code is our own.
 * Treader 2.0 修订（中文行的疏密）：全角标点挨着时收掉中间半个字的空白，行首的左括号左引号、行尾的逗号句号和右括号
 * 右引号也收，版心两边对齐；收多少按字形实际的空白算（ttf_punct_trim_px）。段首不收，缩进不变。段末一行沿用上一行的字距。
 * 标题不单独留在页底；一段的最后一行不单独落到下一页页首，
 * 第一行不单独留在页底，正文最多让出页底一行（三行的段拆成一行加两行）；页面不到六行高时不管。
 * Treader 2.0 revision (Chinese line density): neighbouring full-width punctuation loses the half-character blank between
 * it, and so do opening marks at a line start and closing marks at a line end, so both edges line up; the amount comes from
 * the glyph's real blank (ttf_punct_trim_px). Paragraph starts keep theirs, leaving the indent alone. A paragraph's last
 * line repeats the spacing of the line above. Headings never end a page alone. A paragraph's last
 * line never starts a page alone, nor does its first line end one; body text gives up at most one line at the page bottom
 * (a three-line paragraph splits one and two). Pages under six lines tall are left alone.
 * Treader 2.0 修订（版式）：book_layout_set_decor 给章节标题换样式（加粗、至少 130%，上下多留白，居中、左竖线或下横线），
 * 标题后第一段可以首字下沉两行，第二行按浮动图的办法变窄。标题自己的边距和对齐让位给样式；“原样”时什么都不变。
 * Treader 2.0 revision (decor): book_layout_set_decor restyles chapter titles (bold, at least 130%, more space around,
 * centered, with a bar on the left or a line below), and the paragraph after one may open with a two-line drop cap, the
 * second row narrowing as beside a float. The title's own margins and alignment yield to the style; "plain" changes nothing.
 */
#include "book_layout.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "hyphen_en.h"
#include "ttf_font.h"
#include "tr_i18n.h"

#define PAGE_MAX 4096u
#define PSRAM_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)

static const char* s_text;
static size_t s_len;
static size_t* s_pages;
static size_t s_count;
static size_t s_capacity;
static EpdRect s_rect;
static int s_px;
static size_t s_scan;
static bool s_complete;
static int s_rect_draw_x;  // 正在画的正文区左边 / Left edge of the body being drawn

static const blk_t* s_blocks;
static size_t s_block_count;

// 排版样式；默认就是原来的 1.5 倍行距、三分之一行段距。/ Style; the defaults are the old 1.5x line and 1/3-line gaps.
static int s_line_pct = 150;
static int s_para = 1;          // 0 无 1 小 2 大 / none, small, large
static bool s_indent;
static bool s_underline;
static bool s_skip_blank;
static bool s_hyphenate = true;
static book_title_t s_title;
static bool s_drop;

// 首字下沉：段的起点（SIZE_MAX 是没有）、那个字的位置和字节数、字号和占的宽（含间隙）。排版开头时算好。
// The drop cap: its paragraph's start (SIZE_MAX for none), the character's position and bytes, its size and width with the
// gap. Worked out when layout begins.
static struct { size_t para, at; uint8_t n; bool latin; int px, w; } s_cap = {.para = SIZE_MAX};

void book_layout_set_style(int line_pct, int para, bool indent, bool underline, bool skip_blank) {
    s_line_pct = line_pct < 110 ? 110 : line_pct > 220 ? 220 : line_pct;
    s_para = para < 0 ? 0 : para > 2 ? 2 : para;
    s_indent = indent;
    s_underline = underline;
    s_skip_blank = skip_blank;
}

void book_layout_set_hyphenate(bool on) { s_hyphenate = on; }

void book_layout_set_decor(book_title_t title, bool drop_cap) {
    s_title = title > BOOK_TITLE_LINE ? BOOK_TITLE_PLAIN : title;
    s_drop = drop_cap;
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

// 窄的弯引号（英文段落里换成的专用码位）。/ Narrow curly quotes (the private code points used in English paragraphs).
static bool narrow_close(uint32_t c) { return c == TTF_NARROW_QUOTE(0x2019) || c == TTF_NARROW_QUOTE(0x201D); }
static bool narrow_open(uint32_t c) { return c == TTF_NARROW_QUOTE(0x2018) || c == TTF_NARROW_QUOTE(0x201C); }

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
    if (b == 0xFFFC || (a == 0xFFFC && !no_line_start(b))) return true;   // 图片前后 / Around images
    if (is_space_cp(a)) return true;               // 空格之后 / After spaces
    if (no_line_start(b) || no_line_end(a) || narrow_close(b) || narrow_open(a)) return false;
    if (a == '-' && b < 0x80 && b > ' ') return true;   // 英文连字符之后 / After an English hyphen
    return is_cjk(a) || is_cjk(b);
}

static bool is_hangul(uint32_t c) {
    return (c >= 0xAC00 && c <= 0xD7AF) || (c >= 0x1100 && c <= 0x11FF) || (c >= 0x3130 && c <= 0x318F);
}
// 方块字：中日文字和韩文；对齐时字与字之间都能加宽（韩文断行仍只在空格处）。/ Square scripts: CJK and Hangul;
// justification may widen between any two (Korean still breaks only at spaces).
// 弯引号、破折号、省略号中英文共用，断行时按中文规则，对齐时不算方块字，否则英文引号两边也会被撑开。
// Curly quotes, dashes and ellipses are shared by Chinese and English: they follow the Chinese break rules but are
// not square for justification, or English quotes would get widened gaps.
static bool shared_punct(uint32_t c) {
    return c == 0x2014 || c == 0x2026 || c == 0x201C || c == 0x201D || c == 0x2018 || c == 0x2019;
}
static bool is_square(uint32_t c) { return (is_cjk(c) && !shared_punct(c)) || is_hangul(c); }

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

static bool ascii_letter(uint32_t c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

// off 所在的段（两个换行之间）是不是英文这类西文：有拉丁字母，没有中日韩文字。记住上一次看的段，换文本时清掉。
// Whether the paragraph around off (between newlines) is Western text such as English: Latin letters and no CJK or
// Korean. The last paragraph looked at is remembered, and forgotten when the text changes.
static size_t s_para_from = 1, s_para_to;
static bool s_para_latin;
static bool latin_para(size_t off) {
    if (off >= s_para_from && off < s_para_to) return s_para_latin;
    size_t from = off, to = off;
    while (from > 0 && s_text[from - 1] != '\n' && s_text[from - 1] != '\r') from--;
    while (to < s_len && s_text[to] != '\n' && s_text[to] != '\r') to++;
    bool latin = false, other = false;
    for (size_t i = from; i < to && !other;) {
        const size_t n = codepoint_size(s_text + i, to - i);
        if (!n) break;
        const uint32_t cp = decode(s_text + i, n);
        if (ascii_letter(cp) || (cp >= 0xC0 && cp < 0x250)) latin = true;
        else if (is_square(cp)) other = true;
        i += n;
    }
    s_para_from = from;
    s_para_to = to;
    s_para_latin = latin && !other;
    return s_para_latin;
}

// off 处的字 cp 实际要画的码位：英文段落里的弯引号，还有任何段落里夹在两个英文字母中间的撇号，换成窄的。
// The code point drawn for cp at off: curly quotes in English paragraphs, and an apostrophe between two English letters
// in any paragraph, become narrow.
static uint32_t shown_cp(size_t off, uint32_t cp) {
    if (cp != 0x2018 && cp != 0x2019 && cp != 0x201C && cp != 0x201D) return cp;
    const bool inside = cp == 0x2019 && off > 0 && off + 3 < s_len && ascii_letter((uint8_t)s_text[off - 1]) &&
                        ascii_letter((uint8_t)s_text[off + 3]);
    return inside || latin_para(off) ? TTF_NARROW_QUOTE(cp) : cp;
}

// 把要画的字写成 UTF-8；没换过的照抄原文。返回字节数。/ Write the drawn character as UTF-8, copying the source when it was
// not swapped. Returns the byte count.
static size_t shown_utf8(size_t off, size_t n, uint32_t cp, char out[5]) {
    if (cp < TTF_NARROW_BASE || (!narrow_open(cp) && !narrow_close(cp))) {
        memcpy(out, s_text + off, n);
    } else {
        n = 4;
        out[0] = (char)(0xF0 | cp >> 18);
        out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[3] = (char)(0x80 | (cp & 0x3F));
    }
    out[n] = 0;
    return n;
}

/* ---- 样式段 / Styled runs ---- */

typedef struct {
    uint16_t size;
    uint8_t flags;
    const html_obj_t* obj;   // 图片对象 / Image object
    const html_obj_t* link;  // 所在链接 / Enclosing link
} style_t;

// 顺着一个块往后读样式段；只能往前走。/ Walk a block's runs forward only.
typedef struct {
    const blk_t* block;
    uint32_t next;
    style_t cur;
} style_iter_t;

// 换了样式的章节标题。/ A chapter title under a title style.
static bool is_titled(const blk_t* b) {
    return s_title != BOOK_TITLE_PLAIN && b && !b->image && !b->image_src &&
           (b->title || b->heading || (b->level && b->level <= 3));
}
static bool is_heading(const blk_t* block) { return block && (block->level || block->heading || is_titled(block)); }

static void style_begin(style_iter_t* it, const blk_t* block) {
    it->block = block;
    it->next = 0;
    // 手工块只标了标题、没有样式段时，按加粗放大画。/ Hand-made blocks marked heading without runs draw larger and bold.
    it->cur = block && block->heading && !block->run_count ? (style_t){130, HTML_RUN_BOLD, NULL, NULL}
                                                           : (style_t){100, 0, NULL, NULL};
}

static style_t style_at(style_iter_t* it, size_t off) {
    const blk_t* b = it->block;
    if (b && b->runs)
        while (it->next < b->run_count && b->offset + b->runs[it->next].at <= off) {
            const html_run_t* run = &b->runs[it->next];
            it->cur = (style_t){run->size, run->flags, run->flags & HTML_RUN_OBJECT ? run->obj : NULL,
                                run->flags & HTML_RUN_LINK ? run->obj : NULL};
            it->next++;
        }
    if (is_titled(b) && !it->cur.obj) {
        style_t st = it->cur;
        const int least = b->level == 3 ? 115 : 130;
        if (st.size < least && !(st.flags & (HTML_RUN_SUP | HTML_RUN_SUB))) st.size = (uint16_t)least;
        st.flags |= HTML_RUN_BOLD;
        return st;
    }
    return it->cur;
}

// 这个样式的字号（行高按它算）和实际画字的字号（上下标小一号）。/ The style's size (line height follows it) and the
// size glyphs are drawn at (super/subscripts smaller).
static int style_px(style_t st) {
    int px = s_px * st.size / 100;
    return px < 4 ? 4 : px;
}
static int glyph_px(style_t st) {
    int px = style_px(st);
    if (st.flags & (HTML_RUN_SUP | HTML_RUN_SUB)) px = px * 7 / 10;
    return px < 4 ? 4 : px;
}

static int bold_weight(void) {
    int w = ttf_base_weight() + 300;
    return w < 700 ? 700 : w;
}

// 按样式切字重，只在变了时切。/ Switch the font weight for a style, only when it changes.
static int s_weight_now = -1;
static void use_weight(style_t st) {
    const int w = st.flags & HTML_RUN_BOLD ? bold_weight() : ttf_base_weight();
    if (w != s_weight_now) { ttf_set_weight(w); s_weight_now = w; }
}

static int glyph_width(style_t st, const char* glyph) {
    use_weight(st);
    return ttf_text_width_px(glyph_px(st), glyph);
}

// 全角标点能收掉的空白：右括号、逗号这类在右边（CLOSE），左括号这类在左边（OPEN）；别的字是 0。
// The blank a full-width mark can give up: on the right for commas and closing marks (CLOSE), on the left for opening
// ones (OPEN); 0 for anything else.
typedef enum { MARK_NONE, MARK_OPEN, MARK_CLOSE } mark_t;
static int mark_trim(style_t st, uint32_t cp, mark_t* kind) {
    *kind = MARK_NONE;
    if (!((cp >= 0x2018 && cp <= 0x201D) || (cp >= 0x3001 && cp <= 0x3015) || (cp >= 0xFF01 && cp <= 0xFF5D))) return 0;
    bool opening = false;
    const int trim = ttf_punct_trim_px(glyph_px(st), cp, &opening);
    if (trim > 0) *kind = opening ? MARK_OPEN : MARK_CLOSE;
    return trim;
}

// 前后两个标点之间收掉多少：右标点后面跟着标点收前一个的，两个左标点连着收后一个的。分页和画字都用它。
// How much goes between two marks: a closing mark before any mark gives up its own, two opening marks give up the second's.
// Pagination and drawing share it.
static int mark_kern(mark_t a, int a_trim, mark_t b, int b_trim) {
    if (a == MARK_CLOSE && b != MARK_NONE) return a_trim;
    return a == MARK_OPEN && b == MARK_OPEN ? b_trim : 0;
}

static int tenths_px(int tenths) { return tenths * s_px / 10; }

/* ---- 图片对象 / Image objects ---- */

// 对象怎么排：行内一个字那么高、靠边浮动、单独占一行，或者不占地方（解不出来的浮动图）。
// How an object lays out: one character tall inline, floated to a side, alone on a row, or taking no room (a float
// that could not be decoded).
typedef enum { OBJ_GLYPH, OBJ_FLOAT, OBJ_ROW, OBJ_NONE } obj_kind_t;

// 想显示的大小：先看宽高提示，缺的一边按原图比例补；都没有就用解出来的大小。不超过正文区。
// The wanted display size: the width and height hints first, the missing side from the image's aspect; without hints
// the decoded size. Never larger than the body.
static void obj_size(const html_obj_t* o, int* w, int* h) {
    const int nw = o->pixels ? o->width : 0, nh = o->pixels ? o->height : 0;
    int hw = o->hint_w > 0 ? tenths_px(o->hint_w) : o->hint_w < 0 ? s_rect.width * -o->hint_w / 100 : 0;
    int hh = o->hint_h > 0 ? tenths_px(o->hint_h) : 0;
    if (hw && !hh) hh = nw ? (int)((int64_t)hw * nh / nw) : hw;
    else if (hh && !hw) hw = nh ? (int)((int64_t)hh * nw / nh) : hh;
    else if (!hw) { hw = nw; hh = nh; }
    if (hw < 1) hw = 1;
    if (hh < 1) hh = 1;
    if (hw > s_rect.width) { hh = (int)((int64_t)hh * s_rect.width / hw); hw = s_rect.width; }
    if (hh > s_rect.height) { hw = (int)((int64_t)hw * s_rect.height / hh); hh = s_rect.height; }
    *w = hw < 1 ? 1 : hw;
    *h = hh < 1 ? 1 : hh;
}

static obj_kind_t obj_kind(const html_obj_t* o, style_t st) {
    int w, h;
    if (o->place != HTML_OBJ_INLINE) {
        if (!o->pixels) return OBJ_NONE;
        obj_size(o, &w, &h);
        // 超过半个正文宽的“浮动”图单独占一行。/ A "float" wider than half the body takes a row of its own.
        return w * 2 > s_rect.width ? OBJ_ROW : OBJ_FLOAT;
    }
    if (!o->pixels && !o->hint_w && !o->hint_h) return OBJ_GLYPH;
    obj_size(o, &w, &h);
    // 不超过两行高的行内图缩到一个字高，更大的单独占一行。/ Inline images up to two lines tall shrink to one character;
    // larger ones take a row.
    return h <= 2 * text_line_height(style_px(st)) ? OBJ_GLYPH : OBJ_ROW;
}

// 行内图的宽：高等于字号，按比例，不超过 room。/ Inline width: as tall as the size, proportional, at most room.
static int obj_glyph_w(const html_obj_t* o, style_t st, int room) {
    const int px = style_px(st);
    int w = px, h;
    if (o->pixels || o->hint_w || o->hint_h) { obj_size(o, &w, &h); w = (int)((int64_t)w * px / h); }
    if (w > room) w = room;
    return w < 1 ? 1 : w;
}

// 点中测试：走一遍绘制但不画，记下离点最近的链接或图片。/ Hit probing: walk the drawing without painting and record
// the link or image nearest the point.
typedef struct {
    bool on;
    int x, y, best;
    const html_obj_t* obj;
    EpdRect rect;
    // 找字：离点最近的字的字节位置；或者收集一段字节占的矩形，每行一个。/ Text: the byte offset of the character nearest
    // the point, or the rectangles a byte range covers, one per row.
    bool text;
    size_t off, from, to;
    EpdRect* rects;
    int count, cap;
} probe_t;
static probe_t s_probe;

static void probe_text(size_t off, int x, int y, int w, int h, int slack) {
    if (s_probe.rects) {
        if (off < s_probe.from || off >= s_probe.to || w <= 0) return;
        EpdRect* last = s_probe.count ? &s_probe.rects[s_probe.count - 1] : NULL;
        if (last && last->y == y) { last->width = x + w - last->x; return; }
        if (s_probe.count < s_probe.cap) s_probe.rects[s_probe.count++] = (EpdRect){x, y, w, h};
        return;
    }
    if (s_probe.y < y || s_probe.y >= y + h) return;
    const int d = s_probe.x < x ? x - s_probe.x : s_probe.x >= x + w ? s_probe.x - (x + w - 1) : 0;
    if (d > slack || d >= s_probe.best) return;
    s_probe.best = d;
    s_probe.off = off;
}

static void probe_box(const html_obj_t* o, int x, int y, int w, int h, int slack) {
    if (!s_probe.on || !o) return;
    if (s_probe.y < y - slack || s_probe.y >= y + h + slack) return;
    const int d = s_probe.x < x ? x - s_probe.x : s_probe.x >= x + w ? s_probe.x - (x + w - 1) : 0;
    if (d > slack || d >= s_probe.best) return;
    s_probe.best = d;
    s_probe.obj = o;
    s_probe.rect = (EpdRect){x, y, w, h};
}

// 最近邻缩放画像素；没像素画一个灰框。/ Draw pixels with nearest-neighbour scaling; a gray box without pixels.
static void draw_obj(uint8_t* fb, const html_obj_t* o, int x0, int y0, int w, int h) {
    if (!fb) { probe_box(o, x0, y0, w, h, 0); return; }
    if (!o->pixels || !o->width || !o->height) {
        for (int x = x0; x < x0 + w; ++x) { epd_draw_pixel(x, y0, 0x80, fb); epd_draw_pixel(x, y0 + h - 1, 0x80, fb); }
        for (int y = y0; y < y0 + h; ++y) { epd_draw_pixel(x0, y, 0x80, fb); epd_draw_pixel(x0 + w - 1, y, 0x80, fb); }
        return;
    }
    for (int y = 0; y < h; ++y) {
        const size_t line = (size_t)((int64_t)y * o->height / h) * o->width;
        for (int x = 0; x < w; ++x) epd_draw_pixel(x0 + x, y0 + y, o->pixels[line + (size_t)((int64_t)x * o->width / w)], fb);
    }
}

/* ---- 行 / Rows ---- */

// 一页里往下走的状态：已用高度、上一段的段距、还在起作用的浮动图。页首的行前空白不算。
// Walking down a page: height used, the previous paragraph gap, and the float still in effect. Space before the
// first row of a page is dropped.
typedef struct {
    int64_t used;
    int last_after;
    uint8_t fside;     // HTML_OBJ_LEFT / RIGHT，0 是没有 / 0 for none
    int fw;            // 浮动图占的宽（含间隙）/ Width the float takes, gap included
    int64_t fbottom;   // 浮动图底边（含间隙）/ Float bottom, gap included
} flow_t;

// 一行（或一张图）在页上的样子。分页、绘制和点图都用它，所以位置必然一致。/ How a row (or an image) sits on the page.
// Pagination, drawing and hit tests all use it, so positions always agree.
typedef struct {
    size_t next;            // 下一行起点 / Start of the next row
    size_t text_from, end;  // 要画的字节区间（去掉段首空白）/ Bytes to draw (leading blanks dropped)
    const blk_t* block;
    bool paragraph_end, first, image;
    bool para;              // 段的第一行 / First line of a paragraph
    int lead;               // 行首左标点收掉的空白 / Blank trimmed from an opening mark at the line start
    int pad;                // 章节标题上面的留白，算在行高里 / Space above a chapter title, part of the row height
    bool cap;               // 这一行开头是下沉的首字 / The row opens with the drop cap
    int slack;              // 段末一行右边空着的宽 / Width left empty on a paragraph's last line
    int px;                 // 行的字号 / Line size
    int height;             // 行高 / Row height
    int before;             // 行前空白（边距、分隔线），在页首时不算 / Space before the row, dropped at a page top
    int after;              // 段后间距 / Gap after the paragraph
    int rule;               // 行前分隔线占的高度 / Height of the rule before the row
    bool page_break;        // 块前分页 / Page break before the block
    int x;                  // 字的起点，相对正文区 / Text start, relative to the body
    int room;               // 这一行能用的宽 / Width available to the line
    int width;              // 字宽（去掉行尾空格）/ Text width without trailing spaces
    int extra;              // 两端对齐要补的宽度，负数是空格要压窄 / Width justification adds; negative shrinks spaces
    bool hyphen;            // 行尾在词里断开，补画连字符 / The line ends inside a word; draw a hyphen
    const html_obj_t* fobj; // 这一行开始的浮动图 / Float starting on this row
    uint8_t fplace;
    int fw, fh;
    const html_obj_t* robj; // 单独占这一行的图 / Image taking this row alone
    int rw, rh;
} row_t;

static int cap_gap(int px, int line_height) { return px < 0 ? 0 : px > 3 * line_height ? 3 * line_height : px; }

// 块第一行前的空白：上边距（和上一段的段距合并，取大的）加分隔线。/ Space before a block's first row: the top margin
// (collapsed with the previous paragraph gap, larger wins) plus the rule.
static void block_before(const blk_t* block, int last_after, row_t* r) {
    const int body = text_line_height(s_px);
    const int mt = is_titled(block) ? 0 : cap_gap(tenths_px(block->margin_top), body);
    r->before = mt > last_after ? mt - last_after : 0;
    if (block->rule_before) { r->rule = body; r->before += body; }
    r->page_break = block->page_break;
}

static int float_gap(void) { return s_px / 2; }

static bool titled_next(const blk_t* b) { return (size_t)(b - s_blocks) + 1 < s_block_count && is_titled(b + 1); }

// 让开还在起作用的浮动图，把行推到它下面。/ Clear the float still in effect, pushing the row below it.
static void clear_float(const flow_t* f, row_t* r, int64_t* top, bool* active) {
    if (*active && f->fbottom > *top) { r->before += (int)(f->fbottom - *top); *top = f->fbottom; }
    *active = false;
}

// 整词挪到下一行会空出行宽的百分之几以上才在词里断开。/ A word splits only when moving it whole would leave more than this
// percentage of the line empty.
#define HYPHEN_UNUSED_PCT 5

// 行尾的英文单词从 wstart 起，前 wn 个字母量过（wcum[i] 是第 i 个字母前的行宽）。返回在词里断开的字母数，0 是不断。
// 整个词得是纯 ASCII 字母，后面不挨着别的字母。
// The English word at the line end starts at wstart, with wn letters measured (wcum[i] is the line width before
// letter i). Returns how many letters stay on the line, 0 for no split. The whole word must be ASCII letters with no
// letter right after it.
static size_t hyphen_cut(size_t wstart, size_t limit, const int64_t* wcum, size_t wn, int64_t room, int hyphen_w) {
    size_t wend = wstart;
    while (wend < limit && wend - wstart <= HYPHEN_EN_WORD_MAX && ascii_letter((uint8_t)s_text[wend])) wend++;
    const size_t len = wend - wstart;
    if (len > HYPHEN_EN_WORD_MAX || (wend < limit && (uint8_t)s_text[wend] >= 0x80)) return 0;
    bool breaks[HYPHEN_EN_WORD_MAX];
    if (!hyphen_en(s_text + wstart, len, breaks)) return 0;
    for (size_t i = wn < len ? wn : len; i-- > 1;)
        if (breaks[i] && wcum[i] + hyphen_w <= room) return i;
    return 0;
}

static bool take_row(size_t off, const flow_t* f, row_t* r) {
    memset(r, 0, sizeof(*r));
    const blk_t* block = block_at(off);
    r->block = block;
    const size_t limit = block ? block->offset + block->len : s_len;
    r->first = block && block->offset == off;
    if (r->first) block_before(block, f->last_after, r);
    int64_t top = f->used ? f->used + r->before : 0;
    bool active = f->fside && f->fbottom > top;
    if (block && (block->image || block->image_src)) {
        clear_float(f, r, &top, &active);
        r->image = true;
        r->height = row_height(block, s_px);
        r->next = limit + (limit < s_len && s_text[limit] == '\n');
        return r->next > off;
    }
    const bool para_start = off == 0 || s_text[off - 1] == '\n' || s_text[off - 1] == '\r' || r->first;
    r->para = para_start;
    const bool heading = is_heading(block);
    const bool titled = is_titled(block), cap = off == s_cap.para && !active &&
                                                top + 2 * text_line_height(s_px) <= s_rect.height;
    const uint8_t align = titled ? (s_title == BOOK_TITLE_CENTER ? HTML_ALIGN_CENTER : HTML_ALIGN_LEFT)
                                 : block ? block->align : HTML_ALIGN_AUTO;
    const bool pre = block && block->pre && !titled;
    const bool centered = align == HTML_ALIGN_CENTER || align == HTML_ALIGN_RIGHT;
    style_iter_t it;
    style_begin(&it, block);
    int inset = titled ? (s_title == BOOK_TITLE_BAR ? s_px / 2 : 0) : block ? tenths_px(block->margin_left) : 0;
    if (inset > s_rect.width / 2) inset = s_rect.width / 2;
    if (inset < 0) inset = 0;
    size_t end = off;
    int indent = 0;
    if (para_start && !heading && !pre && !centered) {
        if (s_indent) {
            // 统一缩进两字：去掉段首原有空白。/ Uniform two-character indent: drop the paragraph's own leading blanks.
            for (size_t n; end < limit && (n = blank_size(end));) end += n;
            if (end < limit && s_text[end] != '\r' && s_text[end] != '\n') indent = 2 * ttf_text_width_px(s_px, "中");
        } else if (block && block->indent) {
            indent = tenths_px(block->indent);
        }
    }
    if (titled && para_start) for (size_t n; end < limit && (n = blank_size(end));) end += n;
    if (titled && r->first && s_rect.height >= 8 * text_line_height(s_px) && !(block > s_blocks && is_titled(block - 1)))
        // 章首的居中标题再往下沉一行，像印刷的书。/ A centered title opening a chapter sinks one more line, as in print.
        r->pad = off ? text_line_height(s_px) / 2 : text_line_height(s_px) * (s_title == BOOK_TITLE_CENTER ? 2 : 1);
    if (cap) { r->cap = true; end = s_cap.at + s_cap.n; indent = 0; }
    int left = inset + indent;
    if (left < 0) left = 0;
    if (left * 2 > s_rect.width) left = inset;
    int lo = left, hi = s_rect.width;
    // 旁边有浮动图时这一行变窄。/ A float alongside narrows the row.
    if (active) { if (f->fside == HTML_OBJ_LEFT) lo += f->fw; else hi -= f->fw; }
    if (cap) lo += s_cap.w;
    if (hi - lo < s_px) { clear_float(f, r, &top, &active); lo = left; hi = s_rect.width; }
    r->text_from = end;
    const int saved = ttf_get_weight();
    s_weight_now = -1;
    // brk 是最近一个能断行的位置，brk_w 是它前面去掉行尾空格的宽度；trimmed 是当前去掉行尾空格的宽度。
    // brk is the latest allowed break and brk_w the width before it without trailing spaces; trimmed is the current
    // width without trailing spaces.
    size_t brk = 0;
    int64_t width = 0, brk_w = 0, trimmed = 0;
    uint32_t prev = 0;
    bool overflow = false, bad = false, ink = false;
    int line_px = style_px(style_at(&it, end));
    // 当前英文单词：起点和每个字母前的行宽；接着上一行断开的半个词不再断。/ The current English word: its start and the
    // line width before each letter; the second half of a word split on the previous line is not split again.
    const bool hyphenate = s_hyphenate && !pre && !heading && !centered;
    const bool justified = !pre && (align == HTML_ALIGN_JUSTIFY || (align == HTML_ALIGN_AUTO && !heading));
    // 英文段落里词间空格最多压窄四分之一：squeeze 是已经排下的空格一共能让出的宽度，blank_w 是最近这串空格的宽度，hung 是
    // 有空格放不下、挂在行外了。/ In English paragraphs spaces may shrink by up to a quarter: squeeze is what the spaces
    // placed so far can give, blank_w the width of the latest blanks, hung a space that did not fit and hangs outside.
    const bool condense = justified && end < limit && latin_para(end);
    int64_t squeeze = 0, blank_w = 0;
    bool hung = false;
    size_t wstart = SIZE_MAX, wn = 0;
    int64_t wcum[HYPHEN_EN_WORD_MAX + 1];
    // 全角标点的空白：kind / ptrim 是紧挨着的前一个标点，tail 是最后一个字在行尾能收掉的。/ Full-width mark blanks: kind
    // and ptrim describe the mark right before, tail is what the last glyph gives up at a line end.
    mark_t kind = MARK_NONE;
    int ptrim = 0, tail = 0;
    while (end < limit && s_text[end] != '\r' && s_text[end] != '\n') {
        size_t n = codepoint_size(s_text + end, s_len - end);
        if (!n) { bad = true; break; }
        const uint32_t cp = shown_cp(end, decode(s_text + end, n));
        const style_t st = style_at(&it, end);
        const int64_t room = hi - lo;
        int64_t glyph;
        if (cp == 0xFFFC && st.obj) {
            const obj_kind_t kind = obj_kind(st.obj, st);
            if (kind == OBJ_NONE) { end += n; if (end == r->text_from + n && !ink) r->text_from = end; continue; }
            if (kind == OBJ_FLOAT || kind == OBJ_ROW) {
                // 浮动图和大图只在行首处理，行中遇到就先断行。/ Floats and large images are handled only at a row
                // start; met mid-row, the row ends before them.
                if (ink || width) break;
                int w, h;
                obj_size(st.obj, &w, &h);
                if (kind == OBJ_FLOAT && !r->fobj) {
                    clear_float(f, r, &top, &active);
                    lo = left;
                    hi = s_rect.width;
                    if (top + h <= s_rect.height && hi - lo - w - float_gap() >= 2 * s_px) {
                        r->fobj = st.obj;
                        r->fplace = st.obj->place;
                        r->fw = w;
                        r->fh = h;
                        if (r->fplace == HTML_OBJ_LEFT) lo += w + float_gap();
                        else hi -= w + float_gap();
                        end += n;
                        r->text_from = end;
                        continue;
                    }
                }
                if (r->fobj) break;   // 一行只放一张 / One image per row
                // 单独占一行：让开浮动图，居中。/ Alone on a row: clear the float and center it.
                clear_float(f, r, &top, &active);
                ttf_set_weight(saved);
                s_weight_now = -1;
                r->robj = st.obj;
                r->rw = w;
                r->rh = h;
                r->height = h;
                r->text_from = r->end = end;
                r->next = end + n;
                if (r->next >= limit && r->next < s_len && (s_text[r->next] == '\n' || s_text[r->next] == '\r')) {
                    r->next++;
                    r->paragraph_end = true;
                    r->after = para_gap(text_line_height(s_px), false);
                }
                return true;
            }
            glyph = obj_glyph_w(st.obj, st, (int)room);
        } else {
            // 字体逐字取整后累加 advance；单字测量避免反复扫描整行前缀。
            // Font advances are rounded per glyph and summed; measure each glyph once instead of every prefix.
            char g[5];
            shown_utf8(end, n, cp, g);
            glyph = glyph_width(st, g);
        }
        if (end > r->text_from && can_break(prev, cp)) { brk = end; brk_w = trimmed - tail; }
        mark_t mark = MARK_NONE;
        const int trim = pre || (cp == 0xFFFC && st.obj) ? 0 : mark_trim(st, cp, &mark);
        int kern = mark_kern(kind, ptrim, mark, trim);
        if (!ink && !para_start && end == r->text_from && mark == MARK_OPEN) kern = r->lead = trim;
        const int close = mark == MARK_CLOSE ? trim : 0;
        const bool letter = ascii_letter(cp);
        if (!letter) wstart = SIZE_MAX;
        else if (!ascii_letter(prev)) {
            // 行首紧接上一行断开的词、或前面挨着拉丁扩展字母（如 é）的，不算能断的英文词。/ A word continuing from
            // the previous line, or right after a Latin extended letter (such as é), is not a word to hyphenate.
            const bool continued = end == r->text_from && end > 0 && ascii_letter((uint8_t)s_text[end - 1]);
            const bool accented = prev >= 0xC0 && prev < 0x250;
            wstart = continued || accented ? SIZE_MAX : end;
            wn = 0;
        }
        if (letter && wstart != SIZE_MAX) {
            if (wn <= HYPHEN_EN_WORD_MAX) wcum[wn] = width;
            wn++;
        }
        int64_t candidate = width + glyph - kern;
        if (candidate < 0) { bad = true; break; }
        const int64_t give = condense && ink ? squeeze + blank_w / 4 : 0;
        if ((candidate - close - give > room || (hung && condense)) && !is_space_cp(cp)) {
            if (end == r->text_from) { bad = true; break; }
            const int64_t unused = room - (brk > r->text_from ? brk_w : 0);
            if (hyphenate && unused * 100 > room * HYPHEN_UNUSED_PCT && letter && wstart != SIZE_MAX && wn <= HYPHEN_EN_WORD_MAX) {
                const size_t cut = hyphen_cut(wstart, limit, wcum, wn, room, glyph_width(st, "-"));
                if (cut) {
                    overflow = true;
                    end = wstart + cut;
                    trimmed = wcum[cut] + glyph_width(st, "-");
                    tail = 0;
                    r->hyphen = true;
                    break;
                }
            }
            overflow = true;
            // 能在词间断就退回去；一个词就放不下才按字切。/ Back off to a word break; split inside a word only when
            // one word cannot fit.
            if (brk > r->text_from) { end = brk; trimmed = brk_w; tail = 0; }
            break;
        }
        // 放不下的空格挂在行外，不占宽。/ A space that does not fit hangs outside the line.
        if (is_space_cp(cp)) {
            if (candidate - give <= room) { width = candidate; blank_w += glyph; }
            else hung = true;
        } else {
            width = trimmed = candidate;
            squeeze = give;
            blank_w = 0;
            ink = true;
            tail = close;
        }
        kind = mark;
        ptrim = trim;
        if (style_px(st) > line_px) line_px = style_px(st);
        end += n;
        prev = cp;
    }
    ttf_set_weight(saved);
    s_weight_now = -1;
    if (bad) return false;
    trimmed -= tail;
    // 退回断点后，行字号只看留下来的字。/ After backing off to a break, the line size counts only the kept glyphs.
    if (overflow) {
        style_iter_t again;
        style_begin(&again, block);
        line_px = style_px(style_at(&again, r->text_from));
        for (size_t at = r->text_from; at < end;) {
            size_t n = codepoint_size(s_text + at, s_len - at);
            if (!n) break;
            const int p = style_px(style_at(&again, at));
            if (p > line_px) line_px = p;
            at += n;
        }
    }
    r->end = end;
    r->next = end;
    if (end < s_len && (s_text[end] == '\r' || s_text[end] == '\n')) {
        r->next = end + 1;
        if (s_text[end] == '\r' && r->next < s_len && s_text[r->next] == '\n') r->next++;
        r->paragraph_end = true;
    }
    r->px = line_px;
    r->height = text_line_height(line_px) + r->pad;
    // 折成几行的标题不跟着宽行距散开。/ A title wrapping onto several rows does not spread with wide line spacing.
    if (titled && r->height - r->pad > line_px * 6 / 5) r->height = line_px * 6 / 5 + r->pad;
    r->width = (int)trimmed;
    r->x = lo;
    r->room = hi - lo;
    const int spare = (int)(hi - lo - trimmed);
    if (align == HTML_ALIGN_CENTER) r->x += spare / 2;
    else if (align == HTML_ALIGN_RIGHT) r->x += spare;
    else if (justified && (overflow || spare < 0)) r->extra = spare;
    else if (justified) r->slack = spare;
    r->x -= r->lead;
    if (r->fobj && !ink) {
        // 只放了一张浮动图、没有字的一行不占高度。/ A row holding only a float and no text takes no height.
        r->height = 0;
        return r->next > off;
    }
    if (r->paragraph_end) {
        r->after = para_gap(r->height - r->pad, heading);
        const bool last = !block || r->next >= limit;
        // 连着的标题（“第一章”“雪夜”）之间挨近些，最后一个下面空一行。/ Titles in a row sit close; the last leaves a line.
        if (titled) r->after = last && !titled_next(block) ? text_line_height(s_px) : text_line_height(s_px) / 6;
        else if (block && last) {
            const int mb = cap_gap(tenths_px(block->margin_bottom), r->height);
            if (mb > r->after) r->after = mb;
            // 预排格式的连续行之间不加段距。/ No gap between consecutive preformatted lines.
            if (pre && (size_t)(block - s_blocks) + 1 < s_block_count && block[1].pre) r->after = 0;
        }
    }
    return r->next > off;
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

// 行放好以后更新页里的状态；before 是实际用上的行前空白。/ Update the page state once a row is placed; before is
// the space actually used above it.
static void flow_commit(flow_t* f, const row_t* r, int before) {
    const int64_t top = f->used + before;
    if (r->fobj) {
        f->fside = r->fplace;
        f->fw = r->fw + float_gap();
        f->fbottom = top + r->fh + s_px / 3;
    } else if (r->cap) {
        // 只让第二行变窄：底边停在第二行中间。/ Only the second row narrows: the bottom stops halfway down it.
        f->fside = HTML_OBJ_LEFT;
        f->fw = s_cap.w;
        f->fbottom = top + r->height * 3 / 2;
    }
    f->used = top + r->height + r->after;
    f->last_after = r->after;
}

static flow_t s_flow;

// 本页刚放下的几行，换页时看要不要把最后一两行或标题带到下一页。/ The latest rows on the page, used at a page break to
// decide whether the last lines or a heading move along.
#define KEEP_ROWS 8
typedef struct {
    size_t off;
    int64_t used;                 // 放这行之前的高度 / Height used before this row
    bool para, heading, text;     // text：能按段拆开的正文 / Body text that may be split
} placed_t;

static bool plain_text(const row_t* r) { return !r->image && !r->robj && !is_heading(r->block) && !(r->block && r->block->pre); }

static void keep_add(placed_t* h, int* n, const row_t* r, size_t off) {
    if (*n == KEEP_ROWS) memmove(h, h + 1, (size_t)--*n * sizeof(*h));
    h[(*n)++] = (placed_t){off, s_flow.used, r->para, is_heading(r->block), plain_text(r)};
}

// r 放不下、要从 off 换页：返回真正的换页处。让出来的地方不能超过页高的四成。/ Row r at off does not fit: return where the
// page really breaks. Giving up more than 40% of the page height is not allowed.
static size_t keep_break(const placed_t* h, int n, const row_t* r, size_t off) {
    if (s_rect.height < 6 * text_line_height(s_px)) return off;
    int cut = n;
    if (plain_text(r) && !r->para && n && h[n - 1].text) {
        if (r->paragraph_end || r->next >= s_len) cut--;   // 全文最后一行后面没有换行 / The text may end without a newline
        else if (h[n - 1].para) cut--;
    }
    while (cut > 0 && h[cut - 1].heading) cut--;
    return cut == n || cut == 0 || h[cut].used * 5 < (int64_t)s_rect.height * 3 ? off : h[cut].off;
}

/* ---- 分页 / Pagination ---- */

void book_layout_free(void) {
    free(s_pages);
    s_pages = NULL;
    s_text = NULL;
    s_para_from = 1;
    s_para_to = 0;
    s_count = s_capacity = s_len = 0;
    s_px = 0;
    s_cap.para = SIZE_MAX;
    s_scan = 0;
    s_flow = (flow_t){0};
    s_complete = false;
    s_blocks = NULL;
    s_block_count = 0;
}

// 找标题后面第一段正文，定下沉的首字。/ Find the first body paragraph after the title and set up the drop cap.
static void find_cap(void) {
    s_cap.para = SIZE_MAX;
    if (!s_drop || !s_block_count) return;
    size_t i = 0, off = 0;
    bool seen = false;
    for (; i < s_block_count; ++i) {
        const blk_t* b = &s_blocks[i];
        if (b->title || is_heading(b)) { seen = true; continue; }
        if (b->image || b->image_src) continue;
        // 跳过只有空白的段。/ Skip paragraphs of only blanks.
        const size_t end = b->offset + b->len;
        for (off = b->offset; off < end;) {
            size_t at = off;
            for (size_t n; at < end && (n = blank_size(at));) at += n;
            if (at < end && s_text[at] != '\r' && s_text[at] != '\n') { s_cap.at = at; break; }
            while (at < end && s_text[at] != '\n') at++;
            off = at + 1;
        }
        if (off < end) break;
    }
    if (!seen || i == s_block_count) return;
    const blk_t* b = &s_blocks[i];
    if (b->pre || b->list || b->margin_left || b->align == HTML_ALIGN_CENTER || b->align == HTML_ALIGN_RIGHT) return;
    const size_t end = b->offset + b->len, n = codepoint_size(s_text + s_cap.at, s_len - s_cap.at);
    const uint32_t cp = decode(s_text + s_cap.at, n);
    const bool latin = ascii_letter(cp) || (cp >= 0xC0 && cp < 0x250);
    if (!latin && !(cp >= 0x3041 && cp <= 0x9FFF && cp != 0x30FB && cp != 0x30FC) && !(cp >= 0xAC00 && cp <= 0xD7A3)) return;
    // 至少要排满两行多，不然大字旁边会空着。/ The paragraph must fill over two rows, or the cap would stand beside nothing.
    const int saved = ttf_get_weight();
    s_weight_now = -1;
    const style_t body = {100, 0, NULL, NULL};
    int64_t width = 0;
    const int64_t need = (int64_t)s_rect.width * 23 / 10;
    for (size_t at = s_cap.at; at < end && width < need && s_text[at] != '\n';) {
        const size_t k = codepoint_size(s_text + at, end - at);
        if (!k) break;
        char g[5] = {0};
        memcpy(g, s_text + at, k);
        width += glyph_width(body, g);
        at += k;
    }
    if (width >= need) {
        // 大字从第一行字的顶排到第二行字的底：汉字按字宽，西文按大写字母的高（约字宽的四分之三）。
        // The cap runs from the top of the first row's characters to the bottom of the second's: by the character width for
        // CJK and by the capital height (about three quarters of it) for Latin.
        const int em = glyph_width(body, "中"), tall = latin ? em * 3 / 4 : em, line = text_line_height(s_px);
        int px = tall > 0 ? (int)((int64_t)s_px * (line + tall) / tall) : 0;
        if (px > 240) px = 240;   // 字体一个字最高 240 像素 / The font draws at most 240 px tall
        char g[5] = {0};
        memcpy(g, s_text + s_cap.at, n);
        const int w = ttf_text_width_px(px, g) + em / 4;
        if (px && w * 3 < s_rect.width) {
            s_cap.para = off;
            s_cap.n = (uint8_t)n;
            s_cap.latin = latin;
            s_cap.px = px;
            s_cap.w = w;
        }
    }
    ttf_set_weight(saved);
    s_weight_now = -1;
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
            if (b->run_count && !b->runs) return false;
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
    s_para_from = 1;
    s_para_to = 0;
    s_len = len;
    s_px = px;
    s_rect = rect;
    find_cap();
    if (!append_page(0)) goto fail;
    return book_layout_extend(2);
fail:
    book_layout_free();
    return false;
}

bool book_layout_extend(size_t pages) {
    if (!s_count) return false;
    if (!pages || s_complete) return true;
    size_t target = pages > PAGE_MAX - book_layout_page_count() ? PAGE_MAX : book_layout_page_count() + pages;
    placed_t rows[KEEP_ROWS];
    int placed = 0;   // 每次进来都在新页页首 / Every call starts at a page top
    while (s_scan < s_len) {
        row_t r;
        if (!take_row(s_scan, &s_flow, &r)) goto fail;
        if (skip_line(s_scan)) { s_scan = r.next; continue; }
        if (r.height > s_rect.height) goto fail;
        int before = s_flow.used ? r.before : 0;
        if (s_flow.used && (r.page_break || s_flow.used + before + r.height > s_rect.height)) {
            if (!r.page_break) s_scan = keep_break(rows, placed, &r, s_scan);
            if (!append_page(s_scan)) goto fail;
            s_flow = (flow_t){0};
            placed = 0;
            before = 0;
            if (book_layout_page_count() >= target) return true;
            // 换页后在页首重新取这一行：浮动图和行宽可能不同。/ Take the row again at the new page top: floats and
            // widths may differ.
            if (!take_row(s_scan, &s_flow, &r) || r.height > s_rect.height) goto fail;
        }
        keep_add(rows, &placed, &r, s_scan);
        flow_commit(&s_flow, &r, before);
        s_scan = r.next;
    }
    s_complete = true;
    return true;
fail:
    book_layout_free();
    return false;
}

/* ---- 分页缓存 / Page cache ---- */

// 排版算法变了就改这个数，旧缓存全部作废。/ Bump when the layout algorithm changes; every old cache goes stale.
#define LAYOUT_VERSION 4u

static uint64_t fnv(uint64_t h, const void* data, size_t n) {
    const uint8_t* p = data;
    for (size_t i = 0; i < n; ++i) { h ^= p[i]; h *= 0x100000001b3ull; }
    return h;
}
static uint64_t fnv_int(uint64_t h, int64_t v) { return fnv(h, &v, sizeof(v)); }

uint64_t book_layout_key(uint64_t salt) {
    if (!s_count) return 0;
    uint64_t h = 0xcbf29ce484222325ull;
    const int64_t head[] = {LAYOUT_VERSION, s_rect.width, s_rect.height, s_px, s_line_pct, s_para, s_indent,
                            s_underline, s_skip_blank, s_hyphenate, s_title, s_drop, ttf_base_weight(), (int64_t)salt, (int64_t)s_len,
                            (int64_t)s_block_count};
    for (size_t i = 0; i < sizeof(head) / sizeof(head[0]); ++i) h = fnv_int(h, head[i]);
    h = fnv(h, s_text, s_len);
    // 块的样子、样式段和图片大小都影响分页；指针不算。/ Block looks, runs and image sizes all affect pages; pointers
    // do not count.
    for (size_t i = 0; i < s_block_count; ++i) {
        const blk_t* b = &s_blocks[i];
        const int64_t f[] = {b->heading, b->title, b->level, b->align, b->indent, b->margin_left, b->margin_top, b->margin_bottom,
                             b->list, b->list_number, b->pre, b->page_break, b->rule_before, b->image != NULL,
                             b->image_src != NULL, b->image_width, b->image_height, b->run_count};
        for (size_t k = 0; k < sizeof(f) / sizeof(f[0]); ++k) h = fnv_int(h, f[k]);
        for (uint32_t r = 0; b->runs && r < b->run_count; ++r) {
            const html_run_t* run = &b->runs[r];
            h = fnv_int(h, run->at);
            h = fnv_int(h, run->size);
            h = fnv_int(h, run->flags);
            if (run->obj && (run->flags & HTML_RUN_OBJECT)) {
                const html_obj_t* o = run->obj;
                const int64_t g[] = {o->pixels != NULL, o->width, o->height, o->hint_w, o->hint_h, o->place};
                for (size_t k = 0; k < sizeof(g) / sizeof(g[0]); ++k) h = fnv_int(h, g[k]);
            }
        }
    }
    return h ? h : 1;
}

size_t book_layout_copy_pages(uint32_t* out, size_t cap) {
    if (!s_complete || !out || cap < s_count) return 0;
    for (size_t i = 0; i < s_count; ++i) out[i] = (uint32_t)s_pages[i];
    return s_count;
}

bool book_layout_adopt(const uint32_t* starts, size_t count) {
    if (!s_count || !starts || !count || count > PAGE_MAX || starts[0] != 0) return false;
    for (size_t i = 1; i < count; ++i)
        if (starts[i] <= starts[i - 1] || starts[i] >= s_len || ((unsigned char)s_text[starts[i]] & 0xc0) == 0x80)
            return false;
    if (count > s_capacity) {
        size_t* pages = heap_caps_realloc(s_pages, count * sizeof(*pages), PSRAM_CAPS);
        if (!pages) return false;
        s_pages = pages;
        s_capacity = count;
    }
    for (size_t i = 0; i < count; ++i) s_pages[i] = starts[i];
    s_count = count;
    s_scan = s_len;
    s_complete = true;
    return true;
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

/* ---- 绘制 / Drawing ---- */

// 攒一段同样式、中间不加宽的字一次画。/ Collect glyphs of one style with no widened gap and draw them in one call.
typedef struct {
    uint8_t* fb;
    char buf[192];
    size_t len;
    int x, width, baseline, line_px;
    style_t st;
} seg_t;

static void seg_flush(seg_t* s) {
    if (!s->len) return;
    if (!s->fb) { s->x += s->width; s->width = 0; s->len = 0; return; }
    s->buf[s->len] = 0;
    use_weight(s->st);
    ttf_set_slant(s->st.flags & HTML_RUN_ITALIC ? 20 : 0);
    int y = s->baseline;
    if (s->st.flags & HTML_RUN_SUP) y -= style_px(s->st) / 3;
    else if (s->st.flags & HTML_RUN_SUB) y += style_px(s->st) / 6;
    const int px = glyph_px(s->st);
    ttf_draw_text_px(s->fb, s->x, y, px, s->buf, EPD_DRAW_ALIGN_LEFT, 0, 15);
    // 没有字重轴的字体由 ttf_font 按字重加粗，这里不再错开重画。/ Fonts without a weight axis are emboldened by
    // ttf_font from the weight, so no offset redraw here.
    s->x += s->width;
    s->width = 0;
    s->len = 0;
}

// 列表符号画在左缩进里，第一行字的左边。/ List markers sit in the left inset, left of the first line.
static void draw_marker(uint8_t* fb, const blk_t* block, int text_x, int baseline) {
    char marker[12];
    if (block->list == HTML_LIST_NUMBER) snprintf(marker, sizeof(marker), "%u.", (unsigned)block->list_number);
    else snprintf(marker, sizeof(marker), "\xe2\x80\xa2");
    const int w = ttf_text_width_px(s_px, marker);
    const int x = text_x - s_px / 2 - w;
    if (x >= s_rect_draw_x) ttf_draw_text_px(fb, x, baseline, s_px, marker, EPD_DRAW_ALIGN_LEFT, 0, 15);
}

// 同一段上一行每处加宽多少、头几处多一像素，段末一行照着用。/ How much each gap of the paragraph's previous line widened,
// and how many first gaps took one more pixel; the last line repeats it.
static int s_row_share, s_row_rem;

static void draw_text_row(uint8_t* fb, EpdRect rect, const row_t* r, int top) {
    size_t len = r->end;
    while (len > r->text_from && (s_text[len - 1] == ' ' || s_text[len - 1] == '\t')) len--;   // 行尾空格不画 / No trailing spaces
    const int saved = ttf_get_weight();
    s_weight_now = -1;
    const int baseline = top + ttf_ascender_px(r->px);
    if (fb && r->first && r->block && r->block->list) draw_marker(fb, r->block, rect.x + r->x, baseline);
    // 两端对齐：数能加宽的位置。有汉字、假名的行在字间加宽；韩文行先加宽词间空格（没有空格才在字间），每处最多补一个
    // 字宽；英文每个空格最多半个字宽。超过就不对齐。
    // Justification: count widenable gaps. Lines with Han or kana widen between characters; Korean lines widen the
    // spaces between words (between syllables only without spaces), at most one character per gap; English at most
    // half a character per space. Beyond that the line stays ragged.
    int gaps = 0, share = 0, rem = 0;
    bool square = false;
    const bool repeat = !r->extra && r->slack > 0 && (s_row_share || s_row_rem);
    if (r->extra > 0 || repeat) {
        bool han = false, hangul = false, spaced = false;
        for (size_t i = r->text_from; i < len;) {
            const size_t n = codepoint_size(s_text + i, len - i);
            if (!n) break;
            const uint32_t cp = decode(s_text + i, n);
            if (is_hangul(cp)) hangul = true;
            else if (is_square(cp)) han = true;
            else if (is_space_cp(cp) && i > r->text_from) spaced = true;
            i += n;
        }
        square = han || (hangul && !spaced);
        const int limit = square || hangul ? r->px : r->px / 2;
        uint32_t prev = 0;
        for (size_t i = r->text_from; i < len;) {
            const size_t n = codepoint_size(s_text + i, len - i);
            if (!n) break;
            const uint32_t cp = decode(s_text + i, n);
            if (i > r->text_from && stretch_gap(prev, cp, square)) gaps++;
            prev = cp;
            i += n;
        }
        if (repeat) {
            share = s_row_share;
            rem = s_row_rem < gaps ? s_row_rem : gaps;
            if (!square || share * gaps + rem > r->slack) gaps = share = rem = 0;
        } else if (gaps && r->extra <= gaps * limit) { share = r->extra / gaps; rem = r->extra % gaps; }
        else gaps = 0;
    } else if (r->extra < 0) {
        // 压窄：少掉的宽度平均分到各个词间空格上。/ Shrinking: the missing width is shared by the spaces between words.
        uint32_t prev = 0;
        for (size_t i = r->text_from; i < len;) {
            const size_t n = codepoint_size(s_text + i, len - i);
            if (!n) break;
            const uint32_t cp = decode(s_text + i, n);
            if (i > r->text_from && stretch_gap(prev, cp, false)) gaps++;
            prev = cp;
            i += n;
        }
        if (gaps) { share = r->extra / gaps; rem = r->extra % gaps; }
    }
    // 拉得太开的行（比如挨着图）不带给下一行。/ A line stretched too far (say beside an image) is not repeated.
    const bool carry = square && gaps && share <= r->px / 4;
    s_row_share = carry ? share : 0;
    s_row_rem = carry ? rem : 0;
    seg_t seg = {.fb = fb, .x = rect.x + r->x, .baseline = baseline, .line_px = r->px};
    style_iter_t it;
    style_begin(&it, r->block);
    uint32_t prev = 0;
    const bool pre = r->block && r->block->pre;
    mark_t kind = MARK_NONE;
    int ptrim = 0;
    for (size_t i = r->text_from; i < len;) {
        const size_t n = codepoint_size(s_text + i, len - i);
        if (!n) break;
        const uint32_t cp = shown_cp(i, decode(s_text + i, n));
        const style_t st = style_at(&it, i);
        const bool widen = gaps && i > r->text_from && stretch_gap(prev, cp, square);
        const bool object = cp == 0xFFFC && st.obj;
        mark_t mark = MARK_NONE;
        const int trim = pre || object ? 0 : mark_trim(st, cp, &mark);
        const int kern = mark_kern(kind, ptrim, mark, trim);
        kind = mark;
        ptrim = trim;
        if (widen || kern || object || st.size != seg.st.size || st.flags != seg.st.flags || seg.len + 5 >= sizeof(seg.buf)) {
            seg_flush(&seg);
            seg.st = st;
        }
        if (widen) {
            const int one = (rem > 0) - (rem < 0);
            seg.x += share + one;
            rem -= one;
        }
        seg.x -= kern;
        if (object) {
            // 行内图：一个字高，底边落在基线略下。/ Inline image: one character tall, bottom just below the baseline.
            if (obj_kind(st.obj, st) == OBJ_GLYPH) {
                const int w = obj_glyph_w(st.obj, st, r->room), h = style_px(st);
                draw_obj(fb, st.obj, seg.x, baseline - h * 4 / 5, w, h);
                seg.x += w;
            }
            prev = cp;
            i += n;
            continue;
        }
        char glyph[5];
        const size_t gn = shown_utf8(i, n, cp, glyph);
        memcpy(seg.buf + seg.len, glyph, gn);
        seg.len += gn;
        const int gw = glyph_width(st, glyph);
        // 链接的字点着小，左右上下各放宽半个字。/ Link glyphs are small targets; allow half a character around them.
        if (!fb) probe_box(st.link, seg.x + seg.width, top, gw, r->height, s_px / 2);
        if (!fb && s_probe.text) probe_text(i, seg.x + seg.width, top, gw, s_probe.rects ? r->px : r->height, s_px / 2);
        seg.width += gw;
        prev = cp;
        i += n;
    }
    if (r->hyphen && seg.len + 2 < sizeof(seg.buf)) {
        seg.buf[seg.len++] = '-';
        seg.width += glyph_width(seg.st, "-");
    }
    seg_flush(&seg);
    ttf_set_slant(0);
    ttf_set_weight(saved);
    s_weight_now = -1;
    if (fb && s_underline && !is_heading(r->block)) {
        // 行下虚线：落在字下方、行间空白的中间，整行宽。/ Dashed rule under the text, mid-way into the line gap.
        const int gap = r->height - r->px;
        const int y = top + r->px + (gap > 6 ? gap / 2 : 3);
        if (y < rect.y + rect.height)
            for (int x = rect.x; x < rect.x + rect.width; ++x) if (x % 6 < 4) epd_draw_pixel(x, y, 0x80, fb);
    }
}

// 分隔线：行前空白里居中一条三分之一宽的灰线。/ Rule: a gray line a third of the width, centered in the space before.
static void draw_rule(uint8_t* fb, EpdRect rect, int top, int height) {
    const int y = top + height / 2, w = rect.width / 3, x0 = rect.x + (rect.width - w) / 2;
    for (int x = x0; x < x0 + w; ++x) epd_draw_pixel(x, y, 0x80, fb);
}

// 下沉的首字。汉字的笔画比基线低一点（约字宽的十分之一），放大后往上提，底边和第二行对齐。
// The drop cap. CJK ink dips a little below the baseline (about a tenth of the width), so the large one is raised to line its
// bottom up with the second row.
static void draw_cap(uint8_t* fb, EpdRect rect, const row_t* r, int top) {
    const int x = rect.x + r->x + r->lead - s_cap.w;
    if (!fb) {
        if (s_probe.text) probe_text(s_cap.at, x, top, s_cap.w, s_probe.rects ? r->px : 2 * r->height, s_px / 2);
        return;
    }
    char g[5] = {0};
    memcpy(g, s_text + s_cap.at, s_cap.n);
    int y = top + r->height + ttf_ascender_px(s_px);
    if (!s_cap.latin) y -= (ttf_text_width_px(s_cap.px, "中") - ttf_text_width_px(s_px, "中")) / 10;
    ttf_draw_text_px(fb, x, y, s_cap.px, g, EPD_DRAW_ALIGN_LEFT, 0, 15);
}

// 标题的竖线或横线；top 是字的顶。竖线在几行、几个连着的标题之间不断开。/ A title's bar or line; top is the top of the
// glyphs. The bar runs unbroken through several rows and titles in a row.
static void draw_title_mark(uint8_t* fb, EpdRect rect, const row_t* r, int top) {
    const bool last = (r->paragraph_end || r->next >= s_len) && !titled_next(r->block);
    const int height = r->height - r->pad, thick = s_px / 10 < 3 ? 3 : s_px / 10;
    if (s_title == BOOK_TITLE_BAR)
        for (int y = top; y < top + (last ? r->px : height + r->after) && y < rect.y + rect.height; ++y)
            for (int x = rect.x; x < rect.x + thick; ++x) epd_draw_pixel(x, y, 0, fb);
    if (s_title == BOOK_TITLE_LINE && last) {
        const int y = top + r->px + s_px / 4;
        for (int k = 0; k < 2 && y + k < rect.y + rect.height; ++k)
            for (int x = rect.x; x < rect.x + rect.width; ++x) epd_draw_pixel(x, y + k, 0, fb);
    }
}

static bool page_args_ok(size_t page, EpdRect rect) {
    return page < book_layout_page_count() && rect.width == s_rect.width && rect.height == s_rect.height &&
           rect.x >= 0 && rect.y >= 0 && rect.x <= INT_MAX - rect.width && rect.y <= INT_MAX - rect.height;
}

// 画一页；fb 为 NULL 时只做点中测试。/ Paint a page; with fb NULL only probe hits.
static void paint_page(uint8_t* fb, size_t page, EpdRect rect) {
    size_t off = s_pages[page];
    const size_t end = page + 1 < s_count ? s_pages[page + 1] : s_len;
    flow_t f = {0};
    s_rect_draw_x = rect.x;
    s_row_share = s_row_rem = 0;
    while (off < end) {
        row_t r;
        if (!take_row(off, &f, &r)) return;
        if (skip_line(off)) { off = r.next; continue; }
        const int before = f.used ? r.before : 0;
        if (f.used + before + r.height > rect.height) return;
        const int top = rect.y + (int)f.used + before;
        if (fb && before && r.rule) draw_rule(fb, rect, top - r.rule, r.rule);
        const blk_t* block = r.block;
        if (r.fobj)
            draw_obj(fb, r.fobj, r.fplace == HTML_OBJ_LEFT ? rect.x : rect.x + rect.width - r.fw, top, r.fw, r.fh);
        if (r.robj) {
            draw_obj(fb, r.robj, rect.x + (rect.width - r.rw) / 2, top, r.rw, r.rh);
        } else if (!fb && r.image) {
            // 图片块由 book_layout_image_at 管。/ Image blocks belong to book_layout_image_at.
        } else if (r.image && block->image) {
            int image_width, image_height;
            image_size(block, &image_width, &image_height);
            const int left = rect.x + (rect.width - image_width) / 2;
            for (int y = 0; y < image_height; ++y) for (int x = 0; x < image_width; ++x) {
                size_t src = (size_t)((int64_t)y * block->image_height / image_height) * block->image_width +
                             (size_t)((int64_t)x * block->image_width / image_width);
                epd_draw_pixel(left + x, top + y, block->image[src], fb);
            }
        } else if (r.image) {
            draw_placeholder(fb, block, placeholder_rect(rect, top - rect.y, r.height));
        } else if (r.end > r.text_from) {
            if (r.cap) draw_cap(fb, rect, &r, top);
            draw_text_row(fb, rect, &r, top + r.pad);
            if (fb && is_titled(block)) draw_title_mark(fb, rect, &r, top + r.pad);
        }
        if (r.paragraph_end) s_row_share = s_row_rem = 0;
        flow_commit(&f, &r, before);
        off = r.next;
    }
}

void book_layout_draw_page(uint8_t* fb, size_t page, EpdRect rect, int px) {
    if (!fb || px != s_px || !page_args_ok(page, rect)) return;
    paint_page(fb, page, rect);
}

const html_obj_t* book_layout_object_at(size_t page, EpdRect rect, int x, int y, EpdRect* hit) {
    if (!page_args_ok(page, rect)) return NULL;
    s_probe = (probe_t){.on = true, .x = x, .y = y, .best = INT_MAX};
    paint_page(NULL, page, rect);
    s_probe.on = false;
    if (s_probe.obj && hit) *hit = s_probe.rect;
    return s_probe.obj;
}

size_t book_layout_text_at(size_t page, EpdRect rect, int x, int y) {
    if (!page_args_ok(page, rect)) return SIZE_MAX;
    s_probe = (probe_t){.text = true, .x = x, .y = y, .best = INT_MAX, .off = SIZE_MAX};
    paint_page(NULL, page, rect);
    s_probe.text = false;
    return s_probe.off;
}

int book_layout_range_rects(size_t page, EpdRect rect, size_t from, size_t to, EpdRect* out, int cap) {
    if (!page_args_ok(page, rect) || !out || cap <= 0 || from >= to) return 0;
    s_probe = (probe_t){.text = true, .from = from, .to = to, .rects = out, .cap = cap};
    paint_page(NULL, page, rect);
    const int n = s_probe.count;
    s_probe = (probe_t){0};
    return n;
}

size_t book_layout_image_at(size_t page, EpdRect rect, int x, int y, EpdRect* hit) {
    if (!page_args_ok(page, rect) || x < rect.x || y < rect.y || x >= rect.x + rect.width || y >= rect.y + rect.height)
        return SIZE_MAX;
    size_t off = s_pages[page];
    const size_t end = page + 1 < s_count ? s_pages[page + 1] : s_len;
    flow_t f = {0};
    while (off < end) {
        row_t r;
        if (!take_row(off, &f, &r)) return SIZE_MAX;
        if (skip_line(off)) { off = r.next; continue; }
        const int before = f.used ? r.before : 0;
        if (f.used + before + r.height > rect.height) return SIZE_MAX;
        if (r.image && r.block->image_src && !r.block->image) {
            EpdRect area = placeholder_rect(rect, (int)f.used + before, r.height);
            if (x >= area.x && x < area.x + area.width && y >= area.y && y < area.y + area.height) {
                if (hit) *hit = area;
                return (size_t)(r.block - s_blocks);
            }
        }
        flow_commit(&f, &r, before);
        off = r.next;
    }
    return SIZE_MAX;
}
