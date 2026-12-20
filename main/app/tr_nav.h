/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 标签页之间的跳转，以及从别的页面直接打开一本书。
 * Switching between tab pages, and opening a book directly from another page.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "app.h"
#include "tr_ui.h"

/// 功能对应的页面。/ Page for a feature.
const app_desc_t* tr_nav_tab_app(int tab);
/// 页面属于哪个功能，不是功能页返回 -1。/ Which feature a page belongs to, or -1 for other pages.
int tr_nav_app_tab(const app_desc_t* app);
/// KEY3 和把手的去处：功能页的下一个功能（设置之后回阅读首页），别的页面回阅读首页。/ Where KEY3 and the handle
/// go: the next feature after a feature page (back to the reading home after settings), the reading home from any
/// other page.
const app_desc_t* tr_nav_next_app(const app_desc_t* from);
/// 处理标签栏点击；点中别的标签就请求切页。返回是否点在标签栏上。
/// Handle a tab-bar tap; request a switch for another tab. Returns whether the tap hit the bar.
bool tr_nav_touch(app_ctx_t* ctx, uint16_t x, uint16_t y, tr_tab_t self);
/// 打开一本书：书库页扫描完后直接进入阅读。/ Open a book: the library opens it as soon as its scan finishes.
void tr_nav_open_book(app_ctx_t* ctx, const char* path);

/// 打开一话漫画：漫画页扫描完后直接进入阅读。/ Open a comic episode: the comics page opens it once its scan finishes.
void tr_nav_open_comic(app_ctx_t* ctx, const char* path);
/// 由漫画页实现。/ Implemented by the comics page.
void app_comic_request_open(const char* path);
/// 由书库页实现。/ Implemented by the library page.
void app_book_request_open(const char* path);
/// 由设置页实现：下次进入设置时直接打开“传书”（Wi-Fi / USB）。/ Implemented by settings: open "Transfer" next time.
void app_tr_settings_request_transfer(void);
/// 这个路径是不是阅读器正开着的书（可跨任务调用）。/ Whether this path is the book open in the reader (any task).
bool app_book_path_is_open(const char* path);
