# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：网页面板：首次设置密码、登录、书库（小说和漫画系列）、单本编辑（元数据、封面、TXT 转 EPUB）、上传（分块，
# 过 Cloudflare 的 100 MB 单请求上限）和任务、设置；OPDS 在 opds.py。面板和 OPDS 用各自的密码。
# 可选的漫画下载来源（WEBTOON、E-Hentai）的页面也在这里，没打开时都是 404。
# English: The web panel: first-run password, login, the library (books and comic series), item editing (metadata,
# cover, TXT to EPUB), uploads (chunked, under Cloudflare's 100 MB request limit) and jobs, settings; OPDS lives in
# opds.py. The panel and OPDS have separate passwords. The optional comic download sources' pages (WEBTOON, E-Hentai)
# live here too and answer 404 while turned off.
from __future__ import annotations

import hashlib
import hmac
import io
import logging
import math
import os
import re
import shutil
import threading
import time
from contextlib import asynccontextmanager
from pathlib import Path
from urllib.parse import quote

import httpx
from fastapi import FastAPI, File, Form, HTTPException, Request, UploadFile
from fastapi.responses import FileResponse, HTMLResponse, JSONResponse, RedirectResponse, Response
from fastapi.staticfiles import StaticFiles
from fastapi.templating import Jinja2Templates
from itsdangerous import BadSignature, URLSafeTimedSerializer
from PIL import Image, ImageOps

from . import config, db, downloads, i18n, jobs, lan, library, opds, sources, tunnel
from .convert import calibre, comic as comicconv

logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(name)s: %(message)s")
HERE = Path(__file__).resolve().parent
SESSION_DAYS = 30


@asynccontextmanager
async def lifespan(app: FastAPI):
    config.ensure_dirs()
    db.conn()
    config.load()
    jobs.start()
    downloads.start()
    tunnel.start()
    tunnel.watchdog()
    yield
    tunnel.stop()


app = FastAPI(lifespan=lifespan, docs_url=None, redoc_url=None, openapi_url=None)
app.mount("/static", StaticFiles(directory=HERE / "static"), name="static")
app.include_router(opds.router)
templates = Jinja2Templates(directory=HERE / "templates")
templates.env.filters["datefmt"] = lambda ts: time.strftime("%Y-%m-%d", time.localtime(ts))


# ---- 会话 / Sessions ----

def _signer() -> URLSafeTimedSerializer:
    cfg = config.load()
    # 改密码后旧会话作废：钥匙里带上密码哈希。/ Changing the password voids old sessions: the key includes its hash.
    return URLSafeTimedSerializer(cfg["secret"] + cfg["panel_hash"], salt="session")


def _session(request: Request) -> str | None:
    raw = request.cookies.get("session")
    # 桌面版不设面板密码时只认本机窗口的会话。/ Without a panel password the desktop app accepts only its own window.
    if not raw or not (config.load()["panel_hash"] or _app_window(request)):
        return None
    try:
        return _signer().loads(raw, max_age=SESSION_DAYS * 86400)
    except BadSignature:
        return None


def _csrf(sid: str) -> str:
    return hmac.new(config.load()["secret"].encode(), f"csrf:{sid}".encode(), hashlib.sha256).hexdigest()[:32]


def _https(request: Request) -> bool:
    return request.url.scheme == "https" or request.headers.get("x-forwarded-proto", "") == "https"


def _set_session(resp: Response, request: Request) -> None:
    sid = hashlib.sha256(str(time.time_ns()).encode() + config.load()["secret"].encode()).hexdigest()[:24]
    resp.set_cookie("session", _signer().dumps(sid), max_age=SESSION_DAYS * 86400, httponly=True, samesite="lax",
                    secure=_https(request), path="/")


class Redirect(Exception):
    def __init__(self, url: str):
        self.url = url


@app.exception_handler(Redirect)
async def _redirect(request: Request, exc: Redirect):
    return RedirectResponse(exc.url, status_code=303)


def need_login(request: Request) -> str:
    if not config.load()["panel_hash"] and not config.DESKTOP:
        raise Redirect("/setup")
    sid = _session(request)
    if sid is None:
        if request.url.path.startswith("/api/"):
            raise HTTPException(401)
        raise Redirect("/login?next=" + quote(request.url.path))
    return sid


async def need_post(request: Request) -> str:
    # 登录 + CSRF：表单的 csrf 字段或 X-CSRF 头。/ Login plus CSRF: the form's csrf field or the X-CSRF header.
    sid = need_login(request)
    token = request.headers.get("x-csrf", "")
    if not token:
        ct = request.headers.get("content-type", "")
        if "form" in ct:
            token = str((await request.form()).get("csrf", ""))
    if not hmac.compare_digest(token, _csrf(sid)):
        raise HTTPException(403, "csrf")
    return sid


_fails: dict[str, list[float]] = {}


def _client(request: Request) -> str:
    return request.headers.get("cf-connecting-ip") or (request.client.host if request.client else "?")


def _locked(ip: str) -> bool:
    now = time.time()
    recent = [t for t in _fails.get(ip, []) if now - t < 300]
    _fails[ip] = recent
    return len(recent) >= 5


def render(request: Request, template: str, sid: str | None = None, **ctx) -> HTMLResponse:
    lang = i18n.pick(request, config.load()["lang"])
    ctx.update(request=request, t=i18n.translator(lang), lang=lang, csrf=_csrf(sid) if sid else "",
               version=config.VERSION, path=request.url.path, fmt_size=fmt_size, cover_v=cover_v,
               number_text=library.number_text, sources_on=sources.enabled(), desktop=config.DESKTOP,
               app_window=_app_window(request), lan_hosts=_lan_hosts() if config.DESKTOP else [])
    return templates.TemplateResponse(request, template, ctx)


def _lan_hosts() -> list[str]:
    return [f"{ip}:{config.PORT}" for ip in lan.addresses()] or [f"127.0.0.1:{config.PORT}"]


def _loopback(request: Request) -> bool:
    return bool(request.client) and request.client.host in ("127.0.0.1", "::1")


def _app_window(request: Request) -> bool:
    # 桌面版自己的窗口（本机访问）。/ The desktop app's own window (a local request).
    return config.DESKTOP and _loopback(request)


# ---- 桌面版 / Desktop app ----
# desktop.py 启动时给一个随机令牌；只认本机来的请求。/ desktop.py hands over a random token at start; only local
# requests are accepted.
desktop_hooks: dict = {}


def _desktop_ok(request: Request, token: str) -> bool:
    want = os.environ.get("OPDS_LIBRARY_DESKTOP_TOKEN", "")
    return config.DESKTOP and bool(want) and _loopback(request) and hmac.compare_digest(token, want)


@app.get("/desktop/login")
def desktop_login(request: Request, token: str = ""):
    # 桌面窗口自动登录，不用输面板密码。/ The desktop window signs in without the panel password.
    if not _desktop_ok(request, token):
        raise HTTPException(404)
    resp = RedirectResponse("/", 303)
    _set_session(resp, request)
    return resp


@app.post("/desktop/show")
def desktop_show(request: Request, token: str = ""):
    # 第二次双击 exe：把已经开着的窗口叫出来。/ A second launch brings the open window forward.
    if not _desktop_ok(request, token) or "show" not in desktop_hooks:
        raise HTTPException(404)
    desktop_hooks["show"]()
    return {"ok": True}


def fmt_size(n: int) -> str:
    for unit in ("B", "KB", "MB", "GB"):
        if n < 1024 or unit == "GB":
            return f"{n:.0f} {unit}" if unit == "B" else f"{n:.1f} {unit}"
        n /= 1024
    return str(n)


def cover_v(row) -> int:
    return int(row["updated"])


# ---- 首次设置和登录 / First run and login ----

@app.get("/setup", response_class=HTMLResponse)
def setup_page(request: Request):
    if config.load()["panel_hash"] or config.DESKTOP:
        return RedirectResponse("/", 303)
    return render(request, "setup.html")


@app.post("/setup")
def setup(request: Request, password: str = Form(...), password2: str = Form(...)):
    # 桌面版不走首次设置：面板密码在 App 的设置里可选。/ The desktop app skips first-run setup; the panel password is
    # optional in its settings.
    if config.load()["panel_hash"] or config.DESKTOP:
        return RedirectResponse("/", 303)
    if len(password) < 6 or password != password2:
        return render(request, "setup.html", error=True)
    config.update(panel_hash=config.hash_password(password))
    resp = RedirectResponse("/", 303)
    _set_session(resp, request)
    return resp


@app.get("/login", response_class=HTMLResponse)
def login_page(request: Request, next: str = "/"):
    if not config.load()["panel_hash"]:
        if config.DESKTOP:
            # 没设面板密码：局域网的浏览器进不来。/ No panel password: LAN browsers cannot get in.
            return render(request, "login.html", next=next, lan_off=True)
        return RedirectResponse("/setup", 303)
    return render(request, "login.html", next=next)


@app.post("/login")
def login(request: Request, password: str = Form(...), next: str = Form("/")):
    ip = _client(request)
    if _locked(ip):
        return render(request, "login.html", next=next, locked=True)
    if not config.check_password(password, config.load()["panel_hash"]):
        _fails.setdefault(ip, []).append(time.time())
        return render(request, "login.html", next=next, error=True)
    _fails.pop(ip, None)
    target = next if next.startswith("/") and not next.startswith("//") else "/"
    resp = RedirectResponse(target, 303)
    _set_session(resp, request)
    return resp


@app.post("/logout")
async def logout(request: Request):
    await need_post(request)
    resp = RedirectResponse("/login", 303)
    resp.delete_cookie("session", path="/")
    return resp


@app.get("/lang/{code}")
def set_lang(request: Request, code: str):
    back = request.headers.get("referer", "/")
    resp = RedirectResponse(back if back else "/", 303)
    if code in i18n.LANGS:
        resp.set_cookie("lang", code, max_age=365 * 86400, samesite="lax", path="/")
    return resp


@app.get("/healthz")
def healthz():
    return {"ok": True, "version": config.VERSION}


# ---- 书库 / Library ----

PER_PAGE = 60


@app.get("/", response_class=HTMLResponse)
def library_page(request: Request, kind: str = "book", q: str = "", page: int = 1):
    sid = need_login(request)
    kind = kind if kind in ("book", "comic") else "book"
    page = max(1, page)
    if kind == "comic":
        rows, total = db.groups("comic", "series", q=q, offset=(page - 1) * PER_PAGE, limit=PER_PAGE)
        singles, _ = db.query_items(kind="comic", series="", q=q, limit=500) if page == 1 else ([], 0)
    else:
        rows, total = db.query_items(kind="book", q=q, order="added", offset=(page - 1) * PER_PAGE, limit=PER_PAGE)
        singles = []
    return render(request, "library.html", sid, kind=kind, q=q, rows=rows, singles=singles, page=page,
                  pages=max(1, math.ceil(total / PER_PAGE)), total=total, counts=db.counts(),
                  active=sum(1 for j in db.list_jobs(200) if j["status"] in ("queued", "running", "action")))


@app.get("/series", response_class=HTMLResponse)
def series_page(request: Request, name: str):
    sid = need_login(request)
    rows, total = db.query_items(kind="comic", series=name, order="series", limit=2000)
    if not rows:
        return RedirectResponse("/?kind=comic", 303)
    return render(request, "series.html", sid, name=name, rows=rows, total=total,
                  size=sum(r["size"] for r in rows))


@app.post("/series/rename")
async def series_rename(request: Request, name: str = Form(...), new: str = Form(...)):
    await need_post(request)
    new = new.strip()
    rows, _ = db.query_items(kind="comic", series=name, limit=5000)
    if new and new != name:
        for r in rows:
            library.update_meta(r["id"], library.episode_title(new, r["number"], r["title"]) if r["number"] is not None
                                else r["title"], r["author"], new, r["number"])
    return RedirectResponse("/series?name=" + quote(new or name), 303)


@app.post("/series/delete")
async def series_delete(request: Request, name: str = Form(...)):
    await need_post(request)
    rows, _ = db.query_items(kind="comic", series=name, limit=5000)
    for r in rows:
        library.delete(r["id"])
    return RedirectResponse("/?kind=comic", 303)


@app.get("/item/{item_id}", response_class=HTMLResponse)
def item_page(request: Request, item_id: int, saved: int = 0):
    sid = need_login(request)
    row = db.get_item(item_id)
    if row is None:
        raise HTTPException(404)
    return render(request, "item.html", sid, row=row, saved=saved, preview=library.text_preview(item_id, 1500),
                  calibre=calibre.available())


@app.post("/item/{item_id}")
async def item_save(request: Request, item_id: int):
    await need_post(request)
    f = await request.form()
    row = db.get_item(item_id)
    if row is None:
        raise HTTPException(404)
    title = str(f.get("title", "")).strip() or row["title"]
    num_raw = str(f.get("number", "")).strip()
    try:
        number = float(num_raw) if num_raw else None
    except ValueError:
        number = row["number"]
    library.update_meta(item_id, title, str(f.get("author", "")).strip(), str(f.get("series", "")).strip(), number,
                        str(f.get("description", "")).strip())
    return RedirectResponse(f"/item/{item_id}?saved=1", 303)


@app.post("/item/{item_id}/cover")
async def item_cover(request: Request, item_id: int, cover: UploadFile = File(...)):
    await need_post(request)
    data = await cover.read()
    try:
        library.set_cover(item_id, data)
    except (KeyError, ValueError):
        raise HTTPException(400, "bad image")
    return RedirectResponse(f"/item/{item_id}?saved=1", 303)


@app.post("/item/{item_id}/epub")
async def item_epub(request: Request, item_id: int, cover: UploadFile | None = File(None)):
    await need_post(request)
    row = db.get_item(item_id)
    if row is None or row["format"] != "txt":
        raise HTTPException(400)
    jid = db.add_job("txt2epub", row["title"], {"item": item_id})
    d = jobs.job_dir(jid)
    d.mkdir(parents=True, exist_ok=True)
    params = {"item": item_id}
    if cover is not None and cover.filename:
        p = d / "cover.img"
        p.write_bytes(await cover.read())
        params["cover"] = str(p)
    db.update_job(jid, params=params)
    jobs.wake()
    return RedirectResponse("/upload", 303)


@app.post("/item/{item_id}/delete")
async def item_delete(request: Request, item_id: int):
    await need_post(request)
    row = db.get_item(item_id)
    library.delete(item_id)
    if row is not None and row["kind"] == "comic" and row["series"]:
        return RedirectResponse("/series?name=" + quote(row["series"]), 303)
    return RedirectResponse("/?kind=" + (row["kind"] if row else "book"), 303)


@app.get("/item/{item_id}/download")
def item_download(request: Request, item_id: int):
    need_login(request)
    row = db.get_item(item_id)
    if row is None:
        raise HTTPException(404)
    return FileResponse(library.abs_path(row["path"]), media_type=library.MIME[row["format"]],
                        filename=library.safe_part(row["title"]) + "." + row["format"])


@app.get("/cover/{item_id}.jpg")
def panel_cover(request: Request, item_id: int, big: int = 0):
    need_login(request)
    full, thumb = library.cover_paths(item_id)
    p = full if big else thumb
    if not p.exists():
        raise HTTPException(404)
    return FileResponse(p, media_type="image/jpeg", headers={"Cache-Control": "private, max-age=86400"})


# ---- 上传和任务 / Uploads and jobs ----

BOOK_EXT = {".epub", ".azw3", ".mobi"}
_UID = re.compile(r"^[a-f0-9]{16,40}$")


def _upload_root(uid: str) -> Path:
    if not _UID.match(uid):
        raise HTTPException(400, "bad id")
    return config.TMP / f"up-{uid}"


def _safe_rel(path: str) -> Path:
    parts = [library.safe_part(p, "_") for p in re.split(r"[\\/]+", path) if p not in ("", ".", "..")]
    if not parts:
        raise HTTPException(400, "bad path")
    return Path(*parts)


@app.get("/upload", response_class=HTMLResponse)
def upload_page(request: Request):
    sid = need_login(request)
    return render(request, "upload.html", sid, calibre=calibre.available())


@app.post("/api/upload/{uid}")
async def upload_chunk(request: Request, uid: str, path: str, offset: int = 0):
    await need_post(request)
    root = _upload_root(uid) / "f"
    dst = root / _safe_rel(path)
    dst.parent.mkdir(parents=True, exist_ok=True)
    have = dst.stat().st_size if dst.exists() else 0
    if offset == 0:
        mode = "wb"
    elif offset == have:
        mode = "ab"
    else:
        return JSONResponse({"size": have}, status_code=409)
    with open(dst, mode) as f:
        async for chunk in request.stream():
            f.write(chunk)
    return {"size": dst.stat().st_size}


@app.post("/api/upload/{uid}/done")
async def upload_done(request: Request, uid: str):
    await need_post(request)
    opts = await request.json()
    root = _upload_root(uid) / "f"
    if not root.exists():
        raise HTTPException(400, "nothing uploaded")
    created, skipped = plan_jobs(root, opts)
    shutil.rmtree(root.parent, ignore_errors=True)
    jobs.wake()
    return {"jobs": created, "skipped": skipped}


def plan_jobs(root: Path, opts: dict) -> tuple[list[int], list[str]]:
    # 按扩展名分任务；同一文件夹里的图片合成一话。/ One job per file by extension; images in a folder make an episode.
    series = str(opts.get("series", "")).strip()
    pdf_mode = "comic" if opts.get("pdf_mode") == "comic" else "auto"
    txt_epub = bool(opts.get("txt_epub"))
    kindle_comic = bool(opts.get("kindle_comic"))
    created, skipped = [], []
    image_dirs: dict[Path, list[Path]] = {}
    for f in sorted(root.rglob("*"), key=lambda p: comicconv.natural_key(str(p))):
        if not f.is_file():
            continue
        ext = f.suffix.lower()
        rel = f.relative_to(root)
        if ext in comicconv.IMAGE_EXT:
            image_dirs.setdefault(rel.parent, []).append(f)
            continue
        if ext in (".mobi", ".azw3") and kindle_comic:
            kind, params = "kindle_comic", {"series": series}
        elif ext in BOOK_EXT:
            kind, params = "book", {}
        elif ext == ".txt":
            kind, params = "txt", {"to_epub": txt_epub}
        elif ext == ".pdf":
            kind, params = "pdf", {"mode": pdf_mode, "series": series}
        elif ext in comicconv.ARCHIVE_EXT:
            kind, params = "comic_archive", {"series": series}
        else:
            skipped.append(str(rel))
            continue
        jid = db.add_job(kind, f.name, {})
        d = jobs.job_dir(jid)
        d.mkdir(parents=True, exist_ok=True)
        # 保留原名：Calibre 读不到书名时拿文件名当书名。/ Keep the name: Calibre falls back to it for the title.
        dst = d / f.name
        shutil.move(str(f), dst)
        params.update(file=str(dst), name=f.name)
        db.update_job(jid, params=params)
        created.append(jid)
    for rel_dir, files in image_dirs.items():
        name = rel_dir.name or (files[0].stem if len(files) == 1 else series or "comic")
        parent = rel_dir.parent.name if rel_dir.parent != Path(".") else ""
        jid = db.add_job("comic_images", name, {})
        d = jobs.job_dir(jid) / "img"
        d.mkdir(parents=True, exist_ok=True)
        moved = []
        for k, f in enumerate(files):
            dst = d / f"{k:06d}{f.suffix.lower()}"
            shutil.move(str(f), dst)
            moved.append(str(dst))
        db.update_job(jid, params={"files": moved, "name": name, "parent": parent, "series": series})
        created.append(jid)
    return created, skipped


@app.get("/api/jobs")
def api_jobs(request: Request):
    need_login(request)
    out = []
    for j in db.list_jobs(100):
        out.append({k: j[k] for k in ("id", "kind", "name", "status", "progress", "message", "items", "updated")})
    return {"jobs": out, "counts": db.counts()}


@app.post("/api/jobs/{job_id}/comic")
async def job_to_comic(request: Request, job_id: int):
    await need_post(request)
    j = db.get_job(job_id)
    if j is None or j["status"] != "action":
        raise HTTPException(400)
    p = j["params"]
    if j["kind"] == "kindle_comic":
        p["force"] = True        # 几乎没有图也照样转 / Convert even with hardly any images
    else:
        p["mode"] = "comic"
    db.update_job(job_id, params=p, status="queued", message="", progress=0)
    jobs.wake()
    return {"ok": True}


@app.post("/api/jobs/{job_id}/book")
async def job_to_book(request: Request, job_id: int):
    # 指定当漫画的 MOBI / AZW3 其实是书：改回按小说入库。/ A MOBI / AZW3 marked as a comic is really a book: add it
    # as a book instead.
    await need_post(request)
    j = db.get_job(job_id)
    if j is None or j["status"] != "action" or j["kind"] != "kindle_comic":
        raise HTTPException(400)
    shutil.rmtree(jobs.job_dir(job_id) / "img", ignore_errors=True)
    (jobs.job_dir(job_id) / "mid.epub").unlink(missing_ok=True)
    db.update_job(job_id, kind="book", status="queued", message="", progress=0)
    jobs.wake()
    return {"ok": True}


@app.post("/api/jobs/{job_id}/retry")
async def job_retry(request: Request, job_id: int):
    await need_post(request)
    j = db.get_job(job_id)
    if j is None or j["status"] != "failed":
        raise HTTPException(400)
    src = j["params"].get("file") or (j["params"].get("files") or [None])[0]
    if src and not Path(src).exists():
        raise HTTPException(410, "files gone")
    db.update_job(job_id, status="queued", message="", progress=0)
    jobs.wake()
    return {"ok": True}


@app.post("/api/jobs/{job_id}/delete")
async def job_delete(request: Request, job_id: int):
    await need_post(request)
    j = db.get_job(job_id)
    if j is not None and j["status"] == "running":
        raise HTTPException(409)
    jobs.remove(job_id)
    return {"ok": True}


@app.post("/api/jobs/clear")
async def jobs_clear(request: Request):
    await need_post(request)
    for j in db.clear_finished_jobs():
        shutil.rmtree(jobs.job_dir(j["id"]), ignore_errors=True)
    return {"ok": True}


# ---- 设置 / Settings ----

@app.get("/settings", response_class=HTMLResponse)
def settings_page(request: Request, saved: str = "", error: str = ""):
    sid = need_login(request)
    cfg = config.load()
    return render(request, "settings.html", sid, cfg=cfg, saved=saved, error=error, tunnel=tunnel.status(),
                  calibre=calibre.available(), https=_https(request),
                  host=_lan_hosts()[0] if config.DESKTOP else request.headers.get("host", ""))


def _num(f, key, cast, lo, hi, default):
    try:
        v = cast(str(f.get(key, default)))
    except ValueError:
        return default
    return max(lo, min(hi, v))


@app.post("/settings/{section}")
async def settings_save(request: Request, section: str):
    await need_post(request)
    f = await request.form()
    cfg = config.load()
    if section == "general":
        lang = str(f.get("lang", ""))
        config.update(lang=lang if lang in i18n.LANGS else "")
    elif section == "desktop":
        if not _app_window(request):
            raise HTTPException(403)
        on = bool(f.get("autostart"))
        config.update(desktop={"autostart": on, "start_hidden": bool(f.get("start_hidden"))})
        if "autostart" in desktop_hooks:
            desktop_hooks["autostart"](on)
    elif section == "password":
        if config.DESKTOP and f.get("clear"):
            # 桌面版：去掉密码，局域网浏览器就进不来了；App 窗口自己可以去，不要原密码。/ Desktop: dropping the
            # password shuts LAN browsers out; the app window may do it without the old password.
            if not _app_window(request):
                raise HTTPException(403)
            config.update(panel_hash="")
            resp = RedirectResponse("/settings?saved=password#password", 303)
            _set_session(resp, request)
            return resp
        if cfg["panel_hash"] and not config.check_password(str(f.get("old", "")), cfg["panel_hash"]):
            return RedirectResponse("/settings?error=old#password", 303)
        new = str(f.get("new", ""))
        if len(new) < 6 or new != str(f.get("new2", "")):
            return RedirectResponse("/settings?error=new#password", 303)
        config.update(panel_hash=config.hash_password(new))
        resp = RedirectResponse("/settings?saved=password#password", 303)
        _set_session(resp, request)
        return resp
    elif section == "opds":
        user = str(f.get("user", "")).strip()
        pw = str(f.get("password", ""))
        if not user:
            config.update(opds_user="", opds_hash="")
        elif pw:
            config.update(opds_user=user, opds_hash=config.hash_password(pw))
        elif user != cfg["opds_user"] or not cfg["opds_hash"]:
            return RedirectResponse("/settings?error=opds#opds", 303)
        opds._ok_cache.clear()
    elif section == "comic":
        d = config.COMIC_DEFAULTS
        if f.get("reset"):
            config.update(comic=dict(d))
        else:
            config.update(comic={
                "width": _num(f, "width", int, 200, 4000, d["width"]),
                "height": _num(f, "height", int, 200, 6000, d["height"]),
                "levels": int(f.get("levels", 16)) if str(f.get("levels")) in ("2", "4", "8", "16", "256") else 16,
                "gamma": _num(f, "gamma", float, 0.5, 2.5, d["gamma"]),
                "black_pct": _num(f, "black_pct", float, 0, 10, d["black_pct"]),
                "white_pct": _num(f, "white_pct", float, 0, 10, d["white_pct"]),
                "dither": "fs" if f.get("dither") == "fs" else "none",
                "trim": bool(f.get("trim")),
                "trim_white": _num(f, "trim_white", int, 150, 255, d["trim_white"]),
                "trim_max": _num(f, "trim_max", float, 0, 0.3, d["trim_max"]),
                "spread": str(f.get("spread")) if str(f.get("spread")) in ("rtl", "ltr", "rotate", "none") else "rtl",
                "upscale": bool(f.get("upscale")),
                "pad": bool(f.get("pad")),
                "format": "png" if f.get("format") == "png" else "jpg",
                "quality": _num(f, "quality", int, 40, 100, d["quality"]),
                "autosplit": bool(f.get("autosplit")),
            })
    elif section == "book":
        d = config.BOOK_DEFAULTS
        config.update(book={
            "max_width": _num(f, "max_width", int, 200, 4000, d["max_width"]),
            "max_height": _num(f, "max_height", int, 200, 6000, d["max_height"]),
            "grayscale": bool(f.get("grayscale")),
            "quality": _num(f, "quality", int, 40, 100, d["quality"]),
        })
    elif section == "txt":
        rules = str(f.get("rules", ""))
        for ln in rules.splitlines():
            if ln.strip() and not ln.strip().startswith("#"):
                try:
                    re.compile(ln.strip())
                except re.error:
                    return RedirectResponse("/settings?error=regex#txt", 303)
        config.update(txt_rules=rules)
    elif section == "tunnel":
        token = str(f.get("token", "")).strip()
        if f.get("clear"):
            token = ""
        elif not token:
            token = cfg["tunnel_token"]
        config.update(tunnel_token=token)
        tunnel.start()
    elif section == "sources" and sources.enabled():
        cur = cfg["sources"]
        new = {"check_hours": _num(f, "check_hours", int, 1, 168, cur.get("check_hours") or 6)}
        if sources.is_on("ehentai"):
            new.update(eh_site="ex" if f.get("eh_site") == "ex" else "e",
                       eh_chunk=_num(f, "eh_chunk", int, 20, 500, cur.get("eh_chunk") or 80),
                       eh_jpn_title=bool(f.get("eh_jpn_title")))
            if f.get("eh_clear"):
                new.update(eh_member_id="", eh_pass_hash="", eh_igneous="")
            else:
                # 留空就不改（面板不回显 cookie）。/ Empty keeps the old value (the panel never shows cookies).
                for key in ("eh_member_id", "eh_pass_hash"):
                    v = re.sub(r"[^0-9A-Za-z]", "", str(f.get(key, "")))
                    if v:
                        new[key] = v
            sources.get("ehentai").forget()
        config.update(sources=new)
    else:
        raise HTTPException(404)
    return RedirectResponse(f"/settings?saved={section}#{section}", 303)


@app.get("/api/tunnel")
def api_tunnel(request: Request):
    need_login(request)
    return tunnel.status()


# ---- 下载来源 / Download sources ----

def _source(name: str):
    if not sources.is_on(name):
        raise HTTPException(404)
    return sources.get(name)


def _any_source() -> None:
    if not sources.enabled():
        raise HTTPException(404)


def _err(request: Request, e: sources.SourceError) -> str:
    tr = i18n.translator(i18n.pick(request, config.load()["lang"]))
    return tr(e.key) + (f" ({e.detail})" if e.detail else "")


@app.get("/sources")
def sources_home(request: Request):
    need_login(request)
    _any_source()
    return RedirectResponse(f"/sources/{sources.enabled()[0]}", 303)


@app.get("/sources/downloads", response_class=HTMLResponse)
def downloads_page(request: Request):
    sid = need_login(request)
    _any_source()
    return render(request, "downloads.html", sid, subs=downloads.subs(), labels=_labels())


def _labels() -> dict:
    return {n: sources.get(n).LABEL for n in sources.enabled()}


@app.get("/api/sources/downloads")
def api_downloads(request: Request):
    need_login(request)
    _any_source()
    tr = i18n.translator(i18n.pick(request, config.load()["lang"]))
    labels = _labels()
    out = []
    for r in downloads.list_dl(200):
        name = library.episode_title(r["series"], r["no"], r["ep_title"]) if r["series"] else r["title"]
        msg = (tr(r["message"]) + (f" ({r['detail']})" if r["detail"] else "")) if r["message"] else ""
        out.append({"id": r["id"], "source": labels.get(r["source"], r["source"]), "name": name,
                    "sub": r["ep_title"] if r["series"] else "", "status": r["status"], "progress": r["progress"],
                    "message": msg, "item": r["item"]})
    return {"downloads": out}


@app.post("/api/sources/downloads/clear")
async def downloads_clear(request: Request):
    await need_post(request)
    _any_source()
    downloads.clear_finished()
    return {"ok": True}


@app.post("/api/sources/downloads/cancel-all")
async def downloads_cancel_all(request: Request):
    await need_post(request)
    _any_source()
    return {"cancelled": downloads.cancel_all()}


@app.post("/api/sources/downloads/check")
async def downloads_check(request: Request):
    await need_post(request)
    _any_source()
    # 查订阅要联网，放到后台。/ Checking subscriptions needs the network, so it runs in the background.
    threading.Thread(target=downloads.check_subs, kwargs={"force": True}, daemon=True).start()
    return {"ok": True}


@app.post("/api/sources/downloads/{dl_id}/{action}")
async def downloads_action(request: Request, dl_id: int, action: str):
    await need_post(request)
    _any_source()
    acts = {"retry": downloads.retry, "delete": downloads.remove, "cancel": downloads.cancel}
    ok = acts[action](dl_id) if action in acts else None
    if ok is None:
        raise HTTPException(404)
    if not ok:
        raise HTTPException(409)
    return {"ok": True}


@app.get("/sources/{name}", response_class=HTMLResponse)
def source_page(request: Request, name: str, q: str = "", lang: str = "", seg: str = "", key: str = ""):
    sid = need_login(request)
    mod = _source(name)
    langs = getattr(mod, "LANGS", {})
    if langs:
        if lang in langs and lang != config.load()["sources"]["webtoon_lang"]:
            config.update(sources={"webtoon_lang": lang})
        lang = lang if lang in langs else config.load()["sources"]["webtoon_lang"]
    # 有关键词就搜索；没有时来源有发现页（WEBTOON）就按分段和标签列，否则列最新的。/ A query searches; without
    # one a source with a store (WEBTOON) lists the chosen segment and tab, others list the latest.
    items, error, store = [], "", None
    try:
        if q.strip() or not hasattr(mod, "store"):
            items = mod.search(q, lang)
        else:
            store = mod.store(lang, seg, key)
            items = store["items"]
    except sources.SourceError as e:
        error = _err(request, e)
        if hasattr(mod, "SEGS") and not q.strip():
            store = {"seg": seg if seg in dict(mod.SEGS) else "rank", "key": key, "keys": [], "items": []}
    # 模板里的 lang 是面板界面语言，来源的语言叫 src_lang。/ In templates lang is the panel's UI language; the
    # source's language is src_lang.
    return render(request, "source.html", sid, name=name, label=mod.LABEL, q=q, src_lang=lang, langs=langs,
                  items=items, error=error, subs=downloads.subs(name) if mod.SUBSCRIBE else [],
                  labels=_labels(), store=store, segs=getattr(mod, "SEGS", []))


@app.get("/sources/{name}/title", response_class=HTMLResponse)
def source_title(request: Request, name: str, id: str, queued: int = -1):
    sid = need_login(request)
    mod = _source(name)
    try:
        info = mod.title(id)
    except sources.SourceError as e:
        return render(request, "source_title.html", sid, name=name, label=mod.LABEL, info=None, error=_err(request, e),
                      labels=_labels())
    return render(request, "source_title.html", sid, name=name, label=mod.LABEL, info=info, error="",
                  states=downloads.states(name, info["id"]), subscribed=downloads.is_subscribed(name, info["id"]),
                  can_sub=mod.SUBSCRIBE, queued=queued, labels=_labels())


@app.post("/sources/{name}/download")
async def source_download(request: Request, name: str):
    await need_post(request)
    mod = _source(name)
    f = await request.form()
    tid = str(f.get("id", ""))
    try:
        info = mod.title(tid)
    except sources.SourceError as e:
        raise HTTPException(e.status if 400 <= e.status < 600 else 502, e.key)
    if f.get("all"):
        nos = [e["no"] for e in info["episodes"]]
    else:
        nos = [int(n) for n in f.getlist("no") if str(n).isdigit()]
    n = downloads.enqueue(name, info, nos)
    return RedirectResponse(f"/sources/{name}/title?id={quote(info['id'])}&queued={n}", 303)


@app.post("/sources/{name}/subscribe")
async def source_subscribe(request: Request, name: str):
    await need_post(request)
    mod = _source(name)
    f = await request.form()
    tid = str(f.get("id", ""))
    if not mod.SUBSCRIBE:
        raise HTTPException(400)
    if f.get("off"):
        downloads.unsubscribe(name, tid)
    else:
        try:
            info = mod.title(tid)
        except sources.SourceError as e:
            raise HTTPException(e.status if 400 <= e.status < 600 else 502, e.key)
        downloads.subscribe(name, info, backlog=bool(f.get("backlog")))
    back = str(f.get("back", ""))
    return RedirectResponse(back if back.startswith("/sources") else f"/sources/{name}/title?id={quote(tid)}", 303)


COVER_CACHE_MAX = 600


@app.get("/sources/{name}/img")
def source_img(request: Request, name: str, u: str):
    # 代取来源的封面（图片服务器要 Referer，浏览器直接拿不到），缩成灰度小图缓存在 tmp/source-covers。
    # / Fetch a source's cover for the panel (the image servers want a Referer the browser cannot send), shrunk to a
    # small gray thumbnail cached in tmp/source-covers.
    need_login(request)
    mod = _source(name)
    try:
        url = httpx.URL(u)
    except Exception:
        raise HTTPException(400)
    if url.scheme != "https" or not mod.IMG_HOST_RE.search(url.host or ""):
        raise HTTPException(400)
    cache = config.TMP / "source-covers"
    key = hashlib.sha256(str(url).encode()).hexdigest()[:32]
    p = cache / f"{key}.jpg"
    if not p.exists():
        try:
            data = mod.fetch_image(str(url), pace=False)
            im = Image.open(io.BytesIO(data))
            im = ImageOps.contain(im.convert("RGB"), library.THUMB, Image.LANCZOS)
            cache.mkdir(parents=True, exist_ok=True)
            files = sorted(cache.glob("*.jpg"), key=lambda f: f.stat().st_mtime)
            for old in files[:max(0, len(files) - COVER_CACHE_MAX)]:
                old.unlink(missing_ok=True)
            tmp = p.with_suffix(".part")
            im.save(tmp, "JPEG", quality=80)
            tmp.replace(p)
        except Exception:
            raise HTTPException(404)
    return FileResponse(p, media_type="image/jpeg", headers={"Cache-Control": "private, max-age=86400"})
