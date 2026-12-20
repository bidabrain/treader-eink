/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：联网和后台联网任务：用保存的 Wi-Fi 连网、SNTP 校时、局域网代理、在线升级的检查和下载。网络只在一次任务期间
 * 打开，做完稍留一会儿再断；阻塞的事都在后台任务里跑，页面只轮询状态。
 *
 * English: Networking and the background network job: joining saved Wi-Fi, SNTP time, the LAN proxy, and the online
 * upgrade's check and download. The network is up only for one job and dropped shortly after; blocking work runs on
 * the background task and pages poll the status.
 *
 * 冻结：不碰界面、书库和 NVS 以外的设置；同一时间只跑一个任务。
 * Frozen: no UI, no library, no settings beyond NVS; one job at a time.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 后台任务 / Background job ---- */

typedef enum {
    TR_NET_IDLE = 0,
    TR_NET_CONNECTING,   ///< 连 Wi-Fi / Joining Wi-Fi
    TR_NET_CHECKING,     ///< 检查升级、校时 / Checking for upgrades or syncing time
    TR_NET_DOWNLOADING,  ///< 下载升级包 / Downloading the upgrade package
    TR_NET_DONE,
    TR_NET_FAILED,
} tr_net_phase_t;

typedef struct {
    tr_net_phase_t phase;
    esp_err_t error;          ///< FAILED 时的原因 / Reason when FAILED
    char message[96];         ///< 给用户看的一句话（可能带失败原因）/ One-line user message (may carry the cause)
    int current;              ///< 进度（字节）/ Progress (bytes)
    int total;                ///< 总量（字节）/ Total (bytes)
    uint32_t revision;        ///< 每次变化加一 / Bumped on every change
} tr_net_status_t;

/// 后台任务是否在跑。/ Whether the job is running.
bool tr_net_busy(void);
void tr_net_get_status(tr_net_status_t* out);
/// 最近一次启动的任务序号（启动成功后马上读就是自己的）。/ Sequence number of the most recently started job (read right
/// after a successful start to get your own).
uint32_t tr_net_seq(void);
/// 请求取消；任务在下一个安全点退出。/ Request cancel; the job exits at its next safe point.
void tr_net_cancel(void);
/// 取消并等待任务结束，最多 timeout_ms，停了再断开任务后还留着的 Wi-Fi；锁屏前调用。返回是否已停。
/// Cancel and wait up to timeout_ms for the job to end, then drop any Wi-Fi lingering after it; call before a lock.
/// Returns whether it stopped.
bool tr_net_stop(int timeout_ms);


/// 只联网对一次时（不管“自动校时”开没开），结果看 tr_net_get_status。/ Go online just to sync the time once (regardless
/// of the auto-time switch); see tr_net_get_status.
esp_err_t tr_net_start_time(void);

/* ---- 在线升级 / Online upgrade ---- */

/// 下载的升级包放在这里。/ Downloaded upgrade packages go here.
#define TR_NET_OTA_DIR "/sdcard/update"
/// 在线升级包文件名的结尾。2.0 起一个固件带三种界面语言，只有这一种包。/ The online package name's ending. From 2.0
/// one firmware carries all three UI languages, so there is only this one package.
#define TR_NET_OTA_SUFFIX "-upgrade.bin"
#define TR_NET_STR_(x) #x
#define TR_NET_STR(x) TR_NET_STR_(x)
/// 在线升级包文件名的开头：小纸 Pico 是 treader-，别的板子带上 board.cmake 的 BOARD_OTA_TAG（Metalio 是
/// treader-metalio-）；版本号一律以数字开头，所以 treader- 不会认成别的板子的包。/ The online package name's start:
/// treader- on Read Pico, with board.cmake's BOARD_OTA_TAG on other boards (treader-metalio- on Metalio); versions always
/// start with a digit, so treader- never takes another board's package.
#ifdef BOARD_OTA_TAG
#define TR_NET_OTA_PREFIX "treader-" TR_NET_STR(BOARD_OTA_TAG) "-"
#else
#define TR_NET_OTA_PREFIX "treader-"
#endif

/// GitHub 上 treader2-latest 发布里的升级包。/ The upgrade package in the treader2-latest GitHub release.
typedef struct {
    char version[24];      ///< 文件名里的版本号 / Version from the file name
    char name[64];         ///< <TR_NET_OTA_PREFIX><版本>-upgrade.bin
    char url[200];         ///< 下载地址（会跳转）/ Download URL (redirects)
    uint32_t size;         ///< 字节数 / Bytes
    uint8_t sha256[32];
    bool has_sha256;       ///< GitHub 给了摘要 / GitHub supplied a digest
} tr_net_ota_info_t;

/// 联网读 treader2-latest 的升级包信息；结束后用 tr_net_ota_info 取结果。
/// Fetch the treader2-latest package info; read it with tr_net_ota_info when the job ends.
esp_err_t tr_net_start_ota_check(void);
/// 最近一次成功检查的结果；还没有返回 false。/ The last successful check; false if none yet.
bool tr_net_ota_info(tr_net_ota_info_t* out);
/// 把升级包下载到 TR_NET_OTA_DIR/<name>：先写 <name>.part，已有就断点续传；大小和 SHA-256 都对上才改名成正式文件，
/// 校验不对就删掉。进度在状态的 current / total（字节）。
/// Download the package to TR_NET_OTA_DIR/<name>: write <name>.part, resuming one that exists; only a matching size and
/// SHA-256 rename it into place, and a mismatch deletes it. Progress is the status current / total (bytes).
esp_err_t tr_net_start_ota_download(const tr_net_ota_info_t* info);

/* ---- 书源 / Book sources ---- */

/// 书源地址最长多少字节（含结尾 0）。/ Longest book-source URL in bytes, NUL included.
#define TR_NET_URL_MAX 512

/// 后台 GET 一个地址（OPDS 目录、搜索描述）到内存，最多 max 字节，跟随跳转；user 非空时用 HTTP Basic 认证。结束后用
/// tr_net_take_fetch 取结果。401/403 时状态的 error 是 ESP_ERR_NOT_ALLOWED。
/// GET an address (an OPDS catalog or search description) into memory in the background, at most max bytes,
/// following redirects; a non-empty user adds HTTP Basic authentication. Take the result with tr_net_take_fetch when
/// the job ends. On 401/403 the status error is ESP_ERR_NOT_ALLOWED.
esp_err_t tr_net_start_fetch(const char* url, const char* user, const char* pass, size_t max);
/// 取走最近一次 fetch 的结果（PSRAM，调用方 heap_caps_free，末尾有 0）；final 写跳转后的地址，用来解析相对链接。
/// 没有结果返回 false。
/// Take the last fetch result (PSRAM, caller heap_caps_frees, NUL-terminated); final gets the address after
/// redirects, for resolving relative links. False when there is none.
bool tr_net_take_fetch(uint8_t** data, size_t* len, char* final, size_t cap);
/// 后台把一个地址下载成文件 path（先写 path.part，完整了才改名），最多 max 字节；进度在状态的 current / total。
/// Download an address into the file path in the background (path.part first, renamed when complete), at most max
/// bytes; progress is the status current / total.
esp_err_t tr_net_start_save(const char* url, const char* user, const char* pass, const char* path, size_t max);

/* ---- 局域网代理 / LAN proxy ---- */

typedef enum {
    TR_NET_PROXY_SOCKS5 = 0,   ///< SOCKS5，域名交给代理解析 / SOCKS5, names resolved by the proxy
    TR_NET_PROXY_HTTP = 1,     ///< HTTP CONNECT 隧道 / HTTP CONNECT tunnel
} tr_net_proxy_type_t;

typedef struct {
    bool on;            ///< 开关 / Enabled
    uint8_t type;       ///< tr_net_proxy_type_t
    uint16_t port;      ///< 代理端口 / Proxy port
    char host[64];      ///< 代理地址（IPv4 或主机名）/ Proxy address (IPv4 or host name)
    char user[40];      ///< 用户名，空表示不认证 / User name; empty means no authentication
    char pass[64];      ///< 密码 / Password
} tr_net_proxy_t;

/// 读代理设置（NVS 命名空间 proxy）；没设过就是关。/ Read the proxy settings (NVS namespace proxy); off when never set.
esp_err_t tr_net_proxy_load(tr_net_proxy_t* out);
/// 保存并立即生效，对之后新建的连接有效。/ Save and apply at once, for connections opened afterwards.
esp_err_t tr_net_proxy_save(const tr_net_proxy_t* cfg);
/// 把“192.168.1.5:7890”或带 socks5:// / http:// 头的文字解析进 cfg 的 host、port、type；格式不对返回 false。
/// Parse "192.168.1.5:7890", optionally with a socks5:// or http:// prefix, into host, port and type; false if malformed.
bool tr_net_proxy_parse(const char* text, tr_net_proxy_t* cfg);

/* ---- Wi-Fi 与时间 / Wi-Fi and time ---- */

/// 联网时要不要顺便用 SNTP 对时（主程序按“自动校时”设置调用，默认要）。/ Whether going online also syncs time over SNTP
/// (the app sets this from its "auto time" switch; on by default).
void tr_net_set_sntp(bool on);
/// 后台任务做完后还留着的 Wi-Fi 立即断开；有任务正在跑时不动。传书页开热点或连网前调用。
/// Drop Wi-Fi still lingering after a background job right away; leaves a running job alone. Called before the
/// transfer page starts its own Wi-Fi.
void tr_net_idle_off(void);
/// 系统时间是否已经对过（联网时用 SNTP 对时）。/ Whether system time has been set (SNTP while online).
bool tr_net_time_valid(void);
/// 上次取走之后是否又用 SNTP 对过时（取走即清零）。主程序据此把时间写进 PMU 的 RTC。
/// Whether SNTP set the time since the last call (cleared on read); the app then writes it to the PMU RTC.
bool tr_net_take_time_synced(void);
/// 最近一次 SNTP 对时把系统时间往前（正）或往后（负）挪了多少毫秒；对时前时间无效时为 INT32_MIN。
/// How many milliseconds the last SNTP sync moved the clock forward (positive) or back; INT32_MIN when the time was
/// invalid before.
int32_t tr_net_last_time_fix_ms(void);
/// 用当前的 Wi-Fi（临时网络优先）试连一次，不换别的保存网络，连上就断开；会阻塞到连上或超时。后台在跑任务或传书
/// 占着 Wi-Fi 时直接失败。msg 写结果（连上了，或者连不上的原因）。
/// Try the current Wi-Fi (temporary first) once without switching to other saved networks, then disconnect; blocks
/// until connected or timed out. Fails at once while a background job runs or transfer holds Wi-Fi. msg gets the
/// outcome (connected, or why not).
esp_err_t tr_net_test(int timeout_ms, char* msg, size_t cap);
/// 试连失败的原因。/ Why a connection attempt failed.
typedef enum {
    TR_NET_FAIL_NONE = 0,  ///< 连上了 / Connected
    TR_NET_FAIL_AUTH,      ///< 密码不对 / Wrong password
    TR_NET_FAIL_NO_AP,     ///< 找不到网络 / Network not found
    TR_NET_FAIL_OTHER,     ///< 其他（超时、拿不到 IP 等）/ Anything else (timeout, no IP, ...)
} tr_net_fail_t;
/// 用给定的网络试连一次，连上就断开，不读也不写保存的网络；会阻塞到连上或超时。后台在跑任务或传书占着 Wi-Fi 时直接
/// 失败。设置里 Wi-Fi 页“先连后存”用。
/// Try the given network once and disconnect, reading and writing no saved network; blocks until connected or timed
/// out. Fails at once while a background job runs or transfer holds Wi-Fi. Used by the Settings Wi-Fi page to connect
/// before saving.
esp_err_t tr_net_try(const char* ssid, const char* pass, int timeout_ms, tr_net_fail_t* why);
/// 一个候选网络。/ One candidate network.
typedef struct {
    char ssid[33];
    char password[65];
} tr_net_wifi_cred_t;
/// 多网络回调，由主程序注册（保存的网络列表在主程序里）。都在联网的后台任务里调用，可以阻塞几秒。
/// Multi-network hooks registered by the app, which owns the saved list. Both run on the networking task and may block
/// for a few seconds.
typedef struct {
    /// 当前网络连不上时调用：扫描后给出最多 max 个保存过、在范围内的别的网络，先试的在前，返回个数。failed 是没连上的
    /// 网络名（没有当前网络时为空串）。
    /// Called when the current network fails: scan and return up to max other saved networks in range, first to try
    /// first; returns the count. failed names the network that failed (empty with no current network).
    int (*candidates)(const char* failed, tr_net_wifi_cred_t* out, int max);
    /// 连上一个保存的网络后调用；fallback 为真表示是候选网络（应记成当前网络）。临时网络不调。
    /// Called after joining a saved network; fallback means a candidate (to be made the current one). Not called for
    /// the temporary network.
    void (*joined)(const char* ssid, const char* password, bool fallback);
} tr_net_wifi_hooks_t;
/// 注册多网络回调；hooks 须一直有效。/ Register the multi-network hooks; hooks must stay valid.
void tr_net_set_wifi_hooks(const tr_net_wifi_hooks_t* hooks);

#ifdef __cplusplus
}
#endif
