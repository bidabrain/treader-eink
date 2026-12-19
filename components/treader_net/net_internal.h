/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：组件内部接口：联网、HTTP、在线升级。只在 components/treader_net 内使用。
 *
 * English: Component-private interfaces for networking, HTTP and the online upgrade. Used only inside
 * components/treader_net.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cJSON.h"
#include "esp_err.h"
#include "esp_http_client.h"
#include "treader_net.h"

/// 用系统保存的 Wi-Fi 连网，等到拿到 IP 或超时。/ Join the saved Wi-Fi and wait for an IP or time out.
esp_err_t tr_net_up(int timeout_ms, const volatile bool* cancel);
/// 断网并释放全部 Wi-Fi 资源；可重复调用。/ Disconnect and release all Wi-Fi resources; repeatable.
void tr_net_down(void);
/// 任务做完：Wi-Fi 再留一会儿给紧接着的任务，到时没人用再断。/ A job ended: keep Wi-Fi a little longer for the next
/// job and drop it when unused.
void tr_net_linger(void);
/// 已联网时跑一次 SNTP（不管自动校时开关），成功返回真。/ Run SNTP once while online (regardless of the auto-time
/// switch); true on success.
bool tr_net_sync_time(int wait_ms);
/// 改用公共 DNS；已经换过或没联网返回 false。/ Switch to public DNS; false if already switched or offline.
bool tr_net_use_public_dns(void);

/// 打开 HTTP 连接；域名解析失败时换公共 DNS 再试一次，失败原因留给提示用。
/// Open an HTTP connection, retrying once with public DNS on a lookup failure; the cause is kept for messages.
esp_err_t tr_http_open(esp_http_client_handle_t c, int len);
/// 断网时关掉留着的连接，但留下 TLS 会话给下次重连。/ On network down close the kept connection but keep its TLS
/// session for the next reconnect.
void tr_http_suspend(void);
/// 取一个连到 url 的 client：和上一个请求同一来源且连接还开着就复用，否则新建。头只能用 tr_http_header 设。
/// Take a client for url: reuse the kept one when the previous request had the same origin and it is still open,
/// otherwise create one. Set headers only through tr_http_header.
esp_http_client_handle_t tr_http_take(const char* url, int timeout_ms, esp_http_client_method_t method, int tx_size);
/// 给 take 来的 client 设一个请求头。/ Set a request header on a client from take.
void tr_http_header(esp_http_client_handle_t c, const char* name, const char* value);
/// 发请求并取响应头；复用的连接已被服务器关掉时重连一次。返回响应长度（不知道为 -1），状态码写进 *status。
/// Send the request and fetch the headers, reconnecting once when a reused connection was closed by the server.
/// Returns the content length (-1 if unknown) and writes the status to *status.
esp_err_t tr_http_begin(esp_http_client_handle_t c, const char* body, int body_len, int64_t* length, int* status);
/// 用完交回：响应完整收完且服务器允许保持连接时留着，否则关掉。/ Give a client back: kept when the reply was read in
/// full and the server allows keep-alive, otherwise closed.
void tr_http_give(esp_http_client_handle_t c, bool done);
/// 关掉留着的连接；断网前调用。/ Close the kept connection; call before going offline.
void tr_http_drop(void);
/// 联网失败原因：任务开始时清空，失败时接在提示后面。/ Network failure cause: cleared per job, appended on failure.
void tr_http_clear_detail(void);
const char* tr_http_detail(void);
void tr_http_set_detail(const char* text);
/// GET 到 PSRAM 缓冲（调用方 heap_caps_free），末尾补 0；image 时只收 JPEG/PNG。
/// GET into a PSRAM buffer (caller frees) with a trailing NUL; image accepts JPEG/PNG only.
esp_err_t tr_http_get(const char* url, size_t max, bool image, uint8_t** out, size_t* out_len,
                      const volatile bool* cancel);

/// 带认证（整个 Authorization 头的值，可空）GET 到 PSRAM（调用方 heap_caps_free），末尾补 0，跟随跳转；final 写跳转后
/// 的地址。401/403 返回 ESP_ERR_NOT_ALLOWED，其余非 200 返回 ESP_ERR_NOT_FOUND。
/// GET with authentication (the whole Authorization value, may be empty) into PSRAM (caller heap_caps_frees) with a
/// trailing NUL, following redirects; final gets the address after redirects. 401/403 give ESP_ERR_NOT_ALLOWED and
/// other non-200 replies ESP_ERR_NOT_FOUND.
esp_err_t tr_net_fetch(const char* url, const char* auth, size_t max, uint8_t** out, size_t* out_len, char* final,
                       size_t cap, const volatile bool* cancel);
/// 同上，但写进文件：先写 path.part，收完整了才改名成 path；失败或取消删掉 .part。最多 max 字节。
/// As above but into a file: write path.part and rename it to path only when complete; failure or cancel removes the
/// .part. At most max bytes.
esp_err_t tr_net_fetch_file(const char* url, const char* auth, const char* path, size_t max,
                            void (*progress)(int done, int total), const volatile bool* cancel);
/// 按 UTF-8 字符边界截断复制。/ Copy with truncation on a UTF-8 character boundary.
void tr_net_copy_utf8(char* out, size_t cap, const char* in);
/// 让 cJSON 用 PSRAM（只需调用一次）。/ Route cJSON allocations to PSRAM (call once).
void tr_net_json_use_psram(void);

/// 读 GitHub 上 treader2-latest 的升级包信息。/ Read the treader2-latest package info from GitHub.
esp_err_t tr_net_ota_check(tr_net_ota_info_t* out, const volatile bool* cancel, char* msg, size_t cap);
/// 下载并校验升级包，规则见 tr_net_start_ota_download。/ Download and verify; see tr_net_start_ota_download.
esp_err_t tr_net_ota_download(const tr_net_ota_info_t* info, const volatile bool* cancel,
                              void (*progress)(int done, int total), char* msg, size_t cap);
