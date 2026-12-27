# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：后台任务：一个线程按顺序处理上传（一次一个任务；漫画的页在进程池里并行）。任务的文件在 tmp/job-<id>/，
# 做完删掉；扫描版 PDF、指定当漫画却几乎没有图的 MOBI / AZW3 停在“待处理”，等面板里选怎么办。开机和之后每小时清一次临时文件（见 sweep）。
# English: Background jobs: one thread processes uploads in order (one job at a time; comic pages run in a process
# pool). A job's files live in tmp/job-<id>/ and are removed when it ends; a scanned PDF, or a MOBI / AZW3 marked as
# a comic that has hardly any images, waits in "action" until the panel says what to do. Temporary files are swept at start and hourly after that (see sweep).
from __future__ import annotations

import logging
import shutil
import threading
import time
import traceback
from pathlib import Path

from . import config, db, library
from .convert import calibre, comic as comicconv, epub as epubconv, kindle, pdfbook, txt as txtconv

log = logging.getLogger("opds-library.jobs")
_wake = threading.Event()
_thread: threading.Thread | None = None
SWEEP_EVERY = 3600
UPLOAD_MAX_AGE = 24 * 3600   # 没传完的上传留一天，够续传 / Unfinished uploads stay a day, long enough to resume
ORPHAN_MAX_AGE = 3600


def job_dir(job_id: int) -> Path:
    return config.TMP / f"job-{job_id}"


def start() -> None:
    global _thread
    if _thread is None:
        _thread = threading.Thread(target=_loop, name="jobs", daemon=True)
        _thread.start()


def wake() -> None:
    _wake.set()


def _newest_mtime(path: Path) -> float:
    # 文件夹里最后改动的时间（分块追加只改文件，不改文件夹）。/ Latest change inside a folder (chunks touch files only).
    newest = path.stat().st_mtime
    for f in path.rglob("*"):
        try:
            newest = max(newest, f.stat().st_mtime)
        except OSError:
            pass
    return newest


def sweep(now: float | None = None) -> int:
    # 清掉没人要的临时文件：一天没动的上传、数据库里已没有任务的任务目录、书库里写到一半的 .part。返回删了几个。
    # / Remove temporary files nobody owns: uploads untouched for a day, job folders whose job is gone, and .part files
    # left half written in the library. Returns how many were removed.
    now = time.time() if now is None else now
    removed = 0
    for d in config.TMP.glob("up-*"):
        try:
            if d.is_dir() and now - _newest_mtime(d) > UPLOAD_MAX_AGE:
                shutil.rmtree(d, ignore_errors=True)
                removed += 1
        except OSError:
            pass
    for d in config.TMP.glob("job-*"):
        try:
            jid = int(d.name[4:])
        except ValueError:
            continue
        try:
            if db.get_job(jid) is None and now - _newest_mtime(d) > ORPHAN_MAX_AGE:
                shutil.rmtree(d, ignore_errors=True)
                removed += 1
        except OSError:
            pass
    for f in config.LIBRARY.rglob("*.part"):
        try:
            if now - f.stat().st_mtime > ORPHAN_MAX_AGE:
                f.unlink()
                removed += 1
        except OSError:
            pass
    if removed:
        log.info("sweep: removed %d temporary item(s)", removed)
    return removed


def _loop() -> None:
    last_sweep = 0.0
    while True:
        if time.time() - last_sweep > SWEEP_EVERY:
            last_sweep = time.time()
            try:
                sweep()
            except Exception:
                log.warning("sweep failed: %s", traceback.format_exc())
        job = db.next_job()
        if job is None:
            _wake.wait(5)
            _wake.clear()
            continue
        _run(job)


class NeedsAction(Exception):
    pass


def _run(job: dict) -> None:
    jid = job["id"]
    db.update_job(jid, status="running", progress=0, message="")

    def progress(f: float, msg: str | None = None) -> None:
        fields = {"progress": round(max(0.0, min(1.0, f)) * 100, 1)}
        if msg is not None:
            fields["message"] = msg
        db.update_job(jid, **fields)

    try:
        handler = HANDLERS[job["kind"]]
        items = handler(job, progress) or []
        db.update_job(jid, status="done", progress=100, items=items, message="")
        shutil.rmtree(job_dir(jid), ignore_errors=True)
    except NeedsAction as e:
        db.update_job(jid, status="action", message=str(e))
    except Exception as e:  # 失败的任务保留信息，删掉临时文件 / Keep the message, drop the files
        log.error("job %s failed: %s", jid, traceback.format_exc())
        db.update_job(jid, status="failed", message=str(e)[:500] or e.__class__.__name__)
        shutil.rmtree(job_dir(jid), ignore_errors=True)


def remove(job_id: int) -> None:
    shutil.rmtree(job_dir(job_id), ignore_errors=True)
    db.delete_job(job_id)


# ---- 小说 / Books ----

def _book(job, progress):
    p = job["params"]
    src = Path(p["file"])
    fmt = src.suffix.lower().lstrip(".")
    cfg = config.load()
    work = job_dir(job["id"])
    meta = {"title": "", "author": "", "series": "", "number": None, "description": "", "cover": None}
    if calibre.available():
        progress(0.05, "meta")
        try:
            meta = calibre.read_meta(src)
        except Exception as e:
            log.warning("ebook-meta: %s", e)
    progress(0.2, "images")
    out = src
    if fmt == "epub":
        out = work / ("opt-" + src.name)
        epubconv.optimize_images(src, out, cfg["book"])
    elif fmt in ("azw3", "mobi") and calibre.available():
        out = _optimize_kindle(src, fmt, work, cfg["book"], progress)
    progress(0.9, "")
    title, author = meta["title"], meta["author"]
    if not title:
        title, guess_author = txtconv.guess_title_author(Path(p.get("name", src.name)).stem)
        author = author or guess_author
    return [library.add_file(out, "book", fmt, title, author, meta["series"], meta["number"], meta["description"],
                             meta["cover"])]


def _optimize_kindle(src: Path, fmt: str, work: Path, opt: dict, progress) -> Path:
    # MOBI / AZW3 经 EPUB 往返处理图片；省得不多或往返失败就留原文件。
    # / MOBI / AZW3 images go through an EPUB round trip; keep the original if it saves little or fails.
    try:
        mid = work / "mid.epub"
        calibre.convert(src, mid)
        progress(0.45)
        opt_epub = work / "mid-opt.epub"
        changed, before, after = epubconv.optimize_images(mid, opt_epub, opt)
        if not changed or before - after < max(100_000, before * 0.1):
            return src
        progress(0.65)
        out = work / f"out.{fmt}"
        calibre.convert(opt_epub, out)
        if out.exists() and out.stat().st_size < src.stat().st_size:
            return out
    except Exception as e:
        log.warning("kindle round trip: %s", e)
    return src


def _txt(job, progress):
    p = job["params"]
    src = Path(p["file"])
    cfg = config.load()
    text, enc = txtconv.decode(src.read_bytes())
    text = txtconv.normalize(text)
    progress(0.3, enc)
    title, author = txtconv.guess_title_author(Path(p.get("name", src.name)).stem)
    title = p.get("title") or title
    author = p.get("author") or author
    rules = txtconv.compile_rules(cfg["txt_rules"])
    chapters = txtconv.split_chapters(text, rules, title)
    work = job_dir(job["id"])
    if p.get("to_epub"):
        cover = _cover_bytes(p.get("cover"))
        out = work / "book.epub"
        epubconv.build(out, title, author, chapters, cover, cfg["lang"] or "zh")
        return [library.add_file(out, "book", "epub", title, author, cover=cover, pages=len(chapters))]
    out = work / "book.txt"
    out.write_text(text, encoding="utf-8")
    item = library.add_file(out, "book", "txt", title, author, pages=len(chapters))
    if p.get("cover"):
        cover = _cover_bytes(p.get("cover"))
        if cover and library.save_cover(item, cover):
            db.update_item(item, has_cover=1)
    return [item]


def _cover_bytes(path) -> bytes | None:
    if not path or not Path(path).exists():
        return None
    try:
        return epubconv.cover_jpeg(Path(path).read_bytes(), gray=config.load()["book"]["grayscale"])
    except Exception:
        return None


def _txt2epub(job, progress):
    p = job["params"]
    row = db.get_item(p["item"])
    if row is None or row["format"] != "txt":
        raise ValueError("not a TXT item")
    cfg = config.load()
    text = library.abs_path(row["path"]).read_text(encoding="utf-8", errors="replace")
    chapters = txtconv.split_chapters(text, txtconv.compile_rules(cfg["txt_rules"]), row["title"])
    progress(0.4)
    cover = _cover_bytes(p.get("cover"))
    if cover is None and row["has_cover"]:
        big, _ = library.cover_paths(row["id"])
        cover = big.read_bytes() if big.exists() else None
    out = job_dir(job["id"]) / "book.epub"
    out.parent.mkdir(parents=True, exist_ok=True)
    epubconv.build(out, row["title"], row["author"], chapters, cover, cfg["lang"] or "zh", row["series"],
                   row["description"])
    library.replace_file(row["id"], out, "epub")
    if cover and library.save_cover(row["id"], cover):
        db.update_item(row["id"], has_cover=1)
    db.update_item(row["id"], pages=len(chapters))
    return [row["id"]]


def _pdf(job, progress):
    p = job["params"]
    src = Path(p["file"])
    if p.get("mode") == "comic":
        return _comic_pdf(job, progress)
    info = pdfbook.classify(src)
    if not info["text"]:
        raise NeedsAction("scanned")
    cfg = config.load()
    rules = txtconv.compile_rules(cfg["txt_rules"])
    chapters, meta = pdfbook.extract(src, rules, progress)
    if not any(ps for _, ps in chapters):
        raise NeedsAction("scanned")
    progress(0.7)
    title, author = meta["title"], meta["author"]
    if not title or title.lower().startswith(("microsoft word", "untitled")):
        title, guess_author = txtconv.guess_title_author(Path(p.get("name", src.name)).stem)
        author = author or guess_author
    raw = pdfbook.first_page_jpeg(src)
    cover = epubconv.cover_jpeg(raw, gray=cfg["book"]["grayscale"]) if raw else None
    out = job_dir(job["id"]) / "book.epub"
    epubconv.build(out, title, author, chapters, cover, cfg["lang"] or "zh")
    return [library.add_file(out, "book", "epub", title, author, cover=cover, pages=len(chapters))]


# ---- 漫画 / Comics ----

def _series_last(series: str) -> float:
    row = db.conn().execute("SELECT MAX(number) FROM items WHERE kind='comic' AND series=?", (series,)).fetchone()
    return row[0] or 0


def _make_comic(tasks, series: str, number, title: str, work: Path, progress, lo: float, hi: float) -> int:
    opt = config.load()["comic"]
    if series and number is None:
        number = _series_last(series) + 1
    name = library.episode_title(series, number, title) if series else title
    dst = work / f"ep-{len(list(work.glob('ep-*')))}.cbz"
    pages, first = comicconv.build_cbz(tasks, dst, opt, {"series": series, "number": number, "title": name},
                                       lambda f: progress(lo + (hi - lo) * f))
    return library.add_file(dst, "comic", "cbz", name, "", series, number, cover=first, pages=pages)


def _comic_pdf(job, progress):
    p = job["params"]
    src = Path(p["file"])
    stem = Path(p.get("name", src.name)).stem
    series, number = comicconv.parse_name(stem)
    series = p.get("series") or series
    work = job_dir(job["id"])
    n = comicconv.pdf_page_count(src)
    cfg = config.load()["comic"]
    parts = None
    if cfg.get("autosplit") and n >= 40:
        progress(0.02, "split")
        items = comicconv.detect_pdf_chapters(src)
        if items and len(items) >= 2:
            parts = comicconv.number_from(items, _series_last(series))
    if not parts:
        tasks = [("pdf", src, i) for i in range(n)]
        if number is None and not p.get("series"):
            return [_make_comic(tasks, "", None, stem, work, progress, 0.05, 1.0)]
        return [_make_comic(tasks, series, number, stem, work, progress, 0.05, 1.0)]
    out = []
    for k, (num, extra, start) in enumerate(parts):
        a = 0 if k == 0 else start - 1
        b = n if k == len(parts) - 1 else parts[k + 1][2] - 1
        tasks = [("pdf", src, i) for i in range(a, b)]
        lo, hi = 0.05 + 0.95 * k / len(parts), 0.05 + 0.95 * (k + 1) / len(parts)
        progress(lo, f"{k + 1}/{len(parts)}")
        out.append(_make_comic(tasks, series, num, stem, work, progress, lo, hi))
    return out


def _comic_archive(job, progress):
    p = job["params"]
    src = Path(p["file"])
    stem = Path(p.get("name", src.name)).stem
    work = job_dir(job["id"])
    files = comicconv.extract_archive(src, work / "x")
    if not files:
        raise ValueError("no images")
    progress(0.05, "")
    # 包里有多个文件夹：每个文件夹一话。/ Several folders in the archive: one episode each.
    groups: dict[str, list[Path]] = {}
    for f in files:
        tag = f.with_suffix(f.suffix + ".name")
        name = tag.read_text(encoding="utf-8") if tag.exists() else f.name
        groups.setdefault(name.rsplit("/", 1)[0] if "/" in name else "", []).append(f)
    series, number = comicconv.parse_name(stem)
    series = p.get("series") or series
    if len([g for g in groups.values() if len(g) >= 2]) >= 2:
        out = []
        keys = sorted(groups, key=comicconv.natural_key)
        for k, key in enumerate(keys):
            _, num = comicconv.parse_name(key.rsplit("/", 1)[-1])
            lo, hi = 0.05 + 0.95 * k / len(keys), 0.05 + 0.95 * (k + 1) / len(keys)
            out.append(_make_comic([("file", f, None) for f in groups[key]], series, num,
                                   key.rsplit("/", 1)[-1], work, progress, lo, hi))
        return out
    tasks = [("file", f, None) for f in files]
    if number is None and not p.get("series"):
        return [_make_comic(tasks, "", None, stem, work, progress, 0.05, 1.0)]
    return [_make_comic(tasks, series, number, stem, work, progress, 0.05, 1.0)]


def _kindle_comic(job, progress):
    # 上传时指定当漫画的 MOBI / AZW3：经 EPUB 取出图片做成 CBZ。几乎没有图、字很多的停下来问（force 表示已经确认过）。
    # / A MOBI / AZW3 marked as a comic at upload: images come out through EPUB and become a CBZ. One with hardly any
    # images and a lot of text stops to ask (force means the panel already confirmed).
    p = job["params"]
    src = Path(p["file"])
    if not calibre.available():
        raise NeedsAction("no_calibre")
    stem = Path(p.get("name", src.name)).stem
    work = job_dir(job["id"])
    progress(0.02, "")
    mid = work / "mid.epub"
    if not mid.exists():
        calibre.convert(src, mid, ["--no-default-epub-cover"])
    progress(0.3, "")
    shutil.rmtree(work / "img", ignore_errors=True)
    files, chars = kindle.epub_images(mid, work / "img")
    if not p.get("force") and kindle.looks_like_book(len(files), chars):
        raise NeedsAction("textbook")
    if not files:
        raise ValueError("no images")
    series, number = comicconv.parse_name(stem)
    series = p.get("series") or series
    tasks = [("file", f, None) for f in files]
    if number is None and not p.get("series"):
        return [_make_comic(tasks, "", None, stem, work, progress, 0.35, 1.0)]
    return [_make_comic(tasks, series, number, stem, work, progress, 0.35, 1.0)]


def _comic_images(job, progress):
    p = job["params"]
    files = sorted((Path(f) for f in p["files"]), key=lambda f: comicconv.natural_key(f.name))
    name = p.get("name") or "comic"
    series, number = comicconv.parse_name(name)
    if p.get("parent"):
        # 系列文件夹/第1话/图片：上一级是系列名。/ Series/episode/images: the parent folder names the series.
        series = p["parent"]
    series = p.get("series") or series
    tasks = [("file", f, None) for f in files]
    if number is None and not (p.get("series") or p.get("parent")):
        return [_make_comic(tasks, "", None, name, job_dir(job["id"]), progress, 0.0, 1.0)]
    return [_make_comic(tasks, series, number, name, job_dir(job["id"]), progress, 0.0, 1.0)]


HANDLERS = {
    "book": _book,
    "txt": _txt,
    "txt2epub": _txt2epub,
    "pdf": _pdf,
    "comic_archive": _comic_archive,
    "comic_images": _comic_images,
    "kindle_comic": _kindle_comic,
}
