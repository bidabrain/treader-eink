# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：Kindle 漫画（MOBI / AZW3）转漫画页：先由 Calibre 转成 EPUB，再按书页顺序取出图片，顺便数正文有多少字，
# 好判断它其实是不是一本书。取出的图交给 comic.py 照常做成 CBZ。
# English: Kindle comics (MOBI / AZW3) to comic pages: Calibre turns the file into EPUB, then the images are taken in
# reading order while the body text is counted, so a file that is really a book can be told apart. The images then
# go through comic.py into a CBZ as usual.
from __future__ import annotations

import hashlib
import posixpath
import re
import zipfile
from pathlib import Path
from urllib.parse import unquote
from xml.etree import ElementTree as ET

from . import comic as comicconv

MIN_IMAGES = 3            # 少于这么多张图就不像漫画 / Fewer images than this does not look like a comic
TEXT_PER_IMAGE = 300      # 平均每张图配的字超过它就像书 / More text per image than this looks like a book

_TAG_RE = re.compile(r"<[^>]+>")
_IMG_RE = re.compile(r"""<(?:img|image)\b[^>]*?\s(?:src|xlink:href|href)\s*=\s*["']([^"']+)["']""", re.I)
_SKIP_RE = re.compile(r"<(script|style|head)\b.*?</\1>", re.I | re.S)


def _opf_path(z: zipfile.ZipFile) -> str:
    root = ET.fromstring(z.read("META-INF/container.xml"))
    for el in root.iter():
        if el.tag.endswith("rootfile") and el.get("full-path"):
            return el.get("full-path")
    raise ValueError("no OPF in EPUB")


def epub_images(epub: Path, dest: Path) -> tuple[list[Path], int]:
    # 按书页顺序取出图片（同一张图只要一次，比如重复的封面），返回图片文件和正文字数。
    # / Take the images in reading order (each image once, so a repeated cover counts once); return the image files
    # and the number of body text characters.
    dest.mkdir(parents=True, exist_ok=True)
    files: list[Path] = []
    seen: set[str] = set()
    chars = 0
    with zipfile.ZipFile(epub) as z:
        names = set(z.namelist())
        opf = _opf_path(z)
        base = posixpath.dirname(opf)
        root = ET.fromstring(z.read(opf))
        manifest = {}
        spine = []
        for el in root.iter():
            tag = el.tag.rsplit("}", 1)[-1]
            if tag == "item" and el.get("id") and el.get("href"):
                manifest[el.get("id")] = posixpath.normpath(posixpath.join(base, unquote(el.get("href"))))
            elif tag == "itemref" and el.get("idref"):
                spine.append(el.get("idref"))
        for idref in spine:
            page = manifest.get(idref)
            if not page or page not in names:
                continue
            html = z.read(page).decode("utf-8", "replace")
            body = _SKIP_RE.sub(" ", html)
            chars += len(re.sub(r"\s+", "", _TAG_RE.sub(" ", body)))
            for src in _IMG_RE.findall(body):
                path = posixpath.normpath(posixpath.join(posixpath.dirname(page), unquote(src.split("#")[0])))
                if path not in names or Path(path).suffix.lower() not in comicconv.IMAGE_EXT:
                    continue
                data = z.read(path)
                digest = hashlib.sha1(data).hexdigest()
                if digest in seen:
                    continue
                seen.add(digest)
                out = dest / f"{len(files):05d}{Path(path).suffix.lower()}"
                out.write_bytes(data)
                files.append(out)
    return files, chars


def looks_like_book(images: int, chars: int) -> bool:
    # 图片太少，或者字比图多得多：这是书，不是漫画。/ Too few images, or far more text than images: a book, not a comic.
    return images < MIN_IMAGES or chars > images * TEXT_PER_IMAGE
