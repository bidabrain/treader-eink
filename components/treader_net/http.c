/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * HTTPS 请求：连接复用、失败原因、整段 GET 到 PSRAM。在线升级用它读 GitHub 发布信息。
 * HTTPS requests: connection reuse, failure causes and whole-body GET into PSRAM. The online upgrade reads GitHub
 * release info through it.
 *
 * 冻结：GET 按 Content-Length 在 PSRAM 分配，不超过调用方给的上限；连接提前断开算失败。
 * Frozen: GET sizes its buffer from Content-Length in PSRAM within the caller's cap; an early close is a failure.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_tls_errors.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "net_internal.h"
#include "tr_i18n.h"

#define TAG "tr_http"
#define IO_CHUNK 4096
#define TX_BUF 2048
#define TIMEOUT_MS 15000
// 图片超时短一些：网络卡住时取消（比如换去看别的帖子）能更快生效。/ A shorter image timeout so a cancel (say, opening
// another post) takes effect sooner when the network stalls.
#define IMG_TIMEOUT_MS 8000

// 最近一次联网失败的具体原因，同步失败时接在提示后面，方便在真机上定位。
// The last network failure's cause, appended to sync failure messages to help diagnose on the device.
static char s_detail[48];

void tr_http_clear_detail(void) { s_detail[0] = 0; }
const char* tr_http_detail(void) { return s_detail; }
void tr_http_set_detail(const char* text) { snprintf(s_detail, sizeof(s_detail), "%s", text ? text : ""); }

/* ---- 连接复用 / Connection reuse ---- */

// 留一条连接，同一来源的下一个请求复用它，省掉一次握手。/ One kept connection; the next request to the same
// origin reuses it and skips a handshake.
#ifdef TREADER_FANQIE
#define HDR_MAX 8     // 登录番茄账号要多带几个头 / Signing in to Fanqie needs a few more
#define HDR_NAME 28
#else
#define HDR_MAX 4
#define HDR_NAME 24
#endif
#define CONN_N 1

typedef struct {
    esp_http_client_handle_t keep;
    char keep_origin[160];
    char hdr[HDR_MAX][HDR_NAME];   // 本连接上设过的头，复用前清掉 / Headers set on this client, cleared on reuse
    int hdr_n;
    bool reused;             // 当前请求走的是复用来的连接 / The current request runs on a reused connection
    // 留着的句柄连接还开着；断网后关了连接，句柄和 TLS 会话还在。/ The kept handle's connection is open; after the
    // network drops the connection is closed but the handle and its TLS session stay.
    bool keep_live;
    // 最近一次连接失败的底层原因（esp-tls 错误码），由 tr_http_open 记下。/ The last connect failure's esp-tls code.
    esp_err_t tls_err;
    // 每个请求在日志里记一行：总耗时、建连（TCP+TLS）、等响应头，方便查网络慢在哪。/ Each request logs one line: total
    // time, open (TCP+TLS) and header wait, to show where a slow network spends its time.
    int64_t t0;              // 请求起点 / Request start
    int64_t open_ms;         // 建连（TCP+TLS）用时，复用为 0 / Open (TCP+TLS) time, 0 when reused
    int64_t wait_ms;         // 发出请求到收到响应头 / From request sent to headers in
    const char* kind;
#ifdef TREADER_FANQIE
    bool web;                // 留着的连接是登录类请求的 / The kept connection is a website one
#endif
} conn_t;

static conn_t s_conn[CONN_N];

static conn_t* conn(void) { return &s_conn[0]; }

// 打开连接；域名解析失败就换公共 DNS 再试一次。/ Open the connection; on a DNS failure retry once with public DNS.
esp_err_t tr_http_open(esp_http_client_handle_t c, int len) {
    conn_t* k = conn();
    k->tls_err = ESP_OK;
    const int64_t t0 = esp_timer_get_time();
    esp_err_t err = esp_http_client_open(c, len);
    k->open_ms = (esp_timer_get_time() - t0) / 1000;
    if (err == ESP_OK) return ESP_OK;
    int code = 0, flags = 0;
    k->tls_err = esp_http_client_get_and_clear_last_tls_error(c, &code, &flags);
    if (k->tls_err == ESP_ERR_ESP_TLS_CANNOT_RESOLVE_HOSTNAME && tr_net_use_public_dns()) {
        err = esp_http_client_open(c, len);
        k->tls_err = err == ESP_OK ? ESP_OK : esp_http_client_get_and_clear_last_tls_error(c, &code, &flags);
    }
    return err;
}

// 来源：协议://主机:端口，没写端口就补默认的（esp_http_client_get_url 总带端口，两边要一样）。
// Origin: scheme://host:port, adding the default port when absent (esp_http_client_get_url always has one).
static void origin_of(const char* url, char* out, size_t cap) {
    const char* p = strstr(url, "://");
    if (!p) { out[0] = 0; return; }
    const char* host = p + 3;
    size_t n = 0;
    while (host[n] && host[n] != '/' && host[n] != '?' && host[n] != '#') n++;
    const bool has_port = memchr(host, ':', n) != NULL;
    const bool https = (size_t)(p - url) == 5 && !strncasecmp(url, "https", 5);
    snprintf(out, cap, "%.*s://%.*s%s", (int)(p - url), url, (int)n, host, has_port ? "" : https ? ":443" : ":80");
}

static void forget_headers(conn_t* k, esp_http_client_handle_t c) {
    for (int i = 0; i < k->hdr_n; i++) {
        esp_http_client_delete_header(c, k->hdr[i]);
#ifdef TREADER_FANQIE
        // 这个头连接一建好就有，换回原来的。/ A client starts out with this one: put it back.
        if (!strcasecmp(k->hdr[i], "User-Agent")) esp_http_client_set_header(c, "User-Agent", "ESP32 HTTP Client/1.0");
#endif
    }
    k->hdr_n = 0;
}

static void drop_conn(conn_t* k) {
    if (!k->keep) return;
    esp_http_client_close(k->keep);
    esp_http_client_cleanup(k->keep);
    k->keep = NULL;
    k->keep_live = false;
    k->keep_origin[0] = 0;
}

void tr_http_drop(void) {
    for (int i = 0; i < CONN_N; i++) drop_conn(&s_conn[i]);
}

void tr_http_suspend(void) {
    for (int i = 0; i < CONN_N; i++) {
        if (!s_conn[i].keep) continue;
        esp_http_client_close(s_conn[i].keep);
        s_conn[i].keep_live = false;
    }
}

#ifdef TREADER_FANQIE
// 正在发的登录类请求（tr_net_req_t.site 非空），其余时候是 NULL。/ The website request in flight (tr_net_req_t.site set),
// NULL otherwise.
static const tr_net_req_t* s_web;

// 客户端现在的地址是不是 site 的 HTTPS。/ Whether the client's current address is site over HTTPS.
static bool at_site(esp_http_client_handle_t c) {
    char url[TR_NET_URL_MAX];
    if (!s_web || esp_http_client_get_url(c, url, sizeof(url)) != ESP_OK || strncasecmp(url, "https://", 8)) return false;
    char* host = url + 8;
    host[strcspn(host, "/?#")] = 0;
    if (strchr(host, '@')) return false;
    host[strcspn(host, ":")] = 0;
    const size_t n = strlen(host), want = strlen(s_web->site);
    return n >= want && !strcasecmp(host + n - want, s_web->site) && (n == want || host[n - want - 1] == '.');
}

static void web_headers(esp_http_client_handle_t c) {
    if (!s_web) return;
    const bool ours = at_site(c);
    for (const char* const* h = s_web->headers; h && h[0]; h += 2) {
        if (ours) tr_http_header(c, h[0], h[1]);
        else esp_http_client_delete_header(c, h[0]);
    }
    if (ours && s_web->cookie && s_web->cookie[0]) tr_http_header(c, "Cookie", s_web->cookie);
    else esp_http_client_delete_header(c, "Cookie");
}

static esp_err_t on_event(esp_http_client_event_t* e) {
    if (e->event_id == HTTP_EVENT_ON_HEADER && s_web && s_web->on_cookie && e->header_key && e->header_value &&
        !strcasecmp(e->header_key, "Set-Cookie") && at_site(e->client))
        s_web->on_cookie(s_web->arg, e->header_value);
    return ESP_OK;
}
#endif

esp_http_client_handle_t tr_http_take(const char* url, int timeout_ms, esp_http_client_method_t method,
                                          int tx_size) {
    conn_t* k = conn();
    char origin[sizeof(k->keep_origin)];
    origin_of(url, origin, sizeof(origin));
    k->reused = false;
    k->t0 = esp_timer_get_time();
    if (k->keep && !strcasecmp(origin, k->keep_origin) && esp_http_client_set_url(k->keep, url) == ESP_OK) {
        esp_http_client_handle_t c = k->keep;
        k->keep = NULL;
        forget_headers(k, c);
        esp_http_client_set_method(c, method);
        esp_http_client_set_timeout_ms(c, timeout_ms);
        // 连接还开着才算复用；断网关掉的要重连，但能用保存的 TLS 会话。/ Only a live connection counts as reused; one
        // closed by a network drop reconnects, but with the saved TLS session.
        k->reused = k->keep_live;
        k->kind = k->keep_live ? "reused" : "resumed";
        k->keep_live = false;
        return c;
    }
    drop_conn(k);
    k->hdr_n = 0;
    k->kind = "new";
    esp_http_client_config_t hc = {
        .url = url,
        .timeout_ms = timeout_ms,
        .buffer_size = IO_CHUNK,
        .buffer_size_tx = tx_size,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .method = method,
#ifdef TREADER_FANQIE
        .event_handler = on_event,
#endif
#if CONFIG_ESP_TLS_CLIENT_SESSION_TICKETS
        // 记住 TLS 会话：同一个句柄重连时走简化握手，省掉证书验证和密钥交换。/ Remember the TLS session: reconnecting
        // on the same handle takes the short handshake, skipping certificate checks and key exchange.
        .save_client_session = true,
#endif
    };
    return esp_http_client_init(&hc);
}

void tr_http_header(esp_http_client_handle_t c, const char* name, const char* value) {
    conn_t* k = conn();
    if (esp_http_client_set_header(c, name, value) != ESP_OK) return;
    for (int i = 0; i < k->hdr_n; i++) if (!strcasecmp(k->hdr[i], name)) return;
    if (k->hdr_n < HDR_MAX && strlen(name) < sizeof(k->hdr[0])) snprintf(k->hdr[k->hdr_n++], sizeof(k->hdr[0]), "%s", name);
}

esp_err_t tr_http_begin(esp_http_client_handle_t c, const char* body, int body_len, int64_t* length, int* status) {
    conn_t* k = conn();
    *length = -1;
    *status = 0;
    for (int attempt = 0; attempt < 2; attempt++) {
        const int64_t t0 = esp_timer_get_time();
        esp_err_t err = tr_http_open(c, body_len);
        const bool connect_failed = err != ESP_OK;
        if (err == ESP_OK && body_len && esp_http_client_write(c, body, body_len) != body_len) err = ESP_FAIL;
        if (err == ESP_OK) {
            const int64_t tw = esp_timer_get_time();
            *length = esp_http_client_fetch_headers(c);
            *status = esp_http_client_get_status_code(c);
            k->wait_ms = (esp_timer_get_time() - tw) / 1000;
            // 失败时返回负数；0 是长度未知（分块）。/ Negative on failure; 0 means unknown length (chunked).
            if (*length >= 0 && *status > 0) {
                if (*length == 0) *length = -1;
                k->reused = false;
                return ESP_OK;
            }
            err = ESP_FAIL;
        }
        // 服务器可能已经关了空闲连接：只有复用来的连接才值得重连一次。关掉的连接马上就读到结尾；等满超时说明是服务器
        // 慢，重连只会再等一轮，取消也要多卡一轮。
        // The server may have closed the idle connection: only a reused one is worth one reconnect. A closed one
        // reads its end at once; running into the timeout means the server is slow, and a reconnect would only wait another round and hold up a cancel just as long.
        // 新连接建不起来（Wi-Fi 刚连上、信号弱时常见）也再试一次；服务器真的不通就是多等一轮。
        // A new connection that never opens (common right after Wi-Fi joins on a weak signal) gets one more try too;
        // an unreachable server only costs one more round.
        if (!connect_failed && (!k->reused || esp_timer_get_time() - t0 > 2000 * 1000)) return err;
        k->reused = false;
        esp_http_client_close(c);
    }
    return ESP_FAIL;
}

void tr_http_give(esp_http_client_handle_t c, bool done) {
    if (!c) return;
    conn_t* k = conn();
    k->reused = false;
    char url[384];
    if (esp_http_client_get_url(c, url, sizeof(url)) != ESP_OK) url[0] = 0;
    const char* path = strstr(url, "://");
    path = path ? strchr(path + 3, '/') : NULL;
#ifdef TREADER_FANQIE
    if (s_web && path) url[strcspn(url, "?")] = 0;   // 登录口令在 ? 后面 / Login tokens follow the ?
#endif
    // 总耗时、建连、等响应头、状态码、哪条连接和路径。/ Total, open, header wait, status, which connection and path.
    ESP_LOGI(TAG, "req %s %lld ms (open %lld, wait %lld) http=%d %s#%d %s", done ? "ok" : "fail",
             (long long)((esp_timer_get_time() - k->t0) / 1000), (long long)k->open_ms, (long long)k->wait_ms,
             esp_http_client_get_status_code(c), k->kind ? k->kind : "new", (int)(k - s_conn), path ? path : "");
    k->open_ms = k->wait_ms = 0;
    const bool keep = done && esp_http_client_is_complete_data_received(c) &&
                      esp_http_client_is_persistent_connection(c);
    if (!keep) esp_http_client_close(c);
    if (!url[0]) {
        esp_http_client_cleanup(c);
        return;
    }
    // 连接坏了也留着句柄：TLS 会话还在，下一个请求重连时走简化握手。/ Keep the handle even when the connection broke:
    // its TLS session survives, so the next request reconnects with the short handshake.
    drop_conn(k);
    k->keep = c;
    k->keep_live = keep;
    origin_of(url, k->keep_origin, sizeof(k->keep_origin));
}

static void note(esp_err_t err, int status, esp_http_client_handle_t c) {
    if (err == ESP_OK || err == ESP_ERR_INVALID_STATE) return;
    const esp_err_t tls_err = conn()->tls_err;
    if (status && (status < 200 || status >= 300)) snprintf(s_detail, sizeof(s_detail), "HTTP %d", status);
    else if (tls_err == ESP_ERR_ESP_TLS_CANNOT_RESOLVE_HOSTNAME) snprintf(s_detail, sizeof(s_detail), T("域名解析失败"));
    else if (tls_err == ESP_ERR_MBEDTLS_SSL_HANDSHAKE_FAILED || tls_err == ESP_ERR_MBEDTLS_X509_CRT_PARSE_FAILED)
        snprintf(s_detail, sizeof(s_detail), T("HTTPS 握手失败"));
    else if (tls_err == ESP_ERR_ESP_TLS_CONNECTION_TIMEOUT) snprintf(s_detail, sizeof(s_detail), T("连接服务器超时"));
    else if (err == ESP_ERR_HTTP_CONNECT) snprintf(s_detail, sizeof(s_detail), T("连不上服务器 errno %d"), c ? esp_http_client_get_errno(c) : 0);
    else if (err == ESP_ERR_HTTP_EAGAIN) snprintf(s_detail, sizeof(s_detail), T("服务器响应超时"));
    else snprintf(s_detail, sizeof(s_detail), "%.40s", esp_err_to_name(err));
}

/* ---- 小工具 / Helpers ---- */

void tr_net_copy_utf8(char* out, size_t cap, const char* in) {
    if (!cap) return;
    size_t n = strlen(in);
    if (n >= cap) {
        n = cap - 1;
        // 退到字符开头，不留半个汉字。/ Back up to a character start; never leave half a character.
        while (n && ((unsigned char)in[n] & 0xC0) == 0x80) n--;
    }
    memcpy(out, in, n);
    out[n] = 0;
}

// cJSON 的小节点默认进内部 RAM，联网时内部 RAM 很紧，统一放 PSRAM。
// cJSON's small nodes would land in internal RAM, which is tight while Wi-Fi is up; keep them in PSRAM.
static void* psram_malloc(size_t n) {
    void* p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : malloc(n);
}

void tr_net_json_use_psram(void) {
    static bool done;
    if (done) return;
    cJSON_Hooks hooks = {.malloc_fn = psram_malloc, .free_fn = heap_caps_free};
    cJSON_InitHooks(&hooks);
    done = true;
}


// 可能先跳转。取图片时只认 JPEG 和 PNG 文件头（图床会按 Accept 协商出 WEBP，解不了）。
// May redirect. For images accept only JPEG and PNG magic (image hosts may negotiate WEBP, which we cannot decode).
esp_err_t tr_http_get(const char* url, size_t max, bool image, uint8_t** out, size_t* out_len,
                         const volatile bool* cancel) {
    *out = NULL;
    *out_len = 0;
    esp_http_client_handle_t c = tr_http_take(url, image ? IMG_TIMEOUT_MS : TIMEOUT_MS, HTTP_METHOD_GET, TX_BUF);
    if (!c) return ESP_ERR_NO_MEM;
    if (image) tr_http_header(c, "Accept", "image/jpeg,image/png;q=0.9");
    uint8_t* buf = NULL;
    size_t len = 0;
    esp_err_t err = ESP_FAIL;
    int status = 0;
    int64_t length = -1;
    for (int hop = 0; hop < 4; hop++) {
        err = tr_http_begin(c, NULL, 0, &length, &status);
        if (err != ESP_OK) break;
        if (status < 300 || status >= 400) break;
        // 跟随跳转。/ Follow the redirect.
        if (esp_http_client_set_redirection(c) != ESP_OK) { err = ESP_FAIL; break; }
        esp_http_client_close(c);
    }
    if (err == ESP_OK && status != 200) err = ESP_ERR_NOT_FOUND;
    // 多留一个字节放结尾 0，文本可以直接当字符串用。/ One spare byte for a NUL so text can be used as a string.
    // 知道长度就只申请这么多（一张图常常只有几十 KB，原来每次都先要 1 MB，PSRAM 碎了就失败）；多 1 字节用来发现
    // 实际比声明的长。/ With a known length, allocate just that (an image is often tens of KB; asking 1 MB each
    // time failed once PSRAM fragmented); one extra byte catches a body longer than declared.
    if (err == ESP_OK && length > (int64_t)max) err = ESP_ERR_INVALID_SIZE;
    const size_t cap = err == ESP_OK && length > 0 ? (size_t)length + 1 : max;
    if (err == ESP_OK && !(buf = heap_caps_malloc(cap + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT))) err = ESP_ERR_NO_MEM;
    while (err == ESP_OK) {
        if (cancel && *cancel) { err = ESP_ERR_INVALID_STATE; break; }
        if (len >= cap) { err = ESP_ERR_INVALID_SIZE; break; }
        int n = esp_http_client_read(c, (char*)buf + len, (int)(cap - len));
        if (n < 0) { err = ESP_FAIL; break; }
        if (n == 0) break;
        len += (size_t)n;
    }
    // 连接提前断开时内容不完整，不能当成功。/ A connection that closed early leaves a partial body; that is a failure.
    if (err == ESP_OK && !esp_http_client_is_complete_data_received(c)) err = ESP_FAIL;
    const bool jpeg = len > 3 && buf[0] == 0xFF && buf[1] == 0xD8 && buf[2] == 0xFF;
    const bool png = len > 8 && buf[0] == 0x89 && !memcmp(buf + 1, "PNG", 3);
    if (err == ESP_OK && image && !jpeg && !png) {
        // 记下图床给了什么（前几个字节能看出 WEBP、HEIC 还是网页）。/ Log what the host sent (the first bytes tell
        // WEBP, HEIC or a web page apart).
        if (len >= 12) ESP_LOGW(TAG, "not jpeg/png: %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x", buf[0], buf[1],
                 buf[2], buf[3], buf[4], buf[5], buf[6], buf[7], buf[8], buf[9], buf[10], buf[11]);
        err = ESP_ERR_NOT_SUPPORTED;
    }
    if (err == ESP_OK && !len) err = ESP_ERR_INVALID_SIZE;
    if (err != ESP_OK) ESP_LOGW(TAG, "get: %s http=%d", esp_err_to_name(err), status);
    note(err, status, c);
    tr_http_give(c, err == ESP_OK);
    if (err != ESP_OK) { heap_caps_free(buf); return err; }
    buf[len] = 0;
    *out = buf;
    *out_len = len;
    return ESP_OK;
}

/* ---- 书源下载 / Book source downloads ---- */

// 跟着跳转发 GET，带上认证；成功时停在 200 的响应上，final 写最后的地址。401/403 返回 ESP_ERR_NOT_ALLOWED。
// GET following redirects with authentication; on success it stops at the 200 reply and final gets the last URL.
// 401/403 return ESP_ERR_NOT_ALLOWED.
static esp_err_t auth_begin(esp_http_client_handle_t c, const char* name, const char* auth, int64_t* length, int* status,
                            char* final, size_t cap) {
    esp_err_t err = ESP_FAIL;
    // 账号只发给最初的主机：跳到别的主机（比如下载用的 CDN）就去掉认证头。/ The account goes only to the first host:
    // a redirect to another one (a download CDN, say) drops the auth header.
    char home[96], here[96], url[TR_NET_URL_MAX];
    home[0] = 0;
    if (esp_http_client_get_url(c, url, sizeof(url)) == ESP_OK) origin_of(url, home, sizeof(home));
    for (int hop = 0; hop < 5; hop++) {
        here[0] = 0;
        if (esp_http_client_get_url(c, url, sizeof(url)) == ESP_OK) origin_of(url, here, sizeof(here));
        if (auth && auth[0] && home[0] && !strcasecmp(home, here)) tr_http_header(c, name, auth);
        else esp_http_client_delete_header(c, name);
#ifdef TREADER_FANQIE
        web_headers(c);
#endif
        err = tr_http_begin(c, NULL, 0, length, status);
        if (err != ESP_OK) break;
        if (*status < 300 || *status >= 400) break;
        if (esp_http_client_set_redirection(c) != ESP_OK) { err = ESP_FAIL; break; }
        esp_http_client_close(c);
    }
    if (err == ESP_OK && (*status == 401 || *status == 403)) err = ESP_ERR_NOT_ALLOWED;
    else if (err == ESP_OK && *status != 200) err = ESP_ERR_NOT_FOUND;
    if (final && cap && esp_http_client_get_url(c, final, (int)cap) != ESP_OK) final[0] = 0;
    return err;
}

esp_err_t tr_net_fetch(const char* url, const char* auth, size_t max, uint8_t** out, size_t* out_len, char* final,
                       size_t cap, const volatile bool* cancel) {
    *out = NULL;
    *out_len = 0;
    esp_http_client_handle_t c = tr_http_take(url, TIMEOUT_MS, HTTP_METHOD_GET, TX_BUF);
    if (!c) return ESP_ERR_NO_MEM;
    tr_http_header(c, "Accept", "application/atom+xml,application/xml;q=0.9,*/*;q=0.5");
    int64_t length = -1;
    int status = 0;
    esp_err_t err = auth_begin(c, "Authorization", auth, &length, &status, final, cap);
    if (err == ESP_OK && length > (int64_t)max) err = ESP_ERR_INVALID_SIZE;
    const size_t want = err == ESP_OK && length > 0 ? (size_t)length + 1 : max;
    uint8_t* buf = NULL;
    size_t len = 0;
    if (err == ESP_OK && !(buf = heap_caps_malloc(want + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT))) err = ESP_ERR_NO_MEM;
    while (err == ESP_OK) {
        if (cancel && *cancel) { err = ESP_ERR_INVALID_STATE; break; }
        if (len >= want) { err = ESP_ERR_INVALID_SIZE; break; }
        const int n = esp_http_client_read(c, (char*)buf + len, (int)(want - len));
        if (n < 0) { err = ESP_FAIL; break; }
        if (n == 0) break;
        len += (size_t)n;
    }
    if (err == ESP_OK && !esp_http_client_is_complete_data_received(c)) err = ESP_FAIL;
    if (err == ESP_OK && !len) err = ESP_ERR_INVALID_SIZE;
    if (err != ESP_OK) ESP_LOGW(TAG, "fetch: %s http=%d", esp_err_to_name(err), status);
    note(err, status, c);
    tr_http_give(c, err == ESP_OK);
    if (err != ESP_OK) { heap_caps_free(buf); return err; }
    buf[len] = 0;
    *out = buf;
    *out_len = len;
    return ESP_OK;
}

esp_err_t tr_net_fetch_file(const char* url, const char* auth, const char* path, size_t max,
                            void (*progress)(int done, int total), const volatile bool* cancel) {
    char part[300];
    if (snprintf(part, sizeof(part), "%s.part", path) >= (int)sizeof(part)) return ESP_ERR_INVALID_ARG;
    esp_http_client_handle_t c = tr_http_take(url, TIMEOUT_MS, HTTP_METHOD_GET, TX_BUF);
    if (!c) return ESP_ERR_NO_MEM;
    int64_t length = -1;
    int status = 0;
    esp_err_t err = auth_begin(c, "Authorization", auth, &length, &status, NULL, 0);
    if (err == ESP_OK && length > (int64_t)max) err = ESP_ERR_INVALID_SIZE;
    FILE* f = err == ESP_OK ? fopen(part, "wb") : NULL;
    if (err == ESP_OK && !f) err = ESP_ERR_INVALID_STATE;
    char* buf = err == ESP_OK ? heap_caps_malloc(IO_CHUNK, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) : NULL;
    if (err == ESP_OK && !buf) err = ESP_ERR_NO_MEM;
    size_t done = 0;
    while (err == ESP_OK) {
        if (cancel && *cancel) { err = ESP_ERR_INVALID_STATE; break; }
        const int n = esp_http_client_read(c, buf, IO_CHUNK);
        if (n < 0) { err = ESP_FAIL; break; }
        if (n == 0) break;
        if (done + (size_t)n > max) { err = ESP_ERR_INVALID_SIZE; break; }
        if (fwrite(buf, 1, (size_t)n, f) != (size_t)n) { err = ESP_ERR_INVALID_STATE; break; }
        done += (size_t)n;
        if (progress) progress((int)done, length > 0 ? (int)length : 0);
    }
    heap_caps_free(buf);
    if (err == ESP_OK && !esp_http_client_is_complete_data_received(c)) err = ESP_FAIL;
    if (err == ESP_OK && !done) err = ESP_ERR_INVALID_SIZE;
    if (f && fclose(f)) err = err == ESP_OK ? ESP_ERR_INVALID_STATE : err;
    if (err != ESP_OK) ESP_LOGW(TAG, "fetch file: %s http=%d", esp_err_to_name(err), status);
    note(err, status, c);
    tr_http_give(c, err == ESP_OK);
    if (err == ESP_OK) {
        // FAT 不能覆盖改名，先删同名旧文件。/ FAT cannot rename over a file; remove an old one first.
        remove(path);
        if (rename(part, path)) err = ESP_ERR_INVALID_STATE;
    }
    if (err != ESP_OK) remove(part);
    return err;
}

/* ---- 页面自己的任务用的请求 / Requests for page-supplied jobs ---- */

#ifdef TREADER_FANQIE
esp_err_t tr_net_work_request(const tr_net_req_t* req, uint8_t** out, size_t* out_len, int* status) {
    uint8_t* buf = NULL;
    size_t len = 0;
    int64_t length = -1;
    int code = 0;
    if (out) *out = NULL;
    if (out_len) *out_len = 0;
    if (status) *status = 0;
    const int body_len = req->body ? (int)strlen(req->body) : 0;
    const bool post = req->body != NULL;
    // 登录请求的头和地址都长，另开一条发送缓冲大的连接。/ Website requests have long headers and addresses: use a fresh
    // connection with a larger send buffer.
    if (req->site && !conn()->web) tr_http_drop();
    conn()->web = req->site != NULL;
    s_web = req->site ? req : NULL;
    esp_http_client_handle_t c = tr_http_take(req->url, TIMEOUT_MS, post ? HTTP_METHOD_POST : HTTP_METHOD_GET,
                                              req->site ? 2 * TX_BUF : TX_BUF);
    if (!c) { s_web = NULL; return ESP_ERR_NO_MEM; }
    esp_err_t err;
    bool cut = false;
    if (post) {
        // POST 不跟跳转：密码和内容只给填的那个地址。/ POSTs follow no redirects: the secret and the body go only to the
        // configured address.
        tr_http_header(c, "Content-Type", "application/json");
        if (req->secret && req->secret[0]) tr_http_header(c, req->secret_name, req->secret);
        web_headers(c);
        err = tr_http_begin(c, req->body, body_len, &length, &code);
        if (err == ESP_OK && (code == 401 || code == 403)) err = ESP_ERR_NOT_ALLOWED;
        else if (err == ESP_OK && (code < 200 || code >= 300)) err = ESP_ERR_NOT_FOUND;
    } else {
        err = auth_begin(c, req->secret_name ? req->secret_name : "Authorization", req->secret, &length, &code, NULL, 0);
    }
    if (req->head && length > (int64_t)req->max) length = -1;
    if (err == ESP_OK && length > (int64_t)req->max) err = ESP_ERR_INVALID_SIZE;
    // 知道长度就只申请这么多；分块传输的从 16 KB 起一倍一倍地长，不一上来就要满上限。/ With a known length allocate
    // just that; a chunked reply starts at 16 KB and doubles instead of asking for the whole limit at once.
    size_t cap = err == ESP_OK && length > 0 ? (size_t)length + 1 : req->max < 16384 ? req->max : 16384;
    if (err == ESP_OK && !(buf = heap_caps_malloc(cap + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT))) err = ESP_ERR_NO_MEM;
    while (err == ESP_OK) {
        if (!req->finish && tr_net_work_cancelled()) { err = ESP_ERR_INVALID_STATE; break; }
        if (len >= cap) {
            if (cap >= req->max) {
                if (req->head) cut = true;
                else err = ESP_ERR_INVALID_SIZE;
                break;
            }
            const size_t next = cap * 2 < req->max ? cap * 2 : req->max;
            uint8_t* grown = heap_caps_realloc(buf, next + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (!grown) { err = ESP_ERR_NO_MEM; break; }
            buf = grown;
            cap = next;
        }
        const int n = esp_http_client_read(c, (char*)buf + len, (int)(cap - len));
        if (n < 0) { err = ESP_FAIL; break; }
        if (n == 0) break;
        len += (size_t)n;
    }
    if (err == ESP_OK && !cut && !esp_http_client_is_complete_data_received(c)) err = ESP_FAIL;
    if (err != ESP_OK) ESP_LOGW(TAG, "work: %s http=%d", esp_err_to_name(err), code);
    note(err, code, c);
    // 只收了开头的连接里还有没读完的内容，不能留着用。/ A connection cut short still holds unread data; do not keep it.
    tr_http_give(c, err == ESP_OK && !cut);
    s_web = NULL;
    if (status) *status = code;
    if (err != ESP_OK || !out) { heap_caps_free(buf); return err; }
    buf[len] = 0;
    *out = buf;
    if (out_len) *out_len = len;
    return ESP_OK;
}

esp_err_t tr_net_work_save(const tr_net_req_t* req, const char* path, bool image,
                           void (*progress)(int done, int total)) {
    char part[300];
    if (snprintf(part, sizeof(part), "%s.part", path) >= (int)sizeof(part)) return ESP_ERR_INVALID_ARG;
    esp_http_client_handle_t c = tr_http_take(req->url, image ? IMG_TIMEOUT_MS : TIMEOUT_MS, HTTP_METHOD_GET, TX_BUF);
    if (!c) return ESP_ERR_NO_MEM;
    if (image) tr_http_header(c, "Accept", "image/jpeg,image/png;q=0.9");
    int64_t length = -1;
    int status = 0;
    esp_err_t err = auth_begin(c, req->secret_name ? req->secret_name : "Authorization", req->secret, &length, &status, NULL, 0);
    if (err == ESP_OK && length > (int64_t)req->max) err = ESP_ERR_INVALID_SIZE;
    char* buf = err == ESP_OK ? heap_caps_malloc(IO_CHUNK, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) : NULL;
    if (err == ESP_OK && !buf) err = ESP_ERR_NO_MEM;
    FILE* f = err == ESP_OK ? fopen(part, "wb") : NULL;
    const bool opened = f != NULL;
    if (err == ESP_OK && !f) err = ESP_ERR_INVALID_RESPONSE;
    size_t done = 0;
    while (err == ESP_OK) {
        if (tr_net_work_cancelled()) { err = ESP_ERR_INVALID_STATE; break; }
        // 攒满一块再写：图片开头几个字节一定在第一块里，写卡次数也少。/ Fill a whole chunk before writing: an image's
        // magic is then always in the first one, and the card sees fewer writes.
        int n = 0;
        while (n < IO_CHUNK) {
            const int got = esp_http_client_read(c, buf + n, IO_CHUNK - n);
            if (got < 0) err = ESP_FAIL;
            if (got <= 0) break;
            n += got;
        }
        if (err != ESP_OK || !n) break;
        if (!done && image) {
            // 只收 JPEG 和 PNG，图床可能给解不了的 WEBP 或 HEIC。/ JPEG and PNG only; hosts may send WEBP or HEIC.
            const uint8_t* m = (const uint8_t*)buf;
            const bool jpeg = n > 3 && m[0] == 0xFF && m[1] == 0xD8 && m[2] == 0xFF;
            const bool png = n > 8 && m[0] == 0x89 && !memcmp(m + 1, "PNG", 3);
            if (!jpeg && !png) { err = ESP_ERR_NOT_SUPPORTED; break; }
        }
        if (done + (size_t)n > req->max) { err = ESP_ERR_INVALID_SIZE; break; }
        if (fwrite(buf, 1, (size_t)n, f) != (size_t)n) { err = ESP_ERR_INVALID_RESPONSE; break; }
        done += (size_t)n;
        if (progress) progress((int)done, length > 0 ? (int)length : 0);
    }
    heap_caps_free(buf);
    if (err == ESP_OK && !esp_http_client_is_complete_data_received(c)) err = ESP_FAIL;
    if (err == ESP_OK && !done) err = ESP_ERR_INVALID_SIZE;
    if (f && fclose(f) && err == ESP_OK) err = ESP_ERR_INVALID_RESPONSE;
    if (err != ESP_OK) ESP_LOGW(TAG, "work save: %s http=%d", esp_err_to_name(err), status);
    // 写卡出错不是网络的原因，别接在提示后面。/ A card error is no network cause; keep it out of the message.
    if (err != ESP_ERR_INVALID_RESPONSE) note(err, status, c);
    tr_http_give(c, err == ESP_OK);
    if (err == ESP_OK) {
        remove(path);
        if (rename(part, path)) err = ESP_ERR_INVALID_RESPONSE;
    }
    if (err != ESP_OK && opened) remove(part);
    return err;
}
#endif
