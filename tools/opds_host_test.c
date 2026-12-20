/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：OPDS 解析主机测试：导航目录、书条目、相对链接、实体和 CDATA、HTML 简介、搜索模板和描述文件、条数上限、
 * 不是 Atom 的内容、书源列表的文本格式。
 * English: OPDS parsing host test: navigation catalogs, book entries, relative links, entities and CDATA, HTML
 * summaries, search templates and descriptions, the entry limit, non-Atom content and the source-list text format.
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "opds.h"

static void parse(const char* xml, const char* base, opds_feed_t* f) {
    assert(opds_parse(xml, strlen(xml), base, f) == ESP_OK);
}

static void test_resolve(void) {
    char out[OPDS_URL_MAX];
    const char* base = "https://h.example/opds/root/index.xml?x=1#f";
    assert(opds_resolve(base, "http://o.example/a", out, sizeof(out)) && !strcmp(out, "http://o.example/a"));
    assert(opds_resolve(base, "//cdn.example/b", out, sizeof(out)) && !strcmp(out, "https://cdn.example/b"));
    assert(opds_resolve(base, "/top", out, sizeof(out)) && !strcmp(out, "https://h.example/top"));
    assert(opds_resolve(base, "sub/c.xml", out, sizeof(out)) && !strcmp(out, "https://h.example/opds/root/sub/c.xml"));
    assert(opds_resolve(base, "../up.xml", out, sizeof(out)) && !strcmp(out, "https://h.example/opds/up.xml"));
    assert(opds_resolve(base, "./same?p=2", out, sizeof(out)) && !strcmp(out, "https://h.example/opds/root/same?p=2"));
    assert(opds_resolve(base, "?page=3", out, sizeof(out)) && !strcmp(out, "https://h.example/opds/root/index.xml?page=3"));
    assert(opds_resolve("https://h.example", "a.xml", out, sizeof(out)) && !strcmp(out, "https://h.example/a.xml"));
    assert(opds_resolve("https://h.example/a/b/", "../../../x", out, sizeof(out)) && !strcmp(out, "https://h.example/x"));
    assert(!opds_resolve("not a url", "a.xml", out, sizeof(out)));
    assert(!opds_resolve(base, "x", out, 10));
}

static const char NAV[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<!-- 目录 -->\n"
    "<feed xmlns=\"http://www.w3.org/2005/Atom\" xmlns:opds=\"http://opds-spec.org/2010/catalog\">\n"
    "  <id>root</id><title>My  &amp; Library</title>\n"
    "  <link rel=\"self\" href=\"/opds\" type=\"application/atom+xml;profile=opds-catalog;kind=navigation\"/>\n"
    "  <link rel=\"search\" href=\"search.xml\" type=\"application/opensearchdescription+xml\"/>\n"
    "  <link rel=\"next\" href=\"?page=2\" type=\"application/atom+xml\"/>\n"
    "  <entry><title>新书</title><id>n</id>\n"
    "    <link rel=\"subsection\" href=\"new\" type=\"application/atom+xml;profile=opds-catalog;kind=acquisition\"/>\n"
    "  </entry>\n"
    "  <entry><title>No links</title></entry>\n"
    "  <entry><title type='text'>Authors</title>\n"
    "    <link href='authors/' type='application/atom+xml;profile=opds-catalog'/></entry>\n"
    "</feed>\n";

static void test_nav(void) {
    opds_feed_t f;
    parse(NAV, "https://lib.example/opds/", &f);
    assert(!strcmp(f.title, "My & Library"));
    assert(f.count == 2 && !f.truncated);
    assert(!strcmp(f.entries[0].title, "新书") && !strcmp(f.entries[0].nav, "https://lib.example/opds/new"));
    assert(!strcmp(f.entries[1].nav, "https://lib.example/opds/authors/") && !f.entries[1].acq_count);
    assert(!strcmp(f.next, "https://lib.example/opds/?page=2"));
    assert(!strcmp(f.search, "https://lib.example/opds/search.xml") && !f.search_template);
    opds_feed_free(&f);
}

static const char BOOKS[] =
    "<feed xmlns='http://www.w3.org/2005/Atom' xmlns:dc='http://purl.org/dc/terms/'>"
    "<title><![CDATA[Books <new>]]></title>"
    "<link rel='search' type='application/atom+xml' href='/search?q={searchTerms}&amp;p={startPage?}'/>"
    "<atom:entry xmlns:atom='http://www.w3.org/2005/Atom'>"
    "<atom:title>Alice&#39;s Adventures &#x2014; 1</atom:title>"
    "<atom:author><atom:name>Lewis\n  Carroll</atom:name><atom:uri>x</atom:uri></atom:author>"
    "<atom:summary type='html'>&lt;p&gt;A girl &amp;amp; a &lt;b&gt;rabbit&lt;/b&gt;.&lt;/p&gt;</atom:summary>"
    "<atom:link rel='http://opds-spec.org/image' href='c.jpg' type='image/jpeg'/>"
    "<atom:link rel='alternate' href='alt' type='application/atom+xml;type=entry'/>"
    "<atom:link rel='http://opds-spec.org/acquisition/open-access' href='/get/1.epub' type='application/epub+zip'/>"
    "<atom:link rel='http://opds-spec.org/acquisition' href='/get/1.epub?again' type='application/epub+zip'/>"
    "<atom:link rel='http://opds-spec.org/acquisition' href='/get/1.pdf' type='application/pdf'/>"
    "<atom:link rel='http://opds-spec.org/acquisition' href='/get/1.txt' type='text/plain; charset=utf-8'/>"
    "<atom:link rel='http://opds-spec.org/acquisition' href='/get/1.mobi' type='application/x-mobipocket-ebook'/>"
    "<atom:link rel='http://opds-spec.org/acquisition' href='/get/1.azw3' type='application/vnd.amazon.mobi8-ebook'/>"
    "</atom:entry>"
    "<entry><title>Borrow only</title>"
    "<link rel='http://opds-spec.org/acquisition/borrow' href='/b' type='application/epub+zip'/></entry>"
    "<entry><title>Xhtml</title><content type='xhtml'><div xmlns='http://www.w3.org/1999/xhtml'><p>One</p> "
    "<p>two &amp; three</p></div></content>"
    "<link rel=\"http://opds-spec.org/acquisition\" href=\"k.kepub.epub\" type=\"application/kepub+zip\"/></entry>"
    "<entry><title>Comic 01</title>"
    "<link rel='http://opds-spec.org/acquisition' href='/api/v1/books/7/file' type='application/vnd.comicbook+zip'/>"
    "<link rel='http://opds-spec.org/acquisition' href='/x.cbz' type='application/x-cbz'/></entry>"
    "</feed>";

static void test_books(void) {
    opds_feed_t f;
    parse(BOOKS, "http://192.168.1.5:8080/opds/books", &f);
    assert(!strcmp(f.title, "Books <new>"));
    assert(f.search_template && !strcmp(f.search, "http://192.168.1.5:8080/search?q={searchTerms}&p={startPage?}"));
    assert(f.count == 3);
    const opds_entry_t* e = &f.entries[0];
    assert(!strcmp(e->title, "Alice's Adventures \xe2\x80\x94 1"));
    assert(!strcmp(e->author, "Lewis Carroll"));
    assert(!strcmp(e->summary, "A girl & a rabbit."));
    // 按 EPUB、AZW3、MOBI、TXT 排。/ Ordered EPUB, AZW3, MOBI, TXT.
    assert(e->acq_count == 4 && !e->nav[0]);
    assert(e->acq[0].fmt == OPDS_FMT_EPUB && !strcmp(e->acq[0].href, "http://192.168.1.5:8080/get/1.epub"));
    assert(e->acq[1].fmt == OPDS_FMT_AZW3 && !strcmp(opds_fmt_ext(e->acq[1].fmt), ".azw3"));
    assert(e->acq[2].fmt == OPDS_FMT_MOBI && !strcmp(opds_fmt_name(e->acq[2].fmt), "MOBI"));
    assert(e->acq[3].fmt == OPDS_FMT_TXT && !strcmp(e->acq[3].href, "http://192.168.1.5:8080/get/1.txt"));
    e = &f.entries[1];
    assert(!strcmp(e->title, "Xhtml") && !strcmp(e->summary, "One two & three"));
    assert(e->acq_count == 1 && !strcmp(e->acq[0].href, "http://192.168.1.5:8080/opds/k.kepub.epub"));
    // 漫画书源的 CBZ：两种类型名都认，同一格式只留第一个。/ Comic servers' CBZ: both type names count, the first
    // link of a format is kept.
    e = &f.entries[2];
    assert(e->acq_count == 1 && e->acq[0].fmt == OPDS_FMT_CBZ);
    assert(!strcmp(e->acq[0].href, "http://192.168.1.5:8080/api/v1/books/7/file"));
    assert(!strcmp(opds_fmt_ext(e->acq[0].fmt), ".cbz") && !strcmp(opds_fmt_name(e->acq[0].fmt), "CBZ"));
    opds_feed_free(&f);

    char url[OPDS_URL_MAX];
    assert(opds_search_url("http://h/s?q={searchTerms}&p={startPage?}", "三体 a&b", url, sizeof(url)));
    assert(!strcmp(url, "http://h/s?q=%E4%B8%89%E4%BD%93%20a%26b&p="));
    assert(!opds_search_url("http://h/s", "x", url, sizeof(url)));
    assert(!opds_search_url("http://h/s?q={searchTerms}", "long text", url, 16));
}

static void test_limits(void) {
    // 超过上限的条目丢掉并标出。/ Entries past the limit are dropped and flagged.
    static char big[OPDS_ENTRY_MAX * 200 + 400];
    size_t n = (size_t)snprintf(big, sizeof(big), "<feed>");
    for (int i = 0; i < OPDS_ENTRY_MAX + 5; ++i)
        n += (size_t)snprintf(big + n, sizeof(big) - n,
                              "<entry><title>B%d</title><link rel='http://opds-spec.org/acquisition' href='/%d.txt' "
                              "type='text/plain'/></entry>", i, i);
    snprintf(big + n, sizeof(big) - n, "</feed>");
    opds_feed_t f;
    parse(big, "http://h/", &f);
    assert(f.count == OPDS_ENTRY_MAX && f.truncated);
    assert(!strcmp(f.entries[OPDS_ENTRY_MAX - 1].title, "B59"));
    opds_feed_free(&f);
    // 不是 Atom、被截断、空的。/ Not Atom, truncated, empty.
    const char* html = "<html><body>login</body></html>";
    assert(opds_parse(html, strlen(html), "http://h/", &f) == ESP_ERR_INVALID_RESPONSE && !f.entries);
    const char* json = "{\"metadata\":{}}";
    assert(opds_parse(json, strlen(json), "http://h/", &f) == ESP_ERR_INVALID_RESPONSE);
    const char* cut = "<feed><entry><title>Half<link href='a' rel='http://opds-spec.org/acquisition' type='text/pl";
    assert(opds_parse(cut, strlen(cut), "http://h/", &f) == ESP_OK && f.count == 0);
    opds_feed_free(&f);
    assert(opds_parse("", 0, "http://h/", &f) == ESP_ERR_INVALID_RESPONSE);
    // 长标题按字截断，不留半个汉字。/ A long title is cut on a character boundary.
    static char longt[2000];
    n = (size_t)snprintf(longt, sizeof(longt), "<feed><entry><title>");
    for (int i = 0; i < 100; ++i) n += (size_t)snprintf(longt + n, sizeof(longt) - n, "书");
    snprintf(longt + n, sizeof(longt) - n, "</title><link rel='http://opds-spec.org/acquisition' href='x' type='text/plain'/></entry></feed>");
    parse(longt, "http://h/", &f);
    assert(f.count == 1 && strlen(f.entries[0].title) % 3 == 0 && strlen(f.entries[0].title) < 160);
    opds_feed_free(&f);
}

static void test_opensearch(void) {
    const char* osd =
        "<?xml version='1.0'?><OpenSearchDescription xmlns='http://a9.com/-/spec/opensearch/1.1/'>"
        "<Url type='text/html' template='/html?q={searchTerms}'/>"
        "<Url type='application/atom+xml;profile=opds-catalog' template='/opds/search/{searchTerms}'/>"
        "</OpenSearchDescription>";
    char out[OPDS_URL_MAX];
    assert(opds_search_template(osd, strlen(osd), "https://c.example/opds/search.xml", out, sizeof(out)));
    assert(!strcmp(out, "https://c.example/opds/search/{searchTerms}"));
    const char* untyped = "<OpenSearchDescription><Url template='s?q={searchTerms}'/></OpenSearchDescription>";
    assert(opds_search_template(untyped, strlen(untyped), "https://c.example/a/d.xml", out, sizeof(out)));
    assert(!strcmp(out, "https://c.example/a/s?q={searchTerms}"));
    const char* none = "<OpenSearchDescription><Url type='text/html' template='x'/></OpenSearchDescription>";
    assert(!opds_search_template(none, strlen(none), "https://c.example/", out, sizeof(out)));
}

static void test_sources(void) {
    opds_source_t list[3] = {
        {"Calibre", "http://192.168.1.2:8080/opds", "me", "p@ss word"},
        {"Gutenberg", "https://www.gutenberg.org/ebooks.opds/", "", ""},
        {"Bad\tname", "http://x", "", ""},
    };
    assert(opds_source_valid(&list[0]) && opds_source_valid(&list[1]) && !opds_source_valid(&list[2]));
    opds_source_t ftp = {"F", "ftp://x", "", ""};
    assert(!opds_source_valid(&ftp));
    char text[2048];
    const size_t n = opds_sources_encode(list, 3, text, sizeof(text));
    assert(n && !strcmp(text, "Calibre\thttp://192.168.1.2:8080/opds\tme\tp@ss word\n"
                              "Gutenberg\thttps://www.gutenberg.org/ebooks.opds/\t\t\n"));
    assert(!opds_sources_encode(list, 2, text, 20));
    opds_source_t back[OPDS_SOURCE_MAX];
    assert(opds_sources_encode(list, 3, text, sizeof(text)) == n);
    assert(opds_sources_decode(text, n, back, OPDS_SOURCE_MAX) == 2);
    assert(!memcmp(&back[0], &list[0], sizeof(back[0])) && !memcmp(&back[1], &list[1], sizeof(back[1])));
    const char junk[] = "only name\n\tno name\thttp://x\t\t\nOK\thttps://ok.example\nX\thttp://y\tu\tp";
    assert(opds_sources_decode(junk, strlen(junk), back, OPDS_SOURCE_MAX) == 2);
    assert(!strcmp(back[0].name, "OK") && !back[0].user[0] && !strcmp(back[1].pass, "p"));
    assert(opds_sources_decode(junk, strlen(junk), back, 1) == 1);
}

static void test_series(void) {
    char s[64];
    assert(opds_comic_series("海贼王 第001话", "海贼王", s, sizeof(s)) && !strcmp(s, "海贼王"));
    assert(opds_comic_series("海贼王", "海贼王", s, sizeof(s)) && !strcmp(s, "海贼王"));
    assert(opds_comic_series("海贼王 第12卷", "最近添加", s, sizeof(s)) && !strcmp(s, "海贼王"));
    assert(opds_comic_series("One Piece - 第3話", NULL, s, sizeof(s)) && !strcmp(s, "One Piece"));
    assert(!opds_comic_series("海贼王外传", "海贼王", s, sizeof(s)));
    assert(!opds_comic_series("第001话", "最近添加", s, sizeof(s)));
    assert(!opds_comic_series("单行本", "单本", s, sizeof(s)));
    assert(!opds_comic_series("某书 第一话", "", s, sizeof(s)));
    assert(!opds_comic_series("某书 第12页", "", s, sizeof(s)));
    char tiny[4];
    assert(!opds_comic_series("海贼王 第1话", "海贼王", tiny, sizeof(tiny)));
}

int main(void) {
    test_series();
    test_resolve();
    test_nav();
    test_books();
    test_limits();
    test_opensearch();
    test_sources();
    puts("opds host tests passed");
    return 0;
}
