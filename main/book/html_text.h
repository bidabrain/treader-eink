/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：把章节 HTML 转为 PSRAM UTF-8 文本与非空块表。
 * English: Convert chapter HTML into PSRAM UTF-8 text and nonempty blocks.
 *
 * 冻结：不执行脚本，本模块不打开文件；输入只借用。
 * Frozen: Never execute scripts; this module opens no files; input is borrowed.
 * Treader 2.0 修订（P4b）：原来不解释 CSS，只出纯文字和标题、图片块。2.0 只做本地阅读，排版成了核心，所以改为解释一个
 * CSS 子集（html_css.h）：块上带对齐、缩进、边距、列表符号、分页、预排格式，块内带样式段（粗体、斜体、字号、上下标）。
 * 外部样式表由调用方的回调读出来交给本模块，本模块仍不碰文件。正文文字和字节位置不因样式改变。
 * Treader 2.0 revision (P4b): this used to ignore CSS and emit plain text with heading and image blocks. 2.0 is about
 * local reading, so typesetting is the core and a CSS subset (html_css.h) is now interpreted: blocks carry alignment,
 * indent, margins, list markers, page breaks and preformatting, and styled runs inside a block carry bold, italic,
 * size and super/subscript. External style sheets are read by the caller's callback; this module still touches no
 * files. Styles never change the body text or its byte offsets.
 * Treader 2.0 修订（P4c）：和文字在同一段里的图片、设了 float 的图片不再拆成独立图片块，而是在正文里占一个 U+FFFC，
 * 由带 HTML_RUN_OBJECT 的样式段指向图片对象（引用、宽高提示、靠左靠右）；单独成段的图片仍是图片块。像素由调用方之后
 * 填进对象，本模块不解码。/ Treader 2.0 revision (P4c): images sharing a paragraph with text, and floated images, are
 * no longer split into image blocks; each takes one U+FFFC in the text, with a run flagged HTML_RUN_OBJECT pointing
 * at an image object (reference, size hints, left or right float). Images alone in their paragraph are still image
 * blocks. Callers fill the pixels in later; this module never decodes.
 * Treader 2.0 修订（P4d）：带 href 的 <a> 里的字带 HTML_RUN_LINK，样式段指向一个只有 src（链接地址）的对象；
 * html_fragment_text 按 id 从一页 HTML 里取出那一段的纯文字（给脚注弹窗用）。/ Treader 2.0 revision (P4d): text inside
 * <a href> carries HTML_RUN_LINK with its run pointing at an object holding only src (the link target);
 * html_fragment_text pulls the plain text of the element with a given id out of an HTML page (for footnote popups).
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#define HTML_TEXT_MAX_BYTES (2u * 1024u * 1024u)
#define HTML_TEXT_MAX_BLOCKS 16384u
#define HTML_TEXT_MAX_RUNS 65536u

/// 块的对齐。AUTO 由排版按设置决定（两端对齐）。/ Block alignment; AUTO lets layout decide (justified).
enum { HTML_ALIGN_AUTO = 0, HTML_ALIGN_LEFT, HTML_ALIGN_CENTER, HTML_ALIGN_RIGHT, HTML_ALIGN_JUSTIFY };
/// 列表符号。/ List markers.
enum { HTML_LIST_NONE = 0, HTML_LIST_BULLET, HTML_LIST_NUMBER };

#define HTML_RUN_BOLD 1u    ///< 粗体 / Bold
#define HTML_RUN_ITALIC 2u  ///< 斜体 / Italic
#define HTML_RUN_SUP 4u     ///< 上标 / Superscript
#define HTML_RUN_SUB 8u     ///< 下标 / Subscript
#define HTML_RUN_OBJECT 16u ///< 这个字是图片对象（U+FFFC）/ This character is an image object (U+FFFC)
#define HTML_RUN_LINK 32u   ///< 链接里的字，obj 的 src 是链接地址 / Text inside a link; obj's src is the target
#define HTML_TEXT_MAX_OBJECTS 4096u

/// 图片对象怎么放。/ How an image object is placed.
enum { HTML_OBJ_INLINE = 0, HTML_OBJ_LEFT, HTML_OBJ_RIGHT, HTML_OBJ_LINK };

/// 正文里的图片对象：和块表同一块内存，引用和像素各自分配，html_blocks_free 一起释放。
/// An image object in the text: in the block table's allocation, with its reference and pixels allocated separately
/// and freed by html_blocks_free.
typedef struct {
    char* src;              ///< 图片引用 / Image reference
    uint8_t* pixels;        ///< 八位灰度，调用方解码后填，NULL 是还没有 / 8-bit gray filled by the caller, NULL until then
    uint16_t width, height; ///< 像素尺寸 / Pixel size
    int16_t hint_w;         ///< 宽度提示：正数十分之一字号，负数正文宽百分比，0 没有 / Width hint: tenths of an em, negative percent of the body, 0 none
    int16_t hint_h;         ///< 高度提示，十分之一字号 / Height hint, tenths of an em
    uint8_t place;          ///< HTML_OBJ_* / HTML_OBJ_*
} html_obj_t;

/// 样式段：从块内 at 字节起到下一段之前的样式；块里第一段之前是正文样式（100%、无标记）。
/// A styled run: the style from byte at inside the block up to the next run; before the first run the block uses the
/// body style (100%, no flags).
typedef struct {
    uint32_t at;     ///< 块内字节位置 / Byte position inside the block
    uint16_t size;   ///< 字号，正文的百分比 / Size, percent of the body size
    uint8_t flags;   ///< HTML_RUN_* / HTML_RUN_*
    html_obj_t* obj; ///< HTML_RUN_OBJECT 时指向图片对象，HTML_RUN_LINK 时指向链接 / The image object with HTML_RUN_OBJECT, the link with HTML_RUN_LINK
} html_run_t;

typedef struct {
    size_t offset; ///< UTF-8 字节起点 / UTF-8 byte start
    size_t len; ///< 不含段间换行的字节数 / Bytes excluding the block separator
    bool heading; ///< h1–h3 标题块 / h1-h3 heading block
    bool title; ///< 文字像章节标题的普通段，只在选了标题样式时按标题排 / A plain paragraph reading like a chapter title, laid out as one only with a title style on
    char* image_src; ///< 图片引用，块表持有；缺失时保持文字占位 / Owned image reference; absent references retain text placeholders
    uint8_t* image; ///< 模块持有的八位灰度图，NULL 时绘制占位 / Owned 8-bit grayscale pixels; NULL renders the placeholder
    uint16_t image_width, image_height; ///< 已缩放图像尺寸 / Resized image dimensions
    uint16_t image_first_chapter; ///< 已读章节中同路径图片最早的零基序号 / Earliest zero-based visited chapter containing this image path
    bool image_title; ///< 章首标题前的图片或同资源引用，独立提示 / Image before an opening heading, or the same resource elsewhere, shown separately
    bool image_repeated; ///< 先前已读章节出现过同路径图片 / The same image path appeared in an earlier visited chapter
    uint8_t level; ///< 1–6 是 h1–h6，0 是正文 / 1-6 for h1-h6, 0 for body text
    uint8_t align; ///< HTML_ALIGN_* / HTML_ALIGN_*
    int16_t indent; ///< 首行缩进，正文字号的十分之一，可为负（悬挂）/ First-line indent in tenths of the body size, negative for hanging
    int16_t margin_left; ///< 左缩进，十分之一字号 / Left inset, tenths of the body size
    uint16_t margin_top, margin_bottom; ///< 上下边距，十分之一字号 / Top and bottom margins, tenths of the body size
    uint8_t list; ///< HTML_LIST_* / HTML_LIST_*
    uint16_t list_number; ///< 有序列表的序号 / Ordered list number
    bool pre; ///< 保留空白的预排格式，不对齐不缩进 / Preformatted: blanks kept, never justified or indented
    bool page_break; ///< 块前分页 / Page break before the block
    bool rule_before; ///< 块前一条分隔线（hr）/ A rule (hr) before the block
    const html_run_t* runs; ///< 样式段，和块表同一块内存 / Styled runs, in the block table's allocation
    uint32_t run_count; ///< 样式段数 / Run count
    uint32_t run_first; ///< 解析用：在全章样式段表里的起点 / Parser use: first run in the chapter's run table
} blk_t;

typedef struct {
    char* utf8; ///< 模块分配且零结尾的文本 / Owned NUL-terminated text
    size_t len; ///< 不含结尾零的字节数 / Bytes excluding terminating NUL
    blk_t* blocks; ///< 模块分配的非空块表 / Owned nonempty block table
    size_t count; ///< 块数 / Block count
} html_text_t;

/// 读外部样式表的回调：href 是 HTML 里写的原样路径；返回可 free 的文字和长度，读不到返回 NULL。
/// Reads an external style sheet: href is the path as written in the HTML; returns text to free and its length, or
/// NULL when it cannot be read.
typedef char* (*html_css_loader_t)(void* ctx, const char* href, size_t* len);

/// 要找的锚点：id 借用；offset 填它在哪，找不到是 SIZE_MAX。/ An anchor to find: id is borrowed; offset receives where it
/// is, SIZE_MAX when missing.
typedef struct {
    const char* id;
    size_t offset;
} html_anchor_t;
/// 同 html_to_blocks_styled，顺便找出带这些 id（或 <a name>）的元素落在哪个块，offset 是那个块的文字起点。
/// Like html_to_blocks_styled, also locating the elements with these ids (or <a name>); offset is the text start of
/// the block they fall in.
esp_err_t html_to_blocks_anchored(const char* html, size_t len, html_css_loader_t loader, void* ctx,
                                  html_anchor_t* anchors, size_t anchor_count, html_text_t* out);
/// 只在 HTML 源码里找锚点，不排版；offset 是标签在源码里的位置。/ Find anchors in the HTML source only, without
/// building text; offset is the tag's position in the source.
void html_find_anchors(const char* html, size_t len, html_anchor_t* anchors, size_t anchor_count);
/// 同 html_to_blocks，另外解释 <style> 和经 loader 读到的 <link rel=stylesheet>；loader 可为 NULL。
/// Like html_to_blocks, also interpreting <style> and <link rel=stylesheet> read through loader; loader may be NULL.
esp_err_t html_to_blocks_styled(const char* html, size_t len, html_css_loader_t loader, void* ctx, html_text_t* out);
/// 输出须为空；成功交出所有权，失败清空输出；空输入成功且零块。/ Output must be empty; success transfers ownership, failure clears output; empty input succeeds with zero blocks.
esp_err_t html_to_blocks(const char* html, size_t len, html_text_t* out);
/// 从一页 HTML 里取出 id（或 <a name>）是 id 的元素的纯文字；元素是行内的或者是空的，取包着它的那个块。文字最多
/// cap - 1 字节，段落之间用换行。找不到返回 ESP_ERR_NOT_FOUND。/ Pull the plain text of the element whose id (or
/// <a name>) is id out of an HTML page; for an inline or empty element, the block around it. At most cap - 1 bytes,
/// paragraphs separated by newlines. ESP_ERR_NOT_FOUND when there is none.
esp_err_t html_fragment_text(const char* html, size_t len, const char* id, char* out, size_t cap);
/// 释放文本与块表并清零；可重复调用。/ Free text and blocks and reset; safe to repeat.
void html_text_free(html_text_t* text);
/// 释放块表及其图片，不释放正文；可传 NULL。/ Free blocks and their images without freeing text; NULL is allowed.
void html_blocks_free(blk_t* blocks, size_t count);
