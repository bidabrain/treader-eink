/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：独立 EPUB 书源，按 OPF spine 顺序提供章节与文本块。
 * English: Independent EPUB source exposing chapters and text blocks in OPF spine order.
 *
 * 超过 640 KB 的章节第一次打开时切成约 500 KB 一份存在 TF 卡上，每份算一章；进度仍按原章节的原始字节算。
 * Chapters over 640 KB are cut into parts of about 500 KB on the TF card on first open, each part counting as a
 * chapter; progress still uses the original chapter's source bytes.
 *
 * 冻结：进度使用 spine 原始 HTML 未压缩字节的累计值，不是 ZIP 物理偏移；不接入主循环。
 * Frozen: Progress uses cumulative uncompressed source HTML bytes, not physical ZIP offsets; no event-loop integration.
 */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "html_text.h"

typedef struct book_epub book_epub_t;
/// 打开 EPUB；失败时 out 置空，成功后由 close 释放。/ Open EPUB; clear out on failure, close owns successful cleanup.
esp_err_t book_epub_open(const char *path, book_epub_t **out);
/// 关闭 ZIP 并释放目录，可传 NULL。/ Close ZIP and free the index; NULL is allowed.
void book_epub_close(book_epub_t *book);
/// 返回 spine 章节数，上限 32768。/ Return the spine chapter count, at most 32768.
size_t book_epub_chapter_count(const book_epub_t *book);
/// 复制 UTF-8 标题，容量不足报错而不截断。/ Copy a UTF-8 title; report insufficient capacity instead of truncating.
esp_err_t book_epub_chapter_title(const book_epub_t *book, size_t index, char *buf, size_t cap);
/// 加载 UTF-8、标题/段落及图片引用，不解码图片；调用方 html_text_free。/ Load UTF-8, styled blocks and image references without decoding images; caller uses html_text_free.
esp_err_t book_epub_load(book_epub_t *book, size_t index, html_text_t *out);
/// 明确请求后解码本章单幅本地图片；失败输出清空，成功像素由调用方 free，不修改正文或分页。
/// Decode one local image on explicit request; clear outputs on failure, caller frees successful pixels; text and pagination stay unchanged.
esp_err_t book_epub_load_image(book_epub_t *book, size_t index, const char *reference,
                              uint8_t **pixels, uint16_t *width, uint16_t *height);
/// spine 原始 HTML 未压缩字节总量，不等于 EPUB 文件大小。/ Total uncompressed source HTML bytes in the spine, not EPUB file size.
/// 跟着第 index 章里的链接走：href 相对这一章。chapter 填目标文件是第几章（不在书脊里是 SIZE_MAX）；有 #片段 时把那个
/// 元素的纯文字写进 text 并返回 ESP_OK，没有片段或找不到返回 ESP_ERR_NOT_FOUND；外部链接返回 ESP_ERR_NOT_SUPPORTED。
/// Follow a link in chapter index, with href relative to the chapter. chapter receives the target file's chapter
/// (SIZE_MAX outside the spine); with a #fragment the element's plain text goes into text and ESP_OK returns, without
/// a fragment or when it is missing ESP_ERR_NOT_FOUND; external links return ESP_ERR_NOT_SUPPORTED.
esp_err_t book_epub_link(book_epub_t *book, size_t index, const char *href, char *text, size_t cap, size_t *chapter);
/// 按正文顺序解出章节里的图（行内图、浮动图、单独占一段的图）：每张装进 box_w×box_h、不放大；解够 max_count 张或像素
/// 总数到 budget 就停，剩下的保持没有像素（单独占一段的画占位框）。解不出的、原文件超过 BOOK_BLOCK_IMAGE_MAX 的单独
/// 一段图跳过。/ Decode a chapter's images in text order (inline, floated and on a paragraph of their own): each fits
/// box_w x box_h without enlarging; stops after max_count images or budget pixels in all, leaving the rest without
/// pixels (paragraph images draw a placeholder). Images that fail to decode, and paragraph images whose source is over
/// BOOK_BLOCK_IMAGE_MAX, are skipped.
esp_err_t book_epub_load_objects(book_epub_t *book, size_t index, html_text_t *text, unsigned box_w, unsigned box_h,
                                 size_t budget, size_t max_count);
uint32_t book_epub_total_bytes(const book_epub_t *book);
/// 该章之前所有 spine 原始 HTML 字节累计值。/ Sum of source HTML bytes preceding this chapter in the spine.
uint32_t book_epub_chapter_byte_offset(const book_epub_t *book, size_t index);
/// 超大章节切分缓存放在 <dir>/split 下，默认 /sdcard/.treader（测试可改）。/ The split cache for oversized chapters
/// lives under <dir>/split; defaults to /sdcard/.treader (tests may change it).
void book_epub_set_cache_root(const char *dir);
/// 第一次打开时切超大章节会花时间：切的过程中按百分比回调（同一线程），回调可以刷屏。NULL 取消。
/// Splitting an oversized chapter on first open takes time: the callback gets the percentage while it runs (same
/// thread) and may draw. NULL clears it.
void book_epub_set_progress(void (*cb)(void *ctx, unsigned pct), void *ctx);
/// 删掉这本书的切分缓存（删书、改名时用）。/ Delete this book's split cache (when the book is deleted or renamed).
void book_epub_forget(const char *book_path);
