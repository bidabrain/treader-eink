/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：EPUB 样式表的一个小子集：解析规则、按元素链匹配、按优先级叠加声明。只认排版用得上的属性。
 * English: A small subset of EPUB style sheets: parse rules, match them against an element chain and layer the
 * declarations by specificity. Only properties that matter to typesetting are kept.
 *
 * 冻结：不读文件、不取网络资源；选择器只支持标签、类、ID 和后代 / 子代组合，其余规则整条丢掉；@ 规则（含 @media）跳过。
 * Frozen: no file or network access; selectors support tags, classes, IDs and descendant / child combinators only, any
 * other rule is dropped whole; @-rules (including @media) are skipped.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

/// 一个元素在匹配时的身份：名字都先做哈希。/ An element's identity for matching; names are hashed first.
typedef struct {
    uint32_t tag;     ///< 小写标签名哈希 / Lower-case tag name hash
    uint32_t id;      ///< ID 哈希，0 是没有 / ID hash, 0 when none
    uint32_t cls[4];  ///< 类名哈希 / Class name hashes
    uint8_t ncls;     ///< 类的个数 / Class count
} css_elem_t;

/// css_decl_t.set 的位：哪些属性被声明了。/ Bits of css_decl_t.set: which properties were declared.
enum {
    CSS_SIZE = 1 << 0,
    CSS_WEIGHT = 1 << 1,
    CSS_STYLE = 1 << 2,
    CSS_ALIGN = 1 << 3,
    CSS_INDENT = 1 << 4,
    CSS_MT = 1 << 5,
    CSS_MB = 1 << 6,
    CSS_ML = 1 << 7,
    CSS_DISPLAY = 1 << 8,
    CSS_BREAK = 1 << 9,
    CSS_VALIGN = 1 << 10,
    CSS_PRE = 1 << 11,
    CSS_FLOAT = 1 << 12,
    CSS_WIDTH = 1 << 13,
    CSS_HEIGHT = 1 << 14,
};

enum { CSS_DISPLAY_INLINE = 1, CSS_DISPLAY_BLOCK, CSS_DISPLAY_NONE };
enum { CSS_VALIGN_BASE = 0, CSS_VALIGN_SUPER, CSS_VALIGN_SUB };
enum { CSS_FLOAT_NONE = 0, CSS_FLOAT_LEFT, CSS_FLOAT_RIGHT };

/// 声明集合。长度一律是字号的十分之一（em × 10）。/ A set of declarations. Lengths are tenths of an em.
typedef struct {
    uint16_t set;      ///< CSS_* 位 / CSS_* bits
    uint16_t size;     ///< 字号，父元素的百分比 / Font size, percent of the parent
    int16_t indent;    ///< 首行缩进 / First-line indent
    int16_t mt, mb;    ///< 上下外边距 / Top and bottom margins
    int16_t ml;        ///< 左边距（外边距加内边距）/ Left margin (margin plus padding)
    uint8_t align;     ///< html_text.h 的 HTML_ALIGN_* / HTML_ALIGN_* from html_text.h
    uint8_t display;   ///< CSS_DISPLAY_* / CSS_DISPLAY_*
    uint8_t valign;    ///< CSS_VALIGN_* / CSS_VALIGN_*
    uint8_t floating;  ///< CSS_FLOAT_* / CSS_FLOAT_*
    int16_t width, height; ///< 宽高：正数是十分之一字号，负数是正文宽的百分比（只宽度）/ Width and height: positive in tenths of an em, negative for a percent of the body width (width only)
    bool bold, italic, page_break, pre;
} css_decl_t;

typedef struct css_sheet css_sheet_t;

/// 名字哈希；fold 为真时不分大小写（标签名）。/ Hash a name; fold ignores case (tag names).
uint32_t css_hash(const char* s, size_t n, bool fold);
/// 把一段样式表加进 *sheet（第一次自动创建）；坏规则跳过不报错。只在内存不够时失败。
/// Add a style sheet to *sheet (created on first use); broken rules are skipped quietly. Fails only without memory.
esp_err_t css_sheet_add(css_sheet_t** sheet, const char* css, size_t len);
void css_sheet_free(css_sheet_t* sheet);
/// 规则条数。/ Rule count.
size_t css_sheet_rules(const css_sheet_t* sheet);
/// 按优先级把匹配 chain[depth-1] 的规则叠加到 out（out 里已有的值被覆盖）。chain[0] 是最外层。
/// Layer the rules matching chain[depth-1] onto out by specificity, overriding what is already there. chain[0] is the
/// outermost element.
void css_match(const css_sheet_t* sheet, const css_elem_t* chain, size_t depth, css_decl_t* out);
/// 解析 style 属性里的声明，叠加到 out。/ Parse a style attribute's declarations onto out.
void css_parse_inline(const char* style, size_t len, css_decl_t* out);
/// 把 src 里声明过的属性盖到 dst 上。/ Copy the properties src declares onto dst.
void css_merge(css_decl_t* dst, const css_decl_t* src);
