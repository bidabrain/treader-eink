/* SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 * 中文：TXT、EPUB 与 MOBI 单实例书源分派，不依赖界面。
 * English: Singleton TXT, EPUB and MOBI source dispatch without UI dependencies.
 * 冻结：TXT 保留源字节偏移，EPUB 采用累计 spine HTML 字节；兼容纯文本加载，不改书；缓存见 book_source_internal.h。
 * Frozen: TXT retains source offsets; EPUB uses cumulative spine HTML bytes; retain plain-text loading and never change the book; for caches see
 * book_source_internal.h.
 * Treader 2.0 修订（P5）：MOBI / AZW3 交给 book_mobi，进度用解压后正文的字节位置，接口和 EPUB 一样。
 * Treader 2.0 revision (P5): MOBI / AZW3 go to book_mobi, with progress in decompressed text bytes and the same
 * interface as EPUB.
 */
#include "book_source_internal.h"
#include "book_epub.h"
#include "book_mobi.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
static book_txt_t s_book;
static book_epub_t *s_epub;
static book_mobi_t *s_mobi;
esp_err_t book_open(const char *path) {
    book_close();
    if (!path || !*path) return ESP_ERR_INVALID_ARG;
    const char *ext = strrchr(path, '.');
    if (ext && !strcasecmp(ext, ".epub")) return book_epub_open(path, &s_epub);
    if (book_mobi_name(path)) return book_mobi_open(path, &s_mobi);
    if (!ext || strcasecmp(ext, ".txt")) return ESP_ERR_NOT_SUPPORTED;
    esp_err_t err = book_txt_open(&s_book, path);
    if (err != ESP_OK) book_close();
    return err;
}
void book_close(void) {
    book_epub_close(s_epub); s_epub = NULL;
    book_mobi_close(s_mobi); s_mobi = NULL;
    if (s_book.file) fclose(s_book.file);
    free(s_book.entries); memset(&s_book, 0, sizeof(s_book));
}
size_t book_chapter_count(void) {
    return s_epub ? book_epub_chapter_count(s_epub) : s_mobi ? book_mobi_chapter_count(s_mobi) : s_book.count;
}
esp_err_t book_chapter_title(size_t i, char *buf, size_t cap) {
    if (s_epub) return book_epub_chapter_title(s_epub, i, buf, cap);
    if (s_mobi) return book_mobi_chapter_title(s_mobi, i, buf, cap);
    if (!buf || !cap || i >= s_book.count) return ESP_ERR_INVALID_ARG;
    size_t n = strlen(s_book.entries[i].title);
    if (n >= cap) { buf[0] = 0; return ESP_ERR_INVALID_SIZE; }
    memcpy(buf, s_book.entries[i].title, n + 1); return ESP_OK;
}
bool book_toc_separate(void) { return s_epub && book_epub_toc_count(s_epub); }
size_t book_toc_count(void) {
    const size_t n = s_epub ? book_epub_toc_count(s_epub) : 0;
    return n ? n : book_chapter_count();
}
esp_err_t book_toc_title(size_t i, char *buf, size_t cap) {
    return s_epub && book_epub_toc_count(s_epub) ? book_epub_toc_title(s_epub, i, buf, cap) : book_chapter_title(i, buf, cap);
}
size_t book_toc_chapter(size_t i) { return s_epub && book_epub_toc_count(s_epub) ? book_epub_toc_chapter(s_epub, i) : i; }
size_t book_toc_offset(size_t i) { return s_epub ? book_epub_toc_offset(s_epub, i) : 0; }
size_t book_toc_at(size_t chapter, size_t end) {
    const size_t n = s_epub ? book_epub_toc_count(s_epub) : 0;
    if (!n) return chapter;
    size_t best = 0, best_chapter = 0, best_offset = 0;
    for (size_t i = 0; i < n; ++i) {
        const size_t c = book_epub_toc_chapter(s_epub, i), at = book_epub_toc_offset(s_epub, i);
        if (c > chapter) break;
        // 目录里的顺序可能和正文不一样，按位置取最靠后的。/ The table's order may differ from the text's; take the last
        // by position.
        if (c == chapter && at && at >= end) continue;
        if (c > best_chapter || at >= best_offset) { best = i; best_chapter = c; best_offset = at; }
    }
    return best;
}
esp_err_t book_chapter_load(size_t i, char **utf8, size_t *len) {
    if (!utf8 || !len) return ESP_ERR_INVALID_ARG;
    *utf8 = NULL; *len = 0;
    if (s_epub || s_mobi) {
        html_text_t text = {0};
        esp_err_t err = s_epub ? book_epub_load(s_epub, i, &text) : book_mobi_load(s_mobi, i, &text);
        if (err != ESP_OK) return err;
        *utf8 = text.utf8; *len = text.len; text.utf8 = NULL;
        html_text_free(&text); return ESP_OK;
    }
    if (!s_book.file || i >= s_book.count) return ESP_ERR_INVALID_ARG;
    return book_txt_load(&s_book, i, utf8, len);
}
esp_err_t book_chapter_load_blocks(size_t i, html_text_t *out) {
    if (!out) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    if (s_epub) return book_epub_load(s_epub, i, out);
    if (s_mobi) return book_mobi_load(s_mobi, i, out);
    return book_chapter_load(i, &out->utf8, &out->len);
}
esp_err_t book_chapter_load_image(size_t i, const char *reference, uint8_t **pixels, uint16_t *width, uint16_t *height) {
    if (!pixels || !width || !height) return ESP_ERR_INVALID_ARG;
    *pixels = NULL; *width = *height = 0;
    if (s_mobi) return book_mobi_load_image(s_mobi, i, reference, pixels, width, height);
    if (!s_epub) return ESP_ERR_NOT_SUPPORTED;
    return book_epub_load_image(s_epub, i, reference, pixels, width, height);
}
esp_err_t book_chapter_link(size_t i, const char *href, char *text, size_t cap, size_t *chapter) {
    if (chapter) *chapter = SIZE_MAX;
    if (s_mobi) return book_mobi_link(s_mobi, i, href, text, cap, chapter);
    if (!s_epub) return ESP_ERR_NOT_SUPPORTED;
    return book_epub_link(s_epub, i, href, text, cap, chapter);
}
esp_err_t book_chapter_load_objects(size_t i, html_text_t *text, unsigned box_w, unsigned box_h, size_t budget,
                                    size_t max_count) {
    if (s_mobi) return book_mobi_load_objects(s_mobi, i, text, box_w, box_h, budget, max_count);
    if (!s_epub) return ESP_OK;
    return book_epub_load_objects(s_epub, i, text, box_w, box_h, budget, max_count);
}
uint32_t book_total_bytes(void) {
    return s_epub ? book_epub_total_bytes(s_epub) : s_mobi ? book_mobi_total_bytes(s_mobi) : s_book.total;
}
uint32_t book_chapter_byte_offset(size_t i) {
    if (s_epub) return book_epub_chapter_byte_offset(s_epub, i);
    if (s_mobi) return book_mobi_chapter_byte_offset(s_mobi, i);
    return i < s_book.count ? s_book.entries[i].offset : 0;
}
book_kind_t book_kind(void) { return s_epub ? BOOK_KIND_EPUB : s_mobi ? BOOK_KIND_MOBI : BOOK_KIND_TXT; }
