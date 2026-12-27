/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：书里没有可用的目录时，从正文认出章节。逐章喂进解析好的文字块，最后给出每一章在第几个文件、从哪个字节开始。
 * 先看 h1–h6 标题；标题不够时看单独成段的章节编号：“Chapter 1”“第一章”“제1장”，以及加粗、居中或放大的 ONE、IV、
 * 十二、12。编号要大体连续；单独成段的页码靠“没有特殊样式”和“间隔太短”排除，正文里印的目录页靠“挨得太近”排除。
 *
 * English: finds chapters in the text of a book without a usable table of contents. Parsed chapters are fed in one at
 * a time; the result says in which file and at which byte each chapter starts. h1-h6 headings come first; when there
 * are too few, chapter numbers on a paragraph of their own are used: "Chapter 1", 第一章, 제1장, and ONE, IV, 十二 or
 * 12 when bold, centered or enlarged. Numbers must be mostly consecutive; page numbers are ruled out by their plain
 * style and short spacing, and a contents page printed in the text by its lines being too close together.
 *
 * 冻结：不打开文件、不碰界面；只保留候选标题，不保留正文。
 * Frozen: opens no files and touches no UI; keeps candidate titles only, never the text.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "html_text.h"

typedef struct toc_detect toc_detect_t;
/// 新建，内存不足返回 NULL；用完 toc_detect_free。/ Create, NULL when out of memory; release with toc_detect_free.
toc_detect_t* toc_detect_new(void);
void toc_detect_free(toc_detect_t* d);
/// 按顺序喂进一章；text 只借用。内存不足返回 false。/ Feed the next chapter; text is borrowed. false when out of memory.
bool toc_detect_chapter(toc_detect_t* d, uint32_t chapter, const html_text_t* text);
/// 全部喂完后判断，返回认出的章数，不足 3 章返回 0。/ Decide once everything is fed; returns the chapters found, 0 for
/// fewer than 3.
size_t toc_detect_finish(toc_detect_t* d);
/// 第 i 个结果，按正文顺序；title 归 d 所有。/ Result i in text order; title belongs to d.
void toc_detect_get(const toc_detect_t* d, size_t i, uint32_t* chapter, uint32_t* offset, const char** title);
