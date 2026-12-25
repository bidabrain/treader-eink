/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：StarDict 查词。索引文件 .tdx 放在字典旁边：32 字节文件头（"TRDX"、版本、方向、标志、间隔、各文件大小和条数），
 * 后面是 .idx、.syn 每隔 32 条的字节位置，全是小端；文件大小对不上就重建。查词先在这些位置上二分，再顺着读一小段；
 * 释义只解压 dictzip 里用到的那一块。
 * English: StarDict lookup. The .tdx index sits beside the dictionary: a 32-byte header ("TRDX", version, direction,
 * flags, step, file sizes and counts) followed by the byte position of every 32nd entry of .idx and .syn, all
 * little-endian; it is rebuilt when a file size differs. A lookup bisects those positions and reads a short run;
 * definitions inflate only the dictzip chunk they need.
 *
 * 内存：查词和建索引共用一整块约 120 KB 的工作区（work_t），第一次用时申请，dict_release 整块还掉，中间不再零碎申请；
 * 另外只有位置表（不超过 128 KB，更大的留在卡上现读）和 dictzip 分块表。
 * Memory: lookups and indexing share one block of about 120 KB (work_t), taken on first use and returned whole by
 * dict_release with no small allocations in between; besides it only the position table (up to 128 KB, larger ones stay
 * on the card) and the dictzip chunk table are allocated.
 *
 * 冻结：内存有界、都在 PSRAM，整本不进内存，查一次词不留下任何分配；卡上的数字先查范围再用；字典原文件只读。
 * Frozen: bounded memory, all in PSRAM, never the whole dictionary, and no allocation left behind by a lookup; every
 * number from the card is range-checked; dictionary files are read-only.
 */
#include "dict.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "esp_heap_caps.h"
#include "miniz.h"
#include "../mem_pool.h"

#define PSRAM (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define HEAD 32u
#define STEP 32u
#define WORD_CAP 256u          // StarDict 的词不超过 255 字节 / StarDict words are under 256 bytes
#define READ_BLOCK 32768u
#define SCAN_BLOCK 4096u
#define TEXT_CAP 10240u        // 一次释义最多这么长 / Longest definition returned
#define DEF_CAP 16384u         // 单条释义最多读这么多 / Most bytes read from one entry
#define HITS 6
#define CACHE_SLOTS 256u
#define CHUNK_CAP 65536u       // dictzip 一块不到 64 KB；解压缓冲要是 2 的幂 / A dictzip chunk is under 64 KB; the buffer is a power of two
#define IN_BLOCK 4096u
#define TABLE_CAP 131072u      // 位置表不超过这么大才放进内存 / Position tables up to this size are kept in memory
#define CACHE_WORD 44u
#define FLAG_PREFERRED 1u
#define ORDER_IDX_BYTES 1u     // 按字节排序，不是 StarDict 的不分大小写 / Sorted bytewise, not case-insensitively
#define ORDER_SYN_BYTES 2u
#define ORDER_BAD 0x80u

static char s_root[128] = "/sdcard/dict";
static dict_info_t* s_list;
static int s_count;

static uint32_t le32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static void put32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = (uint8_t)(v >> (8 * i)); }

static int fold(unsigned char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int cmp_ci(const char* a, const char* b) {
    while (*a && fold((unsigned char)*a) == fold((unsigned char)*b)) { a++; b++; }
    return fold((unsigned char)*a) - fold((unsigned char)*b);
}
static int cmp_star(const char* a, const char* b) {
    const int d = cmp_ci(a, b);
    return d ? d : strcmp(a, b);
}

static bool full_path(char* out, size_t cap, const char* base, const char* ext) {
    return snprintf(out, cap, "%s%s", base, ext) < (int)cap;
}
static uint32_t file_size(const char* base, const char* ext) {
    char p[300];
    struct stat st;
    if (!full_path(p, sizeof(p), base, ext) || stat(p, &st) != 0 || st.st_size <= 0 || st.st_size > INT32_MAX) return 0;
    return (uint32_t)st.st_size;
}
static FILE* open_file(const char* base, const char* ext, const char* mode) {
    char p[300];
    FILE* f = full_path(p, sizeof(p), base, ext) ? fopen(p, mode) : NULL;
    // 读的时候都是自己成块读，不要 stdio 再配一份缓冲。/ Reads are already done in blocks; stdio needs no buffer of its own.
    if (f && mode[0] == 'r') setvbuf(f, NULL, _IONBF, 0);
    return f;
}
static uint32_t dict_file_size(const char* base) {
    const uint32_t dz = file_size(base, ".dict.dz");
    return dz ? dz : file_size(base, ".dict");
}

/* ---- 文字 / Text ---- */

// 解一个字符，坏字节当一个字符走过去。/ Decode one character; a bad byte counts as one character.
static uint32_t decode(const char* s, size_t len, size_t at, size_t* next) {
    const uint8_t* p = (const uint8_t*)s + at;
    const size_t left = len - at;
    size_t n = 1;
    uint32_t cp = p[0];
    if (p[0] >= 0xF0 && p[0] < 0xF8 && left >= 4) { n = 4; cp = p[0] & 7; }
    else if (p[0] >= 0xE0 && p[0] < 0xF0 && left >= 3) { n = 3; cp = p[0] & 15; }
    else if (p[0] >= 0xC0 && p[0] < 0xE0 && left >= 2) { n = 2; cp = p[0] & 31; }
    else if (p[0] >= 0x80) cp = 0xFFFD;
    for (size_t i = 1; i < n; ++i) {
        if ((p[i] & 0xC0) != 0x80) { *next = at + 1; return 0xFFFD; }
        cp = cp << 6 | (p[i] & 63);
    }
    *next = at + n;
    return cp;
}
static size_t prev_char(const char* s, size_t at) {
    if (at) --at;
    while (at && ((uint8_t)s[at] & 0xC0) == 0x80) --at;
    return at;
}
static dict_lang_t script(uint32_t c) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= 0xC0 && c < 0x250 && c != 0xD7 && c != 0xF7))
        return DICT_LANG_EN;
    if ((c >= 0xAC00 && c <= 0xD7A3) || (c >= 0x1100 && c < 0x1200) || (c >= 0x3131 && c <= 0x318E)) return DICT_LANG_KO;
    if ((c >= 0x3400 && c <= 0x9FFF) || (c >= 0xF900 && c <= 0xFAFF) || (c >= 0x20000 && c < 0x40000) || c == 0x3007)
        return DICT_LANG_ZH;
    return DICT_LANG_NONE;
}
static bool joiner(uint32_t c) { return c == '\'' || c == 0x2019 || c == '-' || c == 0x2010 || c == 0x2011 || c == 0xAD; }

dict_lang_t dict_lang_at(const char* text, size_t len, size_t off) {
    size_t next;
    return text && off < len ? script(decode(text, len, off, &next)) : DICT_LANG_NONE;
}

// 英文、韩文的整个词；keep_joins 为假时在连字符处断开。/ The whole English or Korean word; without keep_joins it breaks at
// hyphens.
static void word_span(const char* t, size_t len, size_t off, dict_lang_t lang, bool keep_joins, size_t* start, size_t* end) {
    size_t a = off, b = off, next;
    while (a) {
        const size_t p = prev_char(t, a);
        const uint32_t c = decode(t, len, p, &next);
        if (script(c) == lang) { a = p; continue; }
        if (lang == DICT_LANG_EN && joiner(c) && p && (keep_joins || c == 0xAD || c == '\'' || c == 0x2019)) {
            const size_t q = prev_char(t, p);
            if (script(decode(t, len, q, &next)) == lang) { a = q; continue; }
        }
        break;
    }
    while (b < len) {
        const uint32_t c = decode(t, len, b, &next);
        if (script(c) == lang) { b = next; continue; }
        if (lang == DICT_LANG_EN && joiner(c) && next < len && (keep_joins || c == 0xAD || c == '\'' || c == 0x2019)) {
            size_t after;
            if (script(decode(t, len, next, &after)) == lang) { b = after; continue; }
        }
        break;
    }
    *start = a;
    *end = b;
}

// 正文的一段变成查的词：去软连字符，弯引号变直，空白并成一个空格。/ Turn a text range into a lookup word: drop soft
// hyphens, straighten quotes and collapse blanks.
static void normalize(const char* t, size_t start, size_t end, char* out, size_t cap) {
    size_t n = 0, next;
    for (size_t at = start; at < end; at = next) {
        const uint32_t c = decode(t, end, at, &next);
        if (c == 0xAD) continue;
        if (c == 0x2019 || c == 0x2010 || c == 0x2011 || c <= ' ' || c == 0xA0 || c == 0x3000) {
            const char r = c == 0x2019 ? '\'' : c == 0x2010 || c == 0x2011 ? '-' : ' ';
            if (n + 1 >= cap) break;
            if (r != ' ' || (n && out[n - 1] != ' ')) out[n++] = r;
            continue;
        }
        if (n + (next - at) >= cap) break;
        memcpy(out + n, t + at, next - at);
        n += next - at;
    }
    while (n && out[n - 1] == ' ') --n;
    out[n] = 0;
}

size_t dict_span_resize(const char* t, size_t len, size_t start, size_t end, int dir) {
    if (!t || start >= end || end > len) return end;
    const dict_lang_t lang = dict_lang_at(t, len, start);
    size_t next;
    if (lang == DICT_LANG_EN) {
        if (dir > 0) {
            size_t at = end;
            for (int i = 0; i < 8 && at < len; ++i, at = next) {
                const uint32_t c = decode(t, len, at, &next);
                if (script(c) == DICT_LANG_EN) {
                    size_t a, b;
                    word_span(t, len, at, DICT_LANG_EN, true, &a, &b);
                    return b;
                }
                if (c > ' ' && c != 0xA0 && c != 0xAD) return end;   // 隔着标点就不接了 / Punctuation stops it
            }
            return end;
        }
        // 去掉最后一个词；只剩一个词时先断开连字符，再一个字母一个字母退。/ Drop the last word; with one word left, break
        // at a hyphen first and then go letter by letter.
        for (size_t at = end; at > start;) {
            at = prev_char(t, at);
            const uint32_t c = decode(t, len, at, &next);
            if (at > start && (c <= ' ' || c == 0xA0 || c == '-' || c == 0x2010 || c == 0x2011)) {
                while (at > start && script(decode(t, len, prev_char(t, at), &next)) != DICT_LANG_EN) at = prev_char(t, at);
                return at > start ? at : end;
            }
        }
        const size_t p = prev_char(t, end);
        return p > start ? p : end;
    }
    if (dir > 0) {
        if (end >= len) return end;
        size_t at = end;
        uint32_t c = decode(t, len, at, &next);
        if (lang == DICT_LANG_KO && c == ' ' && next < len) { at = next; c = decode(t, len, at, &next); }
        return script(c) == lang ? next : end;
    }
    size_t p = prev_char(t, end);
    while (p > start && script(decode(t, len, prev_char(t, p), &next)) == DICT_LANG_NONE) p = prev_char(t, p);
    return p > start ? p : end;
}

/* ---- 打开一本字典 / An open dictionary ---- */

typedef struct { uint32_t key; char word[CACHE_WORD]; } slot_t;
typedef struct { char head[WORD_CAP]; uint32_t off, size; } hit_t;
typedef struct {
    int id;                    // 列表里的序号，-1 没打开 / List index, -1 when closed
    FILE *idx, *syn, *dict;
    FILE* table;               // 位置表留在卡上时打开着 / Open while the position table stays on the card
    uint32_t idx_size, syn_size, entries, syns, dict_size;
    uint32_t* at;              // .idx 的位置，后面接 .syn 的；太大时为 NULL / Positions of .idx, then .syn; NULL when large
    uint32_t n_idx, n_syn;
    uint8_t order;
    // dictzip
    bool zipped;
    uint32_t chunk_len, chunks;
    uint32_t* chunk_at;
    uint32_t chunk_id;         // 工作区里解开的是哪一块 / Which chunk the work area holds
    uint32_t run_at, run_len;
    int run_file;
} open_t;
static open_t s_open = {.id = -1};

#define SAMPLES 48
typedef struct {
    int file;              // 0 .idx，1 .syn
    FILE *in, *out;
    uint32_t idx_size, syn_size, pos, count[2];
    char word[WORD_CAP], prev[WORD_CAP];
    uint32_t word_n, tail_n;
    uint8_t tail[8];
    bool star, bytes, bad, write_failed;
    uint32_t next_sample;
    uint32_t heads[4];     // 词头各种文字的个数 / Headwords by script
    uint32_t def_off[SAMPLES], def_size[SAMPLES];
    int defs;
    uint8_t order;
} build_t;

// 工作区：一次申请，一次归还。/ The work area: one allocation, returned at once.
typedef struct {
    uint8_t chunk[CHUNK_CAP];  // 最近解开的一块；建索引时当读缓冲 / The last chunk inflated; the read buffer while indexing
    uint8_t in[IN_BLOCK];
    uint8_t run[SCAN_BLOCK];   // 顺着读的一小段 / The short run being read
    uint8_t raw[DEF_CAP];
    char text[TEXT_CAP + 1];
    slot_t cache[CACHE_SLOTS]; // 二分用到的词 / Words met while bisecting
    hit_t hits[HITS];
    tinfl_decompressor state;
    build_t build;
} work_t;
static work_t* s_work;
static int s_build_id = -1;    // 正在建索引的那本，-1 没在建 / The dictionary being indexed, -1 when idle
static void build_stop(void);

static bool need_work(void) {
    if (!s_work) s_work = mem_decode_alloc(sizeof(*s_work));
    return s_work != NULL;
}

static void close_files(open_t* o) {
    if (o->idx) fclose(o->idx);
    if (o->syn) fclose(o->syn);
    if (o->dict) fclose(o->dict);
    if (o->table) fclose(o->table);
    free(o->at);
    free(o->chunk_at);
    *o = (open_t){.id = -1};
}

void dict_release(void) {
    build_stop();
    close_files(&s_open);
    free(s_work);
    s_work = NULL;
}

static bool read_at(FILE* f, uint32_t at, void* dst, size_t n) {
    return fseek(f, (long)at, SEEK_SET) == 0 && fread(dst, 1, n, f) == n;
}

// 读 gzip 头里的分块表（dictzip 的 RA 段）。/ Read the chunk table from the gzip header (dictzip's RA field).
static bool open_dictzip(open_t* o) {
    uint8_t h[12];
    if (!read_at(o->dict, 0, h, 12) || h[0] != 0x1F || h[1] != 0x8B || h[2] != 8 || !(h[3] & 4)) return false;
    const uint32_t xlen = h[10] | h[11] << 8;
    if (xlen > CHUNK_CAP) return false;
    uint8_t* x = s_work->chunk;   // 先借用解压缓冲 / Borrow the inflate buffer
    bool ok = fread(x, 1, xlen, o->dict) == xlen;
    uint32_t n = 0;
    const uint8_t* sizes = NULL;
    for (uint32_t p = 0; ok && p + 4 <= xlen;) {
        const uint32_t sub = x[p + 2] | x[p + 3] << 8;
        if (p + 4 + sub > xlen) break;
        if (x[p] == 'R' && x[p + 1] == 'A' && sub >= 6) {
            o->chunk_len = x[p + 6] | x[p + 7] << 8;
            n = x[p + 8] | x[p + 9] << 8;
            if (6 + n * 2 <= sub) sizes = x + p + 10;
            break;
        }
        p += 4 + sub;
    }
    ok = ok && sizes && n && o->chunk_len;
    if (ok) {
        uint32_t at = 12 + xlen;
        for (int bit = 8; ok && bit <= 16; bit <<= 1) {   // 文件名、注释 / File name, comment
            if (!(h[3] & bit)) continue;
            uint8_t c = 1;
            while (ok && c) { ok = read_at(o->dict, at, &c, 1); ++at; }
        }
        if (h[3] & 2) at += 2;
        o->chunk_at = mem_decode_alloc((n + 1) * sizeof(uint32_t));
        ok = ok && o->chunk_at;
        for (uint32_t i = 0; ok && i < n; ++i) {
            o->chunk_at[i] = at;
            at += sizes[i * 2] | sizes[i * 2 + 1] << 8;
        }
        if (ok) { o->chunk_at[n] = at; ok = at <= o->dict_size; }
        o->chunks = n;
    }
    o->chunk_id = UINT32_MAX;
    return ok;
}

static bool open_data(open_t* o, const char* base) {
    o->dict_size = file_size(base, ".dict.dz");
    o->zipped = o->dict_size != 0;
    if (!o->zipped) o->dict_size = file_size(base, ".dict");
    o->dict = o->dict_size ? open_file(base, o->zipped ? ".dict.dz" : ".dict", "rb") : NULL;
    return o->dict && (!o->zipped || open_dictzip(o));
}

static bool load_chunk(open_t* o, uint32_t id) {
    if (o->chunk_id == id) return true;
    o->chunk_id = UINT32_MAX;
    uint32_t at = o->chunk_at[id], left = o->chunk_at[id + 1] - at, got = 0;
    tinfl_init(&s_work->state);
    // 每块以 full flush 结尾而不是流结束，所以只看解出多少，不看返回值。/ Chunks end in a full flush, not the stream end,
    // so the output size decides, not the status.
    while (left) {
        const uint32_t n = left > IN_BLOCK ? IN_BLOCK : left;
        if (!read_at(o->dict, at, s_work->in, n)) return false;
        at += n;
        left -= n;
        size_t in_n = n, out_n = CHUNK_CAP - got;
        const tinfl_status st = tinfl_decompress(&s_work->state, s_work->in, &in_n, s_work->chunk, s_work->chunk + got, &out_n,
                                                 left ? TINFL_FLAG_HAS_MORE_INPUT : 0);
        got += (uint32_t)out_n;
        if (left && (st < TINFL_STATUS_DONE || in_n != n)) return false;
    }
    if (got != o->chunk_len && !(id + 1 == o->chunks && got && got < o->chunk_len)) return false;
    memset(s_work->chunk + got, 0, CHUNK_CAP - got);
    o->chunk_id = id;
    return true;
}

static bool read_data(open_t* o, uint32_t off, uint32_t size, uint8_t* dst) {
    if (!o->zipped) return off <= o->dict_size && size <= o->dict_size - off && read_at(o->dict, off, dst, size);
    while (size) {
        const uint32_t id = off / o->chunk_len, in = off % o->chunk_len;
        if (id >= o->chunks || !load_chunk(o, id)) return false;
        uint32_t n = o->chunk_len - in;
        if (n > size) n = size;
        memcpy(dst, s_work->chunk + in, n);
        dst += n; off += n; size -= n;
    }
    return true;
}

static bool open_dict(int id) {
    if (s_open.id == id) return true;
    close_files(&s_open);
    if (id < 0 || id >= s_count || s_list[id].state != DICT_READY || !need_work()) return false;
    build_stop();
    const char* base = s_list[id].path;
    open_t* o = &s_open;
    uint8_t h[HEAD];
    o->table = open_file(base, ".tdx", "rb");
    bool ok = o->table && fread(h, 1, HEAD, o->table) == HEAD;
    if (ok) {
        o->order = h[9];
        o->idx_size = le32(h + 12);
        o->syn_size = le32(h + 16);
        o->entries = le32(h + 20);
        o->syns = le32(h + 24);
        o->n_idx = o->entries / STEP + (o->entries % STEP != 0);
        o->n_syn = o->syns / STEP + (o->syns % STEP != 0);
        const uint32_t n = o->n_idx + o->n_syn;
        ok = o->entries && n < (1u << 28) && file_size(base, ".tdx") == HEAD + n * 4;
        // 表放得进内存就读进来，关掉文件；申请不到也照样能查，只是慢些。/ Load the table when it fits and close the file;
        // without the memory lookups still work, just slower.
        if (ok && n * 4 <= TABLE_CAP && (o->at = mem_decode_alloc(n * 4)) != NULL) {
            ok = fread(o->at, 4, n, o->table) == n;
            fclose(o->table);
            o->table = NULL;
        }
    }
    if (ok) {
        o->idx = open_file(base, ".idx", "rb");
        if (o->syn_size) o->syn = open_file(base, ".syn", "rb");
        memset(s_work->cache, 0, sizeof(s_work->cache));
        o->run_file = -1;
        ok = o->idx && (!o->syn_size || o->syn) && open_data(o, base);
    }
    if (!ok) { close_files(o); return false; }
    o->id = id;
    return true;
}

/* ---- 查 / Search ---- */

// 第 i 个位置。/ The i-th position.
static uint32_t position(open_t* o, uint32_t i) {
    if (o->at) return o->at[i];
    uint8_t b[4];
    return read_at(o->table, HEAD + i * 4, b, 4) ? le32(b) : UINT32_MAX;
}

// file：0 是 .idx，1 是 .syn。从 at 读一条，词放进 word，尾巴放进 tail，返回下一条的位置，失败返回 0。
// file: 0 for .idx, 1 for .syn. Read the entry at `at` into word and tail; returns the next position, 0 on failure.
static uint32_t read_entry(open_t* o, int file, uint32_t at, char* word, uint8_t* tail) {
    const uint32_t size = file ? o->syn_size : o->idx_size, tail_n = file ? 4 : 8;
    if (at >= size) return 0;
    for (int again = 0; again < 2; ++again) {
        if (o->run_file == file && at >= o->run_at && at < o->run_at + o->run_len) {
            const uint8_t* p = s_work->run + (at - o->run_at);
            const uint32_t left = o->run_at + o->run_len - at;
            const uint8_t* z = memchr(p, 0, left);
            if (z && (uint32_t)(z - p) + 1 + tail_n <= left) {
                const size_t n = (size_t)(z - p);
                if (n >= WORD_CAP) return 0;
                memcpy(word, p, n + 1);
                memcpy(tail, z + 1, tail_n);
                return at + (uint32_t)n + 1 + tail_n;
            }
        }
        if (again) break;
        uint32_t n = size - at;
        if (n > SCAN_BLOCK) n = SCAN_BLOCK;
        o->run_file = -1;
        if (!read_at(file ? o->syn : o->idx, at, s_work->run, n)) return 0;
        o->run_file = file; o->run_at = at; o->run_len = n;
    }
    return 0;
}

static bool sample_word(open_t* o, int file, uint32_t i, char* word) {
    const uint32_t key = (i << 1 | (uint32_t)file) + 1;
    slot_t* s = &s_work->cache[(key * 2654435761u) >> 24];
    if (s->key == key) { strcpy(word, s->word); return true; }
    uint8_t b[WORD_CAP];
    const uint32_t at = position(o, (file ? o->n_idx : 0) + i), size = file ? o->syn_size : o->idx_size;
    if (at >= size) return false;
    uint32_t n = size - at;
    if (n > WORD_CAP) n = WORD_CAP;
    if (!read_at(file ? o->syn : o->idx, at, b, n) || !memchr(b, 0, n)) return false;
    strcpy(word, (char*)b);
    if (strlen(word) < CACHE_WORD) { s->key = key; strcpy(s->word, word); }
    return true;
}

static void add_hit(hit_t* hits, int* n, const char* head, const uint8_t* tail, bool front) {
    const uint32_t off = be32(tail), size = be32(tail + 4);
    for (int i = 0; i < *n; ++i) if (hits[i].off == off && hits[i].size == size) return;
    if (*n >= HITS) return;
    int at = *n;
    if (front) { memmove(hits + 1, hits, (size_t)*n * sizeof(*hits)); at = 0; }
    snprintf(hits[at].head, sizeof(hits[at].head), "%s", head);
    hits[at].off = off;
    hits[at].size = size;
    ++*n;
}

// 在 .idx 或 .syn 里找这个词的所有条目。/ Find every entry for the word in .idx or .syn.
static bool search(open_t* o, int file, const char* word, hit_t* hits, int* n) {
    const uint32_t count = file ? o->n_syn : o->n_idx;
    if (!count) return true;
    const bool bytes = (o->order & (file ? ORDER_SYN_BYTES : ORDER_IDX_BYTES)) != 0;
    int (*cmp)(const char*, const char*) = bytes ? strcmp : cmp_ci;
    char w[WORD_CAP];
    uint8_t tail[8];
    uint32_t lo = 0, hi = count;   // lo 之前的都比它小 / Samples before lo are smaller
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (!sample_word(o, file, mid, w)) return false;
        if (cmp(w, word) < 0) lo = mid + 1; else hi = mid;
    }
    uint32_t at = position(o, (file ? o->n_idx : 0) + (lo ? lo - 1 : 0));
    const uint32_t size = file ? o->syn_size : o->idx_size;
    int exact = 0;
    for (int seen = 0; at < size && seen < 4096; ++seen) {
        at = read_entry(o, file, at, w, tail);
        if (!at) return false;
        const int d = cmp(w, word);
        if (d > 0) break;
        if (d < 0) continue;
        if (!file) {
            // 大小写也一样的排前面。/ Entries matching in case come first.
            const int before = *n;
            const bool same = strcmp(w, word) == 0;
            add_hit(hits, n, w, tail, same && !exact && before);
            if (same) exact++;
            continue;
        }
        const uint32_t i = be32(tail);
        if (i >= o->entries || *n >= HITS) continue;
        // 先记住读到哪，查完词头再接着读。/ Remember the position; the headword read moves the run buffer.
        uint32_t p = position(o, i / STEP);
        char head[WORD_CAP];
        uint8_t t2[8];
        for (uint32_t k = 0; k <= i % STEP; ++k) if (!(p = read_entry(o, 0, p, head, t2))) return false;
        add_hit(hits, n, head, t2, false);
    }
    return true;
}

/* ---- 释义整理 / Definition clean-up ---- */

typedef struct { char* d; size_t n, line; char mark; bool space; } out_t;

static void put_raw(out_t* o, const char* s, size_t n) {
    if (o->n + n >= TEXT_CAP) return;
    memcpy(o->d + o->n, s, n);
    o->n += n;
}
static bool line_empty(const out_t* o) {
    for (size_t i = o->line; i < o->n; ++i) if ((uint8_t)o->d[i] > ' ') return false;
    return true;
}
static void newline(out_t* o) {
    o->space = false;
    if (line_empty(o)) return;
    put_raw(o, "\n", 1);
    o->line = o->n;
}
static void set_mark(out_t* o, char m) {
    if (o->mark == m) return;
    if (o->space) { put_raw(o, " ", 1); o->space = false; }
    o->mark = m;
    put_raw(o, &m, 1);
}
static void put_text(out_t* o, const char* s, size_t n, bool keep_lines) {
    for (size_t i = 0; i < n; ++i) {
        const uint8_t c = (uint8_t)s[i];
        if (c == '\n' && keep_lines) { newline(o); continue; }
        if (c <= ' ') { if (!line_empty(o)) o->space = true; continue; }
        size_t k = 1;
        while (i + k < n && ((uint8_t)s[i + k] & 0xC0) == 0x80) ++k;
        if (o->space) { put_raw(o, " ", 1); o->space = false; }
        put_raw(o, s + i, k);
        i += k - 1;
    }
}

static size_t encode(uint32_t c, char* b) {
    if (c < 0x80) { b[0] = (char)c; return 1; }
    if (c < 0x800) { b[0] = (char)(0xC0 | c >> 6); b[1] = (char)(0x80 | (c & 63)); return 2; }
    if (c < 0x10000) {
        b[0] = (char)(0xE0 | c >> 12); b[1] = (char)(0x80 | (c >> 6 & 63)); b[2] = (char)(0x80 | (c & 63));
        return 3;
    }
    b[0] = (char)(0xF0 | (c >> 18 & 7)); b[1] = (char)(0x80 | (c >> 12 & 63)); b[2] = (char)(0x80 | (c >> 6 & 63));
    b[3] = (char)(0x80 | (c & 63));
    return 4;
}

// & 开头的实体；返回吃掉几个字节，0 是不认识。/ An entity starting at &; returns bytes consumed, 0 when unknown.
static size_t entity(const char* s, size_t n, char* b, size_t* bn) {
    static const struct { const char* name; uint16_t cp; } NAMES[] = {
        {"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''}, {"nbsp", ' '}, {"mdash", 0x2014},
        {"ndash", 0x2013}, {"ldquo", 0x201C}, {"rdquo", 0x201D}, {"lsquo", 0x2018}, {"rsquo", 0x2019},
        {"hellip", 0x2026}, {"middot", 0xB7}, {"bull", 0x2022}, {"times", 0xD7}, {"rarr", 0x2192}, {"deg", 0xB0},
    };
    const char* semi = memchr(s, ';', n < 12 ? n : 12);
    if (!semi) return 0;
    const size_t k = (size_t)(semi - s) - 1;
    uint32_t c = 0;
    if (k > 1 && s[1] == '#') {
        const bool hex = s[2] == 'x' || s[2] == 'X';
        for (size_t i = hex ? 3 : 2; i <= k; ++i) {
            const int v = s[i] >= '0' && s[i] <= '9' ? s[i] - '0' : hex && (s[i] | 32) >= 'a' && (s[i] | 32) <= 'f' ?
                          (s[i] | 32) - 'a' + 10 : -1;
            if (v < 0 || c > 0x10FFFF) return 0;
            c = c * (hex ? 16 : 10) + (uint32_t)v;
        }
    } else {
        for (size_t i = 0; i < sizeof(NAMES) / sizeof(NAMES[0]); ++i)
            if (strlen(NAMES[i].name) == k && !memcmp(NAMES[i].name, s + 1, k)) c = NAMES[i].cp;
    }
    if (c < ' ' || c > 0x10FFFF || (c >= 0xD800 && c < 0xE000)) return 0;
    *bn = encode(c, b);
    return k + 2;
}

static bool one_of(const char* name, const char* list) {
    const size_t n = strlen(name);
    for (const char* p = list; (p = strstr(p, name)) != NULL; p += n)
        if ((p == list || p[-1] == ' ') && (p[n] == ' ' || !p[n])) return true;
    return false;
}

// 标签变成换行、粗体和灰字，其余丢掉；h、g、x 三种类型共用。/ Tags become line breaks, bold and gray; the rest are
// dropped. Shared by the h, g and x types.
static void put_markup(out_t* o, const char* s, size_t n, char type) {
    struct { char name[12]; char mark; } stack[24];
    int depth = 0;
    const char* skip = NULL;   // 整段不要的标签 / A tag whose content is dropped
    char skip_name[12] = "";
    for (size_t i = 0; i < n;) {
        if (s[i] == '<') {
            const char* gt = memchr(s + i, '>', n - i);
            if (!gt) break;
            const size_t len = (size_t)(gt - (s + i)) + 1;
            const bool close = s[i + 1] == '/';
            char name[12] = "";
            size_t k = 0;
            for (size_t p = i + 1 + close; p < i + len - 1 && k < sizeof(name) - 1; ++p) {
                const char c = (char)fold((unsigned char)s[p]);
                if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))) break;
                name[k++] = c;
            }
            const bool self = len > 2 && s[i + len - 2] == '/';
            const char* tag = s + i;
            i += len;
            if (skip) { if (close && !strcmp(name, skip_name)) skip = NULL; continue; }
            if (!*name) continue;
            if (!close && !self && (one_of(name, "style script audio video rref") || (type == 'x' && !strcmp(name, "k")))) {
                skip = tag;
                strcpy(skip_name, name);
                continue;
            }
            if (one_of(name, "br hr div p li ul ol table blockquote dt dd dl h1 h2 h3 h4 h5 h6 def") ||
                (type != 'x' && !strcmp(name, "tr"))) newline(o);
            if (self || one_of(name, "br hr img wbr input meta link")) continue;
            if (close) {
                int d = depth;
                while (d && strcmp(stack[d - 1].name, name)) --d;
                if (d) depth = d - 1;
            } else if (depth < (int)(sizeof(stack) / sizeof(stack[0]))) {
                const char up = depth ? stack[depth - 1].mark : DICT_MARK_PLAIN;
                bool gray = one_of(name, "ex small abr co") && type == 'x';
                for (size_t p = 0; !gray && p + 5 < len; ++p) gray = !strncasecmp(tag + p, "color", 5);
                const bool bold = one_of(name, "b strong h1 h2 h3 h4 h5 h6 dtrn");
                strcpy(stack[depth].name, name);
                stack[depth++].mark = bold ? DICT_MARK_BOLD : gray ? DICT_MARK_GRAY : up;
            }
            set_mark(o, depth ? stack[depth - 1].mark : DICT_MARK_PLAIN);
            continue;
        }
        if (skip) { ++i; continue; }
        if (s[i] == '&') {
            char b[4];
            size_t bn, used = entity(s + i, n - i, b, &bn);
            if (used) { put_text(o, b, bn, false); i += used; continue; }
            put_text(o, "&", 1, false);
            ++i;
            continue;
        }
        size_t k = i;
        while (k < n && s[k] != '<' && s[k] != '&') ++k;
        put_text(o, s + i, k - i, type == 'x');
        i = k;
    }
    set_mark(o, DICT_MARK_PLAIN);
}

// 条目第一行是 /…/ 或 […] 就标成发音。/ Mark an entry's first line as a pronunciation when it reads /…/ or […].
static void mark_pron(out_t* o, size_t from) {
    size_t a = from, b = from;
    while (b < o->n && o->d[b] != '\n') ++b;
    if (b - a > 160) return;
    while (a < b && (uint8_t)o->d[a] <= ' ') ++a;
    size_t e = b;
    while (e > a && (uint8_t)o->d[e - 1] <= ' ') --e;
    if (e - a < 3) return;
    const char c = o->d[a], z = o->d[e - 1];
    if (!((c == '/' && z == '/') || (c == '[' && z == ']')) || o->n + 1 >= TEXT_CAP) return;
    memmove(o->d + from + 1, o->d + from, o->n - from);
    o->d[from] = DICT_LINE_PRON;
    o->n++;
    o->line++;
}

static void put_field(out_t* o, char type, const char* s, size_t n) {
    const size_t from = o->n;
    newline(o);
    switch (type) {
    case 'h': case 'g': case 'x': put_markup(o, s, n, type); break;
    case 't': put_text(o, "/", 1, false); put_text(o, s, n, false); put_text(o, "/", 1, false); break;
    case 'm': case 'l': case 'y': case 'k': case 'w': put_text(o, s, n, true); break;
    default: return;   // 声音、图片等不显示 / Sounds, pictures and so on are not shown
    }
    newline(o);
    mark_pron(o, from);
}

// 按 sametypesequence（没有就每段自带类型）拆开一条释义。/ Split one definition by sametypesequence, or by the type byte
// each field carries without it.
static void put_entry(out_t* o, const char* types, const char* s, size_t n) {
    const bool fixed = types[0] != 0;
    size_t at = 0;
    for (int f = 0; at < n && (!fixed || types[f]); ++f) {
        const char type = fixed ? types[f] : s[at++];
        const bool last = fixed && !types[f + 1];
        size_t len = n - at, skip = 0;
        if (type >= 'A' && type <= 'Z') {
            if (!last) {
                if (len < 4) return;
                len = be32((const uint8_t*)s + at);
                at += 4;
                if (len > n - at) return;
            }
        } else if (!last) {
            const char* z = memchr(s + at, 0, len);
            if (z) { len = (size_t)(z - (s + at)); skip = 1; }
        }
        put_field(o, type, s + at, len);
        at += len + skip;
    }
}

// 查一个词，写好结果。/ Look up one word and write the result.
static bool lookup_word(const char* word, dict_result_t* out) {
    if (!*word) return false;
    hit_t* hits = s_work->hits;
    int n = 0;
    search(&s_open, 0, word, hits, &n);
    search(&s_open, 1, word, hits, &n);
    if (!n) return false;
    out_t o = {.d = s_work->text, .mark = DICT_MARK_PLAIN};
    const dict_info_t* info = &s_list[s_open.id];
    int shown = 0;
    for (int i = 0; i < n; ++i) {
        const uint32_t size = hits[i].size > DEF_CAP ? DEF_CAP : hits[i].size;
        const char* raw = (const char*)s_work->raw;
        if (size && read_data(&s_open, hits[i].off, size, s_work->raw)) {
            newline(&o);
            const size_t from = o.n;
            if (shown) {
                const char m = DICT_LINE_HEAD;
                put_raw(&o, &m, 1);
                put_text(&o, hits[i].head, strlen(hits[i].head), false);
                newline(&o);
            }
            const size_t body = o.n;
            put_entry(&o, info->types, raw, size);
            if (line_empty(&o) && o.n == body) o.n = o.line = from;
            else if (!shown++) snprintf(out->word, sizeof(out->word), "%.127s", hits[i].head);
        }
    }
    while (o.n && (uint8_t)o.d[o.n - 1] <= ' ') --o.n;
    if (!shown || !o.n) return false;
    o.d[o.n] = 0;
    out->text = o.d;
    out->len = o.n;
    snprintf(out->source, sizeof(out->source), "%s", info->name);
    return true;
}

/* ---- 词形还原 / Undoing inflections ---- */

static bool ends(const char* w, size_t n, const char* tail) {
    const size_t k = strlen(tail);
    return n > k && !strcmp(w + n - k, tail);
}
static bool try_cut(const char* w, size_t cut, const char* add, dict_result_t* out) {
    char b[WORD_CAP];
    const size_t n = strlen(w);
    if (cut >= n || n - cut + strlen(add) >= sizeof(b)) return false;
    memcpy(b, w, n - cut);
    strcpy(b + n - cut, add);
    return lookup_word(b, out);
}

static bool lookup_en(const char* word, dict_result_t* out) {
    if (lookup_word(word, out)) return true;
    char w[WORD_CAP];
    size_t n = strlen(word);
    if (n >= sizeof(w)) return false;
    for (size_t i = 0; i <= n; ++i) w[i] = (char)fold((unsigned char)word[i]);
    if (strcmp(w, word) && lookup_word(w, out)) return true;
    if (ends(w, n, "'s")) { w[n -= 2] = 0; if (lookup_word(w, out)) return true; }
    else if (ends(w, n, "'")) { w[--n] = 0; if (lookup_word(w, out)) return true; }
    static const struct { const char* tail; const char* add; } RULES[] = {
        {"ies", "y"}, {"ied", "y"}, {"ier", "y"}, {"iest", "y"}, {"ily", "y"}, {"es", ""}, {"s", ""}, {"ed", ""},
        {"ed", "e"}, {"ing", ""}, {"ing", "e"}, {"er", ""}, {"er", "e"}, {"est", ""}, {"est", "e"}, {"ly", ""},
        {"n't", ""}, {"'ll", ""}, {"'re", ""}, {"'ve", ""}, {"'d", ""}, {"'m", ""},
    };
    for (size_t i = 0; i < sizeof(RULES) / sizeof(RULES[0]); ++i) {
        const size_t k = strlen(RULES[i].tail);
        if (!ends(w, n, RULES[i].tail) || n - k < 2) continue;
        if (try_cut(w, k, RULES[i].add, out)) return true;
        // stopped → stopp → stop
        if (!*RULES[i].add && n - k > 3 && w[n - k - 1] == w[n - k - 2] && try_cut(w, k + 1, "", out)) return true;
    }
    return false;
}

static bool lookup_ko(const char* word, dict_result_t* out) {
    if (lookup_word(word, out)) return true;
    // 助词从长到短剥，最多剥两层（집에서는 → 집에서 → 집）；常见词尾换成 -다。
    // Strip particles, longest first and at most two layers (집에서는 → 집에서 → 집); common endings become -다.
    static const char* const PARTICLES[] = {
        "에게서", "한테서", "으로써", "으로서", "이라는", "이라고", "입니다", "에서", "에게", "한테", "께서", "으로", "까지",
        "부터", "처럼", "보다", "마다", "조차", "마저", "밖에", "이나", "라도", "이라", "라는", "라고", "하고", "이며",
        "이고", "이다", "은", "는", "이", "가", "을", "를", "의", "에", "로", "와", "과", "도", "만", "들", "나", "요", "야",
    };
    static const char* const ENDINGS[] = {
        "습니다", "었습니다", "았습니다", "었다", "았다", "겠다", "으면", "으며", "는데", "지만", "어서", "아서", "고", "지",
        "면", "며", "게", "는", "은", "을", "어", "아", "자", "니", "서", "기",
    };
    char w[WORD_CAP];
    if (snprintf(w, sizeof(w), "%s", word) >= (int)sizeof(w)) return false;
    for (int layer = 0; layer < 2; ++layer) {
        const size_t n = strlen(w);
        size_t cut = 0;
        for (size_t i = 0; i < sizeof(PARTICLES) / sizeof(PARTICLES[0]); ++i) {
            if (!ends(w, n, PARTICLES[i])) continue;
            if (!cut) cut = strlen(PARTICLES[i]);
            if (try_cut(w, strlen(PARTICLES[i]), "", out)) return true;
        }
        if (!cut) break;
        w[n - cut] = 0;
    }
    const size_t n = strlen(word);
    for (size_t i = 0; i < sizeof(ENDINGS) / sizeof(ENDINGS[0]); ++i)
        if (ends(word, n, ENDINGS[i]) && try_cut(word, strlen(ENDINGS[i]), "다", out)) return true;
    // 复合词：取前面最长的、至少两个字的词。/ Compounds: the longest leading word of at least two syllables.
    for (size_t k = n; k > 9; k -= 3) if (try_cut(word, n - k + 3, "", out)) return true;
    return n > 6 && n <= 9 ? try_cut(word, n - 6, "", out) : false;
}

/* ---- 按方向查 / Lookup by direction ---- */

// 同方向的字典按先后排好：优先的在前，其余按文件名。/ Dictionaries of a direction in order: the preferred one, then by
// file name.
static int in_order(dict_lang_t from, dict_lang_t to, int* ids) {
    int n = 0;
    for (int pass = 0; pass < 2; ++pass)
        for (int i = 0; i < s_count; ++i)
            if (s_list[i].state == DICT_READY && s_list[i].from == from && s_list[i].to == to &&
                s_list[i].preferred == !pass) ids[n++] = i;
    return n;
}

int dict_first(dict_lang_t from, dict_lang_t to) {
    int ids[DICT_MAX];
    return in_order(from, to, ids) ? ids[0] : -1;
}

static bool lookup_range(dict_lang_t from, const char* t, size_t start, size_t end, dict_result_t* out) {
    char w[WORD_CAP];
    normalize(t, start, end, w, sizeof(w));
    out->start = start;
    out->end = end;
    return from == DICT_LANG_EN ? lookup_en(w, out) : from == DICT_LANG_KO ? lookup_ko(w, out) : lookup_word(w, out);
}

static esp_err_t not_found(const char* t, size_t start, size_t end, dict_result_t* out) {
    out->start = start;
    out->end = end;
    normalize(t, start, end, out->word, sizeof(out->word));
    return ESP_ERR_NOT_FOUND;
}

esp_err_t dict_lookup_span(dict_lang_t from, dict_lang_t to, const char* t, size_t len, size_t start, size_t end,
                           dict_result_t* out) {
    if (!t || !out || start >= end || end > len) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    if (!need_work()) return ESP_ERR_NO_MEM;
    int ids[DICT_MAX];
    const int n = in_order(from, to, ids);
    for (int i = 0; i < n; ++i) if (open_dict(ids[i]) && lookup_range(from, t, start, end, out)) return ESP_OK;
    return not_found(t, start, end, out);
}

esp_err_t dict_lookup_at(dict_lang_t from, dict_lang_t to, const char* t, size_t len, size_t off, dict_result_t* out) {
    if (!t || !out || off >= len || dict_lang_at(t, len, off) != from) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    if (!need_work()) return ESP_ERR_NO_MEM;
    int ids[DICT_MAX];
    const int n = in_order(from, to, ids);
    size_t a = off, b = off, next;
    if (from == DICT_LANG_ZH) {
        size_t cuts[12];
        int k = 0;
        for (size_t at = off; k < 12 && at < len && script(decode(t, len, at, &next)) == DICT_LANG_ZH; at = next)
            cuts[k++] = next;
        for (int i = 0; i < n; ++i) {
            if (!open_dict(ids[i])) continue;
            for (int c = k; c-- > 0;) if (lookup_range(from, t, off, cuts[c], out)) return ESP_OK;
        }
        return not_found(t, off, cuts[0], out);
    }
    word_span(t, len, off, from, true, &a, &b);
    for (int i = 0; i < n; ++i) if (open_dict(ids[i]) && lookup_range(from, t, a, b, out)) return ESP_OK;
    if (from == DICT_LANG_EN) {
        // 连字符词整个查不到，就查手指下的那一截。/ When a hyphenated word is missing, look up the part under the finger.
        size_t pa, pb;
        word_span(t, len, off, from, false, &pa, &pb);
        if (pa != a || pb != b)
            for (int i = 0; i < n; ++i) if (open_dict(ids[i]) && lookup_range(from, t, pa, pb, out)) return ESP_OK;
    }
    return not_found(t, a, b, out);
}

void dict_result_clear(dict_result_t* r) {
    if (r) memset(r, 0, sizeof(*r));
}

/* ---- 扫描 / Scanning ---- */

void dict_set_root(const char* dir) {
    dict_close();
    snprintf(s_root, sizeof(s_root), "%s", dir ? dir : "/sdcard/dict");
}
int dict_count(void) { return s_count; }
const dict_info_t* dict_item(int i) { return i >= 0 && i < s_count ? &s_list[i] : NULL; }

static void read_ifo(dict_info_t* d) {
    FILE* f = open_file(d->path, ".ifo", "rb");
    char* b = heap_caps_calloc(1, 4097, PSRAM);
    if (f && b) b[fread(b, 1, 4096, f)] = 0;
    if (f) fclose(f);
    const char* slash = strrchr(d->path, '/');
    snprintf(d->name, sizeof(d->name), "%.63s", slash ? slash + 1 : d->path);
    for (char *save = NULL, *line = b ? strtok_r(b, "\r\n", &save) : NULL; line; line = strtok_r(NULL, "\r\n", &save)) {
        if (!strncmp(line, "bookname=", 9) && line[9]) {
            size_t n = strlen(line + 9);
            if (n >= sizeof(d->name)) {
                n = sizeof(d->name) - 1;
                while (n && ((uint8_t)line[9 + n] & 0xC0) == 0x80) --n;
            }
            memcpy(d->name, line + 9, n);
            d->name[n] = 0;
        } else if (!strncmp(line, "sametypesequence=", 17)) {
            if (strlen(line + 17) < sizeof(d->types)) strcpy(d->types, line + 17);
            else d->state = DICT_BAD;
        } else if (!strcmp(line, "idxoffsetbits=64")) {
            d->state = DICT_BAD;
        }
    }
    free(b);
}

static void read_index_head(dict_info_t* d) {
    uint8_t h[HEAD];
    FILE* f = open_file(d->path, ".tdx", "rb");
    const bool ok = f && fread(h, 1, HEAD, f) == HEAD && !memcmp(h, "TRDX", 4) && h[4] == 1 && !h[5] &&
                    h[6] >= DICT_LANG_EN && h[6] <= DICT_LANG_KO && h[7] >= DICT_LANG_EN && h[7] <= DICT_LANG_KO &&
                    (h[10] | h[11] << 8) == (int)STEP && le32(h + 12) == file_size(d->path, ".idx") &&
                    le32(h + 16) == file_size(d->path, ".syn") && le32(h + 28) == dict_file_size(d->path);
    if (f) fclose(f);
    if (!ok) return;
    d->from = (dict_lang_t)h[6];
    d->to = (dict_lang_t)h[7];
    d->preferred = (h[8] & FLAG_PREFERRED) != 0;
    d->state = h[9] & ORDER_BAD ? DICT_BAD : DICT_READY;
}

static void scan_dir(const char* dir, int depth) {
    DIR* d = opendir(dir);
    if (!d) return;
    char* path = heap_caps_malloc(300, PSRAM);
    for (struct dirent* e; path && s_count < DICT_MAX && (e = readdir(d)) != NULL;) {
        const size_t n = strlen(e->d_name);
        if (e->d_name[0] == '.' || snprintf(path, 300, "%s/%s", dir, e->d_name) >= 256) continue;
        if (e->d_type == DT_DIR) {
            if (depth < 2) scan_dir(path, depth + 1);
            continue;
        }
        if (n < 5 || strcasecmp(e->d_name + n - 4, ".ifo")) continue;
        dict_info_t* i = &s_list[s_count++];
        memset(i, 0, sizeof(*i));
        path[strlen(path) - 4] = 0;
        snprintf(i->path, sizeof(i->path), "%.255s", path);
        i->state = file_size(i->path, ".idx") && dict_file_size(i->path) ? DICT_NEED_INDEX : DICT_BAD;
        read_ifo(i);
        if (i->state == DICT_NEED_INDEX) read_index_head(i);
    }
    free(path);
    closedir(d);
}

static int by_path(const void* a, const void* b) {
    return strcasecmp(((const dict_info_t*)a)->path, ((const dict_info_t*)b)->path);
}

int dict_scan(void) {
    dict_close();
    s_list = heap_caps_calloc(DICT_MAX, sizeof(*s_list), PSRAM);
    if (!s_list) return 0;
    scan_dir(s_root, 0);
    qsort(s_list, (size_t)s_count, sizeof(*s_list), by_path);
    return s_count;
}

static esp_err_t patch_head(int i, int at, uint8_t value) {
    FILE* f = open_file(s_list[i].path, ".tdx", "r+b");
    if (!f) return ESP_FAIL;
    bool ok = fseek(f, at, SEEK_SET) == 0 && fwrite(&value, 1, 1, f) == 1;
    if (fclose(f) != 0) ok = false;
    return ok ? ESP_OK : ESP_FAIL;
}

esp_err_t dict_set_direction(int i, dict_lang_t from, dict_lang_t to) {
    if (i < 0 || i >= s_count || s_list[i].state != DICT_READY || from < DICT_LANG_EN || from > DICT_LANG_KO ||
        to < DICT_LANG_EN || to > DICT_LANG_KO) return ESP_ERR_INVALID_ARG;
    if (patch_head(i, 6, (uint8_t)from) != ESP_OK || patch_head(i, 7, (uint8_t)to) != ESP_OK) return ESP_FAIL;
    s_list[i].from = from;
    s_list[i].to = to;
    return ESP_OK;
}

esp_err_t dict_set_preferred(int i) {
    if (i < 0 || i >= s_count || s_list[i].state != DICT_READY) return ESP_ERR_INVALID_ARG;
    for (int k = 0; k < s_count; ++k) {
        if (k == i || !s_list[k].preferred || s_list[k].from != s_list[i].from || s_list[k].to != s_list[i].to) continue;
        if (patch_head(k, 8, 0) != ESP_OK) return ESP_FAIL;
        s_list[k].preferred = false;
    }
    if (patch_head(i, 8, FLAG_PREFERRED) != ESP_OK) return ESP_FAIL;
    s_list[i].preferred = true;
    return ESP_OK;
}

/* ---- 建索引 / Building the index ---- */

int dict_index_current(void) { return s_build_id; }

static void build_stop(void) {
    if (s_build_id < 0) return;
    build_t* b = &s_work->build;
    if (b->in) fclose(b->in);
    if (b->out) {
        fclose(b->out);
        char p[300];
        if (full_path(p, sizeof(p), s_list[s_build_id].path, ".tdx.tmp")) remove(p);
    }
    s_build_id = -1;
}

static bool build_begin(int id) {
    close_files(&s_open);   // 工作区归建索引用 / The work area now belongs to indexing
    if (!need_work()) return false;
    build_t* b = &s_work->build;
    memset(b, 0, sizeof(*b));
    b->star = b->bytes = true;
    s_build_id = id;
    const char* base = s_list[id].path;
    b->idx_size = file_size(base, ".idx");
    b->syn_size = file_size(base, ".syn");
    b->in = open_file(base, ".idx", "rb");
    b->out = open_file(base, ".tdx.tmp", "wb");
    const uint8_t zero[HEAD] = {0};
    if (!b->out || fwrite(zero, 1, HEAD, b->out) != HEAD) b->write_failed = true;
    if (!b->in) b->bad = true;
    return true;
}

static dict_lang_t head_script(const char* w) {
    size_t next;
    const size_t n = strlen(w);
    dict_lang_t r = DICT_LANG_NONE;
    for (size_t at = 0; at < n; at = next) {
        const dict_lang_t s = script(decode(w, n, at, &next));
        if (s > r) r = s;   // 夹着汉字或韩文就算那种 / Any Han or Hangul decides
    }
    return r;
}

static void build_entry(build_t* b, uint32_t start) {
    const uint32_t i = b->count[b->file]++;
    if (i % STEP == 0) {
        uint8_t p[4];
        put32(p, start);
        if (fwrite(p, 1, 4, b->out) != 4) b->write_failed = true;
    }
    if (i) {
        if (b->star && cmp_star(b->prev, b->word) > 0) b->star = false;
        if (b->bytes && strcmp(b->prev, b->word) > 0) b->bytes = false;
        if (!b->star && !b->bytes) b->bad = true;
    }
    strcpy(b->prev, b->word);
    if (!b->file && start >= b->next_sample) {
        b->heads[head_script(b->word)]++;
        b->next_sample = start + b->idx_size / 1000 + 1;
        const uint32_t off = be32(b->tail), size = be32(b->tail + 4);
        if (b->heads[0] + b->heads[1] + b->heads[2] + b->heads[3] >= (uint32_t)b->defs * (1000 / SAMPLES) &&
            b->defs < SAMPLES) {
            b->def_off[b->defs] = off;
            b->def_size[b->defs++] = size > 2048 ? 2048 : size;
        }
    }
}

// 看释义里哪种文字多，定目标语言；释义里夹着词头语言的例句和说明，所以另两种语言出现得够多就算它。
// The target language from the scripts in the definitions; these also carry examples and notes in the headword's
// language, so another language that shows up often enough wins.
static dict_lang_t target_lang(build_t* b, dict_lang_t from, const char* base, const char* types) {
    open_t o = {.id = -1};
    uint32_t with[4] = {0}, weight[4] = {0}, seen = 0;
    if (open_data(&o, base)) {
        uint8_t* raw = s_work->raw;
        for (int i = 0; i < b->defs; ++i) {
            if (!b->def_size[i] || !read_data(&o, b->def_off[i], b->def_size[i], raw)) continue;
            out_t t = {.d = s_work->text, .mark = DICT_MARK_PLAIN};
            put_entry(&t, types, (char*)raw, b->def_size[i]);
            uint32_t n[4] = {0};
            size_t at = 0, next;
            // 发音那一行不算。/ Leave the pronunciation line out.
            if (t.n && t.d[0] == DICT_LINE_PRON) while (at < t.n && t.d[at] != '\n') ++at;
            for (; at < t.n; at = next) n[script(decode(t.d, t.n, at, &next))]++;
            ++seen;
            for (int k = 1; k < 4; ++k) { with[k] += n[k] != 0; weight[k] += k == DICT_LANG_EN ? n[k] / 5 : n[k]; }
        }
    }
    close_files(&o);
    if (!seen) return DICT_LANG_NONE;
    if (from == DICT_LANG_EN) {
        const dict_lang_t other = with[DICT_LANG_KO] > with[DICT_LANG_ZH] ? DICT_LANG_KO : DICT_LANG_ZH;
        return with[other] * 10 >= seen * 3 ? other : DICT_LANG_EN;
    }
    if (from == DICT_LANG_ZH && with[DICT_LANG_KO] * 10 >= seen * 3) return DICT_LANG_KO;
    // 韩文字典的例句和解说常比译文还长，所以半数释义里有英文就算英文。/ In Korean dictionaries examples and glosses often
    // outweigh the translation, so English in half the definitions decides.
    if (from == DICT_LANG_KO && with[DICT_LANG_EN] * 2 >= seen) return DICT_LANG_EN;
    dict_lang_t best = from;
    for (int k = 1; k < 4; ++k) if (weight[k] > weight[best]) best = (dict_lang_t)k;
    return best;
}

static void build_finish(void) {
    build_t* b = &s_work->build;
    dict_info_t* d = &s_list[s_build_id];
    dict_lang_t from = DICT_LANG_NONE, to = DICT_LANG_NONE;
    if (!b->bad && !b->write_failed) {
        const uint32_t all = b->heads[1] + b->heads[2] + b->heads[3];
        // 有些中文字典把拼音也当词头，所以汉字、韩文占四分之一就算。/ Some Chinese dictionaries list pinyin as headwords
        // too, so a quarter of Han or Hangul is enough.
        from = b->heads[2] * 4 >= all && b->heads[2] >= b->heads[3] ? DICT_LANG_ZH :
               b->heads[3] * 4 >= all ? DICT_LANG_KO : DICT_LANG_EN;
        to = all ? target_lang(b, from, d->path, d->types) : DICT_LANG_NONE;
        if (to == DICT_LANG_NONE) b->bad = true;
    }
    if (!b->bad && !b->write_failed) {
        uint8_t h[HEAD] = {'T', 'R', 'D', 'X', 1, 0, (uint8_t)from, (uint8_t)to, 0, b->order, STEP, 0};
        put32(h + 12, b->idx_size);
        put32(h + 16, b->syn_size);
        put32(h + 20, b->count[0]);
        put32(h + 24, b->count[1]);
        put32(h + 28, dict_file_size(d->path));
        bool ok = fseek(b->out, 0, SEEK_SET) == 0 && fwrite(h, 1, HEAD, b->out) == HEAD;
        if (fclose(b->out) != 0) ok = false;
        b->out = NULL;
        char tmp[300], dst[300];
        full_path(tmp, sizeof(tmp), d->path, ".tdx.tmp");
        full_path(dst, sizeof(dst), d->path, ".tdx");
        if (ok) { remove(dst); ok = rename(tmp, dst) == 0; }
        if (!ok) { remove(tmp); b->write_failed = true; }
    }
    d->state = b->bad ? DICT_BAD : b->write_failed ? DICT_NO_WRITE : DICT_READY;
    if (d->state == DICT_READY) read_index_head(d);
    build_stop();
}

bool dict_index_step(uint32_t* done, uint32_t* total) {
    if (done) *done = 0;
    if (total) *total = 1;
    if (s_build_id < 0) {
        int id = 0;
        while (id < s_count && s_list[id].state != DICT_NEED_INDEX) ++id;
        if (id >= s_count) return true;
        // 内存不够就先放弃，下次再建。/ Without the memory give up for now; the next try builds it.
        if (!build_begin(id)) return true;
    }
    build_t* b = &s_work->build;
    if (!b->bad && !b->write_failed) {
        const uint32_t size = b->file ? b->syn_size : b->idx_size;
        const uint32_t tail_max = b->file ? 4 : 8;
        const size_t n = fread(s_work->chunk, 1, READ_BLOCK, b->in);
        if (!n && b->pos < size) b->bad = true;
        // word_n 记已收的词字节；遇到 0 后收尾巴。tail_n 从 1 开始表示已经过了 0。
        // word_n counts word bytes; after the NUL the tail follows, tail_n starting at 1 once past it.
        for (size_t i = 0; i < n && !b->bad && !b->write_failed; ++i, ++b->pos) {
            if (!b->tail_n) {
                if (b->word_n >= WORD_CAP) { b->bad = true; break; }
                b->word[b->word_n++] = (char)s_work->chunk[i];
                if (!s_work->chunk[i]) b->tail_n = 1;
                continue;
            }
            b->tail[b->tail_n++ - 1] = s_work->chunk[i];
            if (b->tail_n <= tail_max) continue;
            build_entry(b, b->pos + 1 - b->word_n - tail_max);
            b->word_n = b->tail_n = 0;
        }
        if (done) *done = b->pos + (b->file ? b->idx_size : 0);
        if (total) *total = b->idx_size + b->syn_size;
        if (!b->bad && !b->write_failed && b->pos < size) return false;
        if (b->word_n || b->tail_n || !b->count[0]) b->bad = true;
        if (!b->star) b->order |= b->file ? ORDER_SYN_BYTES : ORDER_IDX_BYTES;
        if (!b->bad && !b->write_failed && !b->file && b->syn_size) {
            fclose(b->in);
            b->in = open_file(s_list[s_build_id].path, ".syn", "rb");
            if (!b->in) b->bad = true;
            b->file = 1;
            b->pos = 0;
            b->star = b->bytes = true;
            return false;
        }
    }
    build_finish();
    for (int i = 0; i < s_count; ++i) if (s_list[i].state == DICT_NEED_INDEX) return false;
    return true;
}

void dict_close(void) {
    dict_release();
    free(s_list);
    s_list = NULL;
    s_count = 0;
}
