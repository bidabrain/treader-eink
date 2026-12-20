# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：EPUB：从章节生成 EPUB 3（带 NCX，旧阅读器也能看目录）；把书里的大图缩小、转灰阶；处理封面图。
# English: EPUB: build EPUB 3 from chapters (with an NCX for older readers); shrink and gray in-book images; prepare
# cover images.
from __future__ import annotations

import io
import os
import uuid
import zipfile
from pathlib import Path
from xml.sax.saxutils import escape, quoteattr

from PIL import Image, ImageOps

Image.MAX_IMAGE_PIXELS = 200_000_000

CSS = """body{margin:0;padding:0;line-height:1.6}
h1,h2{font-size:1.3em;text-align:center;margin:1.2em 0 1em}
p{text-indent:2em;margin:0 0 .35em}
div.cover{text-align:center;margin:0;padding:0}
div.cover img{max-width:100%;max-height:100%}
"""


def _lang_code(lang: str) -> str:
    return {"zh": "zh-CN", "en": "en", "ko": "ko"}.get(lang, lang or "zh-CN")


def build(dst: Path, title: str, author: str, chapters: list[tuple[str, list[str]]], cover: bytes | None = None,
          lang: str = "zh", series: str = "", description: str = "") -> None:
    # 章节是 [(标题, 段落)]；cover 是已经处理好的 JPEG。/ chapters are [(title, paragraphs)]; cover is a ready JPEG.
    book_id = f"urn:uuid:{uuid.uuid4()}"
    lc = _lang_code(lang)
    files: list[tuple[str, str]] = []   # (id, href)
    nav_points = []
    tmp = dst.with_name(dst.name + ".part")
    dst.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(tmp, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr(zipfile.ZipInfo("mimetype"), "application/epub+zip", compress_type=zipfile.ZIP_STORED)
        z.writestr("META-INF/container.xml",
                   '<?xml version="1.0" encoding="utf-8"?>\n'
                   '<container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container">'
                   '<rootfiles><rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/>'
                   '</rootfiles></container>\n')
        z.writestr("OEBPS/style.css", CSS)
        if cover:
            z.writestr("OEBPS/images/cover.jpg", cover)
            z.writestr("OEBPS/cover.xhtml", _xhtml(lc, title, '<div class="cover"><img src="images/cover.jpg" alt=""/></div>', "style.css"))
        width = max(4, len(str(len(chapters))))
        for i, (ctitle, paras) in enumerate(chapters, 1):
            href = f"text/c{i:0{width}d}.xhtml"
            body = f"<h2>{escape(ctitle)}</h2>\n" + "\n".join(f"<p>{escape(p)}</p>" for p in paras)
            z.writestr(f"OEBPS/{href}", _xhtml(lc, ctitle, body))
            files.append((f"c{i}", href))
            nav_points.append((ctitle, href))
        nav_list = "\n".join(f'<li><a href="{escape(h)}">{escape(t)}</a></li>' for t, h in nav_points)
        z.writestr("OEBPS/nav.xhtml",
                   f'<?xml version="1.0" encoding="utf-8"?>\n<!DOCTYPE html>\n'
                   f'<html xmlns="http://www.w3.org/1999/xhtml" xmlns:epub="http://www.idpf.org/2007/ops" lang="{lc}" xml:lang="{lc}">'
                   f'<head><title>{escape(title)}</title></head><body>'
                   f'<nav epub:type="toc" id="toc"><h1>{escape(title)}</h1><ol>\n{nav_list}\n</ol></nav></body></html>\n')
        ncx_points = "\n".join(
            f'<navPoint id="n{i}" playOrder="{i}"><navLabel><text>{escape(t)}</text></navLabel>'
            f'<content src="{escape(h)}"/></navPoint>' for i, (t, h) in enumerate(nav_points, 1))
        z.writestr("OEBPS/toc.ncx",
                   f'<?xml version="1.0" encoding="utf-8"?>\n'
                   f'<ncx xmlns="http://www.daisy.org/z3986/2005/ncx/" version="2005-1"><head>'
                   f'<meta name="dtb:uid" content={quoteattr(book_id)}/></head>'
                   f'<docTitle><text>{escape(title)}</text></docTitle><navMap>\n{ncx_points}\n</navMap></ncx>\n')
        manifest = ['<item id="nav" href="nav.xhtml" media-type="application/xhtml+xml" properties="nav"/>',
                    '<item id="ncx" href="toc.ncx" media-type="application/x-dtbncx+xml"/>',
                    '<item id="css" href="style.css" media-type="text/css"/>']
        spine = []
        meta_cover = ""
        if cover:
            manifest += ['<item id="cover-image" href="images/cover.jpg" media-type="image/jpeg" properties="cover-image"/>',
                         '<item id="cover" href="cover.xhtml" media-type="application/xhtml+xml"/>']
            spine.append('<itemref idref="cover" linear="yes"/>')
            meta_cover = '<meta name="cover" content="cover-image"/>'
        for fid, href in files:
            manifest.append(f'<item id="{fid}" href="{escape(href)}" media-type="application/xhtml+xml"/>')
            spine.append(f'<itemref idref="{fid}"/>')
        series_meta = ""
        if series:
            series_meta = (f'<meta property="belongs-to-collection" id="series">{escape(series)}</meta>'
                           f'<meta name="calibre:series" content={quoteattr(series)}/>')
        desc = f"<dc:description>{escape(description)}</dc:description>" if description else ""
        creator = f'<dc:creator id="creator">{escape(author)}</dc:creator>' if author else ""
        from datetime import datetime, timezone
        modified = datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
        z.writestr("OEBPS/content.opf",
                   f'<?xml version="1.0" encoding="utf-8"?>\n'
                   f'<package xmlns="http://www.idpf.org/2007/opf" version="3.0" unique-identifier="bookid" xml:lang="{lc}">'
                   f'<metadata xmlns:dc="http://purl.org/dc/elements/1.1/">'
                   f'<dc:identifier id="bookid">{book_id}</dc:identifier><dc:title>{escape(title)}</dc:title>'
                   f'{creator}<dc:language>{lc}</dc:language>{desc}'
                   f'<meta property="dcterms:modified">{modified}</meta>{meta_cover}{series_meta}</metadata>'
                   f'<manifest>{"".join(manifest)}</manifest>'
                   f'<spine toc="ncx">{"".join(spine)}</spine></package>\n')
    os.replace(tmp, dst)


def _xhtml(lang: str, title: str, body: str, css: str = "../style.css") -> str:
    return (f'<?xml version="1.0" encoding="utf-8"?>\n<!DOCTYPE html>\n'
            f'<html xmlns="http://www.w3.org/1999/xhtml" lang="{lang}" xml:lang="{lang}"><head>'
            f'<title>{escape(title)}</title><link rel="stylesheet" type="text/css" href="{css}"/></head>'
            f'<body>\n{body}\n</body></html>\n')


# ---- 图片 / Images ----

def shrink_image(data: bytes, ext: str, max_w: int, max_h: int, gray: bool, quality: int) -> bytes | None:
    # 按扩展名原格式重写：超出 max 的等比缩小，gray 时转灰阶；没变小返回 None。
    # / Rewrite in the format the extension says: fit inside max, gray when asked; None when not smaller.
    ext = ext.lower()
    if ext not in (".jpg", ".jpeg", ".png", ".webp", ".gif", ".bmp"):
        return None
    try:
        im = Image.open(io.BytesIO(data))
        if getattr(im, "is_animated", False):
            return None
        im.load()
    except Exception:
        return None
    big = im.width > max_w or im.height > max_h
    colored = im.mode not in ("L", "LA", "1", "I", "I;16")
    if not big and not (gray and colored):
        return None
    if big:
        im = ImageOps.contain(im, (max_w, max_h), Image.LANCZOS)
    alpha = im.mode in ("RGBA", "LA") or (im.mode == "P" and "transparency" in im.info)
    out = io.BytesIO()
    if ext in (".jpg", ".jpeg"):
        im = im.convert("L" if gray else "RGB")
        im.save(out, "JPEG", quality=quality, optimize=True, progressive=False)
    elif ext == ".png":
        if gray:
            im = im.convert("LA" if alpha else "L")
            if not alpha:
                # 16 级灰的 PNG 很小，墨水屏也只显示 16 级。/ A 16-gray PNG is small; the panel shows 16 grays.
                im = im.quantize(16, dither=Image.Dither.FLOYDSTEINBERG) if im.mode == "L" else im
        im.save(out, "PNG", optimize=True)
    elif ext == ".webp":
        im = im.convert(("LA" if alpha else "L") if gray else ("RGBA" if alpha else "RGB"))
        im.save(out, "WEBP", quality=quality)
    elif ext == ".gif":
        im = im.convert("L") if gray else im
        im.save(out, "GIF", optimize=True)
    else:
        im = im.convert("L" if gray else "RGB")
        im.save(out, "BMP")
    res = out.getvalue()
    return res if len(res) < len(data) or big else None


def optimize_images(src: Path, dst: Path, opt: dict) -> tuple[int, int, int]:
    # 重写 EPUB 里的图片，返回 (改了几张, 原来字节, 现在字节)。mimetype 保持第一个且不压缩。
    # / Rewrite the images in an EPUB; returns (changed, bytes before, bytes after). mimetype stays first and stored.
    changed, before, after = 0, 0, 0
    tmp = dst.with_name(dst.name + ".part")
    with zipfile.ZipFile(src) as zin, zipfile.ZipFile(tmp, "w", zipfile.ZIP_DEFLATED) as zout:
        names = zin.namelist()
        if "mimetype" in names:
            zout.writestr(zipfile.ZipInfo("mimetype"), zin.read("mimetype"), compress_type=zipfile.ZIP_STORED)
        for info in zin.infolist():
            if info.filename == "mimetype" or info.is_dir():
                continue
            data = zin.read(info)
            ext = os.path.splitext(info.filename)[1].lower()
            if ext in (".jpg", ".jpeg", ".png", ".webp", ".gif", ".bmp"):
                before += len(data)
                new = shrink_image(data, ext, opt["max_width"], opt["max_height"], opt["grayscale"], opt["quality"])
                if new is not None:
                    data = new
                    changed += 1
                after += len(data)
            ct = zipfile.ZIP_STORED if ext in (".jpg", ".jpeg", ".png", ".gif", ".webp") else zipfile.ZIP_DEFLATED
            zi = zipfile.ZipInfo(info.filename, date_time=info.date_time)
            zi.external_attr = info.external_attr
            zout.writestr(zi, data, compress_type=ct)
    os.replace(tmp, dst)
    return changed, before, after


def cover_jpeg(data: bytes, max_w: int = 684, max_h: int = 1216, gray: bool = True, quality: int = 85) -> bytes:
    # 封面：转正方向、去透明、缩进屏幕大小。/ Cover: upright, flattened, fitted to the screen.
    im = Image.open(io.BytesIO(data))
    im = ImageOps.exif_transpose(im)
    if im.mode in ("RGBA", "LA", "P"):
        im = im.convert("RGBA")
        bg = Image.new("RGBA", im.size, (255, 255, 255, 255))
        im = Image.alpha_composite(bg, im)
    im = im.convert("L" if gray else "RGB")
    im = ImageOps.contain(im, (max_w, max_h), Image.LANCZOS) if im.width > max_w or im.height > max_h else im
    out = io.BytesIO()
    im.save(out, "JPEG", quality=quality, optimize=True)
    return out.getvalue()
