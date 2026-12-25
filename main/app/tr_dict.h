/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：查词弹框：长按一个词后从屏幕下方（词在下半页时从上方）出来的面板，以及字典文件夹、方向的公用判断。
 * English: The lookup popup: the panel that appears at the bottom of the screen after a long press (at the top when the
 * word is in the lower half), plus shared decisions about the dictionary folder and directions.
 *
 * 冻结：只在主循环任务里用；弹框开着时借用正文指针，正文释放前必须先 tr_dict_close。
 * Frozen: main loop task only; the popup borrows the book text, so call tr_dict_close before that text is freed.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "dict.h"
#include "epdiy.h"

/// 卡上没有 dict 文件夹就建一个；建不了返回 false。/ Create the card's dict folder when missing; false when it cannot be.
bool tr_dict_make_folder(void);
/// 换过卡就重新扫描（force 时总是扫描），返回字典数。/ Rescan after a card change (always with force); returns the count.
int tr_dict_sync(bool force);
/// 这种语言的书实际译成什么：没选过时按卡上有的字典和界面语言定；不查返回 NONE。
/// What a book language really translates to: without a choice, decided by the card's dictionaries and the UI language;
/// NONE for no lookup.
dict_lang_t tr_dict_target(dict_lang_t from);
/// 方向的名字，例如“英译中”“英英”。/ A direction's name, such as "English to Chinese".
const char* tr_dict_direction(dict_lang_t from, dict_lang_t to);

typedef enum {
    TR_DICT_IGNORE,    ///< 没点中什么 / Nothing hit
    TR_DICT_REDRAW,    ///< 内容变了，重画 / Contents changed; redraw
    TR_DICT_CLOSE,     ///< 收起 / Close
    TR_DICT_TOC,       ///< 收起并打开目录 / Close and open the contents
    TR_DICT_SETTINGS,  ///< 收起并去字典设置 / Close and go to the dictionary settings
} tr_dict_action_t;

/// 查 off 处的词并打开弹框；这种语言设成不查、或者那里不是字时返回 false（调用方照旧打开目录）。
/// Look up the word at off and open the popup; false when that language is set to no lookup or no word is there (the
/// caller opens the contents as before).
bool tr_dict_open(const char* text, size_t len, size_t off);
bool tr_dict_is_open(void);
/// 正在查的一段，给正文画标记。/ The range being looked up, for marking the page.
void tr_dict_range(size_t* start, size_t* end);
/// 面板放在上方（词在下半页时）。/ Put the panel at the top (when the word is in the lower half).
void tr_dict_place(bool top);
void tr_dict_draw(uint8_t* fb);
tr_dict_action_t tr_dict_touch(int x, int y);
/// 翻弹框里的页；翻不动返回 false。/ Turn the popup's page; false when it cannot move.
bool tr_dict_turn(int dir);
/// 建索引往前走一段；要重画时返回 true。/ Move indexing on; true when a redraw is due.
bool tr_dict_tick(void);
/// 收起弹框，还掉查词用的内存和文件。/ Close the popup and return its memory and files.
void tr_dict_close(void);
/// 再把字典列表也放掉（离开书库、拔卡时）。/ Also drop the dictionary list (leaving the library, card removed).
void tr_dict_shutdown(void);
