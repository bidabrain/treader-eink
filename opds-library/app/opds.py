# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：OPDS 1.2 书源（Atom）：根导航、最近添加、小说按书名和作者、漫画按系列、OpenSearch 搜索、下载和封面。
# 每页 50 条（Treader 一页最多收 60 条），链接都用站内绝对路径，经 cloudflared 的 https 域名也能用。
# English: The OPDS 1.2 catalog (Atom): root navigation, recently added, books by title and author, comics by series,
# OpenSearch, downloads and covers. 50 entries a page (Treader takes at most 60); links are site-absolute paths, so
# they work behind the cloudflared https domain too.
from __future__ import annotations

import base64
import hashlib
import time
from datetime import datetime, timezone
from urllib.parse import urlencode
from xml.sax.saxutils import escape, quoteattr

from fastapi import APIRouter, HTTPException, Request
from fastapi.responses import FileResponse, Response

from . import config, db, i18n, library

PAGE = 50
NAV = "application/atom+xml;profile=opds-catalog;kind=navigation"
ACQ = "application/atom+xml;profile=opds-catalog;kind=acquisition"
router = APIRouter(prefix="/opds")

_ok_cache: dict[str, float] = {}


def _authorized(request: Request) -> bool:
    cfg = config.load()
    if not cfg["opds_user"]:
        return True
    hdr = request.headers.get("authorization", "")
    if not hdr.lower().startswith("basic "):
        return False
    try:
        user, _, pw = base64.b64decode(hdr[6:].strip()).decode("utf-8").partition(":")
    except Exception:
        return False
    # 校验过的组合缓存 10 分钟，免得每张封面都跑一次 PBKDF2。/ Cache a verified pair for 10 minutes so every cover
    # request does not run PBKDF2.
    key = hashlib.sha256(f"{cfg['opds_hash']}\0{user}\0{pw}".encode()).hexdigest()
    if _ok_cache.get(key, 0) > time.time():
        return True
    if user == cfg["opds_user"] and config.check_password(pw, cfg["opds_hash"]):
        _ok_cache[key] = time.time() + 600
        return True
    return False


def guard(request: Request) -> None:
    if not _authorized(request):
        raise HTTPException(401, headers={"WWW-Authenticate": 'Basic realm="OPDS", charset="UTF-8"'})


def _ts(t: float) -> str:
    return datetime.fromtimestamp(t, timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def _lang(request: Request) -> str:
    return i18n.pick(request, config.load()["lang"])


def _feed(request: Request, fid: str, title: str, kind: str, entries: list[str], self_url: str,
          total: int | None = None, page: int = 0, start_url: str = "/opds") -> Response:
    links = [
        f'<link rel="self" href={quoteattr(self_url)} type="{kind}"/>',
        f'<link rel="start" href="/opds" type="{NAV}"/>',
        f'<link rel="search" href="/opds/search?q={{searchTerms}}" type="{ACQ}"/>',
        '<link rel="search" href="/opds/opensearch.xml" type="application/opensearchdescription+xml"/>',
    ]
    if total is not None:
        base = self_url.split("?")[0]
        q = dict(request.query_params)
        if (page + 1) * PAGE < total:
            q["page"] = str(page + 1)
            links.append(f'<link rel="next" href={quoteattr(base + "?" + urlencode(q))} type="{kind}"/>')
        if page > 0:
            q["page"] = str(page - 1)
            links.append(f'<link rel="previous" href={quoteattr(base + "?" + urlencode(q))} type="{kind}"/>')
    body = (
        '<?xml version="1.0" encoding="utf-8"?>\n'
        '<feed xmlns="http://www.w3.org/2005/Atom" xmlns:opds="http://opds-spec.org/2010/catalog"'
        ' xmlns:dc="http://purl.org/dc/terms/" xmlns:opensearch="http://a9.com/-/spec/opensearch/1.1/">\n'
        f"<id>urn:opds-library:{escape(fid)}</id>\n<title>{escape(title)}</title>\n<updated>{_ts(time.time())}</updated>\n"
        "<author><name>opds-library</name></author>\n"
        + ("".join(f"<opensearch:totalResults>{total}</opensearch:totalResults>\n"
                   f"<opensearch:itemsPerPage>{PAGE}</opensearch:itemsPerPage>\n" for _ in [0]) if total is not None else "")
        + "\n".join(links) + "\n" + "\n".join(entries) + "\n</feed>\n")
    return Response(body, media_type=f"{kind};charset=utf-8")


def _nav_entry(eid: str, title: str, href: str, content: str = "", kind: str = NAV) -> str:
    c = f'<content type="text">{escape(content)}</content>' if content else ""
    return (f"<entry><title>{escape(title)}</title><id>urn:opds-library:{escape(eid)}</id>"
            f"<updated>{_ts(time.time())}</updated>{c}"
            f'<link rel="subsection" href={quoteattr(href)} type="{kind}"/></entry>')


def _book_entry(row) -> str:
    title = row["title"]
    parts = [f"<entry><title>{escape(title)}</title>",
             f"<id>urn:opds-library:item:{row['id']}</id>",
             f"<updated>{_ts(row['updated'])}</updated>"]
    if row["author"]:
        parts.append(f"<author><name>{escape(row['author'])}</name></author>")
    summary = row["description"] or ""
    if row["kind"] == "comic" and row["pages"]:
        summary = (summary + " " if summary else "") + f"{row['pages']} p"
    if summary:
        parts.append(f'<summary type="text">{escape(summary[:1000])}</summary>')
    if row["series"]:
        parts.append(f'<category term={quoteattr(row["series"])} label={quoteattr(row["series"])}/>')
    fmt = row["format"]
    # 链接短：Treader 的链接上限是 512 字节，书名放在 Content-Disposition 里。
    # / Short links: Treader caps a link at 512 bytes; the title travels in Content-Disposition.
    parts.append(f'<link rel="http://opds-spec.org/acquisition" href="/opds/download/{row["id"]}.{fmt}"'
                 f' type="{library.MIME[fmt]}" length="{row["size"]}"/>')
    if row["has_cover"]:
        v = int(row["updated"])
        parts.append(f'<link rel="http://opds-spec.org/image" href="/opds/cover/{row["id"]}.jpg?v={v}" type="image/jpeg"/>')
        parts.append(f'<link rel="http://opds-spec.org/image/thumbnail" href="/opds/thumb/{row["id"]}.jpg?v={v}"'
                     ' type="image/jpeg"/>')
    parts.append("</entry>")
    return "".join(parts)


def _here(request: Request) -> str:
    q = request.url.query
    return request.url.path + ("?" + q if q else "")


def _page(request: Request) -> int:
    try:
        return max(0, int(request.query_params.get("page", "0")))
    except ValueError:
        return 0


@router.get("")
@router.get("/")
def root(request: Request):
    guard(request)
    t = i18n.translator(_lang(request))
    c = db.counts()
    entries = [
        _nav_entry("recent", t("最近添加"), "/opds/recent", kind=ACQ),
        _nav_entry("books", t("小说"), "/opds/books", t("{n} 本").format(n=c["book"]), ACQ),
        _nav_entry("authors", t("按作者"), "/opds/authors"),
        _nav_entry("comics", t("漫画"), "/opds/comics", t("{n} 个系列").format(n=c["series"])),
    ]
    return _feed(request, "root", "OPDS Library", NAV, entries, "/opds")


@router.get("/recent")
def recent(request: Request):
    guard(request)
    page = _page(request)
    rows, total = db.query_items(order="added", offset=page * PAGE, limit=PAGE)
    t = i18n.translator(_lang(request))
    return _feed(request, "recent", t("最近添加"), ACQ, [_book_entry(r) for r in rows], "/opds/recent", total, page)


@router.get("/books")
def books(request: Request):
    guard(request)
    page = _page(request)
    rows, total = db.query_items(kind="book", order="title", offset=page * PAGE, limit=PAGE)
    t = i18n.translator(_lang(request))
    return _feed(request, "books", t("小说"), ACQ, [_book_entry(r) for r in rows], "/opds/books", total, page)


@router.get("/authors")
def authors(request: Request):
    guard(request)
    page = _page(request)
    rows, total = db.groups("book", "author", offset=page * PAGE, limit=PAGE)
    t = i18n.translator(_lang(request))
    entries = [_nav_entry(f"author:{r['name']}", r["name"], f"/opds/author?of={r['cover_id']}",
                          t("{n} 本").format(n=r["n"]), ACQ) for r in rows]
    return _feed(request, "authors", t("按作者"), NAV, entries, "/opds/authors", total, page)


def _name_of(field: str, of: int | None, name: str | None) -> str:
    # 用某一本的 id 找作者或系列名，链接里不放长名字。/ Find the author or series from one item's id, keeping
    # long names out of links.
    if of is not None:
        row = db.get_item(of)
        if row is None:
            raise HTTPException(404)
        return row[field]
    return name or ""


@router.get("/author")
def author(request: Request, of: int | None = None, name: str | None = None):
    guard(request)
    name = _name_of("author", of, name)
    page = _page(request)
    rows, total = db.query_items(kind="book", author=name, order="title", offset=page * PAGE, limit=PAGE)
    return _feed(request, f"author:{name}", name, ACQ, [_book_entry(r) for r in rows],
                 _here(request), total, page)


@router.get("/comics")
def comics(request: Request):
    guard(request)
    page = _page(request)
    rows, total = db.groups("comic", "series", offset=page * PAGE, limit=PAGE)
    t = i18n.translator(_lang(request))
    entries = [_nav_entry(f"series:{r['name']}", r["name"], f"/opds/series?of={r['cover_id']}",
                          t("{n} 话").format(n=r["n"]), ACQ) for r in rows]
    # 不属于系列的单本漫画放在最后一项。/ Comics outside any series sit in one last entry.
    single = db.query_items(kind="comic", series="", limit=1)[1]
    if single and (page + 1) * PAGE >= total:
        entries.append(_nav_entry("series:", t("单本"), "/opds/series?name=", t("{n} 本").format(n=single), ACQ))
    return _feed(request, "comics", t("漫画"), NAV, entries, "/opds/comics", total, page)


@router.get("/series")
def series(request: Request, of: int | None = None, name: str = ""):
    guard(request)
    name = _name_of("series", of, name)
    page = _page(request)
    rows, total = db.query_items(kind="comic", series=name, order="series", offset=page * PAGE, limit=PAGE)
    t = i18n.translator(_lang(request))
    return _feed(request, f"series:{name}", name or t("单本"), ACQ, [_book_entry(r) for r in rows],
                 _here(request), total, page)


@router.get("/search")
def search(request: Request, q: str = ""):
    guard(request)
    page = _page(request)
    q = q.strip()
    rows, total = db.query_items(q=q, order="title", offset=page * PAGE, limit=PAGE) if q else ([], 0)
    t = i18n.translator(_lang(request))
    return _feed(request, f"search:{q}", t("搜索：{q}").format(q=q), ACQ, [_book_entry(r) for r in rows],
                 "/opds/search?" + urlencode({"q": q}), total, page)


@router.get("/opensearch.xml")
def opensearch(request: Request):
    guard(request)
    body = ('<?xml version="1.0" encoding="utf-8"?>\n'
            '<OpenSearchDescription xmlns="http://a9.com/-/spec/opensearch/1.1/">'
            "<ShortName>OPDS Library</ShortName><Description>OPDS Library</Description><InputEncoding>UTF-8</InputEncoding>"
            f'<Url type="{ACQ}" template="/opds/search?q={{searchTerms}}"/></OpenSearchDescription>\n')
    return Response(body, media_type="application/opensearchdescription+xml")


@router.get("/download/{ref}")
def download(request: Request, ref: str):
    # ref 是“id.格式”或只有 id。/ ref is "id.format" or just the id.
    guard(request)
    head = ref.split(".", 1)[0]
    if not head.isdigit():
        raise HTTPException(404)
    row = db.get_item(int(head))
    if row is None:
        raise HTTPException(404)
    path = library.abs_path(row["path"])
    if not path.exists():
        raise HTTPException(404)
    fname = library.safe_part(row["title"]) + "." + row["format"]
    return FileResponse(path, media_type=library.MIME[row["format"]], filename=fname)


@router.get("/cover/{item_id}.jpg")
def cover(request: Request, item_id: int):
    guard(request)
    big, _ = library.cover_paths(item_id)
    if not big.exists():
        raise HTTPException(404)
    return FileResponse(big, media_type="image/jpeg", headers={"Cache-Control": "max-age=86400"})


@router.get("/thumb/{item_id}.jpg")
def thumb(request: Request, item_id: int):
    guard(request)
    _, small = library.cover_paths(item_id)
    if not small.exists():
        raise HTTPException(404)
    return FileResponse(small, media_type="image/jpeg", headers={"Cache-Control": "max-age=86400"})
