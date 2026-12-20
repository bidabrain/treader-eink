# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：书库文件：入库（放到 library/books/作者/书名.ext 或 library/comics/系列/系列 第NNN话.cbz）、改元数据时
# 同步写进文件并挪路径、封面和缩略图、删除。
# English: Library files: importing (into library/books/<author>/<title>.ext or library/comics/<series>/<series>
# 第NNN话.cbz), writing edited metadata into the file and moving it, covers and thumbnails, deleting.
from __future__ import annotations

import io
import os
import re
import shutil
import zipfile
from pathlib import Path

from PIL import Image, ImageOps

from . import config, db
from .convert import calibre, comic as comicconv, epub as epubconv

MIME = {
    "epub": "application/epub+zip",
    "azw3": "application/x-mobi8-ebook",
    "mobi": "application/x-mobipocket-ebook",
    "txt": "text/plain; charset=utf-8",
    "cbz": "application/vnd.comicbook+zip",
}
BOOK_FORMATS = ("epub", "azw3", "mobi", "txt")
THUMB = (240, 360)


def safe_part(s: str, fallback: str = "untitled") -> str:
    # 文件名里去掉不能用的字符，限制长度。/ Strip characters that cannot be in file names and cap the length.
    s = re.sub(r'[\x00-\x1f<>:"/\\|?*]', "_", s or "").strip(" .")
    s = re.sub(r"\s+", " ", s)
    return (s[:80].rstrip(" .") or fallback)


def number_text(n) -> str:
    if n is None:
        return ""
    return f"{int(n):03d}" if float(n).is_integer() else f"{n:05.1f}"


def episode_title(series: str, number, title: str = "") -> str:
    # 漫画条目的标题：“系列 第001话”，Treader 存进 comics/ 时同系列排在一起。
    # / Comic entry title "series 第001话", so Treader's comics/ shelf keeps a series together.
    if number is None:
        return title or series
    return f"{series} 第{number_text(number)}话" if series else (title or f"第{number_text(number)}话")


def rel_path_for(kind: str, fmt: str, title: str, author: str, series: str, number, except_id=None) -> str:
    if kind == "comic":
        folder = safe_part(series or title, "comic")
        stem = safe_part(episode_title(series, number, title) if series else title, "comic")
        base = f"comics/{folder}/{stem}"
    else:
        base = f"books/{safe_part(author, '_')}/{safe_part(title)}"
    rel = f"{base}.{fmt}"
    k = 2
    while db.path_taken(rel, except_id) or ((config.LIBRARY / rel).exists() and not _owned(rel, except_id)):
        rel = f"{base} ({k}).{fmt}"
        k += 1
    return rel


def _owned(rel: str, item_id) -> bool:
    if item_id is None:
        return False
    row = db.get_item(item_id)
    return row is not None and row["path"] == rel


def abs_path(rel: str) -> Path:
    p = (config.LIBRARY / rel).resolve()
    if config.LIBRARY.resolve() not in p.parents:
        raise ValueError("bad path")
    return p


# ---- 封面 / Covers ----

def cover_paths(item_id: int) -> tuple[Path, Path]:
    return config.COVERS / f"{item_id}.jpg", config.COVERS / f"{item_id}.thumb.jpg"


def save_cover(item_id: int, data: bytes | None) -> bool:
    big, thumb = cover_paths(item_id)
    if not data:
        big.unlink(missing_ok=True); thumb.unlink(missing_ok=True)
        return False
    try:
        im = Image.open(io.BytesIO(data))
        im = ImageOps.exif_transpose(im)
        if im.mode in ("RGBA", "LA", "P"):
            im = im.convert("RGBA")
            bg = Image.new("RGBA", im.size, (255, 255, 255, 255))
            im = Image.alpha_composite(bg, im)
        im = im.convert("RGB")
    except Exception:
        return False
    gray = config.load()["book"]["grayscale"]
    if gray:
        im = im.convert("L")
    full = ImageOps.contain(im, (684, 1216), Image.LANCZOS) if im.width > 684 or im.height > 1216 else im
    full.save(big, "JPEG", quality=85, optimize=True)
    ImageOps.contain(im, THUMB, Image.LANCZOS).save(thumb, "JPEG", quality=80, optimize=True)
    return True


# ---- 入库 / Import ----

def add_file(src: Path, kind: str, fmt: str, title: str, author: str = "", series: str = "", number=None,
             description: str = "", cover: bytes | None = None, pages: int = 0) -> int:
    # 把处理好的文件挪进书库并建一行。/ Move a finished file into the library and add its row.
    title = (title or src.stem).strip()
    rel = rel_path_for(kind, fmt, title, author, series, number)
    dst = abs_path(rel)
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.move(str(src), dst)
    item_id = db.add_item(kind=kind, title=title, author=author, series=series, number=number, format=fmt, path=rel,
                          size=dst.stat().st_size, description=description, pages=pages)
    if cover and save_cover(item_id, cover):
        db.update_item(item_id, has_cover=1)
    return item_id


def update_meta(item_id: int, title: str, author: str, series: str, number, description: str | None = None) -> None:
    row = db.get_item(item_id)
    if row is None:
        raise KeyError(item_id)
    src = abs_path(row["path"])
    fmt = row["format"]
    if fmt in ("epub", "azw3", "mobi") and calibre.available():
        calibre.write_meta(src, title=title, author=author, series=series, number=number)
    elif fmt == "cbz":
        rewrite_comic_info(src, series, number, title)
    rel = rel_path_for(row["kind"], fmt, title, author, series, number, except_id=item_id)
    fields = dict(title=title, author=author, series=series, number=number)
    if description is not None:
        fields["description"] = description
    if rel != row["path"]:
        dst = abs_path(rel)
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.move(str(src), dst)
        _prune(src.parent)
        fields["path"] = rel
        src = dst
    fields["size"] = src.stat().st_size
    db.update_item(item_id, **fields)


def rewrite_comic_info(cbz: Path, series: str, number, title: str) -> None:
    tmp = cbz.with_name(cbz.name + ".part")
    with zipfile.ZipFile(cbz) as zin, zipfile.ZipFile(tmp, "w", zipfile.ZIP_STORED) as zout:
        pages = 0
        rtl = False
        for info in zin.infolist():
            if info.filename.lower() == "comicinfo.xml":
                rtl = b"YesAndRightToLeft" in zin.read(info)
                continue
            pages += not info.is_dir()
            zout.writestr(info, zin.read(info))
        zout.writestr("ComicInfo.xml", comicconv.comic_info(series, number, episode_title(series, number, title),
                                                            pages, rtl), compress_type=zipfile.ZIP_DEFLATED)
    os.replace(tmp, cbz)


def set_cover(item_id: int, data: bytes) -> None:
    row = db.get_item(item_id)
    if row is None:
        raise KeyError(item_id)
    if not save_cover(item_id, data):
        raise ValueError("bad image")
    if row["format"] in ("epub", "azw3", "mobi") and calibre.available():
        big, _ = cover_paths(item_id)
        path = abs_path(row["path"])
        calibre.write_meta(path, cover=big.read_bytes())
        db.update_item(item_id, has_cover=1, size=path.stat().st_size)
    else:
        db.update_item(item_id, has_cover=1)


def replace_file(item_id: int, src: Path, fmt: str) -> None:
    # 换成新文件（比如 TXT 转成 EPUB 之后）。/ Swap in a new file (after TXT to EPUB, say).
    row = db.get_item(item_id)
    old = abs_path(row["path"])
    rel = rel_path_for(row["kind"], fmt, row["title"], row["author"], row["series"], row["number"], except_id=item_id)
    dst = abs_path(rel)
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.move(str(src), dst)
    if old != dst:
        old.unlink(missing_ok=True)
        _prune(old.parent)
    db.update_item(item_id, format=fmt, path=rel, size=dst.stat().st_size)


def delete(item_id: int) -> None:
    row = db.get_item(item_id)
    if row is None:
        return
    try:
        p = abs_path(row["path"])
        p.unlink(missing_ok=True)
        _prune(p.parent)
    except ValueError:
        pass
    save_cover(item_id, None)
    db.delete_item(item_id)


def _prune(folder: Path) -> None:
    # 删掉空了的作者或系列文件夹。/ Remove author or series folders left empty.
    root = config.LIBRARY.resolve()
    folder = folder.resolve()
    while folder != root and root in folder.parents:
        try:
            folder.rmdir()
        except OSError:
            break
        folder = folder.parent


def text_preview(item_id: int, limit: int = 4000) -> str:
    row = db.get_item(item_id)
    if row is None or row["format"] != "txt":
        return ""
    with open(abs_path(row["path"]), encoding="utf-8", errors="replace") as f:
        return f.read(limit)
