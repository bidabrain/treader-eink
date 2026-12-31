/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：番茄小说（只编进番茄版）。经 Tomato-Novel-Downloader 原版服务器搜索、下载 TXT、检查更新，书城读
 * FanqieRankTracker 的榜单。登录番茄账号后可以看账号书架、和番茄 App 同步读到第几章。fanqie_store.c 管卡上的数据和
 * 解析，fanqie_sync.c 管账号和同步的数据（都不联网，主机上可测），fanqie_net.c 和 fanqie_account.c 是后台任务，页面是
 * main/apps/app_fanqie.c。
 *
 * English: Fanqie novels (built into the Fanqie edition only). Searches, downloads TXT and checks updates through an
 * unmodified Tomato-Novel-Downloader server; the store reads FanqieRankTracker's rank lists. With a Fanqie account it shows
 * the account's shelf and syncs the current chapter with the Fanqie app. fanqie_store.c owns the data on the card and the
 * parsing, fanqie_sync.c the account and sync data (neither does networking; both are host-testable), fanqie_net.c and
 * fanqie_account.c are the background job, and the page is main/apps/app_fanqie.c.
 *
 * 冻结：只在用户点了以后才联网；书写进 books/，其余只写 .treader/fanqie/（重置会清）；服务器地址和密码只以加密文件
 * 存在 treader/fanqie/，默认服务器的密码绝不发给用户自己填的地址，也不显示、不写日志。番茄账号的 Cookie 同样只以加密
 * 文件存在 treader/fanqie/，只发给 fanqienovel.com，不写日志；没登录时不发任何账号或进度请求。
 * Frozen: goes online only on a tap; books go to books/ and everything else to .treader/fanqie/ (cleared by a reset); the
 * server address and password exist only as an encrypted file in treader/fanqie/; the default server's password is never
 * sent to an address the user entered, nor shown or logged. The Fanqie account's cookies likewise exist only as an
 * encrypted file in treader/fanqie/, go to fanqienovel.com alone and are never logged; without a login no account or
 * progress request is made.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifndef FQ_CARD
#define FQ_CARD "/sdcard"
#endif
#define FQ_BOOKS_DIR FQ_CARD "/books"
#define FQ_DIR FQ_CARD "/.treader/fanqie"
#define FQ_SHELF_PATH FQ_DIR "/shelf.json"
/// 下载过的书的封面：covers/<books 里的文件名>.img。/ Covers of downloaded books: covers/<file name in books>.img.
#define FQ_COVER_DIR FQ_DIR "/covers"
#define FQ_NEW_PATH FQ_DIR "/new.txt"     ///< 刚取回、还没换上的书 / A book just fetched, not yet put in place
#define FQ_STORE_DIR FQ_DIR "/store"
#define FQ_INDEX_PATH FQ_STORE_DIR "/index.json"

#define FQ_ID_LEN 24
#define FQ_TITLE_LEN 96
#define FQ_AUTHOR_LEN 48
#define FQ_FILE_LEN (FQ_TITLE_LEN + 12)
#define FQ_COVER_LEN 400
#define FQ_URL_LEN 160
#define FQ_PASS_LEN 64
#define FQ_BOOK_MAX 20    ///< 一次搜索、一个分类最多几本 / Most books per search or category
#define FQ_CAT_MAX 48
#define FQ_SHELF_MAX 64

/// 一本搜到的或榜单上的书。/ A book from a search or a rank list.
typedef struct {
    char id[FQ_ID_LEN];
    char title[FQ_TITLE_LEN];
    char author[FQ_AUTHOR_LEN];
    char category[32];
    char reads[16];             ///< 在读人数，如“25.4万”，只有榜单给 / Readers such as "25.4万", rank lists only
    uint16_t chapters;          ///< 0 是不知道 / 0 when unknown
    uint32_t words;
    bool finished;              ///< 已完结 / Completed
    char intro[900];            ///< 按字符边界截断 / Cut on a character boundary
    char cover[FQ_COVER_LEN];   ///< 太长就留空 / Empty when too long
} fq_book_t;

/// 下载过的一本书。/ A downloaded book.
typedef struct {
    char id[FQ_ID_LEN];
    char title[FQ_TITLE_LEN];
    char author[FQ_AUTHOR_LEN];
    char file[FQ_FILE_LEN];     ///< books/ 里的文件名 / File name in books/
    uint16_t chapters;          ///< 本机这份的章节数 / Chapters in the local copy
    uint16_t remote;            ///< 上次检查到的章节数 / Chapters at the last check
    int missing;                ///< 本机这份里下载器没抓到正文的章节数，-1 是还没数过 / Chapters in the local copy whose text the
                                ///< downloader failed to fetch; -1 when not counted yet
} fq_shelf_t;

static inline int fq_pending(const fq_shelf_t* b) { return b->remote > b->chapters ? b->remote - b->chapters : 0; }
/// 有新章节，或者有没下到的章节，要再下一次。/ New chapters, or ones that were not fetched: worth downloading again.
static inline bool fq_wants(const fq_shelf_t* b) { return fq_pending(b) > 0 || b->missing > 0; }

#define FQ_COOKIE_LEN 1800   ///< 再长请求头放不下 / Longer would not fit the request header
#define FQ_CLOUD_MAX 1000

/// 登录的番茄账号。用完 fq_wipe。/ The signed-in Fanqie account. fq_wipe it after use.
typedef struct {
    char cookie[FQ_COOKIE_LEN];   ///< 空是没登录 / Empty when signed out
    char id[FQ_ID_LEN];
    char name[64];
    bool expired;                 ///< 登录过期了，要重新扫码 / The login expired and needs a new scan
} fq_account_t;

/// 账号书架上的一本小说。/ A novel on the account's shelf.
typedef struct {
    char id[FQ_ID_LEN];
    char title[FQ_TITLE_LEN];
    char author[FQ_AUTHOR_LEN];
    uint16_t chapters;
} fq_cloud_t;

/// 同步时要用户选的一本：本机和手机读到的章节不同。/ A book the user must decide on: this device and the phone are at
/// different chapters.
typedef struct {
    char id[FQ_ID_LEN];
    char title[FQ_TITLE_LEN];
    char file[FQ_FILE_LEN];
    char here[72], there[72];        ///< 两边的章节标题，空是没有 / Chapter titles on each side, empty for none
    uint32_t here_time, there_time;  ///< 读的时间，0 是不知道 / When read, 0 when unknown
    uint64_t here_item, there_item;
    int here_index, total;           ///< 上传要用 / Needed for uploading
    uint32_t file_size;              ///< 跳过去要写的进度 / The progress to write when jumping
    uint16_t chapter;
    uint32_t byte_off;
    uint8_t pct;
    bool phone;                      ///< 选手机的 / The phone's side is chosen
} fq_diff_t;

/// 书城的一个分类。/ A store category.
typedef struct {
    char name[32];
    char url[200];              ///< 榜单站里的相对地址 / Address relative to the rank site
    bool male;                  ///< 男频 / Male channel
} fq_cat_t;

/// 服务器设置；读出来的是用户填的，空表示用默认。/ Server settings; as entered by the user, empty meaning the default.
typedef struct {
    char url[FQ_URL_LEN];
    char pass[FQ_PASS_LEN];
    char store[FQ_URL_LEN];
} fq_server_t;

/* ---- 数据和解析 / Data and parsing (fanqie_store.c) ---- */

/// 按 UTF-8 字符边界截断复制。/ Copy, cut on a UTF-8 character boundary.
void fq_copy(char* out, size_t cap, const char* in);
void fq_escape(const char* in, char* out, size_t cap, bool keep_slash);
/// 整理地址：去空白和末尾斜杠，没写协议的补 https://；榜单地址是 .../api/... 时截到站点根。放不下或不像地址返回
/// false。空串合法。/ Tidy an address: trim spaces and trailing slashes, add https:// when no scheme is given; a rank
/// address of the .../api/... form is cut to the site root. False when it does not fit or look like an address; empty
/// is fine.
bool fq_url_tidy(char* url, size_t cap, bool store);
/// 设置和三行文本互换（加密由页面做）。/ Settings to and from three lines of text (the page encrypts).
size_t fq_server_encode(const fq_server_t* s, char* out, size_t cap);
bool fq_server_decode(const char* text, size_t len, fq_server_t* out);
/// 固件里有没有默认下载器。/ Whether the firmware carries a default downloader.
bool fq_has_default(void);
/// 实际要用的地址：下载器地址空着时地址和密码一起换成默认的，填了就只用填的。没有可用的下载器返回 false（书城地址
/// 仍会填好）。用完 fq_wipe。/ The addresses to use: with no downloader address both address and password become the
/// default; with one, only what was entered. False with no usable downloader (the store address is still set). fq_wipe
/// it after use.
bool fq_server_resolve(const fq_server_t* in, fq_server_t* out);
void fq_wipe(void* p, size_t n);

/// 解析搜索结果，返回本数，格式不对返回 -1。/ Parse search results; the count, or -1 when malformed.
int fq_parse_search(const char* json, size_t len, fq_book_t* out, int max);
/// 从更新扫描的结果更新 remote，found 标出扫到的。/ Take remote counts from an update scan, marking the books found.
void fq_parse_updates(const char* json, size_t len, fq_shelf_t* shelf, int n, uint8_t* found);
bool fq_json_running(const char* json, size_t len);
typedef struct {
    int id;                     ///< -1 是没有 / -1 when absent
    char state[12];
    char title[FQ_TITLE_LEN];
    int chapters;
    bool need_format, need_name;
} fq_job_t;
/// 建任务的回应，或者 /api/jobs?id= 的第一项。/ A job creation reply, or the first item of /api/jobs?id=.
bool fq_parse_job(const char* json, size_t len, fq_job_t* out);
/// 在 library 结果里找书名对应的 TXT（文件名正好是书名的优先）；没有时 dir 写第一个目录。/ Find a title's TXT in a library
/// reply (an exact file name first); when there is none, dir gets the first folder.
bool fq_parse_library(const char* json, size_t len, const char* title, char* rel, size_t rel_cap, char* dir, size_t dir_cap);

/// 读书架；卡上已经没有的书从结果里去掉，连同它的封面（books/ 在才判断）。返回本数。只在没有番茄任务在跑时调。
/// Read the shelf; books no longer on the card are left out and their covers removed (only judged when books/ exists).
/// Returns the count. Only call with no Fanqie job running.
int fq_shelf_load(fq_shelf_t* out, int max);
bool fq_shelf_save(const fq_shelf_t* books, int n);
/// 数一本 TXT 里下载器没抓到的章节（正文只有一行“[本章下载失败]”），读不了返回 -1。/ Count the chapters of a TXT the
/// downloader failed to fetch (their text is the single line "[本章下载失败]"); -1 when it cannot be read.
int fq_count_missing(const char* path);
/// 给新书起文件名：书名去掉 FAT 不收的字符，重名就加书号尾数。/ Name a new book's file: the title without characters FAT
/// rejects, plus the id's last digits when taken.
void fq_file_name(const char* title, const char* id, char* out, size_t cap);
/// 下载过的书的封面路径（file 是 books/ 里的文件名）；放不下返回 false。/ A downloaded book's cover path (file is the
/// name in books/); false when it does not fit.
bool fq_cover_path(const char* file, char* out, size_t cap);

/// 读缓存的分类，没有返回 -1。/ Read cached categories; -1 without a cache.
int fq_index_load(fq_cat_t* out, int max, char* date, size_t date_cap);
/// 读缓存的榜单，没有返回 -1。/ Read a cached rank list; -1 without a cache.
int fq_rank_load(const fq_cat_t* cat, fq_book_t* out, int max);
void fq_rank_path(const fq_cat_t* cat, char* out, size_t cap);
/// 榜单换了日期：删掉各分类的旧榜单。/ The rank date changed: delete the old category lists.
void fq_rank_drop(void);
/// 书城第 i 个可用的站点根：0 是设置的地址，其后是 jsDelivr 镜像（只有 github.io 的地址有）；没有了返回 false。
/// The i-th usable store root: 0 is the configured address, then jsDelivr mirrors (github.io addresses only); false past
/// the end.
bool fq_store_base(const char* store, int i, char* out, size_t cap);
/// 番茄图床的不带签名 300×400 JPEG 地址；不是番茄图床返回 false，受限的图（没有这种地址）out 留空。
/// The unsigned 300x400 JPEG address on Fanqie's image host; false for other hosts, and out stays empty for restricted
/// images, which have none.
bool fq_cover_jpeg(const char* url, char* out, size_t cap);

/* ---- 后台任务 / Background job (fanqie_net.c) ---- */

typedef enum {
    FQ_SEARCH,        ///< 搜 text / Search for text
    FQ_DOWNLOAD,      ///< 下载 book（已有就更新）/ Download book (an update when present)
    FQ_CHECK,         ///< 检查所有书的更新，没下全的书当场重下 / Check every book for updates, fetching incomplete ones again
    FQ_UPDATE,        ///< 下载有新章节或没下全的书；text 非空只下这个书号 / Download books with new or missing chapters, or just the id in text
    FQ_RANK,          ///< 取分类列表；cat 非空取这个分类 / Fetch the categories, or the given category
    // 以下要番茄账号（FQ_LOGIN 除外），不用下载器。/ The rest need a Fanqie account (except FQ_LOGIN) but no downloader.
    FQ_LOGIN,         ///< 扫码登录 / Sign in by QR code
    FQ_LOGOUT,        ///< 通知番茄退出这次登录 / Tell Fanqie to end this login
    FQ_CLOUD,         ///< 刷新账号书架 / Refresh the account shelf
    FQ_ADD,           ///< 把 text 这个书号加进账号书架 / Add the id in text to the account shelf
    FQ_SYNC,          ///< 同步进度 / Sync progress
    FQ_RESOLVE,       ///< 按 diffs 里选好的上传和记下 / Upload and record the choices in diffs
} fq_op_t;

typedef struct {
    fq_op_t op;
    const fq_server_t* server;   ///< 用户填的设置 / Settings as entered
    const char* text;
    const fq_book_t* book;
    const fq_cat_t* cat;
    const fq_account_t* account; ///< 登录的账号，没登录是 NULL / The signed-in account, NULL without one
    const fq_diff_t* diffs;      ///< FQ_RESOLVE：选好的书 / FQ_RESOLVE: the decided books
    int diff_n;
} fq_req_t;

/// 启动任务，请求内容会复制一份。状态看 tr_net_get_status。没有可用的下载器是 ESP_ERR_NOT_SUPPORTED，后台忙是
/// ESP_ERR_INVALID_STATE。/ Start a job; the request is copied. Follow it with tr_net_get_status. With no usable downloader
/// ESP_ERR_NOT_SUPPORTED; while the background is busy ESP_ERR_INVALID_STATE.
esp_err_t fq_start(const fq_req_t* req);
/// 登录二维码：内容写进 url，返回序号（换一张就加一），还没有是 0；left 是还剩几秒，scanned 是已扫码等确认。
/// The login QR: its text goes to url; returns a number that grows with each new code, 0 before the first. left gets the
/// seconds remaining and scanned whether it was scanned and awaits confirmation.
unsigned fq_login_qr(char* url, size_t cap, int* left, bool* scanned);
/// 马上换一张二维码。/ Replace the QR code now.
void fq_login_renew(void);
/// 任务里账号变了（登录了、换了 Cookie、过期了）就取走新的，返回 false 是没变。任务结束后调。/ Take the account when the job
/// changed it (signed in, new cookies, expired); false when unchanged. Call after the job ended.
bool fq_take_account(fq_account_t* out);
/// 取走同步后要用户选的书（调用方 heap_caps_free），返回本数。任务结束后调。/ Take the books to decide on after a sync (caller
/// heap_caps_frees); returns the count. Call after the job ended.
int fq_take_diffs(fq_diff_t** out);

/// 把选了手机的那些（diffs 里 phone 为真）写成本机进度并记下，不联网。没读过的书字号用 px。返回改了几本，写卡出错 -1。
/// Turn the books whose phone side was chosen (phone set in diffs) into this device's progress and record it, offline. An
/// unread book gets text size px. The number changed, or -1 on a card error.
int fq_apply_phone(const fq_account_t* account, const fq_diff_t* diffs, int n, int px);

/* ---- 账号数据（fanqie_sync.c）/ Account data (fanqie_sync.c) ---- */

/// 读账号书架缓存，用完 heap_caps_free；没有返回 -1。/ Read the cached account shelf, heap_caps_free it; -1 without one.
int fq_cloud_load(fq_cloud_t** out);
/// 退出登录：删掉账号书架、同步记录和阅读时间。本地的书不动。/ Sign-out: delete the account shelf, sync records and
/// reading times. Local books stay.
void fq_account_forget(void);
/// 阅读页存进度时调：记住这本什么时候读的；没登录过、不是 books/ 里的 TXT 都不管。/ Called when the reader saves progress:
/// remember when the book was read; ignored without a login or for anything but a TXT in books/.
void fq_time_mark(const char* path, uint32_t now);
/// 把记着的阅读时间写进卡（离开阅读、锁屏时）。/ Write remembered reading times to the card (leaving the reader, locking).
void fq_time_flush(void);

/// 批量更新时正在下的是哪本、第几本、一共几本；还没开始返回 false。/ While updating several books: the title being
/// fetched, which one it is and how many there are; false before the first.
bool fq_updating(char* title, size_t cap, int* at, int* total);
/// 取走搜索结果（调用方 heap_caps_free），返回本数，没有是 -1。任务结束后调。/ Take the search results (caller
/// heap_caps_frees); the count, or -1 when there are none. Call after the job ended.
int fq_take_hits(fq_book_t** out);
