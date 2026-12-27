# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：漫画转 CBZ：每页处理照 pdf2cbz（拆跨页、切白边、等比缩放、色阶和 gamma、按灰度级数抖动、基线灰度 JPEG），
# 输入可以是 PDF、CBZ/ZIP、CBR/RAR/7Z 或一组图片。PDF 按书签或 OCR 目录自动分话。页的渲染放进进程池。
# English: Comics to CBZ. Each page is processed as in pdf2cbz (split spreads, trim white borders, fit, levels and
# gamma, dithered quantization, baseline gray JPEG). Input is a PDF, CBZ/ZIP, CBR/RAR/7Z or a set of images. PDFs are
# split into episodes by bookmarks or an OCR'd contents page. Pages render in a process pool.
from __future__ import annotations

import io
import multiprocessing
import os
import re
import shutil
import subprocess
import zipfile
from collections import Counter
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path
from xml.sax.saxutils import escape

import numpy as np
from PIL import Image, ImageFile, ImageFilter, ImageOps

Image.MAX_IMAGE_PIXELS = 200_000_000
ImageFile.LOAD_TRUNCATED_IMAGES = True

IMAGE_EXT = {".jpg", ".jpeg", ".png", ".webp", ".gif", ".bmp", ".tif", ".tiff", ".avif", ".jxl"}
ARCHIVE_EXT = {".cbz", ".zip", ".cbr", ".rar", ".cb7", ".7z"}


def natural_key(s: str):
    return [int(t) if t.isdigit() else t.lower() for t in re.split(r"(\d+)", s)]


# ---- 每页处理（pdf2cbz）/ Per-page processing (pdf2cbz) ----

def trim_box(im, white, max_cut, keep=8):
    # 只切接近纸白的外缘，每边最多 max_cut，留 keep 像素；黑底页不动。
    # / Trim only near-white margins, at most max_cut a side, keeping keep pixels; dark pages stay.
    a = np.asarray(im.filter(ImageFilter.MedianFilter(3)), dtype=np.uint8)
    h, w = a.shape
    ink = a < white
    rows = np.where(ink.sum(1) > w * 0.004)[0]
    cols = np.where(ink.sum(0) > h * 0.004)[0]
    if len(rows) == 0 or len(cols) == 0:
        return (0, 0, w, h)
    x0 = max(0, min(cols[0] - keep, int(w * max_cut)))
    x1 = min(w, max(cols[-1] + 1 + keep, int(w * (1 - max_cut))))
    y0 = max(0, min(rows[0] - keep, int(h * max_cut)))
    y1 = min(h, max(rows[-1] + 1 + keep, int(h * (1 - max_cut))))
    return (x0, y0, x1, y1)


def split_spread(im, opt):
    # 横的跨页：拆两页（rtl 先右后左 / ltr 先左后右）、转 90°，或原样。
    # / A wide spread: two pages (rtl right first / ltr left first), rotated 90 degrees, or as is.
    mode = opt["spread"]
    if mode == "none" or im.width <= im.height * 1.15:
        return [im]
    if mode == "rotate":
        return [im.transpose(Image.Transpose.ROTATE_270)]
    w = im.width // 2
    left, right = im.crop((0, 0, w, im.height)), im.crop((w, 0, im.width, im.height))
    return [right, left] if mode == "rtl" else [left, right]


def level_tables(levels):
    # 抖动用等距灰；写出时换成设备那一档的中点，JPEG 小误差不会跨档。
    # / Dither on even grays; write each level's midpoint so small JPEG errors stay in the same level.
    step = 256 // levels
    out = np.array([step * k + step // 2 for k in range(levels)], dtype=np.float32)
    out[0], out[-1] = 0, 255
    pal = Image.new("P", (1, 1))
    pal.putpalette(sum(([round(255 * k / (levels - 1))] * 3 for k in range(levels)), []))
    return out, pal


def render_page(im, opt) -> bytes:
    if opt["trim"]:
        im = im.crop(trim_box(im, opt["trim_white"], opt["trim_max"]))
    W, H = opt["width"], opt["height"]
    s = min(W / im.width, H / im.height)
    if not opt["upscale"]:
        s = min(s, 1.0)
    im = im.resize((max(1, round(im.width * s)), max(1, round(im.height * s))), Image.LANCZOS)

    a = np.asarray(im, dtype=np.float32)
    lo = min(np.percentile(a, opt["black_pct"]), 40.0)
    hi = max(np.percentile(a, 100 - opt["white_pct"]), 200.0)
    a = 255.0 * np.clip((a - lo) / max(hi - lo, 1.0), 0, 1) ** opt["gamma"]

    levels = opt["levels"]
    if levels < 256:
        out_vals, pal = level_tables(levels)
        g = Image.fromarray(a.round().astype(np.uint8), "L")
        if opt["dither"] == "fs":
            idx = np.asarray(g.convert("RGB").quantize(palette=pal, dither=Image.Dither.FLOYDSTEINBERG), dtype=np.int32)
            idx = np.where(idx >= levels, 0, idx)
        else:
            idx = np.clip(np.rint(a / (255 / (levels - 1))), 0, levels - 1).astype(np.int32)
        a = out_vals[idx]
    out = Image.fromarray(np.clip(a, 0, 255).astype(np.uint8), "L")

    if opt["pad"]:
        canvas = Image.new("L", (W, H), 255)
        canvas.paste(out, ((W - out.width) // 2, (H - out.height) // 2))
        out = canvas
    buf = io.BytesIO()
    if opt["format"] == "png":
        out.save(buf, "PNG", optimize=True)
    else:
        out.save(buf, "JPEG", quality=opt["quality"], optimize=True, progressive=False, subsampling=0)
    return buf.getvalue()


# ---- 取页 / Getting pages ----

def pdf_page_image(doc, i, opt):
    # 优先取整页那一张内嵌图；否则按目标屏幕的 2 倍渲染。/ Prefer a page's single embedded image; else render at 2x.
    import pymupdf
    page = doc[i]
    imgs = page.get_images(full=True)
    if len(imgs) == 1:
        try:
            info = doc.extract_image(imgs[0][0])
            im = Image.open(io.BytesIO(info["image"]))
            if im.width * im.height >= 0.25 * opt["width"] * opt["height"]:
                return im.convert("L")
        except Exception:
            pass
    r = page.rect
    zoom = max(opt["width"] / r.width, opt["height"] / r.height) * 2
    pix = page.get_pixmap(matrix=pymupdf.Matrix(zoom, zoom), colorspace=pymupdf.csGRAY, alpha=False)
    return Image.frombytes("L", (pix.width, pix.height), pix.samples)


def open_gray(data: bytes) -> Image.Image:
    im = Image.open(io.BytesIO(data))
    im = ImageOps.exif_transpose(im)
    if im.mode in ("RGBA", "LA", "P"):
        im = im.convert("RGBA")
        bg = Image.new("RGBA", im.size, (255, 255, 255, 255))
        im = Image.alpha_composite(bg, im)
    return im.convert("L")


# 进程池里的工作：一个任务出一张或两张图（跨页拆开）。/ Pool work: one task yields one or two images (split spread).
_pdf_cache: dict = {}


def _work(task):
    kind, src, ref, opt = task
    try:
        if kind == "pdf":
            import pymupdf
            pymupdf.TOOLS.mupdf_display_errors(False)
            doc = _pdf_cache.get(src)
            if doc is None:
                _pdf_cache.clear()
                doc = _pdf_cache[src] = pymupdf.open(src)
            im = pdf_page_image(doc, ref, opt)
        else:
            im = open_gray(Path(src).read_bytes())
    except Exception:
        return []   # 坏图跳过 / Skip broken images
    return [render_page(p, opt) for p in split_spread(im, opt)]


def workers() -> int:
    env = os.environ.get("OPDS_LIBRARY_WORKERS", "")
    if env.isdigit() and int(env) > 0:
        return int(env)
    return max(1, (os.cpu_count() or 2) - 1)


def comic_info(series: str, number, title: str, pages: int, rtl: bool, extra: dict | None = None) -> str:
    # extra 可带 author、summary、web、lang（下载来源写的）。/ extra may carry author, summary, web and lang (written
    # by download sources).
    extra = extra or {}
    num = "" if number is None else (str(int(number)) if float(number).is_integer() else str(number))
    parts = ['<?xml version="1.0" encoding="utf-8"?>',
             '<ComicInfo xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance">',
             f"  <Title>{escape(title)}</Title>"]
    if series:
        parts.append(f"  <Series>{escape(series)}</Series>")
    if num:
        parts.append(f"  <Number>{num}</Number>")
    for key, tag in (("summary", "Summary"), ("author", "Writer"), ("web", "Web"), ("lang", "LanguageISO")):
        if extra.get(key):
            parts.append(f"  <{tag}>{escape(str(extra[key]))}</{tag}>")
    parts += [f"  <PageCount>{pages}</PageCount>",
              f"  <Manga>{'YesAndRightToLeft' if rtl else 'No'}</Manga>", "</ComicInfo>", ""]
    return "\n".join(parts)


def build_cbz(tasks: list, dst: Path, opt: dict, meta: dict, progress=None) -> tuple[int, bytes | None]:
    # tasks：[("pdf", 路径, 页号) 或 ("file", 路径, None)]；写 dst，返回 (张数, 第一张图)。
    # / tasks: [("pdf", path, page) or ("file", path, None)]; writes dst and returns (images, first image).
    tmp = dst.with_name(dst.name + ".part")
    dst.parent.mkdir(parents=True, exist_ok=True)
    ext = "png" if opt["format"] == "png" else "jpg"
    rendered: list[bytes] = []
    jobs = [(k, str(s), r, opt) for k, s, r in tasks]
    n = max(1, len(jobs))
    w = min(workers(), n)
    if w <= 1:
        it = map(_work, jobs)
        ex = None
    else:
        # 任务线程里 fork 不安全，用 forkserver；Windows 没有，用 spawn。/ Forking from the job thread is unsafe; use
        # forkserver, or spawn on Windows where it does not exist.
        method = "forkserver" if "forkserver" in multiprocessing.get_all_start_methods() else "spawn"
        ex = ProcessPoolExecutor(max_workers=w, mp_context=multiprocessing.get_context(method))
        it = ex.map(_work, jobs, chunksize=4)
    try:
        for k, imgs in enumerate(it):
            rendered.extend(imgs)
            if progress:
                progress((k + 1) / n)
    finally:
        if ex:
            ex.shutdown(cancel_futures=True)
    if not rendered:
        raise ValueError("no pages")
    digits = max(3, len(str(len(rendered))))
    with zipfile.ZipFile(tmp, "w", zipfile.ZIP_STORED) as z:
        for i, data in enumerate(rendered, 1):
            z.writestr(f"{i:0{digits}d}.{ext}", data)
        z.writestr("ComicInfo.xml", comic_info(meta.get("series", ""), meta.get("number"), meta.get("title", ""),
                                               len(rendered), opt["spread"] == "rtl", meta),
                   compress_type=zipfile.ZIP_DEFLATED)
    os.replace(tmp, dst)
    return len(rendered), rendered[0]


# ---- 压缩包 / Archives ----

def extract_archive(src: Path, dest: Path) -> list[Path]:
    # 解出图片，按自然顺序返回。ZIP 用 zipfile，其余交给 bsdtar（libarchive，读 RAR/RAR5/7Z）。
    # / Extract images, returned in natural order. ZIP via zipfile; the rest via bsdtar (libarchive: RAR/RAR5/7Z).
    dest.mkdir(parents=True, exist_ok=True)
    if zipfile.is_zipfile(src):
        with zipfile.ZipFile(src) as z:
            for k, info in enumerate(z.infolist()):
                name = info.filename.replace("\\", "/")
                if info.is_dir() or Path(name).suffix.lower() not in IMAGE_EXT or "__MACOSX" in name:
                    continue
                # 不信任包里的路径：按序号存，保留原名排序。/ Never trust archive paths: store by index, keep order.
                out = dest / f"{k:06d}{Path(name).suffix.lower()}"
                with z.open(info) as fi, open(out, "wb") as fo:
                    shutil.copyfileobj(fi, fo)
                out.with_suffix(out.suffix + ".name").write_text(name, encoding="utf-8")
    else:
        tool = bsdtar()
        if not tool:
            raise RuntimeError("bsdtar not installed")
        r = subprocess.run([tool, "-xf", str(src), "-C", str(dest)], capture_output=True, text=True, errors="replace",
                           creationflags=0x08000000 if os.name == "nt" else 0)
        if r.returncode != 0 and not any(dest.rglob("*")):
            raise RuntimeError(r.stderr.strip() or "extract failed")
        for p in list(dest.rglob("*")):
            if p.is_file() and p.suffix.lower() in IMAGE_EXT:
                p.with_suffix(p.suffix + ".name").write_text(str(p.relative_to(dest)).replace("\\", "/"),
                                                            encoding="utf-8")
    files = [p for p in dest.rglob("*") if p.is_file() and p.suffix.lower() in IMAGE_EXT]
    def key(p: Path):
        tag = p.with_suffix(p.suffix + ".name")
        return natural_key(tag.read_text(encoding="utf-8") if tag.exists() else p.name)
    return sorted(files, key=key)


def bsdtar() -> str | None:
    # Windows 自带的 tar.exe 就是 bsdtar（libarchive），能解 RAR、RAR5、7Z。/ Windows' own tar.exe is bsdtar
    # (libarchive) and reads RAR, RAR5 and 7Z.
    found = shutil.which("bsdtar")
    if not found and os.name == "nt":
        exe = Path(os.environ.get("SystemRoot", r"C:\Windows")) / "System32" / "tar.exe"
        found = str(exe) if exe.is_file() else None
    return found


def is_comic_archive_with_folders(names: list[str]) -> bool:
    return len({n.rsplit("/", 1)[0] for n in names if "/" in n}) > 1


# ---- 系列名和话数 / Series and episode numbers ----

_NUM = r"(\d+(?:\.\d+)?)"
_PATTERNS = [
    rf"第\s*{_NUM}\s*[话話回集章卷册冊部]",
    rf"(?:vol(?:ume)?|v)\.?\s*{_NUM}",
    rf"(?:ch(?:apter)?|ep(?:isode)?|#)\.?\s*{_NUM}",
    rf"{_NUM}\s*[话話回集卷]",
    rf"(?:^|[\s_\-\[(（])({_NUM[1:-1]})\s*$",
]


def parse_name(stem: str) -> tuple[str, float | None]:
    # 从文件名或文件夹名猜系列名和话数。/ Guess the series and episode number from a file or folder name.
    s = re.sub(r"[\[【(（][^\])】）]*(?:汉化|漢化|scan|raw|中文|翻译|翻譯)[^\])】）]*[\])】）]", " ", stem, flags=re.I)
    s = s.replace("_", " ").strip()
    for pat in _PATTERNS:
        m = re.search(pat, s, flags=re.I)
        if m:
            num = float(m.group(1))
            series = (s[:m.start()] + " " + s[m.end():]).strip(" -_.#·:：[]【】()（）")
            series = re.sub(r"\s{2,}", " ", series)
            return series or stem.strip(), num
    return s or stem, None


def number_from(items: list, last: float = 0) -> list[tuple[float, bool, int]]:
    # 照 pdf2cbz 的 number_chapters 定话号，但从 last 接着编；返回 [(话号, 是番外, 起始页)]。
    # / Number chapters as pdf2cbz's number_chapters does, continuing after last; returns [(number, extra, start)].
    diffs = Counter(it["label"] - k for k, it in enumerate(items) if it["label"] is not None)
    base = diffs.most_common(1)[0][0] if diffs and diffs.most_common(1)[0][1] >= 2 else int(last) + 1
    if base <= last:
        base = int(last) + 1
    out, extra = [], 0
    for k, it in enumerate(items):
        num = base + k - extra
        if it["label"] is not None and it["label"] != num and it["label"] < num - 1 and k > 0:
            out.append((num - 1 + 0.5, True, it["start"]))
            extra += 1
            continue
        out.append((float(num), False, it["start"]))
    return out


def detect_pdf_chapters(pdf: Path, log=None) -> list | None:
    # 书签或 OCR 目录分话；失败返回 None（整本一个 CBZ）。/ Split by bookmarks or OCR contents; None means one CBZ.
    import pymupdf
    from . import autosplit
    autosplit.THREADS = workers()
    doc = pymupdf.open(str(pdf))
    try:
        return autosplit.detect(doc, log=log or (lambda *_: None))
    except Exception as e:  # OCR 出错就整本一个 CBZ / OCR errors fall back to one CBZ
        if log:
            log(f"autosplit: {e}")
        return None


def pdf_page_count(pdf: Path) -> int:
    import pymupdf
    with pymupdf.open(str(pdf)) as d:
        return d.page_count


def pdf_has_text(pdf: Path, sample: int = 12) -> tuple[bool, int]:
    # 抽前几页看有没有文字层：(是文字型, 页数)。/ Sample the first pages for a text layer: (text PDF, pages).
    import pymupdf
    with pymupdf.open(str(pdf)) as d:
        n = d.page_count
        pages = list(range(min(n, sample)))
        if n > sample:
            pages += [n // 2, n - 1]
        chars = sum(len(d[i].get_text("text").strip()) for i in pages)
        return chars >= 80 * len(pages), n
