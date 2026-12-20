# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：SQLite 书库：items（每本书或每一话漫画一行）和 jobs（上传后的处理任务）。
# English: The SQLite library: items (one row per book or comic episode) and jobs (processing after upload).
from __future__ import annotations

import json
import sqlite3
import threading
import time
from contextlib import contextmanager

from . import config

SCHEMA = """
CREATE TABLE IF NOT EXISTS items (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    kind TEXT NOT NULL,            -- book | comic
    title TEXT NOT NULL,
    author TEXT NOT NULL DEFAULT '',
    series TEXT NOT NULL DEFAULT '',
    number REAL,                   -- 话数 / episode number
    format TEXT NOT NULL,          -- epub | azw3 | mobi | txt | cbz
    path TEXT NOT NULL,            -- 相对 library/ / relative to library/
    size INTEGER NOT NULL DEFAULT 0,
    has_cover INTEGER NOT NULL DEFAULT 0,
    description TEXT NOT NULL DEFAULT '',
    pages INTEGER NOT NULL DEFAULT 0,
    added REAL NOT NULL,
    updated REAL NOT NULL
);
CREATE INDEX IF NOT EXISTS items_kind ON items(kind, added);
CREATE INDEX IF NOT EXISTS items_series ON items(series);
CREATE TABLE IF NOT EXISTS jobs (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    kind TEXT NOT NULL,
    name TEXT NOT NULL,
    status TEXT NOT NULL,          -- queued | running | done | failed | action
    progress REAL NOT NULL DEFAULT 0,
    message TEXT NOT NULL DEFAULT '',
    params TEXT NOT NULL DEFAULT '{}',
    items TEXT NOT NULL DEFAULT '[]',
    created REAL NOT NULL,
    updated REAL NOT NULL
);
"""

_local = threading.local()
_init_lock = threading.Lock()
_ready = False


def conn() -> sqlite3.Connection:
    global _ready
    c = getattr(_local, "c", None)
    if c is None:
        config.ensure_dirs()
        c = sqlite3.connect(config.DB_PATH, timeout=30, check_same_thread=False)
        c.row_factory = sqlite3.Row
        c.execute("PRAGMA journal_mode=WAL")
        c.execute("PRAGMA foreign_keys=ON")
        with _init_lock:
            if not _ready:
                c.executescript(SCHEMA)
                # 容器重启时，没做完的任务重新排队。/ After a restart, unfinished jobs queue again.
                c.execute("UPDATE jobs SET status='queued', progress=0 WHERE status='running'")
                c.commit()
                _ready = True
        _local.c = c
    return c


@contextmanager
def tx():
    c = conn()
    try:
        yield c
        c.commit()
    except Exception:
        c.rollback()
        raise


def reset_for_tests() -> None:
    global _ready
    c = getattr(_local, "c", None)
    if c is not None:
        c.close()
        _local.c = None
    _ready = False


# ---- items ----

def add_item(**f) -> int:
    now = time.time()
    with tx() as c:
        cur = c.execute(
            "INSERT INTO items(kind,title,author,series,number,format,path,size,has_cover,description,pages,added,updated)"
            " VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?)",
            (f["kind"], f["title"], f.get("author", ""), f.get("series", ""), f.get("number"), f["format"], f["path"],
             f.get("size", 0), int(f.get("has_cover", False)), f.get("description", ""), f.get("pages", 0), now, now))
        return cur.lastrowid


def update_item(item_id: int, **f) -> None:
    if not f:
        return
    f["updated"] = time.time()
    cols = ",".join(f"{k}=?" for k in f)
    with tx() as c:
        c.execute(f"UPDATE items SET {cols} WHERE id=?", (*f.values(), item_id))


def get_item(item_id: int) -> sqlite3.Row | None:
    return conn().execute("SELECT * FROM items WHERE id=?", (item_id,)).fetchone()


def delete_item(item_id: int) -> None:
    with tx() as c:
        c.execute("DELETE FROM items WHERE id=?", (item_id,))


def path_taken(rel: str, except_id: int | None = None) -> bool:
    row = conn().execute("SELECT id FROM items WHERE path=?", (rel,)).fetchone()
    return row is not None and row["id"] != except_id


def _like(q: str) -> str:
    return "%" + q.replace("\\", "\\\\").replace("%", "\\%").replace("_", "\\_") + "%"


def query_items(kind: str | None = None, q: str = "", author: str | None = None, series: str | None = None,
                order: str = "added", offset: int = 0, limit: int = 50) -> tuple[list[sqlite3.Row], int]:
    where, args = [], []
    if kind:
        where.append("kind=?"); args.append(kind)
    if q:
        where.append("(title LIKE ? ESCAPE '\\' OR author LIKE ? ESCAPE '\\' OR series LIKE ? ESCAPE '\\')")
        args += [_like(q)] * 3
    if author is not None:
        where.append("author=?"); args.append(author)
    if series is not None:
        where.append("series=?"); args.append(series)
    w = ("WHERE " + " AND ".join(where)) if where else ""
    orders = {
        "added": "added DESC, id DESC",
        "title": "title COLLATE NOCASE, id",
        "series": "series COLLATE NOCASE, number IS NULL, number, title COLLATE NOCASE, id",
    }
    total = conn().execute(f"SELECT COUNT(*) FROM items {w}", args).fetchone()[0]
    rows = conn().execute(f"SELECT * FROM items {w} ORDER BY {orders[order]} LIMIT ? OFFSET ?",
                          (*args, limit, offset)).fetchall()
    return rows, total


def groups(kind: str, field: str, q: str = "", offset: int = 0, limit: int = 50) -> tuple[list[sqlite3.Row], int]:
    # 按作者或系列分组：名字、条数、最新一条（取封面用）。/ Group by author or series: name, count, newest item (cover).
    assert field in ("author", "series")
    where, args = [f"kind=?", f"{field}<>''"], [kind]
    if q:
        where.append(f"{field} LIKE ? ESCAPE '\\'"); args.append(_like(q))
    w = " AND ".join(where)
    total = conn().execute(f"SELECT COUNT(DISTINCT {field}) FROM items WHERE {w}", args).fetchone()[0]
    rows = conn().execute(
        f"SELECT {field} AS name, COUNT(*) AS n, MAX(added) AS last,"
        f" (SELECT id FROM items i2 WHERE i2.kind=items.kind AND i2.{field}=items.{field}"
        f"  ORDER BY i2.has_cover DESC, i2.number IS NULL, i2.number, i2.id LIMIT 1) AS cover_id"
        f" FROM items WHERE {w} GROUP BY {field} ORDER BY {field} COLLATE NOCASE LIMIT ? OFFSET ?",
        (*args, limit, offset)).fetchall()
    return rows, total


def counts() -> dict:
    rows = conn().execute("SELECT kind, COUNT(*) n, COALESCE(SUM(size),0) s FROM items GROUP BY kind").fetchall()
    out = {"book": 0, "comic": 0, "size": 0}
    for r in rows:
        out[r["kind"]] = r["n"]
        out["size"] += r["s"]
    out["series"] = conn().execute("SELECT COUNT(DISTINCT series) FROM items WHERE kind='comic' AND series<>''").fetchone()[0]
    return out


# ---- jobs ----

def add_job(kind: str, name: str, params: dict) -> int:
    now = time.time()
    with tx() as c:
        return c.execute("INSERT INTO jobs(kind,name,status,params,created,updated) VALUES(?,?,?,?,?,?)",
                         (kind, name, "queued", json.dumps(params, ensure_ascii=False), now, now)).lastrowid


def update_job(job_id: int, **f) -> None:
    if "params" in f:
        f["params"] = json.dumps(f["params"], ensure_ascii=False)
    if "items" in f:
        f["items"] = json.dumps(f["items"])
    f["updated"] = time.time()
    cols = ",".join(f"{k}=?" for k in f)
    with tx() as c:
        c.execute(f"UPDATE jobs SET {cols} WHERE id=?", (*f.values(), job_id))


def get_job(job_id: int) -> dict | None:
    r = conn().execute("SELECT * FROM jobs WHERE id=?", (job_id,)).fetchone()
    return _job(r) if r else None


def _job(r: sqlite3.Row) -> dict:
    d = dict(r)
    d["params"] = json.loads(d["params"] or "{}")
    d["items"] = json.loads(d["items"] or "[]")
    return d


def next_job() -> dict | None:
    r = conn().execute("SELECT * FROM jobs WHERE status='queued' ORDER BY id LIMIT 1").fetchone()
    return _job(r) if r else None


def list_jobs(limit: int = 100) -> list[dict]:
    rows = conn().execute(
        "SELECT * FROM jobs ORDER BY CASE status WHEN 'running' THEN 0 WHEN 'action' THEN 1 WHEN 'queued' THEN 2"
        " ELSE 3 END, id DESC LIMIT ?", (limit,)).fetchall()
    return [_job(r) for r in rows]


def delete_job(job_id: int) -> None:
    with tx() as c:
        c.execute("DELETE FROM jobs WHERE id=?", (job_id,))


def clear_finished_jobs() -> list[dict]:
    rows = conn().execute("SELECT * FROM jobs WHERE status IN ('done','failed')").fetchall()
    with tx() as c:
        c.execute("DELETE FROM jobs WHERE status IN ('done','failed')")
    return [_job(r) for r in rows]
