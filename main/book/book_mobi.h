/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：MOBI 和 AZW3（KF8）书源，接口和 book_epub 一样。旧版 MOBI 按分页标记和目录位置分章；KF8 按骨架表一个文件一章，
 * 把片段插回骨架拼成 XHTML，样式表和图片从书里的流、资源记录读。两种都在 .mobi 里时用 KF8 那份。
 * English: MOBI and AZW3 (KF8) source with the same interface as book_epub. Old MOBI is split into chapters at page
 * breaks and TOC positions; KF8 takes one chapter per skeleton file, inserting the fragments back into the skeleton
 * to rebuild the XHTML, with style sheets and images read from the book's flows and resource records. A .mobi holding
 * both uses the KF8 part.
 *
 * 冻结：只读；有 DRM（加密）的书和 HUFF/CDIC 压缩的书不打开（返回 ESP_ERR_NOT_SUPPORTED）；进度用解压后正文的字节位置；
 * 旧版 MOBI 一章超过 384 KB 就在段落结尾处切开，KF8 一个文件超过 1.5 MB 不收。
 * Frozen: read-only; books with DRM (encryption) or HUFF/CDIC compression are not opened (ESP_ERR_NOT_SUPPORTED);
 * progress uses byte positions in the decompressed text; old MOBI chapters over 384 KB are cut at paragraph ends, and
 * KF8 files over 1.5 MB are left out.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "html_text.h"

typedef struct book_mobi book_mobi_t;

/// 是不是 MOBI 一类的扩展名（.mobi、.azw3、.azw、.prc）。/ Whether the extension is a MOBI kind (.mobi, .azw3, .azw,
/// .prc).
bool book_mobi_name(const char *path);
/// 打开；失败时 out 置空。有 DRM 或 HUFF/CDIC 压缩返回 ESP_ERR_NOT_SUPPORTED。/ Open; out is cleared on failure. DRM or
/// HUFF/CDIC compression returns ESP_ERR_NOT_SUPPORTED.
esp_err_t book_mobi_open(const char *path, book_mobi_t **out);
void book_mobi_close(book_mobi_t *book);
size_t book_mobi_chapter_count(const book_mobi_t *book);
/// 复制章节标题，没有目录标题时是“第 N 节”。/ Copy a chapter title, "第 N 节" without a TOC title.
esp_err_t book_mobi_chapter_title(const book_mobi_t *book, size_t index, char *buf, size_t cap);
/// 加载一章的文字块和图片引用，同 book_epub_load。/ Load a chapter's blocks and image references, as book_epub_load.
esp_err_t book_mobi_load(book_mobi_t *book, size_t index, html_text_t *out);
/// 解一张图，同 book_epub_load_image。/ Decode one image, as book_epub_load_image.
esp_err_t book_mobi_load_image(book_mobi_t *book, size_t index, const char *reference, uint8_t **pixels,
                               uint16_t *width, uint16_t *height);
/// 跟着链接走，同 book_epub_link；脚注文字取目标位置后面第一段。/ Follow a link, as book_epub_link; the note text is
/// the first paragraph at the target.
esp_err_t book_mobi_link(book_mobi_t *book, size_t index, const char *href, char *text, size_t cap, size_t *chapter);
/// 解章节里的图片对象，同 book_epub_load_objects。/ Decode a chapter's image objects, as book_epub_load_objects.
esp_err_t book_mobi_load_objects(book_mobi_t *book, size_t index, html_text_t *text, unsigned box_w, unsigned box_h,
                                 size_t budget, size_t max_count);
uint32_t book_mobi_total_bytes(const book_mobi_t *book);
uint32_t book_mobi_chapter_byte_offset(const book_mobi_t *book, size_t index);
/// 不打开整本书，只取封面图的原始字节（调用方 free）。/ Read only the cover image's raw bytes without opening the whole
/// book (caller frees).
bool book_mobi_cover(const char *path, uint8_t **data, size_t *len);
