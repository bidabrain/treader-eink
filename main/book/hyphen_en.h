/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：英文单词自动断词（Liang 算法，Knuth 的 TeX 模式表），只告诉哪里可以加连字符，不排版。
 * English: Automatic English hyphenation (Liang's algorithm with Knuth's TeX patterns); reports where a hyphen may go
 * and does no layout.
 *
 * 冻结：只认 ASCII 字母组成的词；词首至少留两个字母、词尾至少三个；不分配内存。
 * Frozen: only words of ASCII letters; at least two letters before a break and three after; no allocation.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/// 单词最长多少个字母，更长的不断。/ Longest word considered; longer words are not hyphenated.
#define HYPHEN_EN_WORD_MAX 48

/// word[0..len) 里能断的位置：breaks[i] 为真表示可以在第 i 个字母前断（加连字符）。返回能断的个数；不是纯 ASCII
/// 字母、太短或太长时返回 0。breaks 至少 len 个。
/// Break points in word[0..len): breaks[i] true means a hyphen may go before letter i. Returns the number of points;
/// 0 for words that are not all ASCII letters, too short or too long. breaks holds at least len entries.
size_t hyphen_en(const char* word, size_t len, bool* breaks);
