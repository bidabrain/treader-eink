/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：番茄账号和进度同步的数据部分：账号书架缓存、番茄目录和 TXT 的章节对应、上次同步到哪、本机什么时候读的，以及该
 * 上传、该问还是不动的规则。不联网，主机测试 tools/fanqie_sync_host_test.c；联网在 fanqie_account.c。
 *
 * English: The data side of the Fanqie account and progress sync: the account shelf cache, matching Fanqie's catalog to a
 * TXT, where the last sync left off, when a book was read here, and the rules for uploading, asking or doing nothing. No
 * networking; host test tools/fanqie_sync_host_test.c. Networking is in fanqie_account.c.
 *
 * 冻结：本地“我的番茄书”（shelf.json）的内容和格式不因账号改变，两个书架从不自动合并；对不上的章节不猜；没登录过就
 * 不写任何文件。
 * Frozen: the local shelf (shelf.json) keeps its content and format whatever the account does, and the two shelves are
 * never merged automatically; unmatched chapters are not guessed; nothing is written before a login.
 */
#pragma once

#include "fanqie.h"

#define FQ_CLOUD_PATH FQ_DIR "/cloud.bin"
#define FQ_SYNC_PATH FQ_DIR "/sync.bin"
#define FQ_TIMES_PATH FQ_DIR "/times.bin"
#define FQ_MAP_DIR FQ_DIR "/map"
#define FQ_CATALOG_PATH FQ_DIR "/catalog.json"

uint64_t fq_id(const char* id);

/* ---- 账号 / Account ---- */

/// 账号和文本互换（加密由页面做）；放不下返回 0。/ The account to and from text (the page encrypts it); 0 when it does not
/// fit.
size_t fq_account_encode(const fq_account_t* a, char* out, size_t cap);
bool fq_account_decode(const char* text, size_t len, fq_account_t* out);

/// 把一条 Set-Cookie 收进 Cookie 串：同名的换掉，清空或过期的删掉，放不下的不要。
/// Merge a Set-Cookie into the cookie string: replace the same name, drop cleared or expired ones, skip what does not fit.
void fq_cookie_put(char* jar, size_t cap, const char* set);
/// 取一个 Cookie 的值，没有返回 false。/ Get a cookie's value; false without it.
bool fq_cookie_get(const char* jar, const char* name, char* out, size_t cap);

/* ---- 服务器回应 / Server replies ---- */

typedef enum { FQ_R_OK, FQ_R_EXPIRED, FQ_R_LIMITED, FQ_R_BAD } fq_reply_t;
/// 回应的总状态：成功、登录过期、被限流、其他。/ A reply's overall state: fine, login expired, rate limited, other.
fq_reply_t fq_reply(const char* json, size_t len);

/// 一条云端进度。/ One cloud progress row.
typedef struct { uint64_t book, item; uint32_t time; } fq_row_t;

/// 书架里的小说（只有书号）。返回本数，格式不对 -1；out 用完 heap_caps_free。/ The novels on the shelf (ids only). The count,
/// or -1 when malformed; heap_caps_free out.
int fq_parse_cloud(const char* json, size_t len, fq_cloud_t** out);
/// 用详情填书名、作者、章数；是漫画的把书号清空。/ Fill titles, authors and chapter counts from the details; comics get their
/// id cleared.
bool fq_parse_details(const char* json, size_t len, fq_cloud_t* books, int n);
int fq_parse_rows(const char* json, size_t len, fq_row_t** out);
bool fq_parse_user(const char* json, size_t len, fq_account_t* a);
bool fq_parse_qr(const char* json, size_t len, char* token, size_t token_cap, char* url, size_t url_cap);
typedef enum { FQ_QR_WAIT, FQ_QR_SCANNED, FQ_QR_CONFIRMED, FQ_QR_EXPIRED, FQ_QR_ERROR } fq_qr_state_t;
fq_qr_state_t fq_parse_qr_state(const char* json, size_t len, char* redirect, size_t cap);

/* ---- 卡上的记录 / Records on the card ---- */

bool fq_cloud_save(const fq_cloud_t* books, int n);

/// 每本书上次两边一致时的章节。/ The chapter both sides agreed on at the last sync, per book.
typedef struct { uint64_t book, item; } fq_mark_t;
typedef struct { int n; fq_mark_t at[FQ_SHELF_MAX]; } fq_marks_t;
/// 换了账号就当没同步过。/ Another account's records count as none.
void fq_marks_load(uint64_t account, fq_marks_t* out);
bool fq_marks_save(uint64_t account, const fq_marks_t* m);
uint64_t fq_marks_get(const fq_marks_t* m, uint64_t book);
void fq_marks_set(fq_marks_t* m, uint64_t book, uint64_t item);
/// 登录成功后调：从此记阅读时间。/ Called after a login: reading times are recorded from now on.
void fq_times_enable(void);
/// 本机最后读这本的时间，不知道是 0。/ When the book was last read here, 0 when unknown.
uint32_t fq_time_get(const char* path);

/* ---- 章节对应 / Chapter matching ---- */

#define FQ_NO_OFFSET UINT32_MAX
typedef struct { uint64_t item; uint32_t offset; uint32_t pad; } fq_map_entry_t;
typedef struct { int n; uint32_t size; fq_map_entry_t* at; } fq_map_t;

/// 用存在卡上的目录回应（JSON 文件）给这本 TXT 建对应，写进 map/<书号>.bin。没有章节返回 ESP_FAIL，读写卡出错
/// ESP_ERR_INVALID_RESPONSE。
/// Match a TXT against a catalog reply saved on the card (a JSON file) and write map/<id>.bin. ESP_FAIL without chapters,
/// ESP_ERR_INVALID_RESPONSE on a card error.
esp_err_t fq_map_build(const char* id, const char* catalog, const char* txt);
/// 读对应；TXT 大小变了算没有。用完 fq_map_free。/ Load a match; a TXT of another size counts as none. fq_map_free it.
bool fq_map_load(const char* id, uint32_t txt_size, fq_map_t* out);
void fq_map_free(fq_map_t* m);
/// 文件里这个位置在第几章，第一章之前是 -1。/ The chapter at a file position; -1 before the first.
int fq_map_at(const fq_map_t* m, uint32_t pos);
/// 章节 ID 是第几章，目录里没有是 -1。/ A chapter id's index, -1 when not in the catalog.
int fq_map_find(const fq_map_t* m, uint64_t item);
/// 读 TXT 里从 offset 开始的一行（章节标题）。/ Read the TXT line at offset (a chapter title).
void fq_line_at(const char* txt, uint32_t offset, char* out, size_t cap);

/* ---- 规则 / Rules ---- */

typedef enum {
    FQ_DO_NOTHING,
    FQ_DO_RECORD,    ///< 两边已经一样，记下来 / Both sides agree already: record it
    FQ_DO_UPLOAD,    ///< 只有本机往后读了 / Only this device moved on
    FQ_DO_ASK,       ///< 让用户选 / Ask the user
    FQ_DO_MISSING,   ///< 手机读到的章节本机还没有 / The phone is at a chapter this copy lacks
} fq_do_t;

typedef struct {
    uint64_t local, cloud, mark;   ///< 章节 ID，0 是没有 / Chapter ids, 0 for none
    bool cloud_here;               ///< 云端那章在 TXT 里 / The cloud's chapter is in the TXT
    uint32_t local_time, cloud_time;
} fq_sides_t;

/// phone 写默认选哪边（只对 FQ_DO_ASK）。/ phone gets the default side (FQ_DO_ASK only).
fq_do_t fq_decide(const fq_sides_t* s, bool* phone);

/* ---- 联网（fanqie_account.c）/ Networking (fanqie_account.c) ---- */

typedef struct fq_acc_work fq_acc_work_t;
/// 任务用的账号环境；done 时交回改过的账号。/ A job's account context; changed account data is handed back on close.
fq_acc_work_t* fq_acc_open(const fq_account_t* account, const fq_diff_t* diffs, int n);
void fq_acc_close(fq_acc_work_t* a);
bool fq_acc_ready(const fq_acc_work_t* a);
void fq_acc_run(fq_acc_work_t* a, fq_op_t op, const char* book, const fq_shelf_t* shelf, int n);
/// 检查更新之后顺带同步，结果的话接到 msg 后面。/ Sync along with an update check, appending the outcome to msg.
void fq_acc_sync_after(fq_acc_work_t* a, const fq_shelf_t* shelf, int n, char* msg, size_t cap);
