/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 * 中文：用伪字体验证布局完整性、偏移和测宽复杂度。
 * English: Verify layout completeness, offsets and measurement complexity using a fake font.
 * 冻结：只用于宿主测试。/ Frozen: Host testing only.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "book_layout.h"
#include "ttf_font.h"
static char drawn[20000];
static size_t measured_codepoints;
static size_t measure_calls;
static int first_draw_px, last_draw_px;
static size_t image_pixels;
static int draw_x[256], draw_y[256], draw_px[256], draw_n;
void epd_draw_pixel(int x, int y, uint8_t color, uint8_t* fb) {
    (void)color; (void)fb;
    assert(x >= 0 && y >= 0);
    ++image_pixels;
}
int ttf_text_width_px(int px, const char* text) {
    int n = 0, width = 0;
    for (; *text; text++) if (((unsigned char)*text & 0xc0) != 0x80) {
        n++;
        // 窄弯引号的专用码位（F4 开头）算四分之一宽。/ The private narrow quotes (lead byte F4) take a quarter.
        width += (unsigned char)*text == 0xF4 ? px / 4 : *text == 'i' ? px / 2 : *text == 'W' ? px + px / 2 : px;
    }
    measured_codepoints += (size_t)n;
    measure_calls++;
    return width;
}
// 假标点：“，。」”右边、“「“”左边各有半个字空白。/ Fake marks: half a character blank on the right of ，。」 and the left of
// 「 and the opening quote.
int ttf_punct_trim_px(int px, uint32_t cp, bool* opening) {
    *opening = cp == 0x300C || cp == 0x201C;
    return *opening || cp == 0xFF0C || cp == 0x3002 || cp == 0x300D ? px / 2 : 0;
}
int ttf_ascender_px(int px) { return px; }
static int weight = 400, slant;
static size_t bold_draws, italic_draws;
void ttf_set_weight(int w) { weight = w; }
int ttf_get_weight(void) { return weight; }
int ttf_base_weight(void) { return 400; }
bool ttf_font_has_weight(void) { return true; }
void ttf_set_slant(int pct) { slant = pct; }
void ttf_draw_text_px(uint8_t* fb, int x, int y, int px, const char* text,
                      enum EpdFontFlags align, uint8_t fg, uint8_t bg) {
    (void)fb; (void)x; (void)y; (void)px; (void)align;
    assert(fg <= 15 && bg <= 15);
    if (draw_n < 256) { draw_x[draw_n] = x; draw_y[draw_n] = y; draw_px[draw_n++] = px; }
    if (weight > 400) ++bold_draws;
    if (slant) ++italic_draws;
    if (!drawn[0]) first_draw_px = px;
    last_draw_px = px;
    assert(strlen(drawn) + strlen(text) < sizeof(drawn));
    strcat(drawn, text);
}
static void draw_all(EpdRect r) {
    uint8_t fb = 0;
    drawn[0] = 0; draw_n = 0; bold_draws = italic_draws = 0; image_pixels = 0;
    for (size_t i = 0; i < book_layout_page_count(); ++i) book_layout_draw_page(&fb, i, r, 10);
}
// 样式：对齐、缩进、列表、样式段、边距、分页、分隔线、预排、上标。/ Styles: alignment, insets, lists, runs, margins,
// page breaks, rules, preformatted text and superscript.
static void style_tests(void) {
    book_layout_set_style(150, 1, false, false, false);
    EpdRect r = {0, 0, 100, 200};
    // 居中、靠右、左缩进 2 字（20 px）靠左。/ Centered, right-aligned, and left-aligned with a 2-em (20 px) inset.
    blk_t aligned[] = {{.offset=0,.len=2,.align=HTML_ALIGN_CENTER}, {.offset=3,.len=2,.align=HTML_ALIGN_RIGHT},
                       {.offset=6,.len=2,.align=HTML_ALIGN_LEFT,.margin_left=20}};
    assert(book_layout_build_blocks("ab\ncd\nef", 8, aligned, 3, r, 10));
    draw_all(r);
    assert(draw_n == 3 && draw_x[0] == 40 && draw_x[1] == 80 && draw_x[2] == 20);
    // 列表符号画在缩进里。/ List markers sit in the inset.
    blk_t listed[] = {{.offset=0,.len=1,.list=HTML_LIST_NUMBER,.list_number=3,.margin_left=30}};
    assert(book_layout_build_blocks("x", 1, listed, 1, r, 10));
    draw_all(r);
    assert(!strcmp(drawn, "3.x") && draw_x[0] == 5 && draw_x[1] == 30);
    // 样式段：粗体、斜体、放大，行高跟最大字号走（20 px → 30）。/ Runs: bold, italic, larger; the line height follows
    // the largest size (20 px → 30).
    static const html_run_t runs[] = {{.at=1,.size=100,.flags=HTML_RUN_BOLD}, {.at=2,.size=200,.flags=HTML_RUN_ITALIC}};
    blk_t rich[] = {{.offset=0,.len=3,.runs=runs,.run_count=2}, {.offset=4,.len=1}};
    assert(book_layout_build_blocks("abc\nd", 5, rich, 2, (EpdRect){0,0,100,40}, 10));
    assert(book_layout_page_count() == 2);
    draw_all((EpdRect){0,0,100,40});
    assert(!strcmp(drawn, "abcd") && draw_n == 4 && bold_draws == 1 && italic_draws == 1);
    assert(draw_x[1] == 10 && draw_x[2] == 20 && draw_px[2] == 20 && draw_y[0] == 20 && draw_y[2] == 20);
    blk_t bad_runs[] = {{.offset=0,.len=3,.run_count=1}};
    assert(!book_layout_build_blocks("abc", 3, bad_runs, 1, r, 10));
    // 上边距和上一段的段距合并：b 在 15+5+25=45。页首的上边距不算。/ Top margins collapse with the previous gap: b sits
    // at 15+5+25=45. A top margin at the page top is dropped.
    blk_t spaced[] = {{.offset=0,.len=1}, {.offset=2,.len=1,.margin_top=30}};
    assert(book_layout_build_blocks("a\nb", 3, spaced, 2, (EpdRect){0,0,100,70}, 10));
    draw_all((EpdRect){0,0,100,70});
    assert(book_layout_page_count() == 1 && draw_y[1] == 45 + 10);
    assert(book_layout_build_blocks("a\nb", 3, spaced, 2, (EpdRect){0,0,100,50}, 10));
    assert(book_layout_page_count() == 2);
    draw_all((EpdRect){0,0,100,50});
    assert(draw_y[1] == 10);
    // 块前分页。/ A page break before a block.
    blk_t broken[] = {{.offset=0,.len=1}, {.offset=2,.len=1,.page_break=true}};
    assert(book_layout_build_blocks("a\nb", 3, broken, 2, r, 10) && book_layout_page_count() == 2);
    assert(book_layout_page_start_offset(1) == 2);
    // 分隔线占一行，居中三分之一宽。/ A rule takes one line, a centered third of the width.
    blk_t ruled[] = {{.offset=0,.len=1}, {.offset=2,.len=1,.rule_before=true}};
    assert(book_layout_build_blocks("a\nb", 3, ruled, 2, r, 10));
    draw_all(r);
    assert(image_pixels == 33 && draw_y[1] == 15 + 5 + 15 + 10);
    // 首行缩进：按原文时用样式表的值，缩进两字时统一两字。/ First-line indent: the style sheet's value when following
    // the source, two characters with the setting on.
    blk_t indented[] = {{.offset=0,.len=1,.indent=15}};
    assert(book_layout_build_blocks("x", 1, indented, 1, r, 10));
    draw_all(r);
    assert(draw_x[0] == 15);
    book_layout_set_style(150, 1, true, false, false);
    assert(book_layout_build_blocks("x", 1, indented, 1, r, 10));
    draw_all(r);
    assert(draw_x[0] == 20);
    book_layout_set_style(150, 1, false, false, false);
    // 预排格式：连续行之间不加段距，首空白保留。/ Preformatted: no gap between consecutive lines; leading blanks stay.
    blk_t pre[] = {{.offset=0,.len=2,.pre=true}, {.offset=3,.len=1,.pre=true}, {.offset=5,.len=1}};
    assert(book_layout_build_blocks(" x\ny\nz", 6, pre, 3, r, 10));
    draw_all(r);
    assert(!strcmp(drawn, " xyz") && draw_y[1] == 15 + 10 && draw_y[2] == 15 + 15 + 5 + 10);
    // 上标小一号、抬高。/ Superscripts are smaller and raised.
    static const html_run_t sup[] = {{.at=1,.size=100,.flags=HTML_RUN_SUP}};
    blk_t note[] = {{.offset=0,.len=2,.runs=sup,.run_count=1}};
    assert(book_layout_build_blocks("a1", 2, note, 1, r, 10));
    draw_all(r);
    assert(draw_n == 2 && draw_px[1] == 7 && draw_y[1] == draw_y[0] - 3 && draw_x[1] == 10);
}
// 图片对象：行内小图一个字高，靠边浮动的图让文字绕开，大图单独一行，解不出的浮动图不占地方。/ Image objects: small
// inline images one character tall, floats that text wraps around, large images alone on a row, undecoded floats
// taking no room.
static void object_tests(void) {
    book_layout_set_style(150, 1, false, false, false);
    const EpdRect r = {0, 0, 100, 200};
    static uint8_t px[80 * 60];
    memset(px, 0x40, sizeof(px));
    // 行内：4×4 的图缩到 10 px 高、10 px 宽，b 在 20。/ Inline: a 4x4 image becomes 10x10 and b sits at 20.
    html_obj_t icon = {.pixels = px, .width = 4, .height = 4};
    html_run_t inl[] = {{.at=1,.size=100,.flags=HTML_RUN_OBJECT,.obj=&icon}, {.at=4,.size=100}};
    blk_t inl_b[] = {{.offset=0,.len=5,.runs=inl,.run_count=2}};
    assert(book_layout_build_blocks("a\xef\xbf\xbc" "b", 5, inl_b, 1, r, 10));
    draw_all(r);
    assert(!strcmp(drawn, "ab") && draw_x[1] == 20 && image_pixels == 100);
    // 没解出来、也没给大小的行内图画一个字大的框。/ An undecoded inline image without a size draws a one-character box.
    icon.pixels = NULL;
    assert(book_layout_build_blocks("a\xef\xbf\xbc" "b", 5, inl_b, 1, r, 10));
    draw_all(r);
    assert(draw_x[1] == 20 && image_pixels == 40);
    // 靠左浮动 40×30：前两行从 45 起（图宽加半字间隙），下一段在图下面，从 0 起。/ A 40x30 left float: the first two
    // rows start at 45 (image plus half a character), the next paragraph is below it and starts at 0.
    html_obj_t fl = {.pixels = px, .width = 40, .height = 30, .place = HTML_OBJ_LEFT};
    html_run_t fl_runs[] = {{.at=0,.size=100,.flags=HTML_RUN_OBJECT,.obj=&fl}, {.at=3,.size=100}};
    const char wrap[] = "\xef\xbf\xbc" "aaaaaaaaaa\nbbbbbbbbbb";
    blk_t fl_b[] = {{.offset=0,.len=13,.runs=fl_runs,.run_count=2}, {.offset=14,.len=10}};
    assert(book_layout_build_blocks(wrap, strlen(wrap), fl_b, 2, r, 10));
    draw_all(r);
    assert(!strcmp(drawn, "aaaaaaaaaabbbbbbbbbb") && image_pixels == 1200);
    assert(draw_n == 3 && draw_x[0] == 45 && draw_x[1] == 45 && draw_x[2] == 0);
    assert(draw_y[0] == 10 && draw_y[1] == 25 && draw_y[2] == 35 + 10);
    // 靠右：字从 0 起，宽度一样少。/ Right float: text starts at 0 with the same reduced width.
    fl.place = HTML_OBJ_RIGHT;
    assert(book_layout_build_blocks(wrap, strlen(wrap), fl_b, 2, r, 10));
    draw_all(r);
    assert(draw_n == 3 && draw_x[0] == 0 && draw_x[1] == 0 && draw_x[2] == 0 && draw_y[1] == 25);
    // 解不出的浮动图不占地方。/ An undecoded float takes no room.
    fl.pixels = NULL;
    assert(book_layout_build_blocks(wrap, strlen(wrap), fl_b, 2, r, 10));
    draw_all(r);
    assert(!strcmp(drawn, "aaaaaaaaaabbbbbbbbbb") && draw_x[0] == 0 && image_pixels == 0);
    fl.pixels = px;
    fl.place = HTML_OBJ_LEFT;
    // 这页放不下浮动图：换到下一页页首再浮动。/ A float that does not fit this page floats at the next page top.
    const char late[] = "a\n\xef\xbf\xbc" "bb";
    html_run_t late_runs[] = {{.at=0,.size=100,.flags=HTML_RUN_OBJECT,.obj=&fl}, {.at=3,.size=100}};
    blk_t late_b[] = {{.offset=0,.len=1}, {.offset=2,.len=5,.runs=late_runs,.run_count=2}};
    assert(book_layout_build_blocks(late, strlen(late), late_b, 2, (EpdRect){0,0,100,40}, 10));
    assert(book_layout_page_count() == 2 && book_layout_page_start_offset(1) == 2);
    draw_all((EpdRect){0,0,100,40});
    assert(!strcmp(drawn, "abb") && draw_x[1] == 45 && draw_y[1] == 10 && image_pixels == 1200);
    // 比两行高的行内图单独占一行，居中。/ Inline images taller than two lines take a centered row of their own.
    html_obj_t big = {.pixels = px, .width = 80, .height = 60};
    html_run_t big_runs[] = {{.at=1,.size=100,.flags=HTML_RUN_OBJECT,.obj=&big}, {.at=4,.size=100}};
    assert(book_layout_build_blocks("a\xef\xbf\xbc" "b", 5, (blk_t[]){{.offset=0,.len=5,.runs=big_runs,.run_count=2}}, 1, r, 10));
    draw_all(r);
    assert(!strcmp(drawn, "ab") && draw_n == 2 && draw_y[1] == 15 + 60 + 10 && image_pixels == 4800);
    // 宽度提示：50% 的正文宽，按比例算高。/ Width hint: half the body, height in proportion.
    big.hint_w = -50;
    assert(book_layout_build_blocks("a\xef\xbf\xbc" "b", 5, (blk_t[]){{.offset=0,.len=5,.runs=big_runs,.run_count=2}}, 1, r, 10));
    draw_all(r);
    assert(draw_y[1] == 15 + 37 + 10 && image_pixels == 50 * 37);
    // 点中：链接的字放宽半个字，点浮动图得到图，点空白什么都没有，也不画。/ Hits: link glyphs allow half a character,
    // a float returns its image, blank space returns nothing, and nothing is drawn.
    html_obj_t link = {.src = "n.xhtml#1", .place = HTML_OBJ_LINK};
    html_run_t link_runs[] = {{.at=2,.size=100,.flags=HTML_RUN_LINK,.obj=&link}, {.at=3,.size=100}};
    assert(book_layout_build_blocks("abcd", 4, (blk_t[]){{.offset=0,.len=4,.runs=link_runs,.run_count=2}}, 1, r, 10));
    EpdRect hit = {0};
    draw_all(r);
    image_pixels = 0;
    assert(book_layout_object_at(0, r, 25, 5, &hit) == &link && hit.x == 20 && hit.width == 10 && hit.y == 0);
    assert(book_layout_object_at(0, r, 33, 18, NULL) == &link);
    assert(book_layout_object_at(0, r, 5, 5, NULL) == NULL && book_layout_object_at(0, r, 60, 5, NULL) == NULL);
    assert(book_layout_build_blocks(wrap, strlen(wrap), fl_b, 2, r, 10));
    assert(book_layout_object_at(0, r, 10, 10, &hit) == &fl && hit.width == 40 && hit.height == 30);
    assert(book_layout_object_at(0, r, 80, 10, NULL) == NULL && image_pixels == 0);
}

// 分页缓存：钥匙跟着排版参数、正文、样式和盐变；抄出的页起点能原样收回，坏的不收。/ Page cache: the key follows the
// layout settings, text, styles and salt; copied page starts are accepted back and broken ones are not.
// 英文行的疏密：窄引号、撇号不断行、空格压窄、空出 5% 才断词、断词开关。伪字体一个字 20 宽、空格也是 20。
// English line density: narrow quotes, no break at an apostrophe, shrinking spaces, the 5% rule and the switch. The fake
// font is 20 wide per character, spaces included.
static void density_tests(void) {
    uint8_t fb = 0;
    const char narrow[] = "\xF4\x8F\xBC\x81";   // U+10FF01，窄的 ’ / the narrow ’
    EpdRect r = {0, 0, 200, 30};
    // 英文段落用窄撇号（a don’t = 2+3 字 + 5 + 1 字 = 145）；中文段落里的引号照旧，夹在英文字母中间的撇号仍然窄。
    // English paragraphs use the narrow apostrophe; quotes in a Chinese paragraph stay, an apostrophe between English
    // letters is narrow even there.
    const char en[] = "a don\xe2\x80\x99t";
    assert(book_layout_build(en, strlen(en), r, 20));
    drawn[0] = 0; book_layout_draw_page(&fb, 0, r, 20);
    assert(strstr(drawn, narrow) && !strstr(drawn, "\xe2\x80\x99"));
    const char zh[] = "他\xe2\x80\x9c好\xe2\x80\x9d";
    assert(book_layout_build(zh, strlen(zh), r, 20));
    drawn[0] = 0; book_layout_draw_page(&fb, 0, r, 20);
    assert(!strcmp(drawn, zh));
    const char mixed[] = "说don\xe2\x80\x99t";
    assert(book_layout_build(mixed, strlen(mixed), r, 20));
    drawn[0] = 0; book_layout_draw_page(&fb, 0, r, 20);
    assert(strstr(drawn, narrow));
    // 撇号处不断行：整个 don’t 到下一行。/ No break at the apostrophe: the whole don’t moves down.
    const char wrap[] = "abcdef don\xe2\x80\x99t";
    assert(book_layout_build(wrap, strlen(wrap), (EpdRect){0, 0, 210, 30}, 20) && book_layout_page_start_offset(1) == 7);
    // 压窄：“ab cd ef”要 160，两个空格各让 5，150 放得下、149 放不下；画出来压窄的总数正好是差的宽度。
    // Shrinking: "ab cd ef" needs 160 and its two spaces give 5 each, so 150 fits and 149 does not; the drawn line ends
    // exactly at the edge.
    assert(book_layout_build("ab cd ef", 8, (EpdRect){0, 0, 150, 30}, 20) && book_layout_page_count() == 1);
    draw_n = 0; drawn[0] = 0;
    book_layout_draw_page(&fb, 0, (EpdRect){0, 0, 150, 30}, 20);
    assert(draw_n == 3 && draw_x[0] == 0 && draw_x[1] == 55 && draw_x[2] == 110 && !strcmp(drawn, "ab cd ef"));
    assert(book_layout_build("ab cd ef", 8, (EpdRect){0, 0, 149, 30}, 20) && book_layout_page_start_offset(1) == 6);
    // 整词挪走只空出不到 5% 就不断，空得多才断；开关关掉就都不断。/ No split when moving the word leaves under 5%, a split
    // when it leaves more, and none at all with the switch off.
    const char tight[] = "abcdefghijabcdefghijabcdefghijabcdefg hyphenation";
    const int full = ttf_text_width_px(20, "abcdefghijabcdefghijabcdefghijabcdefg");
    r = (EpdRect){0, 0, full + 30, 30};
    assert(book_layout_build(tight, strlen(tight), r, 20) && book_layout_page_start_offset(1) == 38);
    const char loose[] = "the hyphenation of";
    r = (EpdRect){0, 0, 200, 30};
    assert(book_layout_build(loose, strlen(loose), r, 20));
    const size_t split = book_layout_page_start_offset(1);
    const uint64_t key = book_layout_key(0);
    assert(split > 4 && split < 15);
    book_layout_set_hyphenate(false);
    // 不断词时整词到下一行；分页缓存的钥匙也跟着变。/ With it off the word moves whole, and the page cache key changes too.
    r.width = 240;
    assert(book_layout_build(loose, strlen(loose), r, 20) && book_layout_page_start_offset(1) == 4);
    r.width = 200;
    book_layout_set_hyphenate(true);
    assert(book_layout_build(loose, strlen(loose), r, 20) && book_layout_key(0) == key);
    book_layout_free();
}
// 英文断词：行尾的词按断点拆开、补连字符；接着的半个词不再拆；标题不拆。/ English hyphenation: the word at a line
// end splits at a break point with a hyphen; its second half is not split again; headings are not hyphenated.
static void hyphen_tests(void) {
    book_layout_set_style(150, 1, false, false, false);
    const EpdRect r = {0, 0, 100, 1000};
    const char text[] = "the hyphenation of words";
    drawn[0] = 0;
    assert(book_layout_build(text, strlen(text), r, 10));
    draw_all(r);
    assert(strstr(drawn, "the hy-") && strstr(drawn, "phenation") && !strstr(drawn, "phen-ation"));
    assert(book_layout_page_for_offset(strlen("the hy")) == 0);
    // 词里有非 ASCII 字母、或是标题时，照旧按词断。/ Words with non-ASCII letters, and headings, break between words.
    const char accented[] = "the hyph\xc3\xa9nation of words";
    drawn[0] = 0;
    assert(book_layout_build(accented, strlen(accented), r, 10));
    draw_all(r);
    assert(!strchr(drawn, '-'));
    blk_t heading = {.offset = 0, .len = (uint32_t)strlen(text), .level = 1};
    drawn[0] = 0;
    assert(book_layout_build_blocks(text, strlen(text), &heading, 1, r, 10));
    draw_all(r);
    assert(!strchr(drawn, '-'));
    book_layout_free();
}

// 中文行的疏密：标点挨着收半字，行首行尾也收；段末一行沿用上一行字距。/ Chinese line density: marks give up half a
// character next to each other and at line edges; a paragraph's last line repeats the spacing above.
// 章节标题样式和首字下沉。/ Chapter title styles and the drop cap.
static void decor_tests(void) {
    uint8_t fb = 0;
    const EpdRect r = {0, 0, 100, 300};
    const char text[] = "第一章\n甲乙丙丁戊己庚辛壬癸子丑寅卯辰巳午未申酉戌亥甲乙丙丁戊己庚辛壬癸\n短段";
    const size_t body = strlen("第一章\n");
    const blk_t b[2] = {{.len = body - 1, .title = true}, {.offset = body, .len = strlen(text) - body}};
    book_layout_set_style(150, 0, true, false, false);
    // 都关着：和没有标记时一模一样。/ Both off: exactly as without the mark.
    assert(book_layout_build_blocks(text, strlen(text), b, 2, r, 10));
    const uint64_t plain = book_layout_key(1);
    draw_n = 0; drawn[0] = 0;
    book_layout_draw_page(&fb, 0, r, 10);
    assert(!strncmp(drawn, "第一章", 9) && draw_x[0] == 20);
    // TXT 多出来的标题块在“原样”下不能改变任何排版。/ The title block TXT gains changes nothing under "plain".
    for (int k = 0; k < 24; ++k) {
        book_layout_set_style(150, k % 3, k & 4, k & 8, k / 16);
        const EpdRect q = {0, 0, 87, 97};
        static uint32_t starts[64];
        static char old[sizeof(drawn)];
        assert(book_layout_build(text, strlen(text), q, 10));
        const size_t n = book_layout_page_count();
        assert(n < 64 && book_layout_copy_pages(starts, 64) == n);
        draw_n = 0; drawn[0] = 0;
        book_layout_draw_page(&fb, 0, q, 10);
        strcpy(old, drawn);
        const int old_n = draw_n, x1 = draw_x[1];
        assert(book_layout_build_blocks(text, strlen(text), b, 2, q, 10) && book_layout_page_count() == n);
        for (size_t i = 0; i < n; ++i) assert(book_layout_page_start_offset(i) == starts[i]);
        draw_n = 0; drawn[0] = 0;
        book_layout_draw_page(&fb, 0, q, 10);
        assert(!strcmp(old, drawn) && draw_n == old_n && draw_x[1] == x1);
    }
    book_layout_set_style(150, 0, true, false, false);
    // 居中：标题 13 像素一个字，39 宽，从 30 起；首字单独画在最左，后两行让开它，第三行回到左边。
    // Centered: the title is 13 px a character, 39 wide from x=30; the cap is drawn alone at the left, two rows step aside
    // and the third returns.
    book_layout_set_decor(BOOK_TITLE_CENTER, true);
    assert(book_layout_build_blocks(text, strlen(text), b, 2, r, 10));
    assert(book_layout_key(1) != plain);
    draw_n = 0; drawn[0] = 0;
    book_layout_draw_page(&fb, 0, r, 10);
    assert(draw_x[0] >= 29 && draw_x[0] <= 31 && draw_x[1] == 0);
    assert(!strncmp(drawn, "第一章甲乙丙丁", 21));
    // 首字、后两行合起来文字一个不少。/ The cap and the rows together lose no text.
    size_t shown = strlen(drawn), breaks = 0;
    for (const char* p = text; *p; ++p) breaks += *p == '\n';
    assert(shown == strlen(text) - breaks);
    // 引号开头、太短的段不放大字。/ No cap for paragraphs opening with a quote or too short.
    const char quote[] = "第一章\n“乙丙丁戊己庚辛壬癸子丑寅卯辰巳午未申酉戌亥甲乙丙丁戊己庚辛壬癸", brief[] = "第一章\n甲乙丙";
    const char* const none[2] = {quote, brief};
    for (int i = 0; i < 2; ++i) {
        const size_t n = strlen(none[i]);
        const blk_t c[2] = {{.len = body - 1, .title = true}, {.offset = body, .len = n - body}};
        assert(book_layout_build_blocks(none[i], n, c, 2, r, 10));
        draw_n = 0; drawn[0] = 0;
        book_layout_draw_page(&fb, 0, r, 10);
        assert(draw_x[1] == 20);
    }
    // 各种样式、宽高都能排完，页首递增；两行放不下时也不卡住。/ Every style, width and height paginates to the end with
    // increasing page starts, even when the cap's two rows do not fit.
    for (int s = BOOK_TITLE_PLAIN; s <= BOOK_TITLE_LINE; ++s)
        for (int w = 40; w <= 130; w += 15) for (int h = 15; h <= 200; h += 13) {
            book_layout_set_decor((book_title_t)s, true);
            assert(book_layout_build_blocks(text, strlen(text), b, 2, (EpdRect){0, 0, w, h}, 10));
            assert(book_layout_complete());
            for (size_t k = 1; k < book_layout_page_count(); ++k)
                assert(book_layout_page_start_offset(k) > book_layout_page_start_offset(k - 1));
        }
    book_layout_set_decor(BOOK_TITLE_PLAIN, false);
    book_layout_free();
}

static void mark_tests(void) {
    uint8_t fb = 0;
    book_layout_set_style(150, 0, false, false, false);
    EpdRect r = {0, 0, 50, 300};
    // 甲。」乙 是 40 - 5 = 35，“」乙”从 15 画起。/ The four take 40 - 5 = 35, the last two drawing from 15.
    const char pair[] = "甲。」乙";
    assert(book_layout_build(pair, strlen(pair), r, 10));
    draw_n = 0; drawn[0] = 0;
    book_layout_draw_page(&fb, 0, r, 10);
    assert(!strcmp(drawn, pair) && draw_n == 2 && draw_x[1] == 15);
    // 行尾的逗号只占半格：45 宽放得下“甲乙丙丁，”，44 放不下，“丁，”一起到下一行。/ A comma at the line end takes half a
    // cell: five fit in 45 but not in 44, where the comma takes the character before it down.
    const char tail[] = "甲乙丙丁，戊己";
    assert(book_layout_build(tail, strlen(tail), (EpdRect){0, 0, 45, 15}, 10) && book_layout_page_start_offset(1) == 15);
    assert(book_layout_build(tail, strlen(tail), (EpdRect){0, 0, 44, 15}, 10) && book_layout_page_start_offset(1) == 9);
    // 折到行首的左括号往左收半字（正文从 x=20 起），段首的不收。/ An opening mark wrapped to a line start moves half a
    // character left (the body starts at x=20); one at a paragraph start does not.
    const char open[] = "「甲乙丙丁「戊己";
    r = (EpdRect){20, 0, 50, 300};
    assert(book_layout_build(open, strlen(open), r, 10));
    draw_n = 0;
    book_layout_draw_page(&fb, 0, r, 10);
    assert(draw_n == 2 && draw_x[0] == 20 && draw_x[1] == 15);
    // 预排格式不收。/ Preformatted text keeps full cells.
    const blk_t pre = {.offset = 0, .len = (uint32_t)strlen(pair), .pre = true};
    assert(book_layout_build_blocks(pair, strlen(pair), &pre, 1, r, 10));
    draw_n = 0;
    book_layout_draw_page(&fb, 0, r, 10);
    assert(draw_n == 1);
    // 54 宽放 5 字余 4，四处各加 1；段末两个字之间也加 1。/ Five characters in 54 leave 4, one per gap; the last line's two
    // characters get the same one pixel.
    const char para[] = "甲乙丙丁戊己庚";
    r = (EpdRect){0, 0, 54, 300};
    assert(book_layout_build(para, strlen(para), r, 10));
    draw_n = 0;
    book_layout_draw_page(&fb, 0, r, 10);
    assert(draw_n == 7 && draw_x[4] == 44 && draw_x[5] == 0 && draw_x[6] == 11);
    // 新的一段从头算，不沿用。/ A new paragraph does not inherit it.
    const char two[] = "甲乙丙丁戊己庚\n辛壬";
    assert(book_layout_build(two, strlen(two), r, 10));
    draw_n = 0;
    book_layout_draw_page(&fb, 0, r, 10);
    assert(draw_n == 8 && draw_x[7] == 0);
    book_layout_free();
}

// 换页：页高 10 行、每行 2 字。/ Page breaks: ten rows a page, two characters a row.
static void keep_tests(void) {
    book_layout_set_style(150, 0, false, false, false);
    const EpdRect r = {0, 0, 20, 150};
    char text[400];
    // n 个一行的段，后面接一段 m 行。/ n one-row paragraphs, then one of m rows.
#define FILL(n, m) do { text[0] = 0; for (int i = 0; i < (n); ++i) strcat(text, "a\n"); \
                        for (int i = 0; i < (m); ++i) strcat(text, "甲乙"); } while (0)
#define SECOND() (assert(book_layout_build(text, strlen(text), r, 10)), book_layout_page_start_offset(1))
    FILL(9, 4); assert(SECOND() == 18);            // 只剩段首一行：整段下去 / Lone first line: the paragraph moves
    FILL(8, 4); assert(SECOND() == 16 + 12);       // 两行加两行：不动 / Two and two: unchanged
    FILL(7, 4); assert(SECOND() == 14 + 12);       // 段末一行：带一行陪它 / Lone last line: one more goes along
    FILL(8, 3); assert(SECOND() == 16 + 6);        // 三行拆成一加二，只让一行 / Three split one and two, giving up one row
    FILL(10, 2); assert(SECOND() == 20);           // 段界处换页不动 / A break between paragraphs stays
    // 标题在页底跟着正文走；分批排和一次排完结果一样。/ A heading at the page bottom follows its text; laying out in batches
    // gives the same pages.
    FILL(9, 3);
    blk_t b[11];
    for (int i = 0; i < 10; ++i) b[i] = (blk_t){.offset = (uint32_t)i * 2, .len = i < 9 ? 1 : 18};
    b[8].level = 2;
    assert(book_layout_build_blocks(text, strlen(text), b, 10, r, 10) && book_layout_page_start_offset(1) == 16);
    assert(book_layout_begin_blocks(text, strlen(text), b, 10, r, 10));
    while (!book_layout_complete()) assert(book_layout_extend(1));
    assert(book_layout_page_count() == 2 && book_layout_page_start_offset(1) == 16);
    // 前面都是标题时不让出大半页。/ Mostly headings: the page is not given up.
    for (int i = 0; i < 9; ++i) b[i].level = 2;
    assert(book_layout_build_blocks(text, strlen(text), b, 10, r, 10) && book_layout_page_start_offset(1) >= 12);
#undef FILL
#undef SECOND
    book_layout_free();
}

static void cache_tests(void) {
    book_layout_set_style(150, 1, false, false, false);
    const EpdRect r = {0, 0, 20, 30};
    const char text[] = "甲乙丙丁戊己庚辛壬癸";
    assert(book_layout_build(text, strlen(text), r, 10) && book_layout_page_count() == 3);
    const uint64_t key = book_layout_key(5);
    assert(key && key == book_layout_key(5) && key != book_layout_key(6));
    uint32_t pages[8];
    assert(book_layout_copy_pages(pages, 2) == 0 && book_layout_copy_pages(pages, 8) == 3);
    assert(pages[0] == 0 && pages[1] == 12 && pages[2] == 24);
    book_layout_set_style(160, 1, false, false, false);
    assert(book_layout_build(text, strlen(text), r, 10) && book_layout_key(5) != key);
    book_layout_set_style(150, 1, false, false, false);
    assert(book_layout_build(text, strlen(text), r, 10) && book_layout_key(5) == key);
    assert(book_layout_build(text, strlen(text), r, 11) && book_layout_key(5) != key);
    // 收回：只排了开头时用缓存，直接算排完。/ Adopting: with only the start laid out, the cache completes it at once.
    assert(book_layout_begin_blocks(text, strlen(text), NULL, 0, r, 10) && book_layout_key(5) == key);
    assert(book_layout_adopt(pages, 3) && book_layout_complete() && book_layout_page_count() == 3);
    assert(book_layout_page_start_offset(2) == 24 && book_layout_page_for_offset(13) == 1);
    const uint32_t bad_first[] = {3, 12}, bad_order[] = {0, 12, 12}, bad_mid[] = {0, 13}, bad_end[] = {0, 30};
    assert(book_layout_begin_blocks(text, strlen(text), NULL, 0, r, 10));
    assert(!book_layout_adopt(bad_first, 2) && !book_layout_adopt(bad_order, 3) && !book_layout_adopt(bad_mid, 2) &&
           !book_layout_adopt(bad_end, 2) && !book_layout_adopt(pages, 0));
    book_layout_free();
    assert(!book_layout_adopt(pages, 3) && book_layout_key(5) == 0);
}
int main(void) {
    EpdRect r = {0, 0, 20, 30};
    const char text[] = "甲乙丙丁戊己庚辛壬癸";
    assert(book_layout_build(text, strlen(text), r, 10));
    assert(book_layout_page_count() == 3);
    assert(book_layout_page_start_offset(1) == 12);
    assert(book_layout_page_for_offset(11) == 0);
    assert(book_layout_page_for_offset(12) == 1);
    assert(book_layout_page_for_offset(999) == 2);
    uint8_t fb = 0;
    for (size_t i = 0; i < book_layout_page_count(); i++) {
        assert(book_layout_page_start_offset(i) % 3 == 0);
        book_layout_draw_page(&fb, i, r, 10);
    }
    assert(strcmp(drawn, text) == 0);
    // 按坐标取字，再由字节范围取回矩形：跨行时每行一个，别页的不算。/ Pick a character by point and get rectangles back from a
    // byte range: one per row, other pages excluded.
    assert(book_layout_text_at(0, r, 12, 3) == 3 && book_layout_text_at(1, r, 1, 3) == 12);
    assert(book_layout_text_at(0, r, 30, 3) == SIZE_MAX);
    EpdRect marks[4];
    assert(book_layout_range_rects(0, r, 3, 9, marks, 4) == 2);
    assert(marks[0].x == 10 && marks[0].width == 10 && marks[1].x == 0 && marks[1].width == 10 && marks[1].y > marks[0].y);
    assert(book_layout_range_rects(1, r, 3, 9, marks, 4) == 0);
    // 英文词不切开：“iiW”放不下就整个换行，汉字前后都能断。/ English words stay whole: "iiW" moves down as one, and
    // a break is allowed on either side of a Han character.
    const char mixed[] = "Wi甲iiW";
    assert(book_layout_build(mixed, strlen(mixed), r, 10));
    assert(book_layout_page_count() == 2);
    assert(book_layout_page_start_offset(1) == 5);
    drawn[0] = 0;
    book_layout_draw_page(&fb, 0, r, 10);
    book_layout_draw_page(&fb, 1, r, 10);
    assert(strcmp(drawn, mixed) == 0);
    assert(book_layout_build("", 0, r, 10));
    assert(book_layout_page_count() == 1);
    assert(book_layout_build(NULL, 0, r, 10));
    assert(!book_layout_build(NULL, 1, r, 10));
    assert(book_layout_page_count() == 0);
    assert(!book_layout_build("\xe7\x94", 2, r, 10));
    assert(!book_layout_build("x\0y", 3, r, 10));
    assert(!book_layout_build("x", 1, (EpdRect){0,0,5,30}, 10));
    assert(!book_layout_build("x", 1, (EpdRect){0,0,20,5}, 10));
    char* many = malloc(4097);
    memset(many, 'x', 4097);
    r = (EpdRect){0,0,10,15};
    assert(book_layout_build(many, 4096, r, 10));
    assert(book_layout_page_count() == 4096);
    assert(!book_layout_build(many, 4097, r, 10));
    assert(book_layout_page_count() == 0);
    free(many);
    assert(book_layout_build("a\r\n\r\nb", 6, (EpdRect){0,0,20,100}, 10));
    drawn[0] = 0;
    book_layout_draw_page(&fb, 0, (EpdRect){0,0,20,100}, 10);
    assert(strcmp(drawn, "ab") == 0);
    char long_line[1024];
    memset(long_line, 'z', sizeof(long_line));
    r = (EpdRect){0,0,10000,30};
    measured_codepoints = measure_calls = 0;
    assert(book_layout_build(long_line, sizeof(long_line), r, 10));
    printf("long-line build: %zu calls, %zu measured codepoints\n", measure_calls, measured_codepoints);
    fflush(stdout);
    assert(measured_codepoints <= sizeof(long_line) * 2);
    assert(book_layout_page_count() == 1);
    drawn[0] = 0;
    book_layout_draw_page(&fb, 0, r, 11);
    assert(drawn[0] == 0);
    book_layout_draw_page(&fb, 99, r, 10);
    assert(drawn[0] == 0);
    measured_codepoints = measure_calls = 0;
    book_layout_draw_page(&fb, 0, r, 10);
    // 画页时分行再量一遍、按样式分段再量一遍：每字常数次，不随行长平方增长。/ Drawing measures once to find the
    // rows and once per styled segment: a constant per glyph, never quadratic in the line length.
    assert(measured_codepoints <= sizeof(long_line) * 3);
    assert(strlen(drawn) == sizeof(long_line));
    assert(memcmp(drawn, long_line, sizeof(long_line)) == 0);
    assert(book_layout_page_start_offset(99) == sizeof(long_line));
    assert(!book_layout_build("\xed\xa0\x80", 3, r, 10));
    assert(!book_layout_build("\xf4\x90\x80\x80", 4, r, 10));
    assert(!book_layout_build("\xc0\xaf", 2, r, 10));
    book_layout_free();
    assert(book_layout_page_count() == 0);
    const char styled[] = "Title\nbody";
    blk_t blocks[] = {{.offset=0, .len=5, .heading=true}, {.offset=6, .len=4}};
    // 只标了标题的块按 130% 加粗画：行高 19、段后 9，再放一行正文（15）就超过 40。/ A block only marked heading
    // draws bold at 130%: line 19, gap 9, and one more body line (15) exceeds 40.
    r = (EpdRect){0, 0, 100, 40};
    assert(book_layout_build_blocks(styled, strlen(styled), blocks, 2, r, 10));
    assert(book_layout_page_count() == 2);
    assert(book_layout_page_start_offset(1) == 6);
    drawn[0] = 0;
    book_layout_draw_page(&fb, 0, r, 10);
    book_layout_draw_page(&fb, 1, r, 10);
    assert(!strcmp(drawn, "Titlebody") && first_draw_px == 13 && last_draw_px == 10);
    r.width = 20;
    assert(book_layout_build_blocks(styled, strlen(styled), blocks, 2, r, 10));
    assert(book_layout_page_count() == 3);
    assert(book_layout_page_start_offset(2) == 6);
    drawn[0] = 0;
    for (size_t i = 0; i < book_layout_page_count(); ++i) book_layout_draw_page(&fb, i, r, 10);
    assert(!strcmp(drawn, "Titlebody"));
    assert(!book_layout_build_blocks(styled, strlen(styled), blocks, 2, (EpdRect){0,0,100,18}, 10));
    blocks[1].offset = 5;
    assert(!book_layout_build_blocks(styled, strlen(styled), blocks, 2, r, 10));
    assert(book_layout_page_count() == 0);
    blocks[1].offset = 6;
    blocks[1].len = SIZE_MAX;
    assert(!book_layout_build_blocks(styled, strlen(styled), blocks, 2, r, 10));
    assert(!book_layout_build_blocks(styled, strlen(styled), NULL, 2, r, 10));
    blk_t split_utf8[] = {{.offset=0, .len=1, .heading=true}, {.offset=2, .len=2}};
    assert(!book_layout_build_blocks("甲\nx", 5, split_utf8, 2, r, 10));
    assert(book_layout_build("body", 4, r, 10));
    drawn[0] = 0;
    book_layout_draw_page(&fb, 0, r, 10);
    assert(first_draw_px == 10);
    // 分批与一次分页的边界相同，第一页不必测量整章。
    // Incremental and eager pagination agree; the first page never measures the whole chapter.
    char chapter[1201]; memset(chapter, 'x', 1200); chapter[1200] = 0;
    r = (EpdRect){0,0,40,30};
    assert(book_layout_build(chapter, 1200, r, 10));
    size_t pages = book_layout_page_count(), offsets[256];
    assert(pages < 256);
    for (size_t i=0; i<pages; ++i) offsets[i] = book_layout_page_start_offset(i);
    measured_codepoints = 0;
    assert(book_layout_begin_blocks(chapter, 1200, NULL, 0, r, 10));
    assert(!book_layout_complete() && book_layout_page_count() == 2 && measured_codepoints < 40);
    drawn[0] = 0;
    book_layout_draw_page(&fb, 0, r, 10);
    assert(strlen(drawn) == 8);
    while (!book_layout_complete()) {
        size_t before = book_layout_page_count();
        assert(book_layout_extend(2));
        assert(book_layout_page_count() > before && book_layout_page_count() <= before + 2);
    }
    assert(book_layout_page_count() == pages);
    for (size_t i=0; i<pages; ++i) assert(book_layout_page_start_offset(i) == offsets[i]);
    assert(book_layout_page_for_offset(501) == 62);
    // 图片单块换页，文字不丢失；适配后仍在正文边界内。
    // Images cross pages atomically without losing text and fit inside the body.
    uint8_t pixels[2000]; memset(pixels, 128, sizeof(pixels));
    blk_t illustrated[] = {{.offset=0,.len=1}, {.offset=2,.len=3,.image=pixels,.image_width=40,.image_height=50}, {.offset=6,.len=1}};
    r = (EpdRect){0,0,20,30};
    assert(book_layout_build_blocks("a\nimg\nb", 7, illustrated, 3, r, 10));
    assert(book_layout_page_count() == 3);
    assert(book_layout_page_start_offset(1) == 2 && book_layout_page_start_offset(2) == 6);
    drawn[0] = 0; image_pixels = 0;
    for (size_t i=0; i<3; ++i) book_layout_draw_page(&fb,i,r,10);
    assert(!strcmp(drawn,"ab") && image_pixels == 500);
    // 占位命中与绘图边界一致，不读取像素；重复提示不改变文本偏移。
    // Placeholder hits match drawing bounds without loading pixels; repeat hints preserve text offsets.
    illustrated[1].image = NULL; illustrated[1].image_src = "cover.jpg";
    r = (EpdRect){40,24,604,1000};
    assert(book_layout_build_blocks("a\nimg\nb", 7, illustrated, 3, r, 48));
    size_t before_pages = book_layout_page_count();
    size_t before_offset = book_layout_page_start_offset(0);
    EpdRect hit;
    assert(book_layout_image_at(0,r,100,150,&hit)==1);
    assert(hit.x==48 && hit.y>=r.y && hit.y+hit.height<=r.y+r.height);
    assert(book_layout_image_at(0,r,hit.x,hit.y,NULL)==1);
    assert(book_layout_image_at(0,r,hit.x+hit.width-1,hit.y+hit.height-1,NULL)==1);
    assert(book_layout_image_at(0,r,hit.x-1,hit.y,NULL)==SIZE_MAX);
    assert(book_layout_image_at(0,r,hit.x+hit.width,hit.y,NULL)==SIZE_MAX);
    assert(book_layout_image_at(0,r,hit.x,hit.y+hit.height,NULL)==SIZE_MAX);
    assert(book_layout_image_at(1,r,100,150,NULL)==SIZE_MAX);
    assert(book_layout_image_at(0,(EpdRect){40,24,600,1000},100,150,NULL)==SIZE_MAX);
    drawn[0]=0;book_layout_draw_page(&fb,0,r,48);
    assert(strstr(drawn,"点击查看图片"));
    illustrated[1].image_repeated=true; illustrated[1].image_first_chapter=7;
    drawn[0]=0;book_layout_draw_page(&fb,0,r,48);
    assert(strstr(drawn,"重复图片") && strstr(drawn,"第 8 节"));
    illustrated[1].image_title=true;
    drawn[0]=0;book_layout_draw_page(&fb,0,r,48);
    assert(strstr(drawn,"标题图") && !strstr(drawn,"重复") && !strstr(drawn,"第 8 节"));
    assert(book_layout_page_count()==before_pages && book_layout_page_start_offset(0)==before_offset);
    // 忽略空行：只有空白的段不占高度、不当页首；折行剩下的行尾空格不算空行。
    // Skipped blank lines: blank-only paragraphs take no height and never start a page; trailing blanks left by a wrap
    // are not a blank line.
    const char blanks[] = "a\n\n \xe3\x80\x80\nb\nc";
    r = (EpdRect){0,0,20,40};
    book_layout_set_style(200, 0, false, false, false);
    assert(book_layout_build(blanks, strlen(blanks), r, 10));
    assert(book_layout_page_count() == 3);
    book_layout_set_style(200, 0, false, false, true);
    assert(book_layout_build(blanks, strlen(blanks), r, 10));
    assert(book_layout_page_count() == 2 && book_layout_page_start_offset(1) == 10);
    drawn[0] = 0;
    for (size_t i = 0; i < 2; ++i) book_layout_draw_page(&fb, i, r, 10);
    assert(!strcmp(drawn, "abc"));
    // 行尾空格挂在行外，不会单独成一行。/ Trailing spaces hang outside the line and never make a line of their own.
    assert(book_layout_build("ab  \nc", 6, r, 10));
    assert(book_layout_page_count() == 1);
    book_layout_set_style(150, 1, false, false, false);
    // 断行规则：一页一行（行高 15），看第二页从哪里开始。/ Break rules: one line a page (line height 15); check
    // where page two starts.
    r = (EpdRect){0, 0, 50, 15};
    assert(book_layout_build("ab cd ef", 8, r, 10) && book_layout_page_start_offset(1) == 6);   // 在空格处断 / At the space
    assert(book_layout_build("abcdefgh", 8, r, 10) && book_layout_page_start_offset(1) == 5);   // 长词按字切 / Long word split
    const char comma[] = "甲乙丙丁戊，己";   // 逗号不上行首：戊一起下去 / The comma takes 戊 down with it
    assert(book_layout_build(comma, strlen(comma), r, 10) && book_layout_page_start_offset(1) == 12);
    const char open_q[] = "甲乙丙丁「戊";     // 「不留行尾 / 「 never ends a line
    assert(book_layout_build(open_q, strlen(open_q), r, 10) && book_layout_page_start_offset(1) == 12);
    const char ko[] = "가나 다라마바";        // 韩文在空格处断 / Korean breaks at the space
    assert(book_layout_build(ko, strlen(ko), r, 10) && book_layout_page_start_offset(1) == 7);
    assert(book_layout_build("a-bcdefg", 8, r, 10) && book_layout_page_start_offset(1) == 2);   // 连字符后 / After a hyphen
    // 两端对齐：段中的行把多出的 5 像素分到 4 个字间（2 1 1 1），段末一行不对齐、整行一次画。
    // Justification: a line inside a paragraph spreads its spare 5 px over 4 gaps (2 1 1 1); the paragraph's last line
    // is not justified and draws in one call.
    r = (EpdRect){0, 0, 55, 100};
    const char han[] = "甲乙丙丁戊己";
    assert(book_layout_build(han, strlen(han), r, 10) && book_layout_page_count() == 1);
    drawn[0] = 0; draw_n = 0;
    book_layout_draw_page(&fb, 0, r, 10);
    assert(!strcmp(drawn, han) && draw_n == 6);
    assert(draw_x[0] == 0 && draw_x[1] == 12 && draw_x[2] == 23 && draw_x[3] == 34 && draw_x[4] == 45 && draw_x[5] == 0);
    // 韩文行把多出的宽度给词间空格，音节之间不加宽：가나 다라 宽 50，多出的 5 都在空格后。/ Korean lines give the
    // spare width to the spaces between words, not between syllables: 가나 다라 is 50 wide, all 5 spare px after the space.
    const char ko_just[] = "가나 다라 마";
    assert(book_layout_build(ko_just, strlen(ko_just), r, 10));
    drawn[0] = 0; draw_n = 0;
    book_layout_draw_page(&fb, 0, r, 10);
    assert(draw_n == 3 && draw_x[0] == 0 && draw_x[1] == 35 && draw_x[2] == 0);
    // 英文行把多出的宽度给空格；太稀（每处超过一个字宽）就不对齐。/ English lines give the spare width to spaces;
    // too sparse (over one character per gap) stays ragged.
    r = (EpdRect){0, 0, 55, 100};
    assert(book_layout_build("ab cd efgh", 10, r, 10));
    drawn[0] = 0; draw_n = 0;
    book_layout_draw_page(&fb, 0, r, 10);
    assert(!strcmp(drawn, "ab cdefgh") && draw_n == 3 && draw_x[0] == 0 && draw_x[1] == 35 && draw_x[2] == 0);
    r = (EpdRect){0, 0, 95, 100};
    assert(book_layout_build("ab cd efghijk", 13, r, 10));
    drawn[0] = 0; draw_n = 0;
    book_layout_draw_page(&fb, 0, r, 10);
    assert(draw_n == 2 && draw_x[0] == 0);
    style_tests();
    object_tests();
    mark_tests();
    decor_tests();
    keep_tests();
    cache_tests();
    hyphen_tests();
    density_tests();
    book_layout_free();
    puts("book_layout_host_test: PASS");
}
