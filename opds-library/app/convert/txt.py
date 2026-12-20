# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：TXT：识别编码转 UTF-8、规整空行和空白、按标题行分章（规则和 Treader 的 TXT 目录一致，可加自定义正则）。
# English: TXT: detect the encoding and convert to UTF-8, tidy blank lines and spaces, and split chapters at heading
# lines (the rules match Treader's TXT contents, plus optional custom regexes).
from __future__ import annotations

import codecs
import re

# Treader 认的标题：第 + 数字（阿拉伯或中文）+ 章节卷回集部篇，或 Chapter + 数字。再加几个常见的无号标题。
# / Headings Treader recognises: 第 + a number + 章节卷回集部篇, or Chapter + a number; plus a few unnumbered ones.
DEFAULT_RULES = [
    r"^第\s*[0-9０-９零〇一二三四五六七八九十百千万两]+\s*[章节節卷回集部篇](?:\s|$|[:：、.·\-—])",
    r"^Chapter\s*\d+\b",
    r"^(?:序章|序言|楔子|引子|前言|尾声|尾聲|后记|後記|番外[篇]?|终章|終章)(?:\s|$|[:：、.·\-—])",
]
TITLE_MAX = 40  # 太长的行不算标题 / Longer lines are never headings


def decode(data: bytes) -> tuple[str, str]:
    # 返回 (文字, 编码名)。BOM → UTF-8 → 中文常见编码 → charset-normalizer。
    # / Returns (text, encoding). BOM, then UTF-8, then common CJK encodings, then charset-normalizer.
    for bom, enc in ((codecs.BOM_UTF8, "utf-8-sig"), (codecs.BOM_UTF32_LE, "utf-32"), (codecs.BOM_UTF32_BE, "utf-32"),
                     (codecs.BOM_UTF16_LE, "utf-16"), (codecs.BOM_UTF16_BE, "utf-16")):
        if data.startswith(bom):
            return data.decode(enc, errors="replace"), enc
    try:
        return data.decode("utf-8"), "utf-8"
    except UnicodeDecodeError:
        pass
    # 没有 BOM 的 UTF-16：很多 \0。/ UTF-16 without a BOM: lots of NULs.
    head = data[:4096]
    if head.count(0) > len(head) // 4:
        le = head[1::2].count(0) > head[0::2].count(0)
        return data.decode("utf-16-le" if le else "utf-16-be", errors="replace"), "utf-16"
    candidates = []
    for enc in ("gb18030", "big5", "shift_jis", "euc-kr"):
        try:
            candidates.append((enc, data.decode(enc)))
        except UnicodeDecodeError:
            continue
    if len(candidates) == 1:
        return candidates[0][1], candidates[0][0]
    try:
        from charset_normalizer import from_bytes
        best = from_bytes(data[:2_000_000]).best()
        if best is not None and best.encoding:
            enc = best.encoding
            # GBK 一族统一用 gb18030（超集）。/ Use gb18030, the superset, for the GBK family.
            if enc.lower().replace("_", "") in ("gb2312", "gbk", "gb18030", "hz"):
                enc = "gb18030"
            return data.decode(enc, errors="replace"), enc
    except Exception:
        pass
    if candidates:
        return candidates[0][1], candidates[0][0]
    return data.decode("gb18030", errors="replace"), "gb18030"


_ZW = re.compile("[​‌‍⁠﻿]")


def normalize(text: str) -> str:
    # 统一换行、去零宽字符、去行尾空白、连续空行压成一行。/ Normalize newlines, drop zero-width characters and
    # trailing blanks, and collapse runs of blank lines.
    text = text.replace("\r\n", "\n").replace("\r", "\n")
    text = _ZW.sub("", text).replace("\x00", "")
    lines = [ln.rstrip() for ln in text.split("\n")]
    out, blank = [], 0
    for ln in lines:
        if not ln.strip():
            blank += 1
            if blank == 1 and out:
                out.append("")
            continue
        blank = 0
        out.append(ln)
    while out and not out[-1]:
        out.pop()
    return "\n".join(out) + "\n"


def compile_rules(extra: str = "") -> list[re.Pattern]:
    rules = list(DEFAULT_RULES)
    for ln in (extra or "").splitlines():
        ln = ln.strip()
        if ln and not ln.startswith("#"):
            rules.append(ln)
    out = []
    for r in rules:
        try:
            out.append(re.compile(r, re.I))
        except re.error:
            continue
    return out


def is_heading(line: str, rules: list[re.Pattern]) -> bool:
    s = line.strip().lstrip("　")
    if not s or len(s) > TITLE_MAX:
        return False
    return any(r.search(s) for r in rules)


def split_chapters(text: str, rules: list[re.Pattern], fallback_title: str = "") -> list[tuple[str, list[str]]]:
    # 返回 [(标题, 段落)]。第一个标题前的文字够多时单独成一章。没有标题时按约 6000 字切。
    # / Returns [(title, paragraphs)]. Text before the first heading becomes its own chapter when long enough.
    # Without headings, the text is cut about every 6000 characters.
    chapters: list[tuple[str, list[str]]] = []
    title, paras = None, []
    for ln in text.split("\n"):
        if is_heading(ln, rules):
            if title is not None or sum(len(p) for p in paras) > 200:
                chapters.append((title or fallback_title or "前言", paras))
            title, paras = ln.strip().lstrip("　"), []
            continue
        s = ln.strip().lstrip("　")
        if s:
            paras.append(s)
    if title is not None or paras:
        chapters.append((title or fallback_title or "正文", paras))
    if len(chapters) <= 1 and chapters:
        # 没有标题：按字数切。/ No headings: cut by length.
        all_paras = chapters[0][1]
        chapters, cur, size = [], [], 0
        for p in all_paras:
            cur.append(p)
            size += len(p)
            if size >= 6000:
                chapters.append((f"{len(chapters) + 1}", cur))
                cur, size = [], 0
        if cur or not chapters:
            chapters.append((f"{len(chapters) + 1}", cur))
    return chapters


def guess_title_author(stem: str) -> tuple[str, str]:
    # 《书名》作者、书名 - 作者、书名 作者：xx 这类文件名。/ File names like 《title》author, title - author.
    s = stem.strip()
    m = re.match(r"^《(.+?)》\s*(?:作者[:：]?)?\s*(.*)$", s)
    if m:
        return m.group(1).strip(), m.group(2).strip(" -_()（）[]【】")
    m = re.match(r"^(.+?)\s*(?:作者[:：]|by\s+)\s*(.+)$", s, re.I)
    if m:
        return m.group(1).strip(" -_"), m.group(2).strip()
    m = re.match(r"^(.+?)\s+-\s+(.+)$", s)
    if m:
        return m.group(1).strip(), m.group(2).strip()
    return s, ""
