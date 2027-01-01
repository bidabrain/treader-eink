/* SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 * 中文：以真实文件验证书源解析。
 * English: Exercise source parsing with real files.
 * 冻结：仅供主机验证。/ Frozen: Host validation only.
 */
#include "book_source.h"
#include "book_mobi.h"
#include "gbk.h"
#include "text_enc.h"
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static const char *path = "/tmp/book-source-test.txt";
static void write_bytes(const char *s, size_t n) {
    FILE *f = fopen(path, "wb"); assert(f); assert(fwrite(s, 1, n, f) == n); fclose(f);
}
static void roundtrip(const char *s, size_t n) {
    size_t seen = 0; char *out; size_t len;
    assert(book_open(path) == ESP_OK); assert(book_total_bytes() == n);
    for (size_t i = 0; i < book_chapter_count(); ++i) {
        assert(book_chapter_byte_offset(i) == seen);
        assert(book_chapter_load(i, &out, &len) == ESP_OK);
        assert(len <= 96 * 1024); assert(memcmp(out, s + seen, len) == 0);
        assert(out[len] == 0); seen += len; free(out);
    }
    assert(seen == n); book_close();
}
// 编码识别和解码：CP949 韩文、GBK 中文、UTF-16 有无 BOM、GB18030 四字节、按名字认。/ Encoding detection and
// decoding: CP949 Korean, GBK Chinese, UTF-16 with and without a BOM, GB18030 four-byte characters, names.
static const char ko_cp949[] = "\xc7\xd1\xb1\xb9\xbe\xee \xbc\xd2\xbc\xb3\xc0\xd4\xb4\xcf\xb4\xd9. \xc1\xa6" "1\xc0\xe5 \xbd\xc3\xc0\xdb";
static const char zh_gbk[] = "\xd6\xd0\xce\xc4\xb2\xe2\xca\xd4\xa3\xac\xd5\xe2\xca\xc7\xd2\xbb\xb1\xbe\xd0\xa1\xcb\xb5\xa1\xa3";
static char *convert(text_enc_t enc, const char *src, size_t n) {
    size_t len; char *out = text_enc_to_utf8(enc, src, n, &len); assert(out && strlen(out) == len); return out;
}
static void encoding_tests(void) {
    size_t bom;
    assert(text_enc_detect((const unsigned char *)ko_cp949, strlen(ko_cp949), &bom) == TEXT_ENC_CP949 && !bom);
    assert(text_enc_detect((const unsigned char *)zh_gbk, strlen(zh_gbk), &bom) == TEXT_ENC_GBK && !bom);
    char *out = convert(TEXT_ENC_CP949, ko_cp949, strlen(ko_cp949));
    assert(!strcmp(out, "한국어 소설입니다. 제1장 시작")); free(out);
    // UHC 扩展字（똠、뷁）和汉字。/ UHC extension syllables (똠, 뷁) and hanja.
    out = convert(TEXT_ENC_CP949, "\x8c\x63\xb9\xe6 \x94\xee \xf9\xdb\xcf\xd0", 12);
    assert(!strcmp(out, "똠방 뷁 韓國")); free(out);
    out = convert(TEXT_ENC_GBK, zh_gbk, strlen(zh_gbk)); assert(!strcmp(out, "中文测试，这是一本小说。")); free(out);
    // GB18030 四字节字整个换成一个替换符。/ A GB18030 four-byte character becomes one replacement character.
    out = convert(TEXT_ENC_GBK, "a\x81\x30\x81\x30" "b", 6); assert(!strcmp(out, "a\xef\xbf\xbd" "b")); free(out);
    // 韩文里夹几个汉字、中文里夹韩文都按多数判。/ Korean with some hanja and Chinese with a little Hangul go by the majority.
    assert(text_enc_guess_cjk((const unsigned char *)"\xc7\xd1\xb1\xb9\xbe\xee\xf9\xdb\xcf\xd0\xc0\xd4\xb4\xcf\xb4\xd9", 16) == TEXT_ENC_CP949);
    const unsigned char le[] = {0xff, 0xfe, 'A', 0, 0x2d, 0xd5, 0x3d, 0xd8, 0x00, 0xde, '\n', 0};
    assert(text_enc_detect(le, sizeof(le), &bom) == TEXT_ENC_UTF16LE && bom == 2);
    out = convert(TEXT_ENC_UTF16LE, (const char *)le + 2, sizeof(le) - 2); assert(!strcmp(out, "A픭😀\n")); free(out);
    const unsigned char be[] = {0xfe, 0xff, 0, 'H', 0xd5, 0x5c, 0xd8, 0x3d};
    assert(text_enc_detect(be, sizeof(be), &bom) == TEXT_ENC_UTF16BE && bom == 2);
    // 落单的代理项换成替换符，结尾的半个字也是。/ A lone surrogate becomes a replacement character, as does a half
    // character at the end.
    out = convert(TEXT_ENC_UTF16BE, (const char *)be + 2, sizeof(be) - 2); assert(!strcmp(out, "H한\xef\xbf\xbd")); free(out);
    out = convert(TEXT_ENC_UTF16LE, "a\0b", 3); assert(!strcmp(out, "a\xef\xbf\xbd")); free(out);
    // 没有 BOM 的 UTF-16：靠零字节的位置。/ UTF-16 without a BOM: by where the zero bytes are.
    unsigned char plain[64];
    for (size_t i = 0; i < 32; ++i) { plain[2 * i] = "Chapter one, the beginning.\r\nxy"[i]; plain[2 * i + 1] = 0; }
    assert(text_enc_detect(plain, sizeof(plain), &bom) == TEXT_ENC_UTF16LE && !bom);
    for (size_t i = 0; i < 32; ++i) { plain[2 * i + 1] = plain[2 * i]; plain[2 * i] = 0; }
    assert(text_enc_detect(plain, sizeof(plain), &bom) == TEXT_ENC_UTF16BE && !bom);
    // UTF-8 在样本末尾截断不算错。/ UTF-8 cut at the end of the sample is not an error.
    assert(text_enc_detect((const unsigned char *)"abc\xe4\xb8", 5, &bom) == TEXT_ENC_UTF8);
    assert(text_enc_detect((const unsigned char *)"\xd6\xd0\n", 3, &bom) == TEXT_ENC_GBK);
    text_enc_t enc;
    assert(text_enc_from_name("EUC-KR", 6, &enc) && enc == TEXT_ENC_CP949);
    assert(text_enc_from_name("ks_c_5601-1987", 14, &enc) && enc == TEXT_ENC_CP949);
    assert(text_enc_from_name("GB2312", 6, &enc) && enc == TEXT_ENC_GBK);
    assert(text_enc_from_name("Utf-8", 5, &enc) && enc == TEXT_ENC_UTF8);
    assert(text_enc_from_name("UTF-16", 6, &enc) && enc == TEXT_ENC_UTF16LE);
    assert(!text_enc_from_name("big5", 4, &enc) && !text_enc_from_name("utf-8x", 6, &enc));
    // 整本 TXT：CP949 章节标题和正文，UTF-16LE 带 BOM。/ Whole TXT books: CP949 headings and body, UTF-16LE with a BOM.
    const char ko_book[] = "\xc1\xa6" "1\xc0\xe5 \xbd\xc3\xc0\xdb\n\xc7\xd1\xb1\xb9\xbe\xee\n\xc1\xa6" "2\xc0\xe5\n\xbc\xd2\xbc\xb3\n";
    write_bytes(ko_book, strlen(ko_book)); assert(book_open(path) == ESP_OK);
    size_t len; assert(book_chapter_load(0, &out, &len) == ESP_OK);
    assert(!strncmp(out, "제1장 시작\n한국어", strlen("제1장 시작\n한국어"))); free(out); book_close();
    const char *u = "第1章 开始\n你好\n第2章 结束\n再见\n";
    unsigned char wide[256]; size_t w = 0; wide[w++] = 0xff; wide[w++] = 0xfe;
    for (size_t i = 0; u[i];) {
        uint32_t cp; i += text_enc_next(TEXT_ENC_UTF8, (const unsigned char *)u + i, strlen(u + i), &cp);
        wide[w++] = cp & 0xff; wide[w++] = cp >> 8;
    }
    write_bytes((const char *)wide, w); assert(book_open(path) == ESP_OK); assert(book_chapter_count() == 2);
    char title[41]; assert(book_chapter_title(1, title, sizeof(title)) == ESP_OK && !strcmp(title, "第2章 结束"));
    assert(book_chapter_load(0, &out, &len) == ESP_OK && !strcmp(out, "第1章 开始\n你好\n")); free(out);
    // TXT 的标题行单独成块，两块正好盖住全文；没有标题的章节没有块。/ A TXT title line is its own block and the two cover the
    // whole text; chapters without one have no blocks.
    {
        html_text_t t = {0};
        assert(book_chapter_load_blocks(0, &t) == ESP_OK && t.count == 2 && t.blocks[0].title && !t.blocks[1].title);
        assert(t.blocks[0].len == strlen("第1章 开始") && t.blocks[1].offset == t.blocks[0].len + 1 &&
               t.blocks[1].offset + t.blocks[1].len == t.len);
        html_text_free(&t);
    }
    assert(book_chapter_load(1, &out, &len) == ESP_OK && !strcmp(out, "第2章 结束\n再见\n")); free(out);
    book_close();
}
int main(int argc, char **argv) {
    const char *s = "Chapter 1 Start\nhello\nChapter 2 End\nworld\n";
    write_bytes(s, strlen(s)); assert(book_open(path) == ESP_OK);
    assert(book_chapter_count() == 2); char title[41];
    assert(book_chapter_title(1, title, sizeof(title)) == ESP_OK);
    assert(strcmp(title, "Chapter 2 End") == 0); book_close(); roundtrip(s, strlen(s));
    s = "第一章 开始\n你好\n第二章 结束\n再见\n";
    write_bytes(s, strlen(s)); assert(book_open(path) == ESP_OK); assert(book_chapter_count() == 2); book_close();
    // “第 2 章”这样带空格的标题也算（半角、全角空格），“第 二次”这样的正文不算。/ Titles with blanks such as "第 2 章" count
    // (ASCII and ideographic spaces); body text such as "第 二次" does not.
    s = "第1章 开始\n第 二次见面\n第 2 章 中间\n第 3\n第　三十　章 结束\n再见\n";
    write_bytes(s, strlen(s)); assert(book_open(path) == ESP_OK); assert(book_chapter_count() == 3);
    assert(book_chapter_title(1, title, sizeof(title)) == ESP_OK && !strcmp(title, "第 2 章 中间")); book_close(); roundtrip(s, strlen(s));
    char *large = malloc(300000); assert(large);
    for (size_t i = 0; i < 100000; ++i) memcpy(large + i * 3, "中", 3);
    write_bytes(large, 300000); roundtrip(large, 300000); free(large);
    const char gbk[] = { (char)0xd6,(char)0xd0,(char)0xce,(char)0xc4,'\n' };
    write_bytes(gbk, sizeof(gbk)); assert(book_open(path) == ESP_OK);
    char *out; size_t len; assert(book_chapter_load(0, &out, &len) == ESP_OK);
    assert(strcmp(out, "中文\n") == 0); free(out); book_close();
    char tiny[5] = {0};
    assert(gbk_to_utf8(gbk, sizeof(gbk), tiny, 4) == 3); assert(strcmp(tiny, "中") == 0);
    assert(gbk_to_utf8("\x81", 1, tiny, sizeof(tiny)) == 3); assert(strcmp(tiny, "\xef\xbf\xbd") == 0);
    encoding_tests();
    s = "\xef\xbb\xbf" "Chapter 1\r\nx\xff\nChapter 2\r\ny";
    write_bytes(s, strlen(s)); assert(book_open(path) == ESP_OK); assert(book_chapter_count() == 2);
    assert(book_chapter_load(0, &out, &len) == ESP_OK);
    assert(strcmp(out, "Chapter 1\r\nx\xef\xbf\xbd\n") == 0); free(out);
    assert(book_chapter_title(0, tiny, sizeof(tiny)) == ESP_ERR_INVALID_SIZE);
    assert(book_chapter_load(99, &out, &len) == ESP_ERR_INVALID_ARG); assert(!out && !len); book_close();
    large = malloc(70000); assert(large); memset(large, 'a', 65535);
    memcpy(large + 65535, "中\n", 4); write_bytes(large, 65539); roundtrip(large, 65539);
    large[65535] = (char)0xd6; large[65536] = (char)0xd0; large[65537] = '\n';
    write_bytes(large, 65538); assert(book_open(path) == ESP_OK);
    assert(book_chapter_load(0, &out, &len) == ESP_OK); assert(len == 65539);
    assert(!memcmp(out + 65535, "中\n", 4)); free(out); free(large); book_close();
    FILE *f = fopen(path, "wb"); assert(f);
    for (size_t i = 0; i < 2200; ++i) fprintf(f, "Chapter %zu\nbody\n", i);
    fclose(f); assert(book_open(path) == ESP_OK); assert(book_chapter_count() <= 2048); book_close();
    s = "preface\nChapter 1\nbody\nChapter 2\nend";
    write_bytes(s, strlen(s)); roundtrip(s, strlen(s));
    write_bytes("", 0); assert(book_open(path) == ESP_OK); assert(book_chapter_count() == 1); book_close();
    assert(book_open("/tmp/missing.epub") == ESP_ERR_NOT_FOUND);
    assert(book_open("/tmp/missing.unknown") == ESP_ERR_NOT_SUPPORTED);
    assert(book_chapter_count() == 0);
    for (int a = 1; a < argc; ++a) {
        assert(book_open(argv[a]) == ESP_OK); assert(book_chapter_count() > 0);
        const bool mobi = book_mobi_name(argv[a]), epub = strstr(argv[a], ".epub") != NULL || mobi;
        assert(book_kind() == (mobi ? BOOK_KIND_MOBI : epub ? BOOK_KIND_EPUB : BOOK_KIND_TXT));
        size_t sum = 0;
        for (size_t i = 0; i < book_chapter_count(); ++i) {
            assert(book_chapter_load(i, &out, &len) == ESP_OK); assert(out[len] == 0);
            html_text_t blocks = {0}; assert(book_chapter_load_blocks(i, &blocks) == ESP_OK);
            assert(blocks.len == len && !memcmp(blocks.utf8, out, len));
            assert(epub ? blocks.blocks != NULL && blocks.count > 0 : blocks.count == 0 || (blocks.count <= 2 && blocks.blocks[0].title));
            html_text_free(&blocks);
            assert(book_chapter_title(i, title, sizeof(title)) == ESP_OK);
            sum += len; free(out);
        }
        printf("fixture %s: %zu chapters, %zu UTF-8 bytes\n", argv[a], book_chapter_count(), sum);
        book_close();
        assert(book_kind() == BOOK_KIND_TXT && book_chapter_count() == 0);
    }
    puts("book source host tests passed"); return 0;
}
