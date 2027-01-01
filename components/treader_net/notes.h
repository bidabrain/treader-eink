/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 中文：从发布说明里取更新内容。/ English: Picks the changes out of the release notes.
 */
#pragma once
#include <stddef.h>

/// lang 是 "zh" 或 "en"；条目之间空一行，写进 out（总以零结尾），返回字节数，没有返回 0。/ lang is "zh" or "en"; entries are
/// separated by a blank line and written to out (always NUL-terminated). Returns the bytes, 0 for none.
size_t tr_net_notes_pick(const char* body, const char* lang, char* out, size_t cap);
