/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：番茄小说在 TF 卡上的数据（书架、榜单缓存）和服务器回应的解析。不联网，主机测试
 * tools/fanqie_host_test.c。
 *
 * English: Fanqie data on the TF card (shelf, rank cache, covers) and parsing of server replies. No networking; host
 * test tools/fanqie_host_test.c.
 *
 * 冻结：书架先写 .tmp 再换名；大块内存都在 PSRAM，用完就放。
 * Frozen: the shelf is written to .tmp and renamed; large buffers live in PSRAM and are freed after use.
 */

#include "fanqie.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "cJSON.h"
#include "esp_heap_caps.h"
#include "fanqie_default.h"

#define FILE_MAX (256 * 1024)
#define PSRAM (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)

/* ---- 小工具 / Helpers ---- */

void fq_copy(char* out, size_t cap, const char* in) {
    if (!cap) return;
    size_t n = strlen(in);
    if (n >= cap) {
        n = cap - 1;
        while (n && ((unsigned char)in[n] & 0xC0) == 0x80) n--;
    }
    memmove(out, in, n);
    out[n] = 0;
}

void fq_wipe(void* p, size_t n) {
    volatile uint8_t* b = p;
    while (n--) *b++ = 0;
}

void fq_escape(const char* in, char* out, size_t cap, bool keep_slash) {
    static const char hex[] = "0123456789ABCDEF";
    size_t o = 0;
    for (const unsigned char* p = (const unsigned char*)in; *p && o + 3 < cap; p++) {
        const unsigned char c = *p;
        if ((c < 128 && isalnum(c)) || strchr("-_.~", c) || (keep_slash && c == '/')) out[o++] = (char)c;
        else { out[o++] = '%'; out[o++] = hex[c >> 4]; out[o++] = hex[c & 15]; }
    }
    out[o] = 0;
}

static const cJSON* get(const cJSON* o, const char* key) { return cJSON_GetObjectItemCaseSensitive(o, key); }

// 数字有时写成字符串。/ Numbers sometimes come as strings.
static int num(const cJSON* o, const char* key) {
    const cJSON* v = get(o, key);
    const double d = cJSON_IsNumber(v) ? v->valuedouble : cJSON_IsString(v) && v->valuestring ? strtod(v->valuestring, NULL) : 0;
    return d > 0 && d < 2e9 ? (int)d : 0;
}

static uint16_t num16(const cJSON* o, const char* key) {
    const int v = num(o, key);
    return (uint16_t)(v > UINT16_MAX ? UINT16_MAX : v);
}

static void str(const cJSON* o, const char* key, char* out, size_t cap) {
    const cJSON* v = get(o, key);
    fq_copy(out, cap, cJSON_IsString(v) && v->valuestring ? v->valuestring : "");
}

// 地址截断就没法用，太长宁可不要。/ A cut address is useless; leave it empty when too long.
static void str_whole(const cJSON* o, const char* key, char* out, size_t cap) {
    const cJSON* v = get(o, key);
    const bool ok = cJSON_IsString(v) && v->valuestring && strlen(v->valuestring) < cap;
    snprintf(out, cap, "%s", ok ? v->valuestring : "");
}

// 书号只收数字：它会进地址和文件名。/ Ids are digits only, as they go into addresses and file names.
static bool id_ok(const char* id) { return id[0] && strspn(id, "0123456789") == strlen(id); }

/* ---- 设置 / Settings ---- */

bool fq_url_tidy(char* url, size_t cap, bool store) {
    const char* p = url;
    while (*p == ' ') p++;
    memmove(url, p, strlen(p) + 1);
    size_t n = strlen(url);
    while (n && (url[n - 1] == ' ' || url[n - 1] == '/')) url[--n] = 0;
    if (!n || !strcmp(url, "http:") || !strcmp(url, "https:")) { url[0] = 0; return true; }
    for (const char* c = url; *c; c++) if ((unsigned char)*c <= ' ' || strchr("\"<>\\", *c)) return false;
    const char* mark = strstr(url, "://");
    if (!mark) {
        if (cap < 10 || n >= cap - 8) return false;
        for (size_t i = n + 1; i--;) url[i + 8] = url[i];
        memcpy(url, "https://", 8);
    } else if (strncmp(url, "http://", 7) && strncmp(url, "https://", 8)) {
        return false;
    }
    char* host = strstr(url, "://") + 3;
    if (!*host || *host == '/' || *host == '?') return false;
    char* api = store ? strstr(host, "/api/") : NULL;
    if (api) *api = 0;
    return true;
}

size_t fq_server_encode(const fq_server_t* s, char* out, size_t cap) {
    const int n = snprintf(out, cap, "%s\n%s\n%s\n", s->url, s->pass, s->store);
    return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}

bool fq_server_decode(const char* text, size_t len, fq_server_t* out) {
    memset(out, 0, sizeof(*out));
    char* const field[3] = {out->url, out->pass, out->store};
    const size_t cap[3] = {sizeof(out->url), sizeof(out->pass), sizeof(out->store)};
    size_t at = 0;
    for (int i = 0; i < 3; i++) {
        size_t n = 0;
        while (at + n < len && text[at + n] != '\n') n++;
        if (at + n >= len || n >= cap[i]) { fq_wipe(out, sizeof(*out)); return false; }
        memcpy(field[i], text + at, n);
        at += n + 1;
    }
    return true;
}

bool fq_has_default(void) {
    return FQ_DEFAULT_URL_LEN > 0 && FQ_DEFAULT_URL_LEN < FQ_URL_LEN && FQ_DEFAULT_PASS_LEN < FQ_PASS_LEN;
}

static void unmask(char* out, const uint8_t* in, size_t n) {
    for (size_t i = 0; i < n; i++) out[i] = (char)(in[i] ^ FQ_DEFAULT_KEY[i % 32]);
    out[n] = 0;
}

bool fq_server_resolve(const fq_server_t* in, fq_server_t* out) {
    *out = *in;
    if (!out->store[0]) fq_copy(out->store, sizeof(out->store), FQ_DEFAULT_STORE);
    if (out->url[0]) return true;
    // 地址和密码成对用默认的，单独填的密码不算数。/ Address and password default as a pair; a password alone does not count.
    fq_wipe(out->pass, sizeof(out->pass));
    if (!fq_has_default()) return false;
    unmask(out->url, FQ_DEFAULT_URL, FQ_DEFAULT_URL_LEN);
    unmask(out->pass, FQ_DEFAULT_PASS, FQ_DEFAULT_PASS_LEN);
    return true;
}

/* ---- 服务器回应 / Server replies ---- */

int fq_parse_search(const char* json, size_t len, fq_book_t* out, int max) {
    cJSON* root = cJSON_ParseWithLength(json, len);
    const cJSON* items = get(root, "items");
    int n = cJSON_IsArray(items) ? 0 : -1;
    const cJSON* it;
    if (n == 0) cJSON_ArrayForEach(it, items) {
        if (n >= max) break;
        const cJSON* raw = get(it, "raw");
        fq_book_t* b = &out[n];
        memset(b, 0, sizeof(*b));
        str(it, "book_id", b->id, sizeof(b->id));
        str(it, "title", b->title, sizeof(b->title));
        if (!b->title[0]) str(raw, "book_name", b->title, sizeof(b->title));
        str(it, "author", b->author, sizeof(b->author));
        str(raw, "category", b->category, sizeof(b->category));
        str(raw, "abstract", b->intro, sizeof(b->intro));
        str_whole(raw, "thumb_url", b->cover, sizeof(b->cover));
        b->chapters = num16(raw, "serial_count");
        b->words = (uint32_t)num(raw, "word_number");
        // update_status 为 0 是已完结，可能是数字也可能是字符串。/ update_status 0 means completed, as a number or string.
        const cJSON* st = get(raw, "update_status");
        b->finished = (cJSON_IsNumber(st) && st->valueint == 0) || (cJSON_IsString(st) && !strcmp(st->valuestring, "0"));
        if (id_ok(b->id) && b->title[0]) n++;
    }
    cJSON_Delete(root);
    return n;
}

bool fq_json_running(const char* json, size_t len) {
    cJSON* root = cJSON_ParseWithLength(json, len);
    const bool running = cJSON_IsTrue(get(root, "running"));
    cJSON_Delete(root);
    return running;
}

void fq_parse_updates(const char* json, size_t len, fq_shelf_t* shelf, int n, uint8_t* found) {
    cJSON* root = cJSON_ParseWithLength(json, len);
    static const char* const LISTS[] = {"updates", "no_updates"};
    for (int l = 0; l < 2; l++) {
        const cJSON* row;
        cJSON_ArrayForEach(row, get(root, LISTS[l])) {
            char id[FQ_ID_LEN];
            str(row, "book_id", id, sizeof(id));
            // 服务器上的份数和番茄的目录取大；has_update 说的是服务器自己那份，和本机无关。/ The larger of the server's
            // copy and Fanqie's directory; has_update is about the server's own copy, not ours.
            const uint16_t remote = num16(row, "remote_total"), local = num16(row, "local_total");
            const uint16_t total = remote > local ? remote : local;
            for (int i = 0; total && i < n; i++)
                if (!strcmp(shelf[i].id, id)) { shelf[i].remote = total; found[i] = 1; }
        }
    }
    cJSON_Delete(root);
}

bool fq_parse_job(const char* json, size_t len, fq_job_t* out) {
    memset(out, 0, sizeof(*out));
    out->id = -1;
    cJSON* root = cJSON_ParseWithLength(json, len);
    const cJSON* items = get(root, "items");
    const cJSON* job = cJSON_IsArray(items) ? cJSON_GetArrayItem(items, 0) : root;
    const cJSON* id = get(job, "id");
    if (cJSON_IsNumber(id)) out->id = id->valueint;
    str(job, "state", out->state, sizeof(out->state));
    str(job, "title", out->title, sizeof(out->title));
    out->chapters = num(get(job, "progress"), "chapter_total");
    const cJSON* f = get(job, "format_options");
    const cJSON* b = get(job, "book_name_options");
    out->need_format = f && !cJSON_IsNull(f);
    out->need_name = b && !cJSON_IsNull(b);
    cJSON_Delete(root);
    return out->id >= 0;
}

bool fq_parse_library(const char* json, size_t len, const char* title, char* rel, size_t rel_cap, char* dir, size_t dir_cap) {
    rel[0] = 0;
    if (dir) dir[0] = 0;
    char want[FQ_TITLE_LEN + 8];
    snprintf(want, sizeof(want), "%s.txt", title);
    cJSON* root = cJSON_ParseWithLength(json, len);
    const cJSON* it;
    cJSON_ArrayForEach(it, get(root, "items")) {
        char kind[8], ext[8], name[FQ_TITLE_LEN + 8];
        str(it, "kind", kind, sizeof(kind));
        str(it, "ext", ext, sizeof(ext));
        str(it, "name", name, sizeof(name));
        if (!strcmp(kind, "dir") && dir && !dir[0]) str_whole(it, "rel_path", dir, dir_cap);
        if (strcmp(kind, "file") || strcmp(ext, "txt")) continue;
        // 服务器按“包含”过滤，书名是别的书名一部分时会一起出来：正好相等的优先，否则用第一个。/ The server filters by
        // "contains", so a title inside another one brings both: an exact name wins, else the first.
        const bool exact = !strcmp(name, want);
        if (exact || !rel[0]) str_whole(it, "rel_path", rel, rel_cap);
        if (exact) break;
    }
    cJSON_Delete(root);
    return rel[0] != 0;
}

/* ---- 文件 / Files ---- */

static bool exists(const char* path) {
    struct stat st;
    return stat(path, &st) == 0;
}

static cJSON* read_json(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    cJSON* root = NULL;
    const long n = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    char* buf = n > 0 && n <= FILE_MAX && fseek(f, 0, SEEK_SET) == 0 ? heap_caps_malloc((size_t)n + 1, PSRAM) : NULL;
    if (buf && fread(buf, 1, (size_t)n, f) == (size_t)n) root = cJSON_ParseWithLength(buf, (size_t)n);
    heap_caps_free(buf);
    fclose(f);
    return root;
}

/* ---- 书架 / Shelf ---- */

bool fq_cover_path(const char* file, char* out, size_t cap) {
    return snprintf(out, cap, FQ_COVER_DIR "/%s.img", file) < (int)cap;
}

// 文件名里没有路径分隔符和控制字符。/ A file name without path separators or control characters.
static bool file_ok(const char* file) {
    if (!file[0] || file[0] == '.') return false;
    for (const char* p = file; *p; p++) if ((unsigned char)*p < 32 || strchr("/\\:*?\"<>|", *p)) return false;
    return true;
}

int fq_shelf_load(fq_shelf_t* out, int max) {
    cJSON* root = read_json(FQ_SHELF_PATH);
    // 正式文件不在（掉电停在删旧和改名之间）才用 .tmp。/ Use .tmp only when the file itself is gone (power lost between
    // the delete and the rename).
    if (!root && !exists(FQ_SHELF_PATH)) root = read_json(FQ_SHELF_PATH ".tmp");
    const bool books = exists(FQ_BOOKS_DIR);
    int n = 0;
    const cJSON* it;
    cJSON_ArrayForEach(it, get(root, "books")) {
        if (n >= max) break;
        fq_shelf_t* b = &out[n];
        memset(b, 0, sizeof(*b));
        str(it, "id", b->id, sizeof(b->id));
        str(it, "title", b->title, sizeof(b->title));
        str(it, "author", b->author, sizeof(b->author));
        str(it, "file", b->file, sizeof(b->file));
        b->chapters = num16(it, "chapters");
        b->remote = num16(it, "remote");
        b->missing = get(it, "missing") ? num(it, "missing") : -1;
        if (!id_ok(b->id) || !file_ok(b->file)) continue;
        char path[300];
        snprintf(path, sizeof(path), FQ_BOOKS_DIR "/%s", b->file);
        if (books && !exists(path)) {
            if (fq_cover_path(b->file, path, sizeof(path))) remove(path);
            continue;
        }
        n++;
    }
    cJSON_Delete(root);
    return n;
}

bool fq_shelf_save(const fq_shelf_t* books, int n) {
    cJSON* root = cJSON_CreateObject();
    cJSON* arr = root ? cJSON_AddArrayToObject(root, "books") : NULL;
    bool ok = arr != NULL;
    for (int i = 0; ok && i < n; i++) {
        cJSON* o = cJSON_CreateObject();
        ok = o && cJSON_AddStringToObject(o, "id", books[i].id) && cJSON_AddStringToObject(o, "title", books[i].title) &&
             cJSON_AddStringToObject(o, "author", books[i].author) && cJSON_AddStringToObject(o, "file", books[i].file) &&
             cJSON_AddNumberToObject(o, "chapters", books[i].chapters) && cJSON_AddNumberToObject(o, "remote", books[i].remote) &&
             (books[i].missing < 0 || cJSON_AddNumberToObject(o, "missing", books[i].missing));
        if (ok) cJSON_AddItemToArray(arr, o);
        else cJSON_Delete(o);
    }
    char* text = ok ? cJSON_PrintUnformatted(root) : NULL;
    cJSON_Delete(root);
    if (!text) return false;
    mkdir(FQ_CARD "/.treader", 0775);
    mkdir(FQ_DIR, 0775);
    FILE* f = fopen(FQ_SHELF_PATH ".tmp", "wb");
    const size_t len = strlen(text);
    ok = f && fwrite(text, 1, len, f) == len;
    if (f && fclose(f)) ok = false;
    cJSON_free(text);
    if (!ok) { remove(FQ_SHELF_PATH ".tmp"); return false; }
    remove(FQ_SHELF_PATH);
    return rename(FQ_SHELF_PATH ".tmp", FQ_SHELF_PATH) == 0;
}

int fq_count_missing(const char* path) {
    static const char MARK[] = "[本章下载失败]";
    enum { CHUNK = 32 * 1024, LINE = 64 };
    FILE* f = fopen(path, "rb");
    char* buf = f ? heap_caps_malloc(CHUNK, PSRAM) : NULL;
    if (!buf) { if (f) fclose(f); return -1; }
    // 只留每行开头一小段来比，长行不会是它。/ Keep only the start of each line to compare; a long line is never it.
    char line[LINE];
    size_t n = 0, got;
    int count = 0;
    do {
        got = fread(buf, 1, CHUNK, f);
        // 读完了补一个换行，收掉最后一行。/ At the end a newline closes the last line.
        const size_t len = got ? got : 1;
        if (!got) buf[0] = '\n';
        for (size_t i = 0; i < len; i++) {
            if (buf[i] != '\n') { if (n < LINE) line[n++] = buf[i]; continue; }
            size_t a = 0, b = n;
            while (a < b && (line[a] == ' ' || line[a] == '\t' || (b - a >= 3 && !memcmp(line + a, "　", 3))))
                a += line[a] == ' ' || line[a] == '\t' ? 1 : 3;
            while (b > a && (line[b - 1] == ' ' || line[b - 1] == '\r')) b--;
            count += b - a == sizeof(MARK) - 1 && !memcmp(line + a, MARK, b - a);
            n = 0;
        }
    } while (got);
    const bool bad = ferror(f);
    heap_caps_free(buf);
    fclose(f);
    return bad ? -1 : count;
}

void fq_file_name(const char* title, const char* id, char* out, size_t cap) {
    char base[FQ_TITLE_LEN];
    fq_copy(base, sizeof(base), title);
    for (char* p = base; *p; p++) if ((unsigned char)*p < 32 || strchr("/\\:*?\"<>|", *p)) *p = '_';
    size_t n = strlen(base);
    while (n && (base[n - 1] == ' ' || base[n - 1] == '.')) base[--n] = 0;
    if (base[0] == '.') base[0] = '_';
    if (!base[0]) snprintf(base, sizeof(base), "book");
    snprintf(out, cap, "%s.txt", base);
    char path[300];
    snprintf(path, sizeof(path), FQ_BOOKS_DIR "/%s", out);
    if (!exists(path)) return;
    const size_t k = strlen(id);
    snprintf(out, cap, "%s_%s.txt", base, id + (k > 6 ? k - 6 : 0));
}

/* ---- 书城 / Store ---- */

static uint32_t fnv(const char* s) {
    uint32_t h = 2166136261u;
    while (*s) { h ^= (uint8_t)*s++; h *= 16777619u; }
    return h;
}

void fq_rank_path(const fq_cat_t* cat, char* out, size_t cap) {
    snprintf(out, cap, FQ_STORE_DIR "/c_%08lx.json", (unsigned long)fnv(cat->url));
}

int fq_index_load(fq_cat_t* out, int max, char* date, size_t date_cap) {
    if (date) date[0] = 0;
    cJSON* root = read_json(FQ_INDEX_PATH);
    if (!root) return -1;
    if (date) str(root, "date", date, date_cap);
    int n = 0;
    const cJSON* it;
    cJSON_ArrayForEach(it, get(root, "types")) {
        if (n >= max) break;
        fq_cat_t* c = &out[n];
        char channel[12];
        str(it, "type", c->name, sizeof(c->name));
        str(it, "channel", channel, sizeof(channel));
        str_whole(it, "url", c->url, sizeof(c->url));
        c->male = !strcmp(channel, "male");
        // “all”是 1 MB 的全量文件，没有频道，不用。/ "all" is the 1 MB full file without a channel; skipped.
        if (c->name[0] && c->url[0] && channel[0]) n++;
    }
    cJSON_Delete(root);
    return n;
}

int fq_rank_load(const fq_cat_t* cat, fq_book_t* out, int max) {
    char path[96];
    fq_rank_path(cat, path, sizeof(path));
    cJSON* root = read_json(path);
    if (!root) return -1;
    // 书在 books 或者 categories[0].books 里。/ Books sit in books or categories[0].books.
    const cJSON* books = get(root, "books");
    if (!cJSON_IsArray(books)) books = get(cJSON_GetArrayItem(get(root, "categories"), 0), "books");
    int n = 0;
    const cJSON* it;
    cJSON_ArrayForEach(it, books) {
        if (n >= max) break;
        fq_book_t* b = &out[n];
        memset(b, 0, sizeof(*b));
        char url[160];
        str(it, "url", url, sizeof(url));
        const char* id = strstr(url, "/page/");
        if (id) snprintf(b->id, sizeof(b->id), "%.*s", (int)strspn(id + 6, "0123456789"), id + 6);
        str(it, "title", b->title, sizeof(b->title));
        str(it, "author", b->author, sizeof(b->author));
        str(it, "reads", b->reads, sizeof(b->reads));
        str(it, "intro", b->intro, sizeof(b->intro));
        str_whole(it, "cover", b->cover, sizeof(b->cover));
        fq_copy(b->category, sizeof(b->category), cat->name);
        if (id_ok(b->id) && b->title[0]) n++;
    }
    cJSON_Delete(root);
    return n;
}

void fq_rank_drop(void) {
    DIR* d = opendir(FQ_STORE_DIR);
    if (!d) return;
    char path[320];
    for (struct dirent* e; (e = readdir(d));) {
        if (strncmp(e->d_name, "c_", 2)) continue;
        snprintf(path, sizeof(path), FQ_STORE_DIR "/%.255s", e->d_name);
        remove(path);
    }
    closedir(d);
}

bool fq_store_base(const char* store, int i, char* out, size_t cap) {
    if (i == 0) return snprintf(out, cap, "%s", store) < (int)cap;
    // github.io 连不上时，同一仓库 main 分支的文件可以从 jsDelivr 取。/ When github.io cannot be reached, the same files on
    // the repo's main branch come from jsDelivr.
    static const char* const HOSTS[] = {"fastly", "gcore", "cdn"};
    if (i > (int)(sizeof(HOSTS) / sizeof(HOSTS[0]))) return false;
    const char* owner = strstr(store, "://");
    const char* dot = owner ? strstr(owner + 3, ".github.io/") : NULL;
    if (!dot || strchr(dot + 11, '/') || !dot[11]) return false;
    owner += 3;
    return snprintf(out, cap, "https://%s.jsdelivr.net/gh/%.*s/%s@main", HOSTS[i - 1], (int)(dot - owner), owner, dot + 11) <
           (int)cap;
}

bool fq_cover_jpeg(const char* url, char* out, size_t cap) {
    out[0] = 0;
    // novel-pic-r 是受限的桶，没有不带签名的地址。/ novel-pic-r is a restricted bucket with no unsigned addresses.
    if (strstr(url, "/novel-pic-r/")) return true;
    const char* key = strstr(url, "/novel-pic/");
    if (!key) return false;
    key += strlen("/novel-pic/");
    const size_t n = strcspn(key, "~?/");
    if (!n || snprintf(out, cap, "https://p6-novel.byteimg.com/img/novel-pic/%.*s~300x400.jpeg", (int)n, key) >= (int)cap)
        out[0] = 0;
    return true;
}
