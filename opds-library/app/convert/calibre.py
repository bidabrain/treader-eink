# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：Calibre 命令行后端：ebook-meta 读写元数据和封面，ebook-convert 在 MOBI / AZW3 和 EPUB 之间往返。没有界面。
# English: The Calibre command-line backend: ebook-meta reads and writes metadata and covers; ebook-convert round-trips
# MOBI / AZW3 through EPUB. No GUI.
from __future__ import annotations

import os
import re
import shutil
import subprocess
import tempfile
import xml.etree.ElementTree as ET
from pathlib import Path

ENV = dict(os.environ, QT_QPA_PLATFORM="offscreen", CALIBRE_CONFIG_DIRECTORY=os.environ.get(
    "CALIBRE_CONFIG_DIRECTORY", "/tmp/calibre-config"))


def available() -> bool:
    return shutil.which("ebook-meta") is not None and shutil.which("ebook-convert") is not None


def _run(args: list[str], timeout: int = 900) -> subprocess.CompletedProcess:
    r = subprocess.run(args, capture_output=True, text=True, env=ENV, timeout=timeout)
    if r.returncode != 0:
        tail = (r.stderr or r.stdout or "").strip().splitlines()[-3:]
        raise RuntimeError(f"{Path(args[0]).name} failed: " + " | ".join(tail))
    return r


NS = {"opf": "http://www.idpf.org/2007/opf", "dc": "http://purl.org/dc/elements/1.1/"}


def read_meta(book: Path) -> dict:
    # 读出书名、作者、系列、简介和封面（字节）。/ Read the title, authors, series, description and cover bytes.
    with tempfile.TemporaryDirectory() as d:
        opf, cover = Path(d) / "m.opf", Path(d) / "cover.jpg"
        _run(["ebook-meta", str(book), "--to-opf", str(opf), "--get-cover", str(cover)], timeout=120)
        meta = {"title": "", "author": "", "series": "", "number": None, "description": "", "cover": None}
        try:
            root = ET.parse(opf).getroot()
            md = root.find("opf:metadata", NS)
            if md is not None:
                t = md.find("dc:title", NS)
                meta["title"] = (t.text or "").strip() if t is not None else ""
                authors = [(a.text or "").strip() for a in md.findall("dc:creator", NS) if (a.text or "").strip()]
                meta["author"] = " & ".join(authors)
                desc = md.find("dc:description", NS)
                if desc is not None and desc.text:
                    meta["description"] = re.sub(r"<[^>]+>", " ", desc.text).strip()[:2000]
                for m in md.findall("opf:meta", NS):
                    name, content = m.get("name", ""), m.get("content", "")
                    # OPF 3 写法。/ The OPF 3 form.
                    if m.get("property") == "belongs-to-collection" and (m.text or "").strip() and not meta["series"]:
                        meta["series"] = m.text.strip()
                    elif m.get("property") == "group-position" and meta["number"] is None:
                        try:
                            meta["number"] = float(m.text or "")
                        except ValueError:
                            pass
                    if name == "calibre:series":
                        meta["series"] = content.strip()
                    elif name == "calibre:series_index":
                        try:
                            meta["number"] = float(content)
                        except ValueError:
                            pass
        except ET.ParseError:
            pass
        if meta["author"].lower() in ("unknown", "未知"):
            meta["author"] = ""
        if meta["title"].lower() in ("unknown", "未知"):
            meta["title"] = ""
        if cover.exists() and cover.stat().st_size > 0:
            meta["cover"] = cover.read_bytes()
        return meta


def write_meta(book: Path, title: str | None = None, author: str | None = None, series: str | None = None,
               number: float | None = None, cover: bytes | None = None) -> None:
    args = ["ebook-meta", str(book)]
    if title is not None:
        args += ["--title", title]
    if author is not None:
        args += ["--authors", author or "Unknown"]
    if series is not None:
        args += ["--series", series]
        if number is not None:
            args += ["--index", f"{number:g}"]
    with tempfile.TemporaryDirectory() as d:
        if cover is not None:
            p = Path(d) / "cover.jpg"
            p.write_bytes(cover)
            args += ["--cover", str(p)]
        if len(args) > 2:
            _run(args, timeout=180)


def convert(src: Path, dst: Path, extra: list[str] | None = None) -> None:
    args = ["ebook-convert", str(src), str(dst)]
    if dst.suffix.lower() == ".mobi":
        args += ["--mobi-file-type", "old"]
    _run(args + (extra or []))
