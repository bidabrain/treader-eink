/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：离线查词：扫描 TF 卡 dict/ 里的 StarDict 字典，建小索引，从正文里取词，查出整理好的释义。不画界面、不读设置。
 *
 * English: Offline word lookup: scan the StarDict dictionaries in the TF card's dict/, build small indexes, pick the
 * word out of the book text and return a cleaned definition. No UI and no settings here.
 *
 * 冻结：只认 StarDict 解开后的文件（.ifo .idx .dict / .dict.dz .syn），不解压缩包，不改字典原文件；只在主循环任务里用。
 * Frozen: only unpacked StarDict files (.ifo .idx .dict / .dict.dz .syn); never unpack archives or change the
 * dictionary files; main loop task only.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

/// 语言；数值写在索引文件里，不能改。/ Languages; the values are stored in index files and must not change.
typedef enum { DICT_LANG_NONE, DICT_LANG_EN, DICT_LANG_ZH, DICT_LANG_KO } dict_lang_t;

typedef enum {
    DICT_READY,       ///< 可以查 / Usable
    DICT_NEED_INDEX,  ///< 还没建索引 / Not indexed yet
    DICT_BAD,         ///< 文件不全或格式不支持 / Incomplete or unsupported files
    DICT_NO_WRITE,    ///< 索引写不进卡 / The index could not be written to the card
} dict_state_t;

typedef struct {
    char path[256];         ///< 不带扩展名的完整路径 / Full path without the extension
    char name[64];          ///< 字典名（bookname）/ Dictionary name (bookname)
    char types[8];          ///< sametypesequence
    dict_state_t state;
    dict_lang_t from, to;   ///< 方向，建好索引才知道 / Direction, known once indexed
    bool preferred;         ///< 同方向里优先用它 / Used first within its direction
} dict_info_t;

/// 正文样式标记，夹在释义文字里。/ Style marks inside definition text.
#define DICT_MARK_BOLD '\x01'
#define DICT_MARK_GRAY '\x02'
#define DICT_MARK_PLAIN '\x03'
/// 行首标记：这一行是发音；这一行是另一个词条的词头。/ Line-start marks: a pronunciation; another entry's headword.
#define DICT_LINE_PRON '\x04'
#define DICT_LINE_HEAD '\x05'

typedef struct {
    size_t start, end;   ///< 查的是正文里哪一段 / The byte range of the book text looked up
    char word[128];      ///< 查到的词头；没查到时是查的词 / The headword found, or the word looked up when missing
    char source[64];     ///< 出自哪本字典 / The dictionary it came from
    char* text;          ///< 释义，换行分段，夹样式标记；下次查词或 dict_release 之前有效 / Definition with newlines and marks; valid until the next lookup or dict_release
    size_t len;
} dict_result_t;

#define DICT_MAX 16

/// 换掉字典文件夹（测试用），默认 /sdcard/dict。/ Change the dictionary folder (tests); /sdcard/dict by default.
void dict_set_root(const char* dir);
/// 重新扫描，返回字典数。/ Scan again and return how many dictionaries there are.
int dict_scan(void);
int dict_count(void);
const dict_info_t* dict_item(int i);
/// 建索引走一小步（读一块文件）；都建好了返回 true。done / total 是当前这本的进度，可为 NULL。
/// One small indexing step (one file block); true when nothing is left. done / total report the current dictionary and
/// may be NULL.
bool dict_index_step(uint32_t* done, uint32_t* total);
/// 正在建索引的那本，没有时 -1。/ The dictionary being indexed, or -1.
int dict_index_current(void);
/// 改判断错的方向，写进卡上的索引。/ Correct a misjudged direction; stored in the index on the card.
esp_err_t dict_set_direction(int i, dict_lang_t from, dict_lang_t to);
/// 同方向里优先用这本，写进卡上的索引。/ Prefer this dictionary within its direction; stored in the index on the card.
esp_err_t dict_set_preferred(int i);
/// 这个方向先查哪一本，没有时 -1。/ The dictionary used first for a direction, or -1.
int dict_first(dict_lang_t from, dict_lang_t to);

/// 这个位置是哪种文字；标点、空白、数字返回 NONE。/ The script at an offset; NONE for punctuation, blanks and digits.
dict_lang_t dict_lang_at(const char* text, size_t len, size_t off);
/// 查这个位置上的词：英文、韩文取整个词并还原词形，中文从这个字往后取最长的词。没查到返回 ESP_ERR_NOT_FOUND，
/// start / end / word 仍然有值。/ Look up the word at an offset: the whole word with inflections undone for English and
/// Korean, the longest word starting at the character for Chinese. ESP_ERR_NOT_FOUND still fills start / end / word.
esp_err_t dict_lookup_at(dict_lang_t from, dict_lang_t to, const char* text, size_t len, size_t off, dict_result_t* out);
/// 只查给定的一段（读者自己加长、缩短过）。/ Look up exactly the given range (the reader changed the selection).
esp_err_t dict_lookup_span(dict_lang_t from, dict_lang_t to, const char* text, size_t len, size_t start, size_t end,
                           dict_result_t* out);
/// 加长或缩短一个词（英文）/ 一个字（中文、韩文）；不能再变时原样返回。/ Grow or shrink a range by a word (English) or a
/// character (Chinese, Korean); unchanged when it cannot move.
size_t dict_span_resize(const char* text, size_t len, size_t start, size_t end, int dir);
/// 清空结果（释义在引擎的工作区里，不用释放）。/ Clear a result (its text lives in the engine's work area).
void dict_result_clear(dict_result_t* r);
/// 关掉打开着的字典文件和建到一半的索引，放掉内存；字典列表也清掉。/ Close open dictionary files and any half-built
/// index, free memory and drop the list.
void dict_close(void);
/// 关文件、还掉工作区，留着列表。收起弹框时调用。/ Close files and return the work area but keep the list; called when
/// the popup closes.
void dict_release(void);
