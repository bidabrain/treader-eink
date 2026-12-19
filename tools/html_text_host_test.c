/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 * 中文：验证章节 HTML 解析、边界和分配失败。
 * English: Verify chapter HTML parsing, bounds and allocation failures.
 * 冻结：仅供宿主测试。/ Frozen: Host tests only.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "html_text.h"
int html_test_fail_after = -1;
static html_text_t parse(const char* html, const char* expected) {
    html_text_t out = {0};
    assert(html_to_blocks(html, strlen(html), &out) == ESP_OK);
    assert(out.utf8 != NULL && out.len == strlen(expected));
    assert(strcmp(out.utf8, expected) == 0);
    for (size_t i = 0; i < out.count; ++i) {
        assert(out.blocks[i].len > 0);
        assert(out.blocks[i].offset + out.blocks[i].len <= out.len);
        if (i) assert(out.blocks[i].offset == out.blocks[i - 1].offset + out.blocks[i - 1].len + 1);
    }
    return out;
}
static char* fake_css(void* ctx, const char* href, size_t* len) {
    (void)ctx;
    if (strcmp(href, "../css/a.css")) return NULL;
    const char css[] = ".k{font-style:italic} p.big{font-size:1.5em}";
    char* out = malloc(sizeof(css));
    memcpy(out, css, sizeof(css));
    *len = sizeof(css) - 1;
    return out;
}
static html_text_t styled(const char* html, const char* expected) {
    html_text_t out = {0};
    assert(html_to_blocks_styled(html, strlen(html), fake_css, NULL, &out) == ESP_OK);
    assert(strcmp(out.utf8, expected) == 0);
    return out;
}
static void style_tests(void) {
    // 样式表、类选择器、display:none；文字和字节位置不受样式影响。/ Style sheets, class selectors and display:none;
    // styles never change the text or offsets.
    html_text_t t = styled("<style>p.c{text-align:center;font-weight:bold} .x{display:none}</style>"
                           "<p class='c'>A</p><p>B<span class=\"x\">hid<img src='h.jpg'/></span>C</p>", "A\nBC");
    assert(t.count == 2 && t.blocks[0].align == HTML_ALIGN_CENTER && t.blocks[0].run_count == 1);
    assert(t.blocks[0].runs[0].at == 0 && t.blocks[0].runs[0].flags == HTML_RUN_BOLD && t.blocks[0].runs[0].size == 100);
    assert(t.blocks[1].align == HTML_ALIGN_AUTO && t.blocks[1].run_count == 0 && !t.blocks[1].runs);
    html_text_free(&t);
    // 标题：级别、字号、粗体。/ Headings: level, size and bold.
    t = styled("<h1>T</h1><h5>F</h5>", "T\nF");
    assert(t.blocks[0].level == 1 && t.blocks[0].heading && t.blocks[0].runs[0].size == 140);
    assert(t.blocks[0].runs[0].flags == HTML_RUN_BOLD && t.blocks[1].level == 5 && !t.blocks[1].heading);
    html_text_free(&t);
    // 行内样式段。/ Inline runs.
    t = styled("<p>a<b>b</b><i>c</i><sup>1</sup><small>s</small>e</p>", "abc1se");
    assert(t.count == 1 && t.blocks[0].run_count == 5);
    const html_run_t* r = t.blocks[0].runs;
    assert(r[0].at == 1 && r[0].flags == HTML_RUN_BOLD && r[1].at == 2 && r[1].flags == HTML_RUN_ITALIC);
    assert(r[2].at == 3 && r[2].flags == HTML_RUN_SUP && r[3].at == 4 && r[3].size == 85 && r[3].flags == 0);
    assert(r[4].at == 5 && r[4].size == 100 && r[4].flags == 0);
    html_text_free(&t);
    // 列表、引用。/ Lists and quotes.
    t = styled("<ol><li>x</li><li><p>y</p></li></ol><ul><li>z</li></ul><blockquote><p>q</p></blockquote>", "x\ny\nz\nq");
    assert(t.blocks[0].list == HTML_LIST_NUMBER && t.blocks[0].list_number == 1 && t.blocks[0].margin_left == 20);
    assert(t.blocks[1].list == HTML_LIST_NUMBER && t.blocks[1].list_number == 2);
    assert(t.blocks[2].list == HTML_LIST_BULLET && t.blocks[3].list == HTML_LIST_NONE);
    assert(t.blocks[3].margin_left == 20 && t.blocks[3].margin_top == 5 && t.blocks[3].margin_bottom == 5);
    html_text_free(&t);
    // style 属性、分页、分隔线、align 属性。/ Style attributes, page breaks, rules and the align attribute.
    t = styled("<p style='text-indent:2em;margin-top:16px;margin-bottom:0.5em'>i</p><div style='page-break-before:always'>pb</div>"
               "<hr/><p align='right'>b</p>", "i\npb\nb");
    assert(t.blocks[0].indent == 20 && t.blocks[0].margin_top == 10 && t.blocks[0].margin_bottom == 5);
    assert(t.blocks[1].page_break && !t.blocks[1].rule_before && t.blocks[2].rule_before && !t.blocks[2].page_break);
    assert(t.blocks[2].align == HTML_ALIGN_RIGHT);
    html_text_free(&t);
    // 预排格式按行分块、保留空白。/ Preformatted text splits blocks per line and keeps blanks.
    t = styled("<pre>  x\n y</pre><p>a   b</p>", "  x\n y\na b");
    assert(t.count == 3 && t.blocks[0].pre && t.blocks[1].pre && !t.blocks[2].pre);
    html_text_free(&t);
    // 组合选择器和优先级：ID > 类 > 标签，同级后来的赢。/ Combinators and specificity: ID > class > tag, later wins
    // among equals.
    t = styled("<style>div.n p{font-size:80%} body > p {text-align:right} p{text-align:left} p{text-align:justify}"
               "#i{text-align:left} p{text-align:center} .c{text-align:right} p:first-child{color:red} a+b{x:y}</style>"
               "<body><div class='n'><p>s</p></div><p>r</p><p id='i' class='c'>x</p><p class='c'>y</p></body>", "s\nr\nx\ny");
    assert(t.blocks[0].runs && t.blocks[0].runs[0].size == 80 && t.blocks[0].align == HTML_ALIGN_CENTER);
    assert(t.blocks[1].align == HTML_ALIGN_RIGHT && t.blocks[2].align == HTML_ALIGN_LEFT && t.blocks[3].align == HTML_ALIGN_RIGHT);
    html_text_free(&t);
    // 外部样式表经回调读取；@media 整块跳过；注释不算。/ External sheets come through the callback; @media blocks
    // are skipped whole; comments are ignored.
    t = styled("<head><link rel='stylesheet' type='text/css' href='../css/a.css'/><link rel='alternate stylesheet' href='b.css'/>"
               "<style>/* p{display:none} */ @media print { p { display: none } } @import 'x.css'; em{font-weight:700}</style></head>"
               "<p class='k big'>x<em>y</em></p>", "xy");
    assert(t.blocks[0].run_count == 2 && t.blocks[0].runs[0].flags == HTML_RUN_ITALIC && t.blocks[0].runs[0].size == 150);
    assert(t.blocks[0].runs[1].flags == (HTML_RUN_ITALIC | HTML_RUN_BOLD) && t.blocks[0].runs[1].size == 150);
    html_text_free(&t);
    // 单独成段的图片块不带标题、列表和样式段。/ Standalone image blocks carry no heading, list or runs.
    t = styled("<ul><li><h2><b>a<br/><img src='x.jpg'/></b></h2>b</li></ul>", "a\n[图片]\nb");
    assert(t.blocks[0].list == HTML_LIST_BULLET && t.blocks[0].level == 2 && t.blocks[1].level == 0);
    assert(!t.blocks[1].run_count && !t.blocks[1].list && !t.blocks[2].list && t.blocks[1].image_src);
    html_text_free(&t);
    // 行内图：U+FFFC 加一段指向对象的样式段，宽高属性按 16 px 一字换算。/ Inline images: U+FFFC plus a run pointing at
    // the object; width and height attributes convert at 16 px an em.
    t = styled("<p>字<img src='g.png' width='16' height='32'/>字</p>", "字\xef\xbf\xbc字");
    assert(t.count == 1 && t.blocks[0].run_count == 2);
    const html_run_t* o = &t.blocks[0].runs[0];
    assert(o->at == 3 && o->flags == HTML_RUN_OBJECT && o->obj && !strcmp(o->obj->src, "g.png"));
    assert(o->obj->hint_w == 10 && o->obj->hint_h == 20 && o->obj->place == HTML_OBJ_INLINE && !o->obj->pixels);
    assert(t.blocks[0].runs[1].at == 6 && t.blocks[0].runs[1].flags == 0 && !t.blocks[0].runs[1].obj);
    html_text_free(&t);
    // 段首的图后面跟着字也是行内图；单独一段的图是图片块；display:block 的图拆成块。/ An image opening a paragraph
    // with text after it is inline; one alone in its paragraph is an image block; display:block splits it out.
    t = styled("<p><img src='a.png'/> text</p><p><img src='b.png'/></p><p>x<img style='display:block' src='c.jpg'/>y</p>",
               "\xef\xbf\xbctext\n[图片]\nx\n[图片]\ny");
    assert(t.blocks[0].runs[0].obj && !strcmp(t.blocks[0].runs[0].obj->src, "a.png"));
    assert(!strcmp(t.blocks[1].image_src, "b.png") && !strcmp(t.blocks[3].image_src, "c.jpg"));
    html_text_free(&t);
    // 浮动：图自己的 float，或者浮动的父元素；浮动的元素不分块。/ Floats: the image's own float or a floated parent;
    // floated elements never split blocks.
    t = styled("<p><img style='float:right;width:40%' src='f.jpg'/>text</p><div style='float:left'><img src='g.jpg'/></div><p>t</p>",
               "\xef\xbf\xbctext\n\xef\xbf\xbc\nt");
    assert(t.blocks[0].runs[0].obj->place == HTML_OBJ_RIGHT && t.blocks[0].runs[0].obj->hint_w == -40);
    assert(t.blocks[1].runs[0].obj->place == HTML_OBJ_LEFT && !strcmp(t.blocks[1].runs[0].obj->src, "g.jpg"));
    html_text_free(&t);
    // 内存不够时不漏引用。/ No reference leaks when memory runs out.
    for (int i = 0; i < 12; ++i) {
        html_test_fail_after = i;
        const char* h = "<p>a<img src='x.png'/>b<img src='y.png'/></p><p><img src='z.png'/></p>";
        esp_err_t err = html_to_blocks(h, strlen(h), &t);
        assert(err == ESP_OK || err == ESP_ERR_NO_MEM);
        html_text_free(&t);
    }
    html_test_fail_after = -1;
    // 链接：里面的字带 LINK，指向同一个链接对象；空链接不漏引用。/ Links: the text inside carries LINK and points at
    // one link object; empty links leak nothing.
    t = styled("<p>见<a href='notes.xhtml#n1'><sup>1</sup>注</a>。<a href='#x'></a></p>", "见1注。");
    assert(t.blocks[0].run_count == 3);
    const html_run_t* l1 = &t.blocks[0].runs[0];
    const html_run_t* l2 = &t.blocks[0].runs[1];
    assert(l1->at == 3 && (l1->flags & HTML_RUN_LINK) && (l1->flags & HTML_RUN_SUP) && l1->obj);
    assert(l1->obj->place == HTML_OBJ_LINK && !strcmp(l1->obj->src, "notes.xhtml#n1"));
    assert(l2->at == 4 && l2->flags == HTML_RUN_LINK && l2->obj == l1->obj);
    assert(t.blocks[0].runs[2].at == 7 && !t.blocks[0].runs[2].flags && !t.blocks[0].runs[2].obj);
    html_text_free(&t);
    // 跨块的链接：两块的字都指向它，只释放一次。/ A link across blocks: text in both points at it, freed once.
    t = styled("<a href='c.xhtml'><p>a</p><p>b</p></a>", "a\nb");
    assert(t.blocks[0].runs[0].obj == t.blocks[1].runs[0].obj && t.blocks[1].runs[0].flags == HTML_RUN_LINK);
    html_text_free(&t);
}

// 脚注片段：按 id 取块、行内 id 取包着它的块、<a name>、找不到、截断在字边界。/ Footnote fragments: by id, an
// inline id takes its block, <a name>, missing ids, truncation on a character boundary.
static void fragment_tests(void) {
    char out[64];
    const char page[] =
        "<html><body><p>正文<a href='#n1'>1</a></p>"
        "<aside id='n1' epub:type='footnote'><p>注一：<b>出处</b>。</p><p>第二段</p></aside>"
        "<p><a id='n2'></a>注二在这里</p><div><span id='n3'>行内</span>的注三</div>"
        "<p><a name='n4'>注四</a></p><ol><li id='n5'><p>注五</p></li></ol></body></html>";
    assert(html_fragment_text(page, strlen(page), "n1", out, sizeof(out)) == ESP_OK && !strcmp(out, "注一：出处。\n第二段"));
    assert(html_fragment_text(page, strlen(page), "n2", out, sizeof(out)) == ESP_OK && !strcmp(out, "注二在这里"));
    assert(html_fragment_text(page, strlen(page), "n3", out, sizeof(out)) == ESP_OK && !strcmp(out, "行内的注三"));
    assert(html_fragment_text(page, strlen(page), "n4", out, sizeof(out)) == ESP_OK && !strcmp(out, "注四"));
    assert(html_fragment_text(page, strlen(page), "n5", out, sizeof(out)) == ESP_OK && !strcmp(out, "注五"));
    assert(html_fragment_text(page, strlen(page), "nx", out, sizeof(out)) == ESP_ERR_NOT_FOUND && !out[0]);
    char small[8];
    assert(html_fragment_text(page, strlen(page), "n2", small, sizeof(small)) == ESP_OK && !strcmp(small, "注二"));
    // 没有块包着时取到下一个块开头。/ Without a block around it, up to the next block start.
    const char bare[] = "<a id='q'>引</a>文后<p>别的</p>";
    assert(html_fragment_text(bare, strlen(bare), "q", out, sizeof(out)) == ESP_OK && !strcmp(out, "引文后"));
}
int main(void) {
    fragment_tests();
    style_tests();
    html_text_t t = parse("<HEAD><title>隐</title><style>x</style></HEAD><div><div></div><H1>标题 <i>甲</i></H1><p>A  B\n C</p><div></div><p>乙<br/>丙</p></div>", "标题 甲\nA B C\n乙\n丙");
    assert(t.count == 4 && t.blocks[0].heading && !t.blocks[1].heading);
    html_text_free(&t);
    t = parse("a<script>if(a < b){x='<p>fake</p>'}</script><style>p{content:'<x>'}</style><!-- hidden > -->b", "ab");
    html_text_free(&t);
    t = parse("<head><script>var x='</head>';</script><title>hidden</title></head><p>visible</p>", "visible");
    html_text_free(&t);
    t = parse("a<script><!-- raw JS without a comment close </script>b", "ab");
    html_text_free(&t);
    t = parse("<script>const s = '<!--';</script><p>ok</p>", "ok");
    html_text_free(&t);
    t = parse("<head><style>p:before{content:'<!-- </head>'}</style><title>hidden</title></head><p>ok</p>", "ok");
    html_text_free(&t);
    t = parse("a<3 and 2 > 1", "a<3 and 2 > 1");
    html_text_free(&t);
    t = parse("<p title='x > y'> &amp; &lt; &gt; &quot; &apos; &nbsp; &#20013; &#x1F600; </p>", "& < > \" ' 中 😀");
    html_text_free(&t);
    t = parse("<h2>two</h2><h3>three</h3><h4>four</h4><li>x</li><tr>y</tr><hr><blockquote>z</blockquote>", "two\nthree\nfour\nx\ny\nz");
    assert(t.count == 6 && t.blocks[0].heading && t.blocks[1].heading && !t.blocks[2].heading);
    html_text_free(&t);
    t = parse("  <div><div> </div></div><br><hr> ", "");
    assert(t.count == 0);
    html_text_free(&t);
    t = parse("<img src='cover.jpg'/>", "[图片]");
    assert(t.blocks[0].image_src && !strcmp(t.blocks[0].image_src,"cover.jpg"));
    assert(t.count == 1 && !t.blocks[0].heading);
    html_text_free(&t);
    t = parse("<h1>Before<br/><IMG src='x>y'><br/>After</h1><p>end</p>", "Before\n[图片]\nAfter\nend");
    assert(t.count == 4 && t.blocks[0].heading && !t.blocks[1].heading && t.blocks[2].heading);
    assert(!strcmp(t.blocks[1].image_src, "x>y"));
    html_text_free(&t);
    t = parse("<svg><image href='cover.jpg'/></svg><xhtml:img/><svg:image/></img>", "[图片]\n[图片]\n[图片]");
    html_text_free(&t);
    t = parse("<head><img/></head><script>'<img/>'</script><style><img/></style><!-- <img/> --><p>ok</p>", "ok");
    html_text_free(&t);
    t = parse("a &unknown; &amp b < 3", "a &unknown; &amp b < 3");
    html_text_free(&t);
    t = parse("&#0; &#xD800; &#x110000;", "� � �");
    html_text_free(&t);
    assert(html_to_blocks(NULL, 0, &t) == ESP_OK && t.count == 0);
    html_text_free(&t);
    assert(html_to_blocks(NULL, 1, &t) == ESP_ERR_INVALID_ARG);
    assert(html_to_blocks("x", HTML_TEXT_MAX_BYTES + 1, &t) == ESP_ERR_INVALID_SIZE);
    assert(html_to_blocks("\xe7\x94", 2, &t) != ESP_OK && !t.utf8 && !t.blocks);
    assert(html_to_blocks("<p title='unterminated", 22, &t) == ESP_ERR_INVALID_RESPONSE);
    char* large = malloc(HTML_TEXT_MAX_BYTES);
    memset(large, 'x', HTML_TEXT_MAX_BYTES);
    assert(html_to_blocks(large, HTML_TEXT_MAX_BYTES, &t) == ESP_OK);
    assert(t.len == HTML_TEXT_MAX_BYTES && t.count == 1 && t.utf8[t.len] == 0);
    html_text_free(&t);
    free(large);
    size_t n = HTML_TEXT_MAX_BLOCKS + 1;
    char* many = malloc(n * 8 + 1);
    for (size_t i = 0; i < n; ++i) memcpy(many + i * 8, "<p>x</p>", 8);
    assert(html_to_blocks(many, (n - 1) * 8, &t) == ESP_OK && t.count == HTML_TEXT_MAX_BLOCKS);
    html_text_free(&t);
    assert(html_to_blocks(many, n * 8, &t) == ESP_ERR_INVALID_SIZE);
    assert(!t.utf8 && !t.blocks && t.count == 0);
    free(many);
    for (int i = 0; i < 2; ++i) {
        html_test_fail_after = i;
        assert(html_to_blocks("<p>test</p>", 11, &t) == ESP_ERR_NO_MEM);
        assert(!t.utf8 && !t.blocks);
        html_test_fail_after = i;
        assert(html_to_blocks("<img/>", 6, &t) == ESP_ERR_NO_MEM);
        assert(!t.utf8 && !t.blocks);
    }
    html_test_fail_after = -1;
    html_text_free(&t);
    puts("html_text_host_test: PASS");
}
