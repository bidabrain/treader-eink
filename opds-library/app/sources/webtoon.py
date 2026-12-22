# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：从 webtoons.com 读公开页面：排行、搜索、作品详情、免费话列表、每一话的图片地址，再下载图片。照 Treader 1.x 的
# WEBTOON 服务器：只读网页上公开免费的内容，不登录、不碰付费或抢先看的话；同一时间只发一个请求，图片之间随机等一下；
# 图片服务器要 Referer，没有就拒绝。网页改版时只改这个文件。
# 编号：官方作品就是 title_no（如 "95"），业余 Canvas 作品前面加 c（如 "c1060813"）。title_no 本身属于某一种语言的
# 站点，所以语言只在排行和搜索时用。
# English: Reads public pages from webtoons.com (rankings, search, title details, free episode lists and each
# episode's image URLs) and downloads the images. Follows Treader 1.x's WEBTOON server: only content that is free and
# public on the web, no sign-in, no paid or early-access episodes; one request at a time with a random pause between
# images; the image server needs the Referer and refuses requests without it. A site redesign only touches this file.
# Ids: official titles are the title_no ("95"); amateur Canvas titles get a c prefix ("c1060813"). A title_no belongs
# to one language's site, so the language is only used for rankings and search.
from __future__ import annotations

import html
import random
import re
import threading
import time
from typing import Any, Callable

import httpx

from . import SourceError, t

NAME = "webtoon"
LABEL = "WEBTOON"
STRIP = True                 # 竖长条：按屏幕高度在空白处切页 / Tall strips: cut pages at screen height in gutters
BASE = "https://www.webtoons.com"
MOBILE = "https://m.webtoons.com"
UA = ("Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) "
      "Chrome/131.0 Safari/537.36")
REFERER = "https://www.webtoons.com/"
ID_RE = re.compile(r"^c?\d{1,10}$")
# 面板代取封面时只认这些主机。/ The only hosts the panel's cover proxy fetches from.
IMG_HOST_RE = re.compile(r"(^|\.)pstatic\.net$")
SUBSCRIBE = True             # 连载，能订阅新话 / Ongoing series that can be subscribed to
LANGS = {"en": "English", "zh-hant": "繁體中文", "es": "Español", "fr": "Français", "de": "Deutsch",
         "th": "ภาษาไทย", "id": "Indonesia"}
DEFAULT_LANG = "en"
# 发现页的分段和每段里的小标签，照 TreaderOS 的 WEBTOON 客户端：排行（趋势、人气、原创）、星期（周一到周日连载）、
# 完结、类型（从网站读，名字是网站那种语言）。/ Store segments and the tabs inside each, after TreaderOS's WEBTOON
# client: rankings (trending, popular, originals), weekdays (series updating Monday to Sunday), completed, and genres
# (read from the site, named in the site's language).
SEGS = [("rank", t("排行")), ("day", t("星期")), ("done", t("完结")), ("genre", t("类型"))]
RANKS = [("trending", t("趋势")), ("popular", t("人气")), ("originals", t("原创"))]
DAYS = [("monday", t("周一")), ("tuesday", t("周二")), ("wednesday", t("周三")), ("thursday", t("周四")),
        ("friday", t("周五")), ("saturday", t("周六")), ("sunday", t("周日"))]
STORE_ITEMS = 120
DELAY = (0.4, 1.2)           # 两张图之间随机等几秒 / Random pause between images, in seconds
CACHE_TTL = 600
CACHE_MAX = 200

_lock = threading.Lock()     # 同时只有一个请求 / One request at a time
_cache: dict[str, tuple[float, Any]] = {}
_client: httpx.Client | None = None


def client() -> httpx.Client:
    global _client
    if _client is None:
        _client = httpx.Client(timeout=25.0, follow_redirects=True,
                               headers={"User-Agent": UA, "Accept-Language": "en;q=0.9,zh-TW;q=0.8"})
    return _client


def _get(url: str, *, json_body: bool = False, ttl: float = CACHE_TTL, parse: Callable[[Any], Any] | None = None):
    # 取一个地址；ttl 秒内同一地址用缓存，缓存只存解析后的小结果。/ Fetch a URL; within ttl seconds the cached copy
    # is reused, and only the small parsed result is cached.
    hit = _cache.get(url)
    if hit and time.time() - hit[0] < ttl:
        return hit[1]
    with _lock:
        try:
            r = client().get(url)
        except httpx.HTTPError as e:
            raise SourceError(502, t("连不上 WEBTOON"), e.__class__.__name__) from None
    if r.status_code == 404:
        raise SourceError(404, t("WEBTOON 上没有这个页面"))
    if r.status_code >= 400:
        raise SourceError(502, t("WEBTOON 返回错误"), f"HTTP {r.status_code}")
    try:
        value = r.json() if json_body else r.text
    except ValueError:
        raise SourceError(502, t("WEBTOON 返回的内容看不懂（网页可能改版了）")) from None
    if parse:
        value = parse(value)
    if ttl > 0:
        if len(_cache) >= CACHE_MAX:
            _cache.pop(next(iter(_cache)))
        _cache[url] = (time.time(), value)
    return value


def fetch_image(url: str, pace: bool = True) -> bytes:
    # 下载一张图（带 Referer）。pace 时先随机等一下；封面不等。/ Download one image (with the Referer). With pace,
    # wait a random moment first; covers do not wait.
    if pace and DELAY[1] > 0:
        time.sleep(random.uniform(*DELAY))
    with _lock:
        try:
            r = client().get(url, headers={"Referer": REFERER})
        except httpx.HTTPError as e:
            raise SourceError(502, t("图片下载失败"), e.__class__.__name__) from None
    if r.status_code >= 400 or not r.content:
        raise SourceError(502, t("图片下载失败"), f"HTTP {r.status_code}")
    return r.content


# ---- 解析 / Parsing ----

def _text(s: str) -> str:
    s = re.sub(r"<br\s*/?>", "\n", s or "")
    s = re.sub(r"<[^>]+>", "", s)
    s = html.unescape(s)
    return "\n".join(" ".join(line.split()) for line in s.split("\n")).strip()


def _first(pattern: str, s: str) -> str:
    m = re.search(pattern, s, re.S)
    return _text(m.group(1)) if m else ""


_CARD_RE = re.compile(r'<a\s+href="([^"]*?/list\?title_no=(\d+)[^"]*)"([^>]*)>(.*?)</a>', re.S)


def parse_cards(page: str) -> list[dict]:
    # 列表页里的作品卡片（排行、搜索通用）。/ Title cards on a list page (rankings and search share the markup).
    out: list[dict] = []
    seen: set[str] = set()
    for href, no, attrs, body in _CARD_RE.findall(page):
        if "_episode" in attrs or "detail_list" in attrs:
            continue
        canvas = "/canvas/" in href or 'data-webtoon-type="CHALLENGE"' in attrs
        tid = ("c" if canvas else "") + no
        if tid in seen:
            continue
        title = _first(r'<strong class="title">(.*?)</strong>', body) or _first(r'<p class="subj">(.*?)</p>', body)
        if not title:
            continue
        seen.add(tid)
        out.append({
            "id": tid,
            "title": title,
            "author": _first(r'<div class="author">(.*?)</div>', body),
            "genre": _first(r'<div class="genre">(.*?)</div>', body),
            "cover": html.unescape((re.search(r'<img[^>]+src="([^"]+)"', body) or [None, ""])[1]),
            "canvas": canvas,
            "adult": 'data-title-unsuitable-for-children="true"' in body,
        })
    return out


_GENRE_RE = re.compile(r'href="[^"]*/genres/([a-z_]+)\?sortOrder=[A-Z]+"[^>]*data-genre="[A-Z_]+"[^>]*>(.*?)</a>', re.S)


def parse_genres(page: str) -> list[dict]:
    # 类型页顶上的类型列表。/ The genre list at the top of the genres page.
    out, seen = [], set()
    for key, name in _GENRE_RE.findall(page):
        if key not in seen:
            seen.add(key)
            out.append({"key": key, "name": _text(name)})
    return out


def parse_title(page: str) -> dict:
    author = _first(r'<div class="author_area">(.*?)<button', page) or _first(r'<h2 class="author">(.*?)</h2>', page)
    author = re.sub(r"\s*,\s*", ", ", author.replace("\n", " ")).strip(", ")
    day = _first(r'<p class="day_info">(.*?)</p>', page)
    return {
        "title": _first(r'<h1 class="subj"[^>]*>(.*?)</h1>', page) or _first(r'<h3 class="subj[^"]*"[^>]*>(.*?)</h3>', page),
        "summary": _first(r'<p class="summary">(.*?)</p>', page),
        "author": author,
        "genre": _first(r'<h2 class="genre[^"]*">(.*?)</h2>', page),
        "cover": html.unescape((re.search(r'<meta property="og:image" content="([^"]+)"', page) or [None, ""])[1]),
        "web": html.unescape((re.search(r'<meta property="og:url" content="([^"]+)"', page) or [None, ""])[1]),
        "done": "ico_completed" in page or "完結" in day or "COMPLETED" in day.upper(),
    }


def parse_images(page: str) -> list[str]:
    urls = re.findall(r'<img[^>]*class="_images[^"]*"[^>]*data-url="([^"]+)"', page)
    urls += [u for u in re.findall(r'<img[^>]*data-url="([^"]+)"[^>]*class="_images', page) if u not in urls]
    return [html.unescape(u) for u in urls]


def parse_episodes(data: dict) -> list[dict]:
    # 手机版接口的话列表（从旧到新）。/ The mobile API's episode list, oldest first.
    out = []
    for e in (data.get("result") or {}).get("episodeList") or []:
        no = int(e.get("episodeNo") or 0)
        if no <= 0:
            continue
        out.append({"no": no, "title": _text(e.get("episodeTitle") or f"#{no}"),
                    "date": int((e.get("exposureDateMillis") or 0) / 1000),
                    "viewer": str(e.get("viewerLink") or "")})
    out.sort(key=lambda e: e["no"])
    return out


def parse_ref(text: str) -> str:
    # 面板里粘贴的作品链接或编号 → 作品编号；认不出返回空。/ A title link or id pasted in the panel -> title id;
    # empty when not recognised.
    text = (text or "").strip()
    if ID_RE.match(text):
        return text
    m = re.search(r"[?&]title_?[nN]o=(\d{1,10})", text) if "webtoons.com" in text else None
    if m:
        return ("c" if "/canvas/" in text or "/challenge/" in text else "") + m.group(1)
    return ""


# ---- 读取 / Reading ----

def _check(tid: str) -> None:
    if not ID_RE.match(tid or ""):
        raise SourceError(400, t("作品编号不对"))


def _lang(lang: str) -> str:
    return lang if lang in LANGS else DEFAULT_LANG


def store(lang: str, seg: str = "rank", key: str = "") -> dict:
    # 发现页一段的列表：返回这段的小标签（keys）、选中的 key 和作品。/ One store segment: its tabs (keys), the chosen
    # key and the titles.
    lang = _lang(lang)
    seg = seg if seg in dict(SEGS) else "rank"
    keys: list[dict] = []
    if seg == "rank":
        keys = [{"key": k, "name": n} for k, n in RANKS]
        key = key if key in dict(RANKS) else "trending"
        url = f"{BASE}/{lang}/ranking/{key}"
    elif seg == "day":
        keys = [{"key": k, "name": n} for k, n in DAYS]
        key = key if key in dict(DAYS) else DAYS[time.localtime().tm_wday][0]
        url = f"{BASE}/{lang}/originals/{key}?sortOrder=MANA"
    elif seg == "done":
        key = ""
        url = f"{BASE}/{lang}/originals/complete?sortOrder=MANA"
    else:
        keys = _get(f"{BASE}/{lang}/genres", parse=parse_genres)
        if not keys:
            raise SourceError(502, t("读不到类型列表（网页可能改版了）"))
        key = key if any(k["key"] == key for k in keys) else keys[0]["key"]
        url = f"{BASE}/{lang}/genres/{key}?sortOrder=MANA"
    items = [c for c in _get(url, parse=parse_cards) if not c["canvas"]][:STORE_ITEMS]
    return {"seg": seg, "key": key, "keys": keys, "items": items}


def search(q: str, lang: str = DEFAULT_LANG) -> list[dict]:
    q = (q or "").strip()[:60]
    if not q:
        return store(lang)["items"]
    ref = parse_ref(q)
    if ref and not q.isdigit():
        return [{"id": ref, "title": q, "author": "", "genre": "", "cover": "", "canvas": ref.startswith("c"),
                 "adult": False}]
    url = str(httpx.URL(f"{BASE}/{_lang(lang)}/search", params={"keyword": q}))
    items = _get(url, ttl=300, parse=parse_cards)
    return sorted(items, key=lambda c: c["canvas"])[:60]   # 官方作品排前面 / Official titles first


def episodes(tid: str) -> list[dict]:
    _check(tid)
    kind = "canvas" if tid.startswith("c") else "webtoon"
    return _get(f"{MOBILE}/api/v1/{kind}/{tid.lstrip('c')}/episodes?pageSize=99999", json_body=True,
                parse=parse_episodes)


def title(tid: str) -> dict:
    # 作品详情；episodeList 会跳到这部作品自己语言的正式地址。/ Title details; episodeList redirects to the title's
    # canonical page in its own language.
    _check(tid)
    path = "/challenge/episodeList" if tid.startswith("c") else "/episodeList"
    info = dict(_get(f"{BASE}{path}?titleNo={tid.lstrip('c')}", parse=parse_title))
    if not info["title"]:
        raise SourceError(404, t("没有这部作品"))
    eps = episodes(tid)
    return {"id": tid, **info, "episodes": eps, "latest": eps[-1]["no"] if eps else 0}


def images(tid: str, no: int) -> list[str]:
    _check(tid)
    ep = next((e for e in episodes(tid) if e["no"] == int(no)), None)
    if ep is None:
        raise SourceError(404, t("没有这一话"))
    viewer = ep["viewer"]
    if viewer.startswith("/"):
        url = BASE + viewer
    elif tid.startswith("c"):
        url = f"{BASE}/{DEFAULT_LANG}/canvas/x/x/viewer?title_no={tid[1:]}&episode_no={int(no)}"
    else:
        url = f"{BASE}/{DEFAULT_LANG}/x/x/x/viewer?title_no={tid}&episode_no={int(no)}"
    urls = _get(url, parse=parse_images)
    if not urls:
        raise SourceError(403, t("这一话不能免费看，或者网页改版了"))
    return urls


def forget() -> None:
    _cache.clear()
