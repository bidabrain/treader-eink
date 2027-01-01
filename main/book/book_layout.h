/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：借用章节 UTF-8 文本，生成分页并绘制正文。
 * English: Paginate borrowed chapter UTF-8 text and draw its body.
 *
 * 冻结：不释放原文、不刷新屏幕；调用方持有字体绘制互斥锁。
 * Frozen: Never free source text or present the display; caller holds the font draw lock.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "epdiy.h"
#include "html_text.h"

/// 排版样式：行距（字号的百分比，110～220）、段距 0 无 1 小 2 大、首行缩进两字、行下虚线、忽略空行（只有空白的段不占高度）。
/// 改了要重新排版。
/// Style: line height as a percent of the size (110-220), paragraph gap 0 none 1 small 2 large, two-character first-line
/// indent, dashed rules under lines, skipped blank lines (blank-only paragraphs take no height). Re-paginate after
/// changing it.
void book_layout_set_style(int line_pct, int para, bool indent, bool underline, bool skip_blank);
/// 行尾放不下的英文单词能不能在词里断开（加连字符），默认能；关掉就整词挪到下一行。改了要重新排版。
/// Whether an English word that does not fit at a line end may split with a hyphen, on by default; off moves the whole
/// word to the next line. Re-paginate after changing it.
void book_layout_set_hyphenate(bool on);
/// 章节标题样式：照书里的样子、居中、左边竖线、下面横线。/ Chapter title styles: as the book has it, centered, a bar on the
/// left, a line below.
typedef enum { BOOK_TITLE_PLAIN, BOOK_TITLE_CENTER, BOOK_TITLE_BAR, BOOK_TITLE_LINE } book_title_t;
/// 标题样式（管 h1–h3 和文字像章节标题的第一段）和首字下沉（标题后第一段的首字放大占两行；段不到三行、以引号开头或
/// 章首没有标题时不放）。改了要重新排版。
/// The title style (for h1-h3 and a first paragraph that reads like a chapter title) and the drop cap (the first character
/// of the paragraph after the title grows to two lines; not for paragraphs under three lines, ones opening with a quote, or
/// chapters without a title). Re-paginate after changing them.
void book_layout_set_decor(book_title_t title, bool drop_cap);
/// 重排借用文本；空文一页，失败清空布局，超过 4096 页返回 false。/ Borrow and paginate; empty text has one page, failure clears layout, over 4096 pages fails.
bool book_layout_build(const char* utf8, size_t len, EpdRect rect, int px);
/// 借用块表；标题字号加8，块间单换行；原文与块表须存活至free。/ Borrow blocks; headings add 8 px, with one newline between blocks; text and blocks must outlive layout.
bool book_layout_build_blocks(const char* utf8, size_t len, const blk_t* blocks, size_t count, EpdRect rect, int px);
/// 初始化并只排前两页；后续由调用方分批推进，原文继续借用。/ Initialize the first two pages; caller advances later batches while retaining source ownership.
bool book_layout_begin_blocks(const char* utf8, size_t len, const blk_t* blocks, size_t count, EpdRect rect, int px);
/// 最多增加指定页数；失败清空布局，调用方必须停止阅读。/ Add at most the requested pages; failure clears layout and requires ending reading.
bool book_layout_extend(size_t pages);
/// 是否完成整章分页。/ Whether the whole chapter has been paginated.
bool book_layout_complete(void);
/// 释放页表，不释放原文。/ Free layout storage, never the borrowed text.
void book_layout_free(void);
/// 返回已完成页数；未建立布局时为零，分批排版时不是整章总页数。/ Return completed pages, zero without a layout; incremental counts are not the chapter total.
size_t book_layout_page_count(void);
/// 使用建立布局时的宽高与字号绘图；不匹配或越界时不绘制。/ Draw with the built dimensions and size; mismatches or invalid pages do nothing.
void book_layout_draw_page(uint8_t* fb, size_t page, EpdRect rect, int px);
/// 命中本页未加载图片占位，返回块索引及可选矩形；未命中为 SIZE_MAX；与绘制使用相同锁。
/// Hit an unloaded image placeholder, returning its block index and optional bounds; SIZE_MAX if absent; use the drawing lock.
size_t book_layout_image_at(size_t page, EpdRect rect, int x, int y, EpdRect* hit);
/// 点中本页的链接（HTML_OBJ_LINK，src 是地址）或正文里的图片对象，返回它和可选矩形；链接左右上下放宽半个字，取最近的；
/// 没点中返回 NULL；与绘制使用相同锁。/ Hit a link on the page (HTML_OBJ_LINK, src is its target) or an image object
/// in the text, returning it and optional bounds; links allow half a character around and the nearest wins; NULL when
/// nothing is hit; use the drawing lock.
const html_obj_t* book_layout_object_at(size_t page, EpdRect rect, int x, int y, EpdRect* hit);
/// 点中的字在正文里的字节位置（左右放宽半个字），没点中字返回 SIZE_MAX；与绘制使用相同锁。/ The byte offset of the
/// character at a point (half a character of slack sideways), SIZE_MAX when no text is there; use the drawing lock.
size_t book_layout_text_at(size_t page, EpdRect rect, int x, int y);
/// 一段正文在这一页上占的矩形（高是字高），每行一个，返回个数；与绘制使用相同锁。/ The rectangles a byte range covers on the page,
/// one per row and as tall as the characters; returns how many. Use the drawing lock.
int book_layout_range_rects(size_t page, EpdRect rect, size_t from, size_t to, EpdRect* out, int cap);
/// 分页缓存的钥匙：排版参数、正文、块、样式段和图片大小的散列，salt 由调用方给（字体）。没排版返回 0。
/// The page cache key: a hash of layout settings, text, blocks, runs and image sizes, with a caller salt (the font).
/// 0 without a layout.
uint64_t book_layout_key(uint64_t salt);
/// 排完时把各页起点抄进 out，返回页数；没排完或放不下返回 0。/ When complete, copy page starts into out and return
/// the page count; 0 when incomplete or out is too small.
size_t book_layout_copy_pages(uint32_t* out, size_t cap);
/// 用缓存的页起点代替排版（begin 之后调用）：第一页从 0 起、严格递增、落在字符边界上才收，收了就算排完。
/// Use cached page starts instead of paginating (after begin): accepted only when the first is 0, they strictly
/// increase and fall on character boundaries; once accepted the layout is complete.
bool book_layout_adopt(const uint32_t* starts, size_t count);
/// 查找字节偏移所属页，越界偏移夹到末页。/ Find page containing a byte offset; excessive offsets clamp to the last page.
size_t book_layout_page_for_offset(size_t off);
/// 返回页首偏移；已完成页数索引是待排页起点（完成后为文本末尾），更大索引返回文本长度。
/// Return a page start; index equal to completed count marks the pending page (EOF when complete), larger indexes return text length.
size_t book_layout_page_start_offset(size_t page);
