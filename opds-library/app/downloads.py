# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：可选下载来源的队列和订阅。面板选的话排进 source_dl 表，一个线程按顺序下：取图片地址、一张张下到
# tmp/dl-<id>/、竖长条先切成屏幕高的页，再照上传的漫画流程转 CBZ（色阶、抖动、ComicInfo）、按系列入库。订阅（source_subs）
# 每隔 check_hours 小时查一次新话，新的自动排队。某个来源整体不能用时（额度、封 IP、没登录）暂停它一阵，别的来源照常。
# 面板可以取消排着或正在下的话：正在下的在下一张图或下一页之前停下。
# 只有 OPDS_LIBRARY_SOURCES 打开了来源才建表、起线程。
# English: The queue and subscriptions of the optional download sources. Episodes picked in the panel go into the
# source_dl table and one thread downloads them in order: get the image URLs, download each into tmp/dl-<id>/, cut tall
# strips into screen-high pages first, then convert to CBZ like uploaded comics (levels, dithering, ComicInfo) and
# import by series. Subscriptions (source_subs) are checked every check_hours hours and new episodes queue themselves.
# When a whole source stops working (quota, IP ban, no sign-in) it pauses for a while and other sources go on. The
# panel can cancel queued or running episodes; a running one stops before its next image or page. Tables
# and the thread exist only when OPDS_LIBRARY_SOURCES turns a source on.
from __future__ import annotations

import logging
import shutil
import threading
import time
import traceback
from pathlib import Path

from . import config, db, library, sources
from .convert import comic as comicconv
from .convert.strip import Pager, looks_like_strip
from .sources import SourceError, t

log = logging.getLogger("opds-library.downloads")

SCHEMA = """
CREATE TABLE IF NOT EXISTS source_subs (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    source TEXT NOT NULL,
    tid TEXT NOT NULL,
    title TEXT NOT NULL DEFAULT '',
    author TEXT NOT NULL DEFAULT '',
    cover TEXT NOT NULL DEFAULT '',
    seen INTEGER NOT NULL DEFAULT 0,      -- 已知最新话号，比它新的才自动下 / Newest known episode; newer ones download
    checked REAL NOT NULL DEFAULT 0,
    message TEXT NOT NULL DEFAULT '',
    created REAL NOT NULL,
    UNIQUE(source, tid)
);
CREATE TABLE IF NOT EXISTS source_dl (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    source TEXT NOT NULL,
    tid TEXT NOT NULL,
    no INTEGER NOT NULL,
    series TEXT NOT NULL DEFAULT '',      -- 空 = 单本 / Empty means a single volume
    title TEXT NOT NULL DEFAULT '',       -- 作品名 / Title name
    ep_title TEXT NOT NULL DEFAULT '',
    author TEXT NOT NULL DEFAULT '',
    web TEXT NOT NULL DEFAULT '',
    status TEXT NOT NULL,                 -- queued | running | done | failed
    progress REAL NOT NULL DEFAULT 0,
    message TEXT NOT NULL DEFAULT '',     -- 可翻译的中文短句 / Translatable Chinese phrase
    detail TEXT NOT NULL DEFAULT '',
    item INTEGER,
    created REAL NOT NULL,
    updated REAL NOT NULL,
    UNIQUE(source, tid, no)
);
"""

PAUSE = 600                  # 来源整体失败后暂停几秒 / Seconds a source pauses after a source-wide failure
_wake = threading.Event()
_thread: threading.Thread | None = None
_ready = False
_paused: dict[str, float] = {}
_cancel: set[int] = set()    # 面板要取消的正在下的那一话 / Running downloads the panel asked to cancel
_init_lock = threading.Lock()


class Cancelled(Exception):
    pass


def conn():
    global _ready
    c = db.conn()
    if not _ready:
        with _init_lock:
            if not _ready:
                c.executescript(SCHEMA)
                # 重启后没下完的重新排队。/ After a restart, unfinished downloads queue again.
                c.execute("UPDATE source_dl SET status='queued', progress=0 WHERE status='running'")
                c.commit()
                _ready = True
    return c


def reset_for_tests() -> None:
    global _ready
    _ready = False
    _paused.clear()


def work_dir(dl_id: int) -> Path:
    return config.TMP / f"dl-{dl_id}"


def start() -> None:
    global _thread
    if not sources.enabled() or _thread is not None:
        return
    conn()
    _thread = threading.Thread(target=_loop, name="downloads", daemon=True)
    _thread.start()


def wake() -> None:
    _wake.set()


# ---- 队列 / Queue ----

def enqueue(source: str, info: dict, nos: list[int]) -> int:
    # info 是来源的 title() 结果。已经下好或在排的跳过，失败的重新排。返回排了几话。/ info is the source's title()
    # result. Done or queued episodes are skipped, failed ones queue again. Returns how many were queued.
    eps = {e["no"]: e for e in info["episodes"]}
    single = source == "ehentai" and len(eps) == 1
    series = "" if single else info["title"]
    now = time.time()
    added = 0
    c = conn()
    for no in sorted(set(int(n) for n in nos)):
        e = eps.get(no)
        if e is None:
            continue
        row = c.execute("SELECT id, status FROM source_dl WHERE source=? AND tid=? AND no=?",
                        (source, info["id"], no)).fetchone()
        if row is not None and row["status"] != "failed":
            continue
        if row is not None:
            c.execute("UPDATE source_dl SET status='queued', progress=0, message='', detail='', updated=? WHERE id=?",
                      (now, row["id"]))
        else:
            c.execute("INSERT INTO source_dl(source,tid,no,series,title,ep_title,author,web,status,created,updated)"
                      " VALUES(?,?,?,?,?,?,?,?,'queued',?,?)",
                      (source, info["id"], no, series, info["title"], e.get("title") or "", info.get("author") or "",
                       info.get("web") or "", now, now))
        added += 1
    c.commit()
    wake()
    return added


def states(source: str, tid: str) -> dict[int, dict]:
    rows = conn().execute("SELECT no, status, progress, item FROM source_dl WHERE source=? AND tid=?",
                          (source, tid)).fetchall()
    return {r["no"]: dict(r) for r in rows}


def list_dl(limit: int = 200) -> list[dict]:
    rows = conn().execute(
        "SELECT * FROM source_dl ORDER BY CASE status WHEN 'running' THEN 0 WHEN 'queued' THEN 1 WHEN 'failed' THEN 2"
        " ELSE 3 END, CASE status WHEN 'queued' THEN id ELSE -updated END LIMIT ?", (limit,)).fetchall()
    return [dict(r) for r in rows]


def get_dl(dl_id: int) -> dict | None:
    r = conn().execute("SELECT * FROM source_dl WHERE id=?", (dl_id,)).fetchone()
    return dict(r) if r else None


def _set(dl_id: int, **f) -> None:
    f["updated"] = time.time()
    cols = ",".join(f"{k}=?" for k in f)
    c = conn()
    c.execute(f"UPDATE source_dl SET {cols} WHERE id=?", (*f.values(), dl_id))
    c.commit()


def retry(dl_id: int) -> bool:
    r = get_dl(dl_id)
    if r is None or r["status"] != "failed":
        return False
    _paused.pop(r["source"], None)
    _set(dl_id, status="queued", progress=0, message="", detail="")
    wake()
    return True


def remove(dl_id: int) -> bool:
    r = get_dl(dl_id)
    if r is None or r["status"] == "running":
        return False
    c = conn()
    c.execute("DELETE FROM source_dl WHERE id=?", (dl_id,))
    c.commit()
    shutil.rmtree(work_dir(dl_id), ignore_errors=True)
    return True


def cancel(dl_id: int) -> bool:
    # 排着的直接删；正在下的在下一张图或下一页之前停下，然后删掉这一行和临时文件。/ A queued download is removed at
    # once; a running one stops before its next image or page, then its row and files are removed.
    r = get_dl(dl_id)
    if r is None or r["status"] not in ("queued", "running"):
        return False
    if r["status"] == "running":
        _cancel.add(dl_id)
        return True
    return remove(dl_id)


def cancel_all() -> int:
    n = 0
    for r in conn().execute("SELECT id FROM source_dl WHERE status IN ('queued','running')").fetchall():
        n += cancel(r["id"])
    return n


def clear_finished() -> None:
    # 只清列表，书库里的漫画不动；清掉后同一话可以再下。/ Clears the list only, not the library; a cleared episode
    # can be downloaded again.
    c = conn()
    c.execute("DELETE FROM source_dl WHERE status IN ('done','failed')")
    c.commit()


def counts() -> dict:
    rows = conn().execute("SELECT status, COUNT(*) n FROM source_dl GROUP BY status").fetchall()
    return {r["status"]: r["n"] for r in rows}


# ---- 订阅 / Subscriptions ----

def subscribe(source: str, info: dict, backlog: bool) -> None:
    # backlog：把已有的话也全部排上；否则只等以后的新话。/ backlog queues every existing episode too; otherwise only
    # future episodes download.
    c = conn()
    c.execute("INSERT INTO source_subs(source,tid,title,author,cover,seen,checked,created) VALUES(?,?,?,?,?,?,?,?)"
              " ON CONFLICT(source,tid) DO UPDATE SET title=excluded.title, author=excluded.author,"
              " cover=excluded.cover",
              (source, info["id"], info["title"], info.get("author") or "", info.get("cover") or "",
               info.get("latest") or 0, time.time(), time.time()))
    c.commit()
    if backlog:
        enqueue(source, info, [e["no"] for e in info["episodes"]])


def unsubscribe(source: str, tid: str) -> None:
    c = conn()
    c.execute("DELETE FROM source_subs WHERE source=? AND tid=?", (source, tid))
    c.commit()


def subs(source: str | None = None) -> list[dict]:
    if source:
        rows = conn().execute("SELECT * FROM source_subs WHERE source=? ORDER BY title COLLATE NOCASE",
                              (source,)).fetchall()
    else:
        rows = conn().execute("SELECT * FROM source_subs ORDER BY title COLLATE NOCASE").fetchall()
    return [dict(r) for r in rows]


def is_subscribed(source: str, tid: str) -> bool:
    return conn().execute("SELECT 1 FROM source_subs WHERE source=? AND tid=?", (source, tid)).fetchone() is not None


def check_subs(force: bool = False) -> int:
    # 查订阅的新话并排队，返回排了几话。/ Check subscriptions for new episodes and queue them; returns how many.
    hours = max(1, int(config.load()["sources"].get("check_hours") or 6))
    now = time.time()
    added = 0
    c = conn()
    for s in subs():
        if s["source"] not in sources.enabled() or (not force and now - s["checked"] < hours * 3600):
            continue
        msg = ""
        try:
            mod = sources.get(s["source"])
            mod.forget()
            info = mod.title(s["tid"])
            new = [e["no"] for e in info["episodes"] if e["no"] > s["seen"]]
            if new:
                added += enqueue(s["source"], info, new)
            seen = max([s["seen"]] + [e["no"] for e in info["episodes"]])
            c.execute("UPDATE source_subs SET seen=?, title=?, cover=? WHERE id=?",
                      (seen, info["title"], info.get("cover") or s["cover"], s["id"]))
        except SourceError as e:
            msg = e.key
            log.warning("subscription %s/%s: %s", s["source"], s["tid"], e)
        except Exception:
            msg = t("检查失败")
            log.warning("subscription %s/%s: %s", s["source"], s["tid"], traceback.format_exc())
        c.execute("UPDATE source_subs SET checked=?, message=? WHERE id=?", (now, msg, s["id"]))
        c.commit()
    return added


# ---- 下载线程 / Download thread ----

def _next() -> dict | None:
    now = time.time()
    on = [s for s in sources.enabled() if now - _paused.get(s, 0) > PAUSE]
    if not on:
        return None
    marks = ",".join("?" * len(on))
    r = conn().execute(f"SELECT * FROM source_dl WHERE status='queued' AND source IN ({marks}) ORDER BY id LIMIT 1",
                       on).fetchone()
    return dict(r) if r else None


def _loop() -> None:
    last_check = 0.0
    while True:
        try:
            if time.time() - last_check > 600:
                last_check = time.time()
                check_subs()
            row = _next()
        except Exception:
            log.warning("downloads: %s", traceback.format_exc())
            row = None
        if row is None:
            _wake.wait(30)
            _wake.clear()
            continue
        run(row)


def run(row: dict) -> None:
    dl_id = row["id"]
    _set(dl_id, status="running", progress=0, message="", detail="")

    def progress(f: float) -> None:
        # 每张图、每页都会回调到这里，顺便看要不要取消。/ Called for every image and page; also checks for a cancel.
        if dl_id in _cancel:
            raise Cancelled()
        _set(dl_id, progress=round(max(0.0, min(1.0, f)) * 100, 1))

    try:
        progress(0)
        item = _download(row, progress)
        _set(dl_id, status="done", progress=100, item=item)
    except Cancelled:
        c = conn()
        c.execute("DELETE FROM source_dl WHERE id=?", (dl_id,))
        c.commit()
    except SourceError as e:
        mod = sources.get(row["source"])
        if getattr(mod, "is_blocking", None) and mod.is_blocking(e):
            _paused[row["source"]] = time.time()
        _set(dl_id, status="failed", message=e.key, detail=e.detail)
    except Exception as e:
        log.error("download %s failed: %s", dl_id, traceback.format_exc())
        _set(dl_id, status="failed", message=t("转换失败"), detail=(str(e) or e.__class__.__name__)[:300])
    finally:
        _cancel.discard(dl_id)
        shutil.rmtree(work_dir(dl_id), ignore_errors=True)


def _download(row: dict, progress) -> int:
    mod = sources.get(row["source"])
    urls = mod.images(row["tid"], row["no"])
    work = work_dir(row["id"])
    shutil.rmtree(work, ignore_errors=True)
    (work / "src").mkdir(parents=True)
    files = []
    for k, url in enumerate(urls):
        progress(0.75 * k / len(urls))
        data = mod.fetch_image(url)
        f = work / "src" / f"{k:05d}.img"
        f.write_bytes(data)
        files.append(f)
        progress(0.75 * (k + 1) / len(urls))

    opt = dict(config.load()["comic"])
    if mod.STRIP or looks_like_strip(files):
        # 竖长条（WEBTOON 一律是，别的来源看图片形状）：先切成屏幕高的页，每页已经是页面宽度，不再切白边、不拆跨页、
        # 从左往右。/ Tall strips (always for WEBTOON, by image shape for other sources): cut into screen-high pages
        # first; each is already page width, so no trimming, no spread split, left to right.
        (work / "pages").mkdir()
        pages: list[Path] = []

        def sink(page):
            p = work / "pages" / f"{len(pages):05d}.png"
            page.save(p, "PNG", compress_level=1)
            pages.append(p)

        pager = Pager(opt["width"], opt["height"], sink)
        for k, f in enumerate(files):
            progress(0.75 + 0.05 * k / len(files))
            try:
                pager.feed(f.read_bytes())
            except Exception:
                log.warning("skip broken image %s", f)
        pager.finish()
        files = pages
        opt.update(trim=False, spread="none", autosplit=False)
    if not files:
        raise SourceError(502, t("这一话没有图片"))

    series = row["series"]
    number = row["no"] if series else None
    name = library.episode_title(series, number, row["ep_title"]) if series else row["title"]
    dst = work / "out.cbz"
    pages_n, first = comicconv.build_cbz([("file", f, None) for f in files], dst, opt,
                                         {"series": series, "number": number, "title": name, "author": row["author"],
                                          "summary": row["ep_title"], "web": row["web"]},
                                         lambda f: progress(0.8 + 0.2 * f))
    return library.add_file(dst, "comic", "cbz", name, row["author"], series, number,
                            description=row["ep_title"] if series else "", cover=first, pages=pages_n)
