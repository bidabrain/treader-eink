/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：书的文字编码：UTF-8、GBK（简体中文）、CP949（韩文，KS X 1001 加 UHC 扩展）、UTF-16。识别（BOM、UTF-16 的零字节、
 * UTF-8 是否有效，都不是时比较按 GBK 和 CP949 解出来的字像不像常用中文、韩文）和逐字解码、整段转成 UTF-8。
 * English: Text encodings for books: UTF-8, GBK (Simplified Chinese), CP949 (Korean, KS X 1001 plus the UHC
 * extension) and UTF-16. Detection (BOM, UTF-16 zero bytes, UTF-8 validity, and otherwise whether the text decoded
 * as GBK or CP949 looks like common Chinese or Korean), per-character decoding and whole-buffer UTF-8 conversion.
 *
 * 冻结：解码保留原文件的字节位置（逐字报告用了几个字节），坏字节换成 U+FFFD，至少前进一个字节；不读写文件。
 * Frozen: Decoding keeps source byte positions (each character reports the bytes it used), replaces bad bytes with
 * U+FFFD and always advances at least one byte; no file I/O.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    TEXT_ENC_UTF8 = 0, ///< UTF-8
    TEXT_ENC_GBK,      ///< GBK / GB2312（GB18030 的四字节字换成 U+FFFD）/ GBK / GB2312 (GB18030 four-byte characters become U+FFFD)
    TEXT_ENC_CP949,    ///< CP949 / EUC-KR
    TEXT_ENC_UTF16LE,  ///< UTF-16 小端 / UTF-16 little-endian
    TEXT_ENC_UTF16BE,  ///< UTF-16 大端 / UTF-16 big-endian
} text_enc_t;

/// 解一个字：s 起有 n 个字节可用，返回用掉的字节数（n 不为 0 时至少 1），坏的给 U+FFFD。
/// Decode one character from n available bytes at s, returning the bytes used (at least 1 when n is not 0); bad
/// input gives U+FFFD.
size_t text_enc_next(text_enc_t enc, const unsigned char* s, size_t n, uint32_t* cp);
/// 看一段开头的样本猜编码，*bom 填 BOM 长度。样本末尾截断的半个字不算错。/ Guess the encoding from a sample at the
/// start, setting *bom to the BOM length. A character cut off at the sample's end is not an error.
text_enc_t text_enc_detect(const unsigned char* s, size_t n, size_t* bom);
/// 不是 UTF-8 的双字节文字：按 GBK 和 CP949 各解一遍，韩文音节占六成以上且比常用汉字的比例高时是 CP949，否则 GBK。
/// For non-UTF-8 double-byte text: decode as both GBK and CP949; CP949 when Hangul syllables are at least 60% and
/// outnumber common Han characters proportionally, otherwise GBK.
text_enc_t text_enc_guess_cjk(const unsigned char* s, size_t n);
/// 按名字认编码（不分大小写），如 gb2312、euc-kr、utf-16。/ Recognize an encoding by name (case-insensitive), such
/// as gb2312, euc-kr or utf-16.
bool text_enc_from_name(const char* name, size_t len, text_enc_t* enc);
/// 整段转成零结尾的 UTF-8（PSRAM，调用方 free），内存不够返回 NULL。/ Convert a whole buffer to NUL-terminated
/// UTF-8 (PSRAM, caller frees); NULL when out of memory.
char* text_enc_to_utf8(text_enc_t enc, const char* src, size_t n, size_t* out_len);
/// 一个码点编成 UTF-8，返回字节数（0 当 U+FFFD）。/ Encode a code point as UTF-8 and return its length (0 becomes
/// U+FFFD).
size_t text_enc_put_utf8(uint32_t cp, char out[4]);
