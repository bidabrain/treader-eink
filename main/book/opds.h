/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：OPDS 1.x 书源目录（Atom XML）的解析、相对链接补全、搜索地址拼接，和书源列表的文本格式。不联网、不读写文件、
 * 不碰界面，主机上可以直接测试。
 * English: OPDS 1.x catalogs (Atom XML): parsing, resolving relative links, building search addresses, and the text
 * format of the source list. No networking, files or UI, so it runs in host tests.
 *
 * 冻结：只认能直接下载的 EPUB、AZW3、MOBI、TXT 和漫画 CBZ（acquisition 和 acquisition/open-access），借阅、购买、
 * PDF 之类不列下载；不解析外部实体；一页最多 OPDS_ENTRY_MAX 条，多的丢掉并标出来。OPDS 2（JSON）不支持。CBZ 是后加的：
 * 书库和漫画共用同一份书源，漫画书源（Komga、Kavita 等）给的是 CBZ。
 * Frozen: only directly downloadable EPUB, AZW3, MOBI, TXT and comic CBZ (acquisition and acquisition/open-access)
 * are offered; borrowing, buying, PDF and the like are not; CBZ came later because the library and comics share one
 * source list and comic servers (Komga, Kavita and the like) serve CBZ; no external entities; at most OPDS_ENTRY_MAX entries a page, the rest dropped and
 * flagged. OPDS 2 (JSON) is not supported.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#define OPDS_URL_MAX 512    ///< 链接最长字节数（含结尾 0）/ Longest link, NUL included
#define OPDS_ENTRY_MAX 60   ///< 一页最多几条 / Most entries a page
#define OPDS_ACQ_MAX 4      ///< 一条最多几个下载格式 / Most download formats per entry
#define OPDS_SOURCE_MAX 12  ///< 最多保存几个书源 / Most saved sources

typedef enum {
    OPDS_FMT_EPUB = 1,  ///< EPUB（含 kepub）/ EPUB (kepub included)
    OPDS_FMT_TXT,       ///< 纯文本 / Plain text
    OPDS_FMT_AZW3,      ///< AZW3（KF8）/ AZW3 (KF8)
    OPDS_FMT_MOBI,      ///< 旧版 MOBI / Old MOBI
    OPDS_FMT_CBZ,       ///< 漫画 CBZ，存到 comics/ / Comic CBZ, saved under comics/
} opds_fmt_t;

/// 格式名（EPUB、TXT、AZW3、MOBI、CBZ）。/ Format name (EPUB, TXT, AZW3, MOBI, CBZ).
const char* opds_fmt_name(uint8_t fmt);
/// 存盘扩展名（.epub、.txt、.azw3、.mobi、.cbz）。/ File extension for saving (.epub, .txt, .azw3, .mobi, .cbz).
const char* opds_fmt_ext(uint8_t fmt);
/// 一话漫画属于哪个系列：条目标题以所在目录的标题开头（书库工具的系列目录就是“系列名”，条目是“系列名 第001话”），
/// 或者形如“X 第12话 / 卷 / 回 / 集”时取 X。找得到返回 true，系列名去掉首尾空格写进 out。
/// Which series a comic episode belongs to: the entry title starts with the title of the catalog it sits in (the
/// library tool's series catalog is titled "series" with entries "series 第001话"), or it reads "X 第12话 / 卷 / 回 /
/// 集", giving X. Returns true when found, writing the series name trimmed into out.
bool opds_comic_series(const char* entry_title, const char* feed_title, char* out, size_t cap);

/// 一个下载链接。/ One download link.
typedef struct {
    char href[OPDS_URL_MAX];  ///< 已补全的地址 / Resolved address
    uint8_t fmt;              ///< opds_fmt_t
} opds_acq_t;

/// 目录里的一条：子目录（nav）或一本书（有下载链接）。/ One catalog entry: a sub-catalog (nav) or a book (with
/// download links).
typedef struct {
    char title[160];
    char author[96];
    char summary[480];         ///< 去掉标签的简介 / Summary with tags stripped
    char nav[OPDS_URL_MAX];    ///< 子目录地址，没有为空 / Sub-catalog address, empty when none
    opds_acq_t acq[OPDS_ACQ_MAX];
    uint8_t acq_count;
} opds_entry_t;

/// 一页目录。/ One catalog page.
typedef struct {
    char title[160];
    char next[OPDS_URL_MAX];     ///< 下一页，没有为空 / Next page, empty when none
    char search[OPDS_URL_MAX];   ///< 搜索：模板或描述文件地址 / Search: a template or a description address
    bool search_template;        ///< search 是带 {searchTerms} 的模板 / search is a {searchTerms} template
    opds_entry_t* entries;       ///< 调用方用 opds_feed_free 释放 / Freed with opds_feed_free
    int count;
    bool truncated;              ///< 超过 OPDS_ENTRY_MAX 条 / More than OPDS_ENTRY_MAX entries
} opds_feed_t;

/// 解析一页 Atom 目录；base 是这一页的地址（跳转之后的），用来补全相对链接。不是 Atom feed 返回
/// ESP_ERR_INVALID_RESPONSE，内存不够 ESP_ERR_NO_MEM。
/// Parse one Atom catalog page; base is the page's address (after redirects) for resolving relative links. Not an
/// Atom feed gives ESP_ERR_INVALID_RESPONSE; out of memory ESP_ERR_NO_MEM.
esp_err_t opds_parse(const char* xml, size_t len, const char* base, opds_feed_t* out);
void opds_feed_free(opds_feed_t* feed);
/// 从 OpenSearch 描述文件里取 Atom 搜索模板（补全成绝对地址）。/ Take the Atom search template from an OpenSearch
/// description, resolved to an absolute address.
bool opds_search_template(const char* xml, size_t len, const char* base, char* out, size_t cap);
/// 把搜索词按百分号编码填进模板的 {searchTerms}，别的可选参数 {xxx?} 去掉。/ Put the percent-encoded terms into the
/// template's {searchTerms} and drop other optional {xxx?} parameters.
bool opds_search_url(const char* tmpl, const char* terms, char* out, size_t cap);
/// 用 base 补全 ref（绝对、//主机、/路径、?查询、#片段、相对路径，处理 . 和 ..）。/ Resolve ref against base
/// (absolute, //host, /path, ?query, #fragment and relative paths, with . and .. handled).
bool opds_resolve(const char* base, const char* ref, char* out, size_t cap);

/* ---- 书源列表 / Source list ---- */

/// 一个书源。/ One source.
typedef struct {
    char name[64];
    char url[OPDS_URL_MAX];
    char user[64];
    char pass[64];
} opds_source_t;

/// 书源能不能存：名字和地址不空，地址是 http(s)，字段里没有 Tab、换行。/ Whether a source may be stored: a name and an
/// http(s) address, and no tab or newline in any field.
bool opds_source_valid(const opds_source_t* s);
/// 编成文本（一行一个，字段用 Tab 分开）；放不下返回 0。/ Encode as text (one per line, tab-separated fields); 0 when
/// it does not fit.
size_t opds_sources_encode(const opds_source_t* list, int count, char* out, size_t cap);
/// 从文本读回，坏行跳过；返回个数。/ Decode the text, skipping bad lines; returns the count.
int opds_sources_decode(const char* text, size_t len, opds_source_t* out, int max);
