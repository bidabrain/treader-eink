/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：番茄账号和进度同步的数据和规则，见 fanqie_sync.h。不联网。
 *
 * English: Data and rules of the Fanqie account and progress sync, see fanqie_sync.h. No networking.
 *
 * 冻结：文件先写 .tmp 再换名；大块内存都在 PSRAM，用完就放；番茄目录可能上兆，只从卡上分块读，不整份放进内存。
 * Frozen: files are written to .tmp and renamed; large buffers live in PSRAM and are freed after use; Fanqie's catalog can
 * exceed a megabyte, so it is read from the card in chunks and never held whole.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE   // strcasestr
#endif
#include "fanqie_sync.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "cJSON.h"
#include "esp_heap_caps.h"

#define PSRAM (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define CHUNK 4096
#define TITLE_CAP 300      // 归一后更长的行不会是标题 / A longer normalized line is no title
#define CHAPTERS_MAX 20000
#define SAME_TITLE_MAX 8   // 重名更多的标题不用来定位 / A title shared by more chapters locates nothing
#define REPEAT_GAP 512     // 标题在正文开头又写一遍的距离 / How close a heading repeated in the text follows
#define TIMES_MAX 128

/* ---- 小工具 / Helpers ---- */

static uint64_t fnv(uint64_t h, const void* data, size_t n) {
    const uint8_t* p = data;
    while (n--) { h ^= *p++; h *= 1099511628211ull; }
    return h;
}
#define FNV_START 14695981039346656037ull

uint64_t fq_id(const char* id) {
    return id[0] && strspn(id, "0123456789") == strlen(id) ? strtoull(id, NULL, 10) : 0;
}

static const cJSON* get(const cJSON* o, const char* key) { return cJSON_GetObjectItemCaseSensitive(o, key); }

static const char* text_of(const cJSON* o, const char* key) {
    const cJSON* v = get(o, key);
    return cJSON_IsString(v) && v->valuestring ? v->valuestring : "";
}

// 数字有时写成字符串。大号 ID 只认字符串：写成数字会丢精度。
// Numbers sometimes come as strings. Large ids count only as strings, since numbers lose precision.
static double num(const cJSON* o, const char* key) {
    const cJSON* v = get(o, key);
    return cJSON_IsNumber(v) ? v->valuedouble : cJSON_IsString(v) && v->valuestring ? strtod(v->valuestring, NULL) : -1;
}

static uint32_t num32(const cJSON* o, const char* key) {
    const double d = num(o, key);
    return d > 0 && d < 4294967295.0 ? (uint32_t)d : 0;
}

static void ensure_dir(void) {
    mkdir(FQ_CARD "/.treader", 0775);
    mkdir(FQ_DIR, 0775);
}

// 两段内容写成一个文件，先 .tmp 再换名。/ Write two parts as one file through .tmp and a rename.
static bool save_file(const char* path, const void* head, size_t head_n, const void* body, size_t body_n) {
    char tmp[128];
    if (snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= (int)sizeof(tmp)) return false;
    ensure_dir();
    FILE* f = fopen(tmp, "wb");
    if (!f) return false;
    bool ok = fwrite(head, 1, head_n, f) == head_n && (!body_n || fwrite(body, 1, body_n, f) == body_n);
    ok = fflush(f) == 0 && fsync(fileno(f)) == 0 && ok;
    ok = fclose(f) == 0 && ok;
    if (ok) {
        remove(path);
        ok = rename(tmp, path) == 0;
    }
    if (!ok) remove(tmp);
    return ok;
}

// 掉电停在换名中间时用 .tmp。/ Power lost mid-rename leaves the .tmp.
static FILE* open_saved(const char* path) {
    FILE* f = fopen(path, "rb");
    if (f) return f;
    char tmp[128];
    return snprintf(tmp, sizeof(tmp), "%s.tmp", path) < (int)sizeof(tmp) ? fopen(tmp, "rb") : NULL;
}

/* ---- 账号 / Account ---- */

size_t fq_account_encode(const fq_account_t* a, char* out, size_t cap) {
    const int n = snprintf(out, cap, "%s\n%s\n%s\n%d\n", a->cookie, a->id, a->name, a->expired);
    return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}

bool fq_account_decode(const char* text, size_t len, fq_account_t* out) {
    memset(out, 0, sizeof(*out));
    char flag[4];
    char* const at[] = {out->cookie, out->id, out->name, flag};
    const size_t cap[] = {sizeof(out->cookie), sizeof(out->id), sizeof(out->name), sizeof(flag)};
    for (int i = 0; i < 4; i++) {
        const char* end = memchr(text, '\n', len);
        const size_t n = end ? (size_t)(end - text) : 0;
        if (!end || n >= cap[i]) { fq_wipe(out, sizeof(*out)); return false; }
        memcpy(at[i], text, n);
        at[i][n] = 0;
        text = end + 1;
        len -= n + 1;
    }
    out->expired = flag[0] == '1';
    if (out->cookie[0]) return true;
    fq_wipe(out, sizeof(*out));
    return false;
}

// 名字相同的那一段在哪，没有返回 NULL；段的格式是 "名字=值"，用 "; " 隔开。
// Where the pair of that name is, NULL without one; pairs are "name=value", separated by "; ".
static char* cookie_find(char* jar, const char* name, size_t n) {
    for (char* p = jar; *p;) {
        if (!strncmp(p, name, n) && p[n] == '=') return p;
        p = strstr(p, "; ");
        if (!p) return NULL;
        p += 2;
    }
    return NULL;
}

void fq_cookie_put(char* jar, size_t cap, const char* set) {
    const size_t pair = strcspn(set, ";"), name = strcspn(set, "=");
    if (!name || name >= pair) return;
    for (size_t i = 0; i < pair; i++) if ((unsigned char)set[i] <= ' ' || set[i] == 127) return;
    // 只给番茄 App 分享用的两条很长，这里用不到。/ Two long ones only serve sharing the login between sites.
    if (!strncmp(set, "sid_ucp", 7) || !strncmp(set, "ssid_ucp", 8)) return;
    char* old = cookie_find(jar, set, name);
    if (old) {
        char* next = strstr(old, "; ");
        if (next) memmove(old, next + 2, strlen(next + 2) + 1);
        else if (old == jar) *old = 0;
        else old[-2] = 0;
    }
    if (pair == name + 1 || strcasestr(set + pair, "max-age=0") || strcasestr(set + pair, "max-age=-")) return;
    const size_t used = strlen(jar);
    if (used + pair + 3 > cap) return;
    snprintf(jar + used, cap - used, "%s%.*s", used ? "; " : "", (int)pair, set);
}

bool fq_cookie_get(const char* jar, const char* name, char* out, size_t cap) {
    const char* p = cookie_find((char*)jar, name, strlen(name));
    const char* v = p ? p + strlen(name) + 1 : "";
    const size_t n = strcspn(v, ";");
    out[0] = 0;
    if (!p || !n || n >= cap) return false;
    memcpy(out, v, n);
    out[n] = 0;
    return true;
}

/* ---- 服务器回应 / Server replies ---- */

static fq_reply_t reply_of(const cJSON* root) {
    if (!cJSON_IsObject(root)) return FQ_R_BAD;
    const cJSON* v = get(root, "code");
    if (!v) return FQ_R_BAD;
    const int code = (int)num(root, "code");
    if (code == 0) return FQ_R_OK;
    if (code == 100) return FQ_R_LIMITED;
    if (code == 101108 || code == 101119 || strstr(text_of(root, "message"), "登录")) return FQ_R_EXPIRED;
    return FQ_R_BAD;
}

fq_reply_t fq_reply(const char* json, size_t len) {
    cJSON* root = cJSON_ParseWithLength(json, len);
    const fq_reply_t r = reply_of(root);
    cJSON_Delete(root);
    return r;
}

int fq_parse_cloud(const char* json, size_t len, fq_cloud_t** out) {
    *out = NULL;
    cJSON* root = cJSON_ParseWithLength(json, len);
    const cJSON* list = get(root, "data");
    if (cJSON_IsObject(list)) list = get(list, "book_shelf_info");
    int n = -1;
    if (reply_of(root) == FQ_R_OK && cJSON_IsArray(list)) {
        const int max = cJSON_GetArraySize(list);
        fq_cloud_t* b = heap_caps_calloc((size_t)(max < 1 ? 1 : max > FQ_CLOUD_MAX ? FQ_CLOUD_MAX : max), sizeof(*b), PSRAM);
        if (b) {
            n = 0;
            const cJSON* e;
            cJSON_ArrayForEach(e, list) {
                const char* id = text_of(e, "book_id");
                if (n == FQ_CLOUD_MAX) break;
                if (num(e, "book_type") != 0 || !fq_id(id) || strlen(id) >= FQ_ID_LEN) continue;
                fq_copy(b[n++].id, FQ_ID_LEN, id);
            }
            *out = b;
        }
    }
    cJSON_Delete(root);
    return n;
}

bool fq_parse_details(const char* json, size_t len, fq_cloud_t* books, int n) {
    cJSON* root = cJSON_ParseWithLength(json, len);
    const cJSON* list = get(get(root, "data"), "detail_list");
    const bool ok = reply_of(root) == FQ_R_OK && cJSON_IsArray(list);
    const cJSON* e;
    if (ok) cJSON_ArrayForEach(e, list) {
        const char* id = text_of(e, "book_id");
        for (int i = 0; id[0] && i < n; i++) {
            if (strcmp(books[i].id, id)) continue;
            fq_copy(books[i].title, sizeof(books[i].title), text_of(e, "book_name"));
            fq_copy(books[i].author, sizeof(books[i].author), text_of(e, "author"));
            const uint32_t c = num32(e, "serial_count");
            books[i].chapters = (uint16_t)(c > UINT16_MAX ? UINT16_MAX : c);
            if (num(e, "genre") == 1) books[i].id[0] = 0;
            break;
        }
    }
    cJSON_Delete(root);
    return ok;
}

int fq_parse_rows(const char* json, size_t len, fq_row_t** out) {
    *out = NULL;
    cJSON* root = cJSON_ParseWithLength(json, len);
    const cJSON* list = get(root, "data");
    int n = -1;
    if (reply_of(root) == FQ_R_OK && cJSON_IsArray(list)) {
        fq_row_t* r = heap_caps_calloc((size_t)cJSON_GetArraySize(list) + 1, sizeof(*r), PSRAM);
        if (r) {
            n = 0;
            const cJSON* e;
            cJSON_ArrayForEach(e, list) {
                r[n] = (fq_row_t){fq_id(text_of(e, "book_id")), fq_id(text_of(e, "item_id")), num32(e, "read_timestamp")};
                if (r[n].book && r[n].item) n++;
            }
            *out = r;
        }
    }
    cJSON_Delete(root);
    return n;
}

bool fq_parse_user(const char* json, size_t len, fq_account_t* a) {
    cJSON* root = cJSON_ParseWithLength(json, len);
    const cJSON* d = get(root, "data");
    const char* id = text_of(d, "id");
    const bool ok = reply_of(root) == FQ_R_OK && fq_id(id) && strlen(id) < sizeof(a->id);
    if (ok) {
        fq_copy(a->id, sizeof(a->id), id);
        fq_copy(a->name, sizeof(a->name), text_of(d, "name"));
        for (char* p = a->name; *p; p++) if ((unsigned char)*p < 32) *p = ' ';
    }
    cJSON_Delete(root);
    return ok;
}

bool fq_parse_qr(const char* json, size_t len, char* token, size_t token_cap, char* url, size_t url_cap) {
    cJSON* root = cJSON_ParseWithLength(json, len);
    const cJSON* d = get(root, "data");
    const char* t = text_of(d, "token");
    const char* u = text_of(d, "qrcode_index_url");
    const bool ok = t[0] && strlen(t) < token_cap && !strncmp(u, "https://", 8) && strlen(u) < url_cap;
    snprintf(token, token_cap, "%s", ok ? t : "");
    snprintf(url, url_cap, "%s", ok ? u : "");
    cJSON_Delete(root);
    return ok;
}

fq_qr_state_t fq_parse_qr_state(const char* json, size_t len, char* redirect, size_t cap) {
    cJSON* root = cJSON_ParseWithLength(json, len);
    const cJSON* d = get(root, "data");
    const char* s = text_of(d, "status");
    const char* u = text_of(d, "redirect_url");
    snprintf(redirect, cap, "%s", strlen(u) < cap ? u : "");
    const fq_qr_state_t r = !strcmp(s, "new") ? FQ_QR_WAIT : !strcmp(s, "scanned") ? FQ_QR_SCANNED
                          : !strcmp(s, "confirmed") || !strcmp(s, "success") ? FQ_QR_CONFIRMED
                          : !strcmp(s, "expired") ? FQ_QR_EXPIRED : FQ_QR_ERROR;
    cJSON_Delete(root);
    return r;
}

/* ---- 账号书架缓存 / Account shelf cache ---- */

typedef struct { char magic[4]; uint32_t entry, n; } cloud_head_t;

bool fq_cloud_save(const fq_cloud_t* books, int n) {
    const cloud_head_t h = {{'F', 'Q', 'C', '1'}, sizeof(fq_cloud_t), (uint32_t)n};
    return save_file(FQ_CLOUD_PATH, &h, sizeof(h), books, sizeof(*books) * (size_t)n);
}

int fq_cloud_load(fq_cloud_t** out) {
    *out = NULL;
    FILE* f = open_saved(FQ_CLOUD_PATH);
    if (!f) return -1;
    cloud_head_t h;
    int n = -1;
    if (fread(&h, 1, sizeof(h), f) == sizeof(h) && !memcmp(h.magic, "FQC1", 4) && h.entry == sizeof(fq_cloud_t) &&
        h.n <= FQ_CLOUD_MAX) {
        fq_cloud_t* b = heap_caps_calloc(h.n ? h.n : 1, sizeof(*b), PSRAM);
        if (b && fread(b, sizeof(*b), h.n, f) == h.n) {
            n = (int)h.n;
            for (int i = 0; i < n; i++) b[i].id[FQ_ID_LEN - 1] = b[i].title[FQ_TITLE_LEN - 1] = b[i].author[FQ_AUTHOR_LEN - 1] = 0;
            *out = b;
        } else {
            heap_caps_free(b);
        }
    }
    fclose(f);
    return n;
}

/* ---- 同步记录 / Sync records ---- */

typedef struct { char magic[4]; uint32_t n; uint64_t account; } marks_head_t;

void fq_marks_load(uint64_t account, fq_marks_t* out) {
    memset(out, 0, sizeof(*out));
    FILE* f = open_saved(FQ_SYNC_PATH);
    if (!f) return;
    marks_head_t h;
    if (fread(&h, 1, sizeof(h), f) == sizeof(h) && !memcmp(h.magic, "FQS1", 4) && h.account == account &&
        h.n <= FQ_SHELF_MAX && fread(out->at, sizeof(out->at[0]), h.n, f) == h.n)
        out->n = (int)h.n;
    fclose(f);
}

bool fq_marks_save(uint64_t account, const fq_marks_t* m) {
    const marks_head_t h = {{'F', 'Q', 'S', '1'}, (uint32_t)m->n, account};
    return save_file(FQ_SYNC_PATH, &h, sizeof(h), m->at, sizeof(m->at[0]) * (size_t)m->n);
}

uint64_t fq_marks_get(const fq_marks_t* m, uint64_t book) {
    for (int i = 0; i < m->n; i++) if (m->at[i].book == book) return m->at[i].item;
    return 0;
}

// 最近同步的排最后，满了丢最前面的。/ The latest goes last; when full the first is dropped.
void fq_marks_set(fq_marks_t* m, uint64_t book, uint64_t item) {
    int i = 0;
    while (i < m->n && m->at[i].book != book) i++;
    if (i == m->n && m->n == FQ_SHELF_MAX) i = 0;
    if (i < m->n) {
        memmove(&m->at[i], &m->at[i + 1], sizeof(m->at[0]) * (size_t)(m->n - i - 1));
        m->n--;
    }
    m->at[m->n++] = (fq_mark_t){book, item};
}

/* ---- 阅读时间 / Reading times ---- */

typedef struct { uint32_t name, time; } read_time_t;
static struct {
    enum { T_UNKNOWN, T_ON, T_OFF } state;
    bool dirty;
    read_time_t at[TIMES_MAX];
} s_times;

// 只有 books/ 里的 TXT 有名字，其他是 0。/ Only a TXT in books/ has a name; anything else is 0.
static uint32_t time_name(const char* path) {
    const size_t dir = strlen(FQ_BOOKS_DIR "/");
    const char* ext = strrchr(path, '.');
    if (strncmp(path, FQ_BOOKS_DIR "/", dir) || !ext || strcasecmp(ext, ".txt")) return 0;
    const uint64_t h = fnv(FNV_START, path + dir, strlen(path + dir));
    const uint32_t n = (uint32_t)(h ^ h >> 32);
    return n ? n : 1;
}

static bool times_on(void) {
    if (s_times.state == T_UNKNOWN) {
        memset(&s_times, 0, sizeof(s_times));
        FILE* f = open_saved(FQ_TIMES_PATH);
        char magic[4] = "";
        s_times.state = f && fread(magic, 1, 4, f) == 4 && !memcmp(magic, "FQT1", 4) ? T_ON : T_OFF;
        if (s_times.state == T_ON && fread(s_times.at, sizeof(s_times.at), 1, f) != 1) memset(s_times.at, 0, sizeof(s_times.at));
        if (f) fclose(f);
    }
    return s_times.state == T_ON;
}

static bool times_save(void) { return save_file(FQ_TIMES_PATH, "FQT1", 4, s_times.at, sizeof(s_times.at)); }

void fq_times_enable(void) {
    if (times_on()) return;
    memset(&s_times, 0, sizeof(s_times));
    s_times.state = T_ON;
    s_times.dirty = !times_save();
}

void fq_time_mark(const char* path, uint32_t now) {
    const uint32_t name = time_name(path);
    if (!name || !times_on()) return;
    read_time_t* slot = &s_times.at[0];
    for (int i = 0; i < TIMES_MAX; i++) {
        if (s_times.at[i].name == name) { slot = &s_times.at[i]; break; }
        if (s_times.at[i].time < slot->time) slot = &s_times.at[i];
    }
    if (slot->name == name && slot->time == now) return;
    *slot = (read_time_t){name, now};
    s_times.dirty = true;
}

void fq_time_flush(void) {
    if (s_times.state == T_ON && s_times.dirty && times_save()) s_times.dirty = false;
}

uint32_t fq_time_get(const char* path) {
    const uint32_t name = time_name(path);
    if (name && times_on())
        for (int i = 0; i < TIMES_MAX; i++) if (s_times.at[i].name == name) return s_times.at[i].time;
    return 0;
}

void fq_account_forget(void) {
    static const char* const FILES[] = {FQ_CLOUD_PATH, FQ_SYNC_PATH, FQ_TIMES_PATH,
                                        FQ_CLOUD_PATH ".tmp", FQ_SYNC_PATH ".tmp", FQ_TIMES_PATH ".tmp"};
    for (size_t i = 0; i < sizeof(FILES) / sizeof(FILES[0]); i++) remove(FILES[i]);
    memset(&s_times, 0, sizeof(s_times));
    s_times.state = T_OFF;
}

/* ---- 章节对应 / Chapter matching ---- */

// 标题去掉所有空白后的散列：两边的空格、全角空格和换行不影响。
// A title's hash without any whitespace, so spaces, full-width spaces and line ends do not matter.
typedef struct { uint64_t h; int n; uint8_t part[2]; int parts; } title_hash_t;

static void hash_byte(title_hash_t* t, uint8_t c) {
    // U+3000 是 E3 80 80，U+00A0 是 C2 A0，U+FEFF 是 EF BB BF。/ The UTF-8 bytes of the wide blanks and the BOM.
    static const uint8_t WIDE[][3] = {{0xE3, 0x80, 0x80}, {0xEF, 0xBB, 0xBF}};
    if (t->parts == 2) {
        const uint8_t a = t->part[0], b = t->part[1];
        t->parts = 0;
        for (int i = 0; i < 2; i++) if (a == WIDE[i][0] && b == WIDE[i][1] && c == WIDE[i][2]) return;
        t->h = fnv(t->h, t->part, 2);
        t->n += 2;
    } else if (t->parts == 1) {
        const uint8_t a = t->part[0];
        if (a == 0xC2 && c == 0xA0) { t->parts = 0; return; }
        if ((a == 0xE3 && c == 0x80) || (a == 0xEF && c == 0xBB)) { t->part[1] = c; t->parts = 2; return; }
        t->parts = 0;
        t->h = fnv(t->h, &a, 1);
        t->n++;
    }
    if (c == 0xC2 || c == 0xE3 || c == 0xEF) { t->part[0] = c; t->parts = 1; return; }
    if (c <= ' ') return;
    t->h = fnv(t->h, &c, 1);
    t->n++;
}

static uint64_t hash_end(const title_hash_t* t) { return t->n > 0 && t->n <= TITLE_CAP ? t->h : 0; }
#define HASH_NEW ((title_hash_t){.h = FNV_START})

typedef struct { uint64_t item, title; } chapter_t;
typedef struct { uint64_t title; int32_t chapter; } by_title_t;
typedef struct { uint32_t offset; int32_t chapter, prev; } found_t;

typedef struct { FILE* f; uint8_t* buf; size_t at, len; bool bad; } reader_t;

static int next_byte(reader_t* r) {
    if (r->at == r->len) {
        r->len = fread(r->buf, 1, CHUNK, r->f);
        r->at = 0;
        if (!r->len) { r->bad = r->bad || ferror(r->f); return -1; }
    }
    return r->buf[r->at++];
}

static int hex4(reader_t* r) {
    int v = 0;
    for (int i = 0; i < 4; i++) {
        const int c = next_byte(r);
        const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) return -1;
        v = v << 4 | d;
    }
    return v;
}

static void put_utf8(char* out, size_t cap, size_t* n, uint32_t c) {
    char b[4];
    int k = 0;
    if (c < 0x80) b[k++] = (char)c;
    else if (c < 0x800) { b[k++] = (char)(0xC0 | c >> 6); b[k++] = (char)(0x80 | (c & 63)); }
    else if (c < 0x10000) { b[k++] = (char)(0xE0 | c >> 12); b[k++] = (char)(0x80 | (c >> 6 & 63)); b[k++] = (char)(0x80 | (c & 63)); }
    else { b[k++] = (char)(0xF0 | c >> 18); b[k++] = (char)(0x80 | (c >> 12 & 63)); b[k++] = (char)(0x80 | (c >> 6 & 63)); b[k++] = (char)(0x80 | (c & 63)); }
    for (int i = 0; i < k && *n + 1 < cap; i++) out[(*n)++] = b[i];
}

// 读一个字符串（开头的引号已经读过），放不下的截掉。/ Read a string whose opening quote was consumed, cutting what does
// not fit.
static bool json_string(reader_t* r, char* out, size_t cap) {
    size_t n = 0;
    uint32_t high = 0;
    for (int c; (c = next_byte(r)) >= 0;) {
        if (c == '"') { out[n] = 0; return true; }
        if (c != '\\') { if (n + 1 < cap) out[n++] = (char)c; continue; }
        c = next_byte(r);
        if (c == 'u') {
            const int v = hex4(r);
            if (v < 0) return false;
            if (v >= 0xD800 && v < 0xDC00) { high = (uint32_t)v; continue; }
            put_utf8(out, cap, &n, v >= 0xDC00 && v < 0xE000 && high ? 0x10000 + ((high - 0xD800) << 10) + ((uint32_t)v - 0xDC00) : (uint32_t)v);
            high = 0;
        } else {
            put_utf8(out, cap, &n, c == 'n' || c == 't' || c == 'r' || c == 'b' || c == 'f' ? ' ' : c < 0 ? 0 : (uint32_t)c);
        }
    }
    return false;
}

// 按顺序取目录里每章的 itemId 和 title；out 为 NULL 时只数。出错返回 -1。
// Take each chapter's itemId and title in order; only count them when out is NULL. -1 on an error.
static int read_catalog(const char* path, uint8_t* buf, chapter_t* out, int cap) {
    FILE* f = fopen(path, "rb");
    if (!f) return -1;
    reader_t r = {.f = f, .buf = buf};
    char s[TITLE_CAP * 2], key[16] = "";
    uint64_t item = 0, title = 0;
    int n = 0;
    bool value = false, ok = true;
    for (int c; ok && (c = next_byte(&r)) >= 0;) {
        if (c == '"') {
            ok = json_string(&r, s, sizeof(s));
            if (!value) { fq_copy(key, sizeof(key), s); continue; }
            if (!strcmp(key, "itemId")) item = fq_id(s);
            else if (!strcmp(key, "title")) {
                title_hash_t h = HASH_NEW;
                for (const char* p = s; *p; p++) hash_byte(&h, (uint8_t)*p);
                title = hash_end(&h);
            }
        } else if (c == ':') {
            value = true;
        } else if (c == ',' || c == '{' || c == '[') {
            value = false;
        } else if (c == '}') {
            if (item && n < CHAPTERS_MAX) {
                if (out && n < cap) out[n] = (chapter_t){item, title};
                n++;
            }
            item = title = 0;
            value = false;
        }
    }
    ok = ok && !r.bad;
    fclose(f);
    return ok ? n : -1;
}

static int cmp_title(const void* a, const void* b) {
    const by_title_t *x = a, *y = b;
    if (x->title != y->title) return x->title < y->title ? -1 : 1;
    // 同名的从后往前：同一行只能算其中一章。/ Same titles run backwards, so one line counts for one chapter only.
    return y->chapter - x->chapter;
}

// 逐行找标题，取“章节顺序和文件顺序都递增”的最长一串：正文里偶然出现的标题、重名和开头的目录都由前后章节排除。
// Find titles line by line and keep the longest run increasing in both chapter and file order: chance mentions, repeated
// titles and a leading table of contents are ruled out by the neighbours.
typedef struct {
    const by_title_t* index;
    int n;
    found_t* found;
    int found_n, found_cap;
    int32_t* tail;
    int tails;
    uint32_t last;   // 上一个标题行 / The previous title line
} matcher_t;

static void match_line(matcher_t* m, uint64_t h, uint32_t offset) {
    int lo = 0, hi = m->n;
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        if (m->index[mid].title < h) lo = mid + 1; else hi = mid;
    }
    int end = lo;
    while (end < m->n && m->index[end].title == h) end++;
    if (end == lo || end - lo > SAME_TITLE_MAX) return;
    bool taken = false;
    for (; lo < end && m->found_n < m->found_cap; lo++) {
        const int32_t c = m->index[lo].chapter;
        int a = 0, b = m->tails;
        while (a < b) {
            const int mid = (a + b) / 2;
            if (m->found[m->tail[mid]].chapter < c) a = mid + 1; else b = mid;
        }
        if (a < m->tails) {
            // 正文开头又写一遍标题（中间没有别的标题）：章从前一个算起。/ The heading repeated at the start of the text, with no
            // other title in between: the chapter starts at the first one.
            const found_t* old = &m->found[m->tail[a]];
            if (old->chapter == c && old->offset == m->last && offset - old->offset < REPEAT_GAP) continue;
        }
        m->found[m->found_n] = (found_t){offset, c, a ? m->tail[a - 1] : -1};
        m->tail[a] = m->found_n++;
        taken = true;
        if (a == m->tails) m->tails++;
    }
    if (taken) m->last = offset;
}

typedef struct { char magic[4]; uint32_t n, size, pad; } map_head_t;

static void map_path(const char* id, char* out, size_t cap) { snprintf(out, cap, FQ_MAP_DIR "/%s", id); }

esp_err_t fq_map_build(const char* id, const char* catalog, const char* txt) {
    if (!fq_id(id) || strlen(id) >= FQ_ID_LEN) return ESP_ERR_INVALID_ARG;
    uint8_t* buf = heap_caps_malloc(CHUNK, PSRAM);
    if (!buf) return ESP_ERR_NO_MEM;
    const int n = read_catalog(catalog, buf, NULL, 0);
    if (n <= 0) { heap_caps_free(buf); return n < 0 ? ESP_ERR_INVALID_RESPONSE : ESP_FAIL; }
    // 一次要齐，免得在堆里留下零碎的洞。/ Taken in one block so the heap is not left with small holes.
    const size_t found_cap = (size_t)n * 6 + 1024;
    const size_t need = (size_t)n * (sizeof(chapter_t) + sizeof(by_title_t) + sizeof(fq_map_entry_t) + sizeof(int32_t)) + found_cap * sizeof(found_t);
    uint8_t* mem = heap_caps_malloc(need, PSRAM);
    FILE* f = mem ? fopen(txt, "rb") : NULL;
    esp_err_t err = !mem ? ESP_ERR_NO_MEM : !f ? ESP_ERR_INVALID_RESPONSE : ESP_OK;
    if (err == ESP_OK) {
        chapter_t* ch = (chapter_t*)mem;
        by_title_t* index = (by_title_t*)(ch + n);
        fq_map_entry_t* out = (fq_map_entry_t*)(index + n);
        found_t* found = (found_t*)(out + n);
        int32_t* tail = (int32_t*)(found + found_cap);
        if (read_catalog(catalog, buf, ch, n) != n) err = ESP_ERR_INVALID_RESPONSE;
        int titles = 0;
        for (int i = 0; err == ESP_OK && i < n; i++) {
            out[i] = (fq_map_entry_t){ch[i].item, FQ_NO_OFFSET, 0};
            if (ch[i].title) index[titles++] = (by_title_t){ch[i].title, i};
        }
        if (err == ESP_OK) qsort(index, (size_t)titles, sizeof(*index), cmp_title);
        matcher_t m = {.index = index, .n = titles, .found = found, .found_cap = (int)found_cap, .tail = tail};
        reader_t r = {.f = f, .buf = buf};
        uint32_t at = 0, start = 0;
        title_hash_t line = HASH_NEW;
        for (int c = 0; err == ESP_OK && c >= 0;) {
            c = next_byte(&r);
            if (c >= 0) at++;
            if (c >= 0 && c != '\n') { hash_byte(&line, (uint8_t)c); continue; }
            const uint64_t h = hash_end(&line);
            if (h) match_line(&m, h, start);
            start = at;
            line = HASH_NEW;
        }
        if (r.bad) err = ESP_ERR_INVALID_RESPONSE;
        if (err == ESP_OK) {
            for (int i = m.tails ? tail[m.tails - 1] : -1; i >= 0; i = found[i].prev) out[found[i].chapter].offset = found[i].offset;
            const map_head_t h = {{'F', 'Q', 'M', '1'}, (uint32_t)n, at, 0};
            char path[96];
            map_path(id, path, sizeof(path));
            ensure_dir();
            mkdir(FQ_MAP_DIR, 0775);
            if (!save_file(path, &h, sizeof(h), out, sizeof(*out) * (size_t)n)) err = ESP_ERR_INVALID_RESPONSE;
        }
    }
    if (f) fclose(f);
    heap_caps_free(mem);
    heap_caps_free(buf);
    return err;
}

bool fq_map_load(const char* id, uint32_t txt_size, fq_map_t* out) {
    memset(out, 0, sizeof(*out));
    if (!fq_id(id) || strlen(id) >= FQ_ID_LEN) return false;
    char path[96];
    map_path(id, path, sizeof(path));
    FILE* f = open_saved(path);
    if (!f) return false;
    map_head_t h;
    if (fread(&h, 1, sizeof(h), f) == sizeof(h) && !memcmp(h.magic, "FQM1", 4) && h.n && h.n <= CHAPTERS_MAX && h.size == txt_size) {
        out->at = heap_caps_malloc(sizeof(*out->at) * h.n, PSRAM);
        if (out->at && fread(out->at, sizeof(*out->at), h.n, f) == h.n) {
            out->n = (int)h.n;
            out->size = h.size;
        } else {
            fq_map_free(out);
        }
    }
    fclose(f);
    return out->n > 0;
}

void fq_map_free(fq_map_t* m) {
    heap_caps_free(m->at);
    memset(m, 0, sizeof(*m));
}

int fq_map_at(const fq_map_t* m, uint32_t pos) {
    int best = -1;
    for (int i = 0; i < m->n; i++)
        if (m->at[i].offset != FQ_NO_OFFSET && m->at[i].offset <= pos) best = i;
    return best;
}

int fq_map_find(const fq_map_t* m, uint64_t item) {
    for (int i = 0; item && i < m->n; i++) if (m->at[i].item == item) return i;
    return -1;
}

void fq_line_at(const char* txt, uint32_t offset, char* out, size_t cap) {
    out[0] = 0;
    FILE* f = fopen(txt, "rb");
    if (!f) return;
    char line[TITLE_CAP + 1];
    const size_t n = fseek(f, (long)offset, SEEK_SET) == 0 ? fread(line, 1, sizeof(line) - 1, f) : 0;
    fclose(f);
    line[n] = 0;
    line[strcspn(line, "\r\n")] = 0;
    char* p = line;
    if (!strncmp(p, "\xEF\xBB\xBF", 3)) p += 3;
    while (*p == ' ' || *p == '\t' || !strncmp(p, "\xE3\x80\x80", 3)) p += *p == ' ' || *p == '\t' ? 1 : 3;
    fq_copy(out, cap, p);
}

/* ---- 规则 / Rules ---- */

fq_do_t fq_decide(const fq_sides_t* s, bool* phone) {
    *phone = false;
    if (s->local == s->cloud) return !s->local || s->mark == s->local ? FQ_DO_NOTHING : FQ_DO_RECORD;
    if (!s->cloud) {
        // 云端没有这本的进度：第一次先问，之后往后读了就传。/ No cloud position: ask the first time, then upload progress.
        if (s->mark == s->local) return FQ_DO_NOTHING;
        return s->mark && s->local_time ? FQ_DO_UPLOAD : FQ_DO_ASK;
    }
    if (s->local && s->mark == s->cloud) return s->local_time ? FQ_DO_UPLOAD : FQ_DO_ASK;
    if (!s->cloud_here) return FQ_DO_MISSING;
    *phone = !s->local || s->mark == s->local || s->cloud_time >= s->local_time;
    return FQ_DO_ASK;
}
