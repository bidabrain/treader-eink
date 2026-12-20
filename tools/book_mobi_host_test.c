/* SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 中文：用生成的 MOBI / AZW3 样本检查 book_mobi：分章、目录标题、正文、图片、脚注、封面和坏文件。
 * English: Check book_mobi with generated MOBI / AZW3 samples: chapters, TOC titles, text, images, notes, covers and
 * damaged files.
 * 冻结：仅供主机验证。/ Frozen: Host validation only.
 */
#include "book_mobi.h"
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// 打印一本书的概况，给手边的真书用。/ Print an overview of a book, for real books at hand.
static void dump(const char *path) {
    book_mobi_t *b;
    esp_err_t err = book_mobi_open(path, &b);
    printf("%s: open %d\n", path, err);
    if (err != ESP_OK) return;
    printf("  chapters %zu, bytes %u\n", book_mobi_chapter_count(b), book_mobi_total_bytes(b));
    for (size_t i = 0; i < book_mobi_chapter_count(b); ++i) {
        char title[160];
        assert(book_mobi_chapter_title(b, i, title, sizeof(title)) == ESP_OK);
        html_text_t t;
        err = book_mobi_load(b, i, &t);
        size_t images = 0, objects = 0, links = 0;
        for (size_t k = 0; err == ESP_OK && k < t.count; ++k) {
            if (t.blocks[k].image_src) ++images;
            for (uint32_t r = 0; r < t.blocks[k].run_count; ++r) {
                if (t.blocks[k].runs[r].flags & HTML_RUN_OBJECT) ++objects;
                if (t.blocks[k].runs[r].flags & HTML_RUN_LINK) ++links;
            }
        }
        printf("  [%zu] @%u %s: err %d, %zu blocks, %zu images, %zu objects, %zu links: %.80s\n", i,
               book_mobi_chapter_byte_offset(b, i), title, err, err == ESP_OK ? t.count : 0, images, objects, links,
               err == ESP_OK && t.utf8 ? t.utf8 : "");
        for (size_t k = 0; err == ESP_OK && k < t.count; ++k) {
            if (t.blocks[k].image_src) {
                uint8_t *px; uint16_t w, h;
                esp_err_t e = book_mobi_load_image(b, i, t.blocks[k].image_src, &px, &w, &h);
                printf("    image %s: %d %ux%u\n", t.blocks[k].image_src, e, w, h);
                free(px);
            }
            for (uint32_t r = 0; r < t.blocks[k].run_count; ++r) if (t.blocks[k].runs[r].flags & HTML_RUN_LINK) {
                char note[200]; size_t ch;
                esp_err_t e = book_mobi_link(b, i, t.blocks[k].runs[r].obj->src, note, sizeof(note), &ch);
                printf("    link %s: %d -> %zu \"%s\"\n", t.blocks[k].runs[r].obj->src, e, ch, note);
            }
        }
        if (err == ESP_OK) {
            book_mobi_load_objects(b, i, &t, 400, 600, 1u << 20, 8);
            html_text_free(&t);
        }
    }
    book_mobi_close(b);
    uint8_t *cover; size_t n;
    const bool ok = book_mobi_cover(path, &cover, &n);
    printf("  cover %d %zu\n", ok, n);
    free(cover);
}

/* ---- 自己拼的 MOBI / Hand-built MOBI ---- */

static const char *tmp = "/tmp/book-mobi-test.mobi";
static void put32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void put16(uint8_t *p, uint16_t v) { p[0] = v >> 8; p[1] = v; }

// 不压缩的旧版 MOBI：每段 4096 字节，末尾带一个多字节附加字节。/ Uncompressed old MOBI: 4096-byte records, each with
// one trailing multibyte entry byte.
static void make_mobi(const char *text, size_t len, uint32_t encoding, uint16_t compression, uint16_t crypt) {
    const uint32_t recs = (uint32_t)((len + 4095) / 4096), n = recs + 1, r0len = 16 + 232;
    FILE *f = fopen(tmp, "wb");
    assert(f);
    uint8_t head[78] = {0};
    memcpy(head, "test", 4);
    memcpy(head + 60, "BOOKMOBI", 8);
    put16(head + 76, (uint16_t)n);
    fwrite(head, 1, sizeof(head), f);
    uint32_t at = 78 + n * 8 + 2;
    for (uint32_t i = 0; i < n; ++i) {
        uint8_t e[8] = {0};
        put32(e, at);
        fwrite(e, 1, 8, f);
        at += i == 0 ? r0len : (uint32_t)((i < recs ? 4096 : len - (recs - 1) * 4096u) + 1);
    }
    fwrite("\0\0", 1, 2, f);
    uint8_t r0[16 + 232];
    memset(r0, 0, sizeof(r0));
    put16(r0, compression);
    put32(r0 + 4, (uint32_t)len);
    put16(r0 + 8, (uint16_t)recs);
    put16(r0 + 10, 4096);
    put16(r0 + 12, crypt);
    memcpy(r0 + 16, "MOBI", 4);
    put32(r0 + 20, 232);
    put32(r0 + 24, 2);
    put32(r0 + 28, encoding);
    put32(r0 + 0x24, 6);
    put32(r0 + 0x6c, 0xffffffffu);
    put16(r0 + 0xf2, 1);
    put32(r0 + 0xf4, 0xffffffffu);
    fwrite(r0, 1, sizeof(r0), f);
    for (uint32_t i = 0; i < recs; ++i) {
        const size_t m = i + 1 < recs ? 4096 : len - i * 4096u;
        fwrite(text + i * 4096u, 1, m, f);
        fputc(0, f);  // 多字节附加：0 表示去掉 1 字节 / Multibyte trailer: 0 means strip 1 byte
    }
    fclose(f);
}

static void check_contiguous(book_mobi_t *b) {
    uint32_t prev = 0;
    for (size_t i = 0; i < book_mobi_chapter_count(b); ++i) {
        const uint32_t at = book_mobi_chapter_byte_offset(b, i);
        assert(i ? at > prev : at == 0);
        assert(at < book_mobi_total_bytes(b));
        prev = at;
    }
}

// 每章的每一段都按顺序出现且只出现一次。编译时调小 PART_MAX 会把每个文件按片段分成几章。
// Every paragraph of every chapter appears once and in order. Built with a small PART_MAX each file is grouped into
// several chapters by fragments.
static void grouped(const char *path) {
    book_mobi_t *b;
    assert(book_mobi_open(path, &b) == ESP_OK);
    const size_t count = book_mobi_chapter_count(b);
#ifdef MOBI_SMALL_PARTS
    assert(count > 6);
#else
    assert(count == 4);
#endif
    check_contiguous(b);
    char title[64];
    assert(book_mobi_chapter_title(b, 0, title, sizeof(title)) == ESP_OK && !strcmp(title, "第1章 Chapter 1"));
    size_t cap = 1u << 20, used = 0;
    char *all = malloc(cap);
    for (size_t i = 0; i < count; ++i) {
        html_text_t h;
        assert(book_mobi_load(b, i, &h) == ESP_OK);
        assert(used + h.len + 1 < cap);
        memcpy(all + used, h.utf8, h.len);
        used += h.len;
        html_text_free(&h);
    }
    all[used] = 0;
    const char *at = all;
    for (int c = 1; c <= 3; ++c)
        for (int k = 1; k < 400; ++k) {
            char want[64];
            snprintf(want, sizeof(want), "第 %d 章第 %d 段。", c, k);
            const char *p = strstr(at, want);
            assert(p && !strstr(p + 1, want));
            at = p + strlen(want);
        }
    free(all);
    book_mobi_close(b);
}

static void synthetic(void) {
    // 分页标记分三章；第三章超长，按段尾再切；CP1252 弯引号换成 UTF-8。/ Page breaks make three chapters; the third
    // is over-long and cut again at paragraph ends; CP1252 curly quotes become UTF-8.
    const size_t cap = 1200u * 1024u;
    char *t = malloc(cap);
    size_t n = (size_t)sprintf(t, "<html><body><h1>One</h1><p>\x93Quoted\x94 caf\xe9.</p><mbp:pagebreak/>"
                                  "<h1>Two</h1><p>Second.</p><mbp:pagebreak/><h1>Three</h1>");
    while (n < 1000u * 1024u) n += (size_t)sprintf(t + n, "<p>Paragraph %zu of a very long chapter.</p>", n);
    n += (size_t)sprintf(t + n, "</body></html>");
    make_mobi(t, n, 1252, 1, 0);
    book_mobi_t *b;
    assert(book_mobi_open(tmp, &b) == ESP_OK);
    assert(book_mobi_total_bytes(b) == n);
    const size_t count = book_mobi_chapter_count(b);
    assert(count >= 5 && count <= 7);
    check_contiguous(b);
    for (size_t i = 0; i < count; ++i) {
        const uint32_t end = i + 1 < count ? book_mobi_chapter_byte_offset(b, i + 1) : book_mobi_total_bytes(b);
        assert(end - book_mobi_chapter_byte_offset(b, i) <= 400u * 1024u);
        char title[32];
        assert(book_mobi_chapter_title(b, i, title, sizeof(title)) == ESP_OK && title[0]);
    }
    html_text_t h;
    assert(book_mobi_load(b, 0, &h) == ESP_OK);
    assert(strstr(h.utf8, "\xe2\x80\x9cQuoted\xe2\x80\x9d caf\xc3\xa9."));
    assert(!strstr(h.utf8, "Second"));
    html_text_free(&h);
    assert(book_mobi_load(b, 1, &h) == ESP_OK && strstr(h.utf8, "Second.") && !strstr(h.utf8, "Three"));
    html_text_free(&h);
    assert(book_mobi_load(b, count - 1, &h) == ESP_OK && strstr(h.utf8, "very long chapter"));
    html_text_free(&h);
    book_mobi_close(b);

    // 加密和 HUFF/CDIC 不打开，其他压缩值算坏文件。/ Encryption and HUFF/CDIC are refused; other compression values
    // are damage.
    make_mobi(t, 5000, 65001, 1, 2);
    assert(book_mobi_open(tmp, &b) == ESP_ERR_NOT_SUPPORTED && !b);
    make_mobi(t, 5000, 65001, 17480, 0);
    assert(book_mobi_open(tmp, &b) == ESP_ERR_NOT_SUPPORTED && !b);
    make_mobi(t, 5000, 65001, 3, 0);
    assert(book_mobi_open(tmp, &b) != ESP_OK && !b);
    free(t);
    FILE *f = fopen(tmp, "wb");
    fputs("not a palm database at all, just text that is long enough to have a header......", f);
    fclose(f);
    assert(book_mobi_open(tmp, &b) != ESP_OK && !b);
    assert(book_mobi_open("/tmp/no-such-book.mobi", &b) != ESP_OK && !b);
}

/* ---- calibre 样本 / calibre samples ---- */

static uint8_t *slurp(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    assert(f);
    fseek(f, 0, SEEK_END);
    *n = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *d = malloc(*n);
    assert(fread(d, 1, *n, f) == *n);
    fclose(f);
    return d;
}

static void sample(const char *path, bool kf8) {
    book_mobi_t *b;
    assert(book_mobi_open(path, &b) == ESP_OK);
    // 四章加 calibre 生成的目录页。/ Four chapters plus the TOC page calibre adds.
    assert(book_mobi_chapter_count(b) == 5);
    check_contiguous(b);
    char title[64];
    for (size_t i = 0; i < 4; ++i) {
        char want[64];
        snprintf(want, sizeof(want), "第%zu章 Chapter %zu", i + 1, i + 1);
        assert(book_mobi_chapter_title(b, i, title, sizeof(title)) == ESP_OK && !strcmp(title, want));
    }
    assert(book_mobi_chapter_title(b, 0, title, 4) == ESP_ERR_INVALID_SIZE);
    html_text_t h;
    assert(book_mobi_load(b, 0, &h) == ESP_OK);
    assert(!strncmp(h.utf8, "第1章 Chapter 1", strlen("第1章 Chapter 1")) && (!kf8 || h.blocks[0].heading));
    assert(strstr(h.utf8, "第 1 章第 5 段。") && !strstr(h.utf8, "第 2 章"));
    // 插图、居中样式、脚注链接。/ The illustration, centered style and footnote link.
    const char *image = NULL, *link = NULL;
    bool centered = false;
    for (size_t k = 0; k < h.count; ++k) {
        if (h.blocks[k].image_src) image = h.blocks[k].image_src;
        if (!strncmp(h.utf8 + h.blocks[k].offset, "Centered", 8)) centered = h.blocks[k].align == HTML_ALIGN_CENTER;
        for (uint32_t r = 0; r < h.blocks[k].run_count; ++r)
            if (h.blocks[k].runs[r].flags & HTML_RUN_LINK) link = h.blocks[k].runs[r].obj->src;
    }
    assert(image && link && centered);
    uint8_t *px;
    uint16_t w, hgt;
    assert(book_mobi_load_image(b, 0, image, &px, &w, &hgt) == ESP_OK && w == 120 && hgt == 80);
    free(px);
    assert(book_mobi_load_image(b, 0, kf8 ? "kindle:embed:00ZZ" : "mobi:999", &px, &w, &hgt) != ESP_OK && !px);
    char note[128];
    size_t ch;
    assert(book_mobi_link(b, 0, link, note, sizeof(note), &ch) == ESP_OK);
    assert(ch == 2 && !strcmp(note, "Footnote one: a note about the fox."));
    assert(book_mobi_link(b, 0, "http://example.com/", note, sizeof(note), &ch) == ESP_ERR_NOT_SUPPORTED);
    html_text_free(&h);
    // 目录页的链接指向各章。/ TOC page links lead to each chapter.
    assert(book_mobi_load(b, 4, &h) == ESP_OK);
    size_t links = 0;
    for (size_t k = 0; k < h.count; ++k)
        for (uint32_t r = 0; r < h.blocks[k].run_count; ++r)
            if (h.blocks[k].runs[r].flags & HTML_RUN_LINK) {
                assert(book_mobi_link(b, 4, h.blocks[k].runs[r].obj->src, note, sizeof(note), &ch) == ESP_OK);
                assert(ch == links);
                ++links;
            }
    assert(links == 4);
    html_text_free(&h);
    assert(book_mobi_load(b, 5, &h) == ESP_ERR_INVALID_ARG);
    book_mobi_close(b);
    uint8_t *cover;
    size_t n;
    assert(book_mobi_cover(path, &cover, &n) && n > 100);
    assert((cover[0] == 0xff && cover[1] == 0xd8) || cover[0] == 0x89);
    free(cover);
}

// 截断和乱改字节：要么打不开，要么能读，不越界（ASan 看着）。/ Truncation and byte damage: the book either fails to
// open or reads, never out of bounds (under ASan).
static void damaged(const char *path) {
    size_t n;
    uint8_t *d = slurp(path, &n);
    uint32_t seed = 12345;
    for (int round = 0; round < 60; ++round) {
        uint8_t *c = malloc(n);
        memcpy(c, d, n);
        size_t m = n;
        if (round < 10) m = n * (size_t)(round + 1) / 11;
        else for (int k = 0; k < 8; ++k) {
            seed = seed * 1103515245u + 12345u;
            c[(seed >> 8) % n] ^= (uint8_t)(1u << (seed % 8));
        }
        FILE *f = fopen(tmp, "wb");
        fwrite(c, 1, m, f);
        fclose(f);
        free(c);
        book_mobi_t *b;
        if (book_mobi_open(tmp, &b) != ESP_OK) { assert(!b); continue; }
        for (size_t i = 0; i < book_mobi_chapter_count(b); ++i) {
            html_text_t h;
            if (book_mobi_load(b, i, &h) == ESP_OK) {
                book_mobi_load_objects(b, i, &h, 200, 200, 1u << 20, 4);
                html_text_free(&h);
            }
            char note[64];
            size_t ch;
            book_mobi_link(b, i, "filepos:100", note, sizeof(note), &ch);
            book_mobi_link(b, i, "kindle:pos:fid:0001:off:0000000000", note, sizeof(note), &ch);
        }
        book_mobi_close(b);
        uint8_t *cover;
        size_t cn;
        if (book_mobi_cover(tmp, &cover, &cn)) free(cover);
    }
    free(d);
}

int main(int argc, char **argv) {
    if (argc > 2 && !strcmp(argv[1], "--dump")) {
        for (int i = 2; i < argc; ++i) dump(argv[i]);
        return 0;
    }
    assert(book_mobi_name("a/b.MOBI") && book_mobi_name("x.azw3") && book_mobi_name("x.azw") && book_mobi_name("x.prc"));
    assert(!book_mobi_name("x.epub") && !book_mobi_name("mobi") && !book_mobi_name(NULL));
    synthetic();
    grouped("tools/mobi_fixtures/long.azw3");
#ifdef MOBI_SMALL_PARTS
    puts("book_mobi grouping test passed");
    return 0;
#endif
    sample("tools/mobi_fixtures/sample.mobi", false);
    sample("tools/mobi_fixtures/sample.azw3", true);
    sample("tools/mobi_fixtures/sample_kf8.mobi", true);
    damaged("tools/mobi_fixtures/sample.mobi");
    damaged("tools/mobi_fixtures/sample.azw3");
    puts("book_mobi host test passed");
    return 0;
}
