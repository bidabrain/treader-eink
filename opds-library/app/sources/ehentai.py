# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：E-Hentai / ExHentai 来源，照 Treader 1.x webtoon hub 的做法：列表页只取画廊链接（gid + token），标题、分类、
# 标签、页数、封面统一用官方 JSON 接口 gdata 取；图片先翻画廊详情页拿每张的查看页（/s/<key>/<gid>-<页>），再从查看页
# 取图片地址，图片服务器失败时用 nl 换一台重试一次；图片额度用完（509 图）、封 IP、没登录都直接报错，不一张张重试。
# 一部画廊按“每话张数”切成几话，免得一个 CBZ 太大。
# 登录 cookie（ipb_member_id、ipb_pass_hash）可选，只发给 e-hentai.org / exhentai.org，存在 /data/config.json 或
# 环境变量里，面板不回显。只给自己用，请遵守站点条款，别调小请求间隔。
# 作品编号：“me” + 5 位 36 进制 gid + 8 位 36 进制 token，编号里带着 token，不用另存映射。
# English: The E-Hentai / ExHentai source, following Treader 1.x's webtoon hub: list pages only yield gallery links
# (gid + token); title, category, tags, page count and cover come from the official gdata JSON API. Images come from
# the gallery pages' viewer links (/s/<key>/<gid>-<page>), then the image URL on each viewer page; a failed image
# server is retried once on another via nl. A used-up image quota (the 509 image), an IP ban or a missing sign-in fail
# at once instead of retrying image by image. A gallery is split into episodes of "images per episode" so no CBZ gets
# too big.
# Sign-in cookies (ipb_member_id, ipb_pass_hash) are optional, sent only to e-hentai.org / exhentai.org, kept in
# /data/config.json or the environment, and never shown back in the panel. Personal use only; follow the site's terms
# and do not shorten the request delays.
# Title ids: "me" + the gid in 5 base-36 digits + the token in 8; the token rides in the id, so no mapping is stored.
from __future__ import annotations

import html
import math
import os
import random
import re
import threading
import time
from typing import Any

import httpx

from .. import config
from . import SourceError, t
from .webtoon import UA

NAME = "ehentai"
LABEL = "E-Hentai"
STRIP = False                # 一张图一页 / One image per page
API = "https://api.e-hentai.org/api.php"
ID_RE = re.compile(r"^me[0-9a-z]{13}$")
# 面板代取封面时只认这些主机。/ The only hosts the panel's cover proxy fetches from.
IMG_HOST_RE = re.compile(r"(^|\.)(ehgt\.org|e-hentai\.org|exhentai\.org)$")
SUBSCRIBE = False            # 画廊是完整的一部，不订阅 / Galleries are complete works; no subscriptions
GALLERY_RE = re.compile(r"https?://(?:e-hentai|exhentai)\.org/g/(\d+)/([0-9a-f]{10})")
PAGE_RE = re.compile(r"https?://(?:e-hentai|exhentai)\.org/s/([0-9a-f]{10})/(\d+)-(\d+)")
NEXT_RE = re.compile(r"[?&;]next=(\d+)")
LIST_PAGES = 2
LIST_ITEMS = 50
DELAY = (1.0, 2.5)           # 两次取图之间随机等几秒 / Random pause between images, in seconds
CACHE_TTL = 1800
CACHE_MAX = 400
QUOTA = t("E-Hentai 图片额度用完了（509），过一阵再下；登录账号额度更多")
BAN = t("E-Hentai 暂时封了服务器 IP（请求太频繁），过一阵再试")
NO_LOGIN = t("ExHentai 没登录上：检查 cookie（可能过期了）")

_lock = threading.Lock()     # 同时只有一个请求 / One request at a time
_cache: dict[str, tuple[float, Any]] = {}
_client: httpx.Client | None = None


# ---- 设置与连接 / Settings and connection ----

def settings() -> dict:
    # 环境变量优先，便于 compose 里直接写。/ The environment wins, so compose files can set it.
    s = dict(config.load()["sources"])
    for key, env in (("eh_member_id", "EH_MEMBER_ID"), ("eh_pass_hash", "EH_PASS_HASH"), ("eh_site", "EH_SITE")):
        if os.environ.get(env, "").strip():
            s[key] = os.environ[env].strip()
    return s


def signed_in() -> bool:
    s = settings()
    return bool(s.get("eh_member_id") and s.get("eh_pass_hash"))


def ex() -> bool:
    # 用 ExHentai（要登录 cookie）。/ Use ExHentai (needs the sign-in cookies).
    return settings().get("eh_site") == "ex" and signed_in()


def base() -> str:
    return "https://exhentai.org" if ex() else "https://e-hentai.org"


def site_name() -> str:
    return "ExHentai" if ex() else "E-Hentai"


def cookies(host: str) -> str:
    # 只发给 e-hentai.org / exhentai.org 本站；nw=1 跳过内容警告页。/ Only sent to e-hentai.org / exhentai.org
    # themselves; nw=1 skips the content-warning page.
    if not (host == "e-hentai.org" or host.endswith(".e-hentai.org") or host == "exhentai.org"):
        return ""
    s = settings()
    parts = ["nw=1"]
    for k, c in (("eh_member_id", "ipb_member_id"), ("eh_pass_hash", "ipb_pass_hash"), ("eh_igneous", "igneous")):
        v = re.sub(r"[^0-9A-Za-z]", "", str(s.get(k) or ""))
        if v:
            parts.append(f"{c}={v}")
    return "; ".join(parts)


def client() -> httpx.Client:
    global _client
    if _client is None:
        _client = httpx.Client(timeout=httpx.Timeout(30.0, connect=15.0), follow_redirects=False,
                               headers={"User-Agent": UA, "Accept-Language": "en;q=0.9,ja;q=0.8"})
    return _client


def _request(method: str, url: str, **kw) -> httpx.Response:
    # 重定向自己跟，好让 cookie 只跟着本站走。/ Redirects are followed by hand so cookies stay on the site.
    try:
        with _lock:
            for _ in range(4):
                host = httpx.URL(url).host
                headers = {"Referer": base() + "/"}
                c = cookies(host)
                if c:
                    headers["Cookie"] = c
                r = client().request(method, url, headers=headers, **kw)
                if host == "exhentai.org":
                    _keep_igneous(r)
                loc = r.headers.get("location")
                if r.status_code not in (301, 302, 303, 307, 308) or not loc:
                    return r
                url = str(httpx.URL(url).join(loc))
                if r.status_code == 303 or (r.status_code in (301, 302) and method == "POST"):
                    method, kw = "GET", {}
            return r
    except httpx.HTTPError as e:
        raise SourceError(502, t("连不上 E-Hentai"), f"{httpx.URL(url).host}, {e.__class__.__name__}") from None


def _keep_igneous(r: httpx.Response) -> None:
    # ExHentai 第一次访问时发 igneous，记下来以后带上；mystery 表示这个账号进不了。/ ExHentai hands out igneous on
    # the first visit; keep it for later. mystery means the account has no access.
    for h in r.headers.get_list("set-cookie"):
        m = re.match(r"\s*igneous=([^;]*)", h)
        if m:
            v = re.sub(r"[^0-9A-Za-z]", "", m.group(1))
            if v and v != "mystery" and v != config.load()["sources"].get("eh_igneous"):
                config.update(sources={"eh_igneous": v})


def check_page(r: httpx.Response) -> str:
    # 网页请求的通用检查，返回正文。/ Common checks for a page request; returns the body.
    text = r.text
    if "temporarily banned" in text[:500]:
        raise SourceError(503, BAN)
    if r.status_code == 404:
        raise SourceError(404, t("E-Hentai 上没有这个页面"))
    if r.status_code != 200:
        raise SourceError(502, t("E-Hentai 返回错误"), f"HTTP {r.status_code}")
    if not text.strip() or r.headers.get("content-type", "").startswith("image/"):
        # ExHentai 没登录好时给空白页或熊猫图。/ ExHentai serves a blank page or the panda image when not signed in.
        raise SourceError(401, NO_LOGIN)
    return text


def _page(url: str) -> str:
    return check_page(_request("GET", url))


def _cached(key: str, ttl: float = CACHE_TTL) -> Any:
    hit = _cache.get(key)
    return hit[1] if hit and time.time() - hit[0] < ttl else None


def _remember(key: str, value: Any) -> Any:
    if len(_cache) >= CACHE_MAX:
        _cache.pop(next(iter(_cache)))
    _cache[key] = (time.time(), value)
    return value


def forget() -> None:
    _cache.clear()


# ---- 编号 / Ids ----

def _b36(n: int, width: int) -> str:
    digits = "0123456789abcdefghijklmnopqrstuvwxyz"
    out = ""
    while n:
        n, r = divmod(n, 36)
        out = digits[r] + out
    return out.rjust(width, "0")


def make_id(gid: int, token: str) -> str:
    if not 0 < gid < 36 ** 5 or not re.fullmatch(r"[0-9a-f]{10}", token):
        raise SourceError(400, t("画廊编号不对"))
    return "me" + _b36(gid, 5) + _b36(int(token, 16), 8)


def split_id(tid: str) -> tuple[int, str]:
    if not ID_RE.match(tid or ""):
        raise SourceError(400, t("作品编号不对"))
    return int(tid[2:7], 36), f"{int(tid[7:], 36):010x}"


def parse_ref(text: str) -> str:
    # 粘贴的画廊链接 → 作品编号；认不出返回空。/ A pasted gallery link -> title id; empty when not recognised.
    text = (text or "").strip()
    if ID_RE.match(text):
        return text
    m = GALLERY_RE.search(text)
    return make_id(int(m.group(1)), m.group(2)) if m else ""


# ---- 解析 / Parsing ----

def parse_list(page: str) -> tuple[list[tuple[int, str]], str]:
    # 列表页里的画廊（按出现顺序去重）和下一页的 next 游标。/ Galleries on a list page (deduplicated in order) and
    # the next-page cursor.
    seen, out = set(), []
    for gid, token in GALLERY_RE.findall(page):
        if gid not in seen:
            seen.add(gid)
            out.append((int(gid), token))
    nxt = ""
    m = re.search(r'id="dnext"[^>]*href="([^"]+)"', page) or re.search(r'id="unext"[^>]*href="([^"]+)"', page)
    if m:
        n = NEXT_RE.search(html.unescape(m.group(1)))
        nxt = n.group(1) if n else ""
    return out, nxt


def parse_pages(page: str) -> dict[int, str]:
    # 画廊详情页里每张图的查看页：页号 → 地址。/ Viewer pages on a gallery page: page number -> URL.
    out: dict[int, str] = {}
    for m in PAGE_RE.finditer(page):
        out.setdefault(int(m.group(3)), m.group(0))
    return out


def gallery_error(page: str) -> str:
    m = re.search(r'<div class="d">\s*<p>([^<]+)</p>', page)
    return html.unescape(m.group(1)).strip() if m else ""


def parse_viewer(page: str) -> tuple[str, str]:
    # 查看页里的图片地址和换服务器用的 nl 键。/ The image URL on a viewer page and the nl key for another server.
    m = re.search(r'<img[^>]*id="img"[^>]*src="([^"]+)"', page) or re.search(r'<img[^>]*src="([^"]+)" style', page)
    nl = re.search(r"return nl\('([^']+)'\)", page)
    return (html.unescape(m.group(1)) if m else ""), (nl.group(1) if nl else "")


def is_quota(url: str) -> bool:
    # 额度用完时图片地址换成 509 提示图。/ With the quota used up the image URL becomes the 509 notice image.
    return bool(re.search(r"/509s?\.gif", url))


def is_blocking(err: SourceError) -> bool:
    # 这种失败说明整个来源暂时不能用，排着的话不用一话一话再试。/ Failures that make the whole source unusable for a
    # while; queued episodes need not each retry.
    return err.key in (QUOTA, BAN, NO_LOGIN)


# ---- 元数据 / Metadata ----

def gdata(pairs: list[tuple[int, str]]) -> dict[int, dict]:
    # 官方接口一次最多 25 部；结果按 gid 缓存。/ The official API takes up to 25 per call; results cached by gid.
    out, need = {}, []
    for gid, token in pairs:
        hit = _cached(f"g:{gid}")
        if hit:
            out[gid] = hit
        else:
            need.append([gid, token])
    for i in range(0, len(need), 25):
        r = _request("POST", API, json={"method": "gdata", "gidlist": need[i:i + 25], "namespace": 1})
        if r.status_code != 200:
            raise SourceError(502, t("E-Hentai 返回错误"), f"API HTTP {r.status_code}")
        try:
            items = r.json().get("gmetadata") or []
        except ValueError:
            raise SourceError(502, t("E-Hentai 返回的内容看不懂（网页可能改版了）")) from None
        for m in items:
            if m.get("error") or not m.get("gid"):
                continue
            out[int(m["gid"])] = _remember(f"g:{m['gid']}", m)
    return out


def _title_of(m: dict) -> str:
    jpn = html.unescape(m.get("title_jpn") or "").strip()
    en = html.unescape(m.get("title") or "").strip()
    return (jpn or en) if settings().get("eh_jpn_title") else (en or jpn)


def _tags(m: dict, ns: str) -> list[str]:
    return [x.split(":", 1)[1] for x in m.get("tags") or [] if x.startswith(ns + ":")]


def _author(m: dict) -> str:
    return ", ".join((_tags(m, "artist") or _tags(m, "group"))[:2]) or html.unescape(m.get("uploader") or "")


def _card(m: dict) -> dict:
    return {"id": make_id(int(m["gid"]), m["token"]), "title": _title_of(m), "author": _author(m),
            "genre": m.get("category", ""), "cover": m.get("thumb") or "", "canvas": False, "adult": True,
            "pages": int(m.get("filecount") or 0)}


# ---- 搜索 / Search ----

def _search_url(q: str, nxt: str) -> str:
    params = {"f_search": q}
    if nxt:
        params["next"] = nxt
    return str(httpx.URL(base() + "/", params={k: v for k, v in params.items() if v}))


def search(q: str, lang: str = "") -> list[dict]:
    # 关键词搜索；空关键词是最新上传；粘贴画廊链接直接给那一部。/ Keyword search; an empty query lists the latest
    # uploads; a pasted gallery link gives that gallery.
    q = (q or "").strip()[:120]
    ref = parse_ref(q)
    if ref:
        gid, token = split_id(ref)
        m = gdata([(gid, token)]).get(gid)
        return [_card(m)] if m else []
    key = f"search:{base()}:{q}"
    hit = _cached(key, 300)
    if hit is not None:
        return hit
    items, nxt, seen = [], "", set()
    for _ in range(LIST_PAGES):
        pairs, nxt = parse_list(_page(_search_url(q, nxt)))
        pairs = [p for p in pairs if p[0] not in seen]
        seen.update(p[0] for p in pairs)
        meta = gdata(pairs)
        items += [_card(meta[gid]) for gid, _ in pairs if gid in meta]
        if not nxt or len(items) >= LIST_ITEMS:
            break
    return _remember(key, items[:LIST_ITEMS])


# ---- 作品与话 / Titles and episodes ----

def chunk() -> int:
    try:
        n = int(settings().get("eh_chunk") or 80)
    except ValueError:
        n = 80
    return max(20, min(500, n))


def _meta(tid: str) -> dict:
    gid, token = split_id(tid)
    m = gdata([(gid, token)]).get(gid)
    if not m:
        raise SourceError(404, t("E-Hentai 上没有这个画廊（可能被删了）"))
    return m


def title(tid: str) -> dict:
    m = _meta(tid)
    n, size = int(m.get("filecount") or 0), chunk()
    count = max(1, math.ceil(n / size)) if n else 0
    posted = int(m.get("posted") or 0)
    eps = [{"no": i + 1, "title": "" if count == 1 else f"{i * size + 1}–{min(n, (i + 1) * size)}", "date": posted}
           for i in range(count)]
    tags = [x for x in m.get("tags") or [] if not x.startswith(("artist:", "group:"))][:24]
    gid, token = split_id(tid)
    return {"id": tid, "title": _title_of(m), "author": _author(m), "genre": m.get("category", ""),
            "summary": "  ".join(tags), "cover": m.get("thumb") or "", "web": f"{base()}/g/{gid}/{token}/",
            "done": True, "episodes": eps, "latest": count, "pages": n}


def episodes(tid: str) -> list[dict]:
    return title(tid)["episodes"]


def _gallery_page(gid: int, token: str, p: int) -> dict[int, str]:
    key = f"gp:{gid}:{p}"
    hit = _cached(key, 3600)
    if hit is not None:
        return hit
    page = _page(f"{base()}/g/{gid}/{token}/?p={p}")
    pages = parse_pages(page)
    if not pages:
        err = gallery_error(page)
        if err:
            raise SourceError(404, t("E-Hentai 上没有这个画廊（可能被删了）"), err)
        raise SourceError(502, t("画廊页里没找到图片（网页可能改版了）"))
    return _remember(key, pages)


def images(tid: str, no: int) -> list[str]:
    # 第 no 话那几张图的查看页地址（按页号）。/ Viewer-page URLs of episode no's images, in page order.
    gid, token = split_id(tid)
    m = _meta(tid)
    n, size = int(m.get("filecount") or 0), chunk()
    a, b = (int(no) - 1) * size + 1, min(n, int(no) * size)
    if no <= 0 or a > b:
        raise SourceError(404, t("没有这一话"))
    first = _gallery_page(gid, token, 0)
    per = max(1, len(first))            # 一页详情页有几张（20 或 40，看账号设置）/ Images per gallery page (20 or 40)
    found: dict[int, str] = dict(first)
    for p in range((a - 1) // per, (b - 1) // per + 1):
        if p and not all(i in found for i in range(p * per + 1, min(n, (p + 1) * per) + 1)):
            found.update(_gallery_page(gid, token, p))
    out = [found[i] for i in range(a, b + 1) if i in found]
    if not out:
        raise SourceError(502, t("画廊页里没找到图片（网页可能改版了）"))
    return out


def _download(url: str) -> bytes:
    if is_quota(url):
        raise SourceError(509, QUOTA)
    r = _request("GET", url)
    if r.status_code != 200 or not r.content:
        raise SourceError(502, t("图片下载失败"), f"HTTP {r.status_code}")
    if not r.headers.get("content-type", "image/").startswith("image/"):
        check_page(r)
        raise SourceError(502, t("图片下载失败"), "not an image")
    return r.content


def fetch_image(url: str, pace: bool = True) -> bytes:
    # 查看页地址先解析成图片地址再下；封面这类直接是图片的地址直接下。图片服务器失败时换一台再试一次。
    # / A viewer-page URL is resolved to its image first; direct image URLs such as covers are fetched as is. A failed
    # image server is retried once on another.
    if pace and DELAY[1] > 0:
        time.sleep(random.uniform(*DELAY))
    if not PAGE_RE.match(url):
        return _download(url)
    img, nl = parse_viewer(_page(url))
    if not img:
        raise SourceError(502, t("查看页里没找到图片（网页可能改版了）"))
    try:
        return _download(img)
    except SourceError as e:
        if e.status == 509 or not nl:
            raise
    img, _ = parse_viewer(_page(url + ("&" if "?" in url else "?") + "nl=" + nl))
    if not img:
        raise SourceError(502, t("查看页里没找到图片（网页可能改版了）"))
    return _download(img)
