# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：PDF 小说转 EPUB：判断是不是文字型（扫描版交给漫画），按页取文字、去页眉页脚和页码、把断行接回段落，
# 有书签按书签分章，没有就按 TXT 的标题规则分章。
# English: PDF novels to EPUB. Decide whether a PDF has real text (scans go to comics), take the text page by page,
# drop running heads, footers and page numbers, rejoin broken lines into paragraphs, and split chapters by bookmarks or
# else by the TXT heading rules.
from __future__ import annotations

import re
from collections import Counter
from pathlib import Path

from . import txt as txtconv

END_PUNCT = "。！？!?…」』”’）)】》.:：;；~～—"


def classify(pdf: Path, sample: int = 14) -> dict:
    # 返回 {"text": 是文字型, "pages": 页数}。扫描图上叠了 OCR 文字层的也算扫描版：大部分抽样页是整页图。
    # / Returns {"text": has real text, "pages": count}. Scans with an OCR text layer count as scans: most sampled
    # pages are a full-page image.
    import pymupdf
    with pymupdf.open(str(pdf)) as d:
        n = d.page_count
        idx = sorted(set(list(range(min(n, sample))) + ([n // 3, n // 2, (2 * n) // 3, n - 1] if n > sample else [])))
        chars, full_img = 0, 0
        for i in idx:
            p = d[i]
            chars += len(p.get_text("text").strip())
            area = p.rect.width * p.rect.height
            for info in p.get_image_info():
                x0, y0, x1, y1 = info["bbox"]
                if area and (x1 - x0) * (y1 - y0) >= 0.7 * area:
                    full_img += 1
                    break
        k = max(1, len(idx))
        text = chars / k >= 120 and full_img / k < 0.5
        return {"text": text, "pages": n}


def _page_lines(page) -> list[tuple[float, float, str]]:
    # 一页的行：(y0, y1, 文字)。/ A page's lines: (y0, y1, text).
    out = []
    for b in page.get_text("dict")["blocks"]:
        for ln in b.get("lines", []):
            t = "".join(s["text"] for s in ln["spans"]).strip()
            if t:
                out.append((ln["bbox"][1], ln["bbox"][3], t, ln["bbox"][0], ln["bbox"][2]))
    out.sort(key=lambda x: (round(x[0]), x[3]))
    return out


def extract(pdf: Path, rules, progress=None) -> tuple[list[tuple[str, list[str]]], dict]:
    import pymupdf
    with pymupdf.open(str(pdf)) as d:
        n = d.page_count
        pages = []
        for i in range(n):
            p = d[i]
            pages.append((p.rect.height, p.rect.width, _page_lines(p)))
            if progress and i % 20 == 0:
                progress(0.6 * i / max(1, n))
        toc = [(lvl, t.strip(), pg) for lvl, t, pg in d.get_toc(simple=True) if 1 <= pg <= n]
        meta = d.metadata or {}

    # 页眉页脚：出现在很多页的上下边缘的同一行文字（数字换成 #）；纯页码行。
    # / Running heads and footers: the same edge text on many pages (digits as #); bare page-number lines.
    edge = Counter()
    for h, _, lines in pages:
        for y0, y1, t, *_ in lines:
            if y1 < h * 0.08 or y0 > h * 0.92:
                edge[re.sub(r"\d+", "#", t)] += 1
    repeated = {k for k, v in edge.items() if v >= max(3, n * 0.3)}

    def keep(h, y0, y1, t):
        if re.fullmatch(r"[-–—\s]*(?:第\s*)?\d+\s*(?:页|頁)?[-–—\s]*|[ivxlcdmIVXLCDM]+", t):
            return False
        if (y1 < h * 0.08 or y0 > h * 0.92) and re.sub(r"\d+", "#", t) in repeated:
            return False
        return True

    widths = [x1 - x0 for _, w, lines in pages for _, _, _, x0, x1 in lines]
    full = sorted(widths)[int(len(widths) * 0.8)] if widths else 0

    # 每页的段落：行宽明显短于整行，或者以句末标点结束，就断段。
    # / Paragraphs per page: break after a line clearly shorter than a full line or ending in final punctuation.
    page_paras: list[list[str]] = []
    carry = ""
    for h, _, lines in pages:
        paras = []
        for y0, y1, t, x0, x1 in lines:
            if not keep(h, y0, y1, t):
                continue
            if txtconv.is_heading(t, rules):
                if carry:
                    paras.append(carry); carry = ""
                paras.append("\x00" + t)
                continue
            carry = (carry + (" " if carry and re.match(r"[A-Za-z0-9]", t[:1]) and re.match(r"[A-Za-z0-9,]", carry[-1:])
                              else "") + t) if carry else t
            short = full and (x1 - x0) < full * 0.85
            if short or t[-1:] in END_PUNCT and (x1 - x0) < full * 0.97:
                paras.append(carry); carry = ""
        page_paras.append(paras)
    if carry:
        page_paras[-1].append(carry)

    title = (meta.get("title") or "").strip()
    author = (meta.get("author") or "").strip()
    chapters: list[tuple[str, list[str]]] = []
    top = [t for t in toc if t[0] == 1] or toc
    if len(top) >= 2:
        starts = [(pg - 1, t) for _, t, pg in top]
        if starts[0][0] > 0:
            starts.insert(0, (0, title or "前言"))
        for k, (pg, t) in enumerate(starts):
            end = starts[k + 1][0] if k + 1 < len(starts) else len(page_paras)
            paras = [p.lstrip("\x00") for ps in page_paras[pg:end] for p in ps]
            if paras and paras[0] == t:
                paras = paras[1:]
            if paras or t:
                chapters.append((t, paras))
    else:
        text = "\n".join(p.lstrip("\x00") for ps in page_paras for p in ps)
        chapters = txtconv.split_chapters(text, rules, title)
    chapters = [(t, ps) for t, ps in chapters if ps or t]
    return chapters, {"title": title, "author": author}


def first_page_jpeg(pdf: Path) -> bytes | None:
    import pymupdf
    with pymupdf.open(str(pdf)) as d:
        if not d.page_count:
            return None
        p = d[0]
        z = 1216 / max(p.rect.height, 1)
        return p.get_pixmap(matrix=pymupdf.Matrix(z, z), alpha=False).tobytes("jpeg")
