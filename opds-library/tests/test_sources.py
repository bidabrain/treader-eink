# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：可选下载来源（WEBTOON、E-Hentai）的测试，全部用伪造的网页和图片（httpx MockTransport），不连真网站：
# 解析、编号、分话、防盗链 Referer、509 额度、换图片服务器、竖长条切页、下载入库（ComicInfo、系列、话号）、订阅新话、
# 面板页面和开关（不开时 404、没有入口）。
# English: Tests of the optional download sources (WEBTOON, E-Hentai), all against fake pages and images (httpx
# MockTransport) without touching the real sites: parsing, ids, episode splitting, the hotlink Referer, the 509 quota,
# switching image servers, strip page cutting, downloading into the library (ComicInfo, series, episode numbers),
# subscriptions, the panel pages and the switch (404 and no entry when off).
import io
import json
import re
import zipfile

import httpx
import pytest
from fastapi.testclient import TestClient
from PIL import Image, ImageDraw

from app import config, db, downloads, jobs, library, main, sources
from app.convert.strip import Pager
from app.sources import SourceError, ehentai, webtoon


def strip_png(w=800, h=2600, panels=3) -> bytes:
    # 竖长条：几格画面，中间留白。/ A tall strip: a few panels with white gutters.
    im = Image.new("RGB", (w, h), (255, 255, 255))
    d = ImageDraw.Draw(im)
    ph = h // panels
    for k in range(panels):
        d.rectangle((40, k * ph + 60, w - 40, (k + 1) * ph - 60), fill=(90 + 20 * k, 90, 90), outline=(0, 0, 0), width=5)
    buf = io.BytesIO()
    im.save(buf, "PNG")
    return buf.getvalue()


def small_png(text="p") -> bytes:
    im = Image.new("RGB", (300, 420), (255, 255, 255))
    ImageDraw.Draw(im).rectangle((20, 20, 280, 400), outline=(0, 0, 0), width=4)
    buf = io.BytesIO()
    im.save(buf, "PNG")
    return buf.getvalue()


# ---- 伪造的 WEBTOON / Fake WEBTOON ----

WT_SEARCH = """
<ul class="webtoon_list">
<li><a href="https://www.webtoons.com/en/fantasy/test-tower/list?title_no=95"
   class="link _card_item" data-title-no="95" data-webtoon-type="WEBTOON">
  <div class="image_wrap" data-title-unsuitable-for-children="false"><img src="https://webtoon-phinf.pstatic.net/c/95.jpg?type=q90"></div>
  <div class="info_text"><strong class="title">Test Tower</strong><div class="author">SIU</div></div></a></li>
<li><a href="https://www.webtoons.com/en/canvas/small/list?title_no=1060813"
   class="link _card_item" data-title-no="1060813" data-webtoon-type="CHALLENGE">
  <div class="image_wrap"><img src="https://webtoon-phinf.pstatic.net/c/c1.jpg"></div>
  <div class="info_text"><strong class="title">Small &amp; Canvas</strong><div class="author">Amy</div></div></a></li>
</ul>"""

WT_TITLE = """<html><head><meta property="og:image" content="https://webtoon-phinf.pstatic.net/c/95.jpg?type=crop">
<meta property="og:url" content="https://www.webtoons.com/en/fantasy/test-tower/list?title_no=95"></head>
<body><h2 class="genre g_fantasy">Fantasy</h2><h1 class="subj">Test Tower</h1>
<div class="author_area">SIU<button>info</button></div><p class="summary">A tower.<br>Climb it.</p>
<p class="day_info">UP EVERY SUNDAY</p></body></html>"""


WT_GENRES = """<ul>
<li><a href="https://www.webtoons.com/en/genres/drama?sortOrder=MANA" class="_genre" data-genre="DRAMA">Drama</a></li>
<li><a href="https://www.webtoons.com/en/genres/fantasy?sortOrder=MANA" class="_genre" data-genre="FANTASY">Fantasy</a></li>
<li><a href="https://www.webtoons.com/en/genres/drama?sortOrder=MANA" class="_genre" data-genre="DRAMA">Drama</a></li>
</ul>"""


class FakeWebtoon:
    def __init__(self):
        self.episodes = 2
        self.no_referer = 0
        self.lists = []

    def handler(self, request: httpx.Request) -> httpx.Response:
        url = str(request.url)
        if "/search" in url:
            return httpx.Response(200, text=WT_SEARCH)
        if "/ranking/" in url or "/originals/" in url or "/genres/" in url:
            self.lists.append(url)
            return httpx.Response(200, text=WT_SEARCH)
        if url.endswith("/genres"):
            return httpx.Response(200, text=WT_GENRES)
        if "/episodeList" in url:
            return httpx.Response(200, text=WT_TITLE)
        if "m.webtoons.com/api/v1/webtoon/95/episodes" in url:
            eps = [{"episodeNo": n, "episodeTitle": f"Ep. {n} &amp; more", "exposureDateMillis": 1404176400000 + n,
                    "viewerLink": f"/en/fantasy/test-tower/ep-{n}/viewer?title_no=95&episode_no={n}"}
                   for n in range(1, self.episodes + 1)]
            return httpx.Response(200, json={"result": {"episodeList": eps}})
        m = re.search(r"/viewer\?title_no=95&episode_no=(\d+)", url)
        if m:
            n = m.group(1)
            imgs = "".join(f'<img src="bg.gif" alt="" class="_images" data-url="https://webtoon-phinf.pstatic.net/e{n}/{k}.png?type=q90" width="800">'
                           for k in range(2))
            return httpx.Response(200, text=f"<div id='_imageList'>{imgs}</div>")
        if "webtoon-phinf.pstatic.net" in url:
            if request.headers.get("referer") != webtoon.REFERER:
                self.no_referer += 1
                return httpx.Response(403)
            return httpx.Response(200, content=strip_png(), headers={"content-type": "image/png"})
        return httpx.Response(404)


# ---- 伪造的 E-Hentai（只有方框图，没有任何内容）/ Fake E-Hentai (plain boxes, no content) ----

GID, TOKEN = 123456, "0a1b2c3d4e"
FILECOUNT = 25


class FakeEH:
    def __init__(self):
        self.quota = False
        self.bad_server = True
        self.tall = False
        self.cookies = []

    def handler(self, request: httpx.Request) -> httpx.Response:
        url = str(request.url)
        host = request.url.host
        if host.endswith("e-hentai.org"):
            self.cookies.append(request.headers.get("cookie", ""))
        if url.startswith(ehentai.API):
            body = json.loads(request.content)
            assert body["method"] == "gdata"
            meta = [{"gid": GID, "token": TOKEN, "title": "Test Gallery", "title_jpn": "テスト",
                     "category": "Non-H", "thumb": "https://ehgt.org/t/1.jpg", "uploader": "someone",
                     "posted": "1700000000", "filecount": str(FILECOUNT), "expunged": False,
                     "tags": ["artist:alice", "language:english", "other:full color"]}
                    for gid, _ in body["gidlist"] if gid == GID]
            return httpx.Response(200, json={"gmetadata": meta})
        if host == "e-hentai.org" and request.url.path == "/":
            links = f'<a href="https://e-hentai.org/g/{GID}/{TOKEN}/">x</a><a href="https://e-hentai.org/g/{GID}/{TOKEN}/">y</a>'
            return httpx.Response(200, text=f"<table>{links}</table>")
        m = re.match(rf"https://e-hentai\.org/g/{GID}/{TOKEN}/\?p=(\d+)", url)
        if m:
            p = int(m.group(1))
            rng = range(p * 20 + 1, min(FILECOUNT, (p + 1) * 20) + 1)
            links = "".join(f'<a href="https://e-hentai.org/s/abcdef0123/{GID}-{i}">{i}</a>' for i in rng)
            return httpx.Response(200, text=f"<div id='gdt'>{links}</div>")
        m = re.match(rf"https://e-hentai\.org/s/abcdef0123/{GID}-(\d+)(\?nl=(\w+))?", url)
        if m:
            i = m.group(1)
            if self.quota:
                src = "https://ehgt.org/g/509.gif"
            elif m.group(3):
                src = f"https://good.example.org/h/{i}.png"
            else:
                src = f"https://bad.example.org/h/{i}.png"
            return httpx.Response(200, text=f'<img id="img" src="{src}" style="x"><a onclick="return nl(\'k{i}\')">')
        if host == "bad.example.org":
            if self.bad_server:
                return httpx.Response(500)
            data = strip_png(w=700, h=2400) if self.tall else small_png()
            return httpx.Response(200, content=data, headers={"content-type": "image/png"})
        if host == "good.example.org" or host == "ehgt.org":
            data = strip_png(w=700, h=2400) if self.tall else small_png()
            return httpx.Response(200, content=data, headers={"content-type": "image/png"})
        return httpx.Response(404)


@pytest.fixture
def on(monkeypatch):
    monkeypatch.setenv("OPDS_LIBRARY_SOURCES", "webtoon,ehentai")
    fw, fe = FakeWebtoon(), FakeEH()
    monkeypatch.setattr(webtoon, "_client", httpx.Client(transport=httpx.MockTransport(fw.handler), follow_redirects=True))
    monkeypatch.setattr(ehentai, "_client", httpx.Client(transport=httpx.MockTransport(fe.handler)))
    monkeypatch.setattr(webtoon, "DELAY", (0, 0))
    monkeypatch.setattr(ehentai, "DELAY", (0, 0))
    webtoon.forget()
    ehentai.forget()
    downloads._paused.clear()
    c = downloads.conn()
    c.execute("DELETE FROM source_dl")
    c.execute("DELETE FROM source_subs")
    c.commit()
    return fw, fe


@pytest.fixture(scope="module")
def client():
    jobs._thread = object()        # 测试里不跑后台线程 / No background threads in tests
    downloads._thread = object()
    with TestClient(main.app) as c:
        if not config.load()["panel_hash"]:
            r = c.post("/setup", data={"password": "secret1", "password2": "secret1"})
        else:
            r = c.post("/login", data={"password": "secret1", "next": "/"})
        assert r.status_code == 200
        c.csrf = re.search(r'data-csrf="([0-9a-f]+)"', r.text).group(1)
        yield c


def run_downloads():
    while (row := downloads._next()) is not None:
        downloads.run(row)


def cbz_names(item_id):
    row = db.get_item(item_id)
    with zipfile.ZipFile(library.abs_path(row["path"])) as z:
        return row, z.namelist(), z.read("ComicInfo.xml").decode(), [z.read(n) for n in z.namelist() if n.endswith(".jpg")]


# ---- 开关 / Switch ----

def test_off_by_default(client, monkeypatch):
    monkeypatch.delenv("OPDS_LIBRARY_SOURCES", raising=False)
    assert sources.enabled() == []
    assert client.get("/sources", follow_redirects=False).status_code == 404
    assert client.get("/sources/webtoon").status_code == 404
    assert client.get("/api/sources/downloads").status_code == 404
    assert "/sources" not in client.get("/").text
    monkeypatch.setenv("OPDS_LIBRARY_SOURCES", " WebToon ; nope ")
    assert sources.enabled() == ["webtoon"]
    assert client.get("/sources/ehentai").status_code == 404


# ---- WEBTOON ----

def test_webtoon_parsing():
    cards = webtoon.parse_cards(WT_SEARCH)
    assert [c["id"] for c in cards] == ["95", "c1060813"]
    assert cards[1]["title"] == "Small & Canvas" and cards[1]["canvas"]
    info = webtoon.parse_title(WT_TITLE)
    assert info["title"] == "Test Tower" and info["author"] == "SIU" and info["summary"] == "A tower.\nClimb it."
    assert webtoon.parse_ref("https://www.webtoons.com/en/canvas/x/list?title_no=1060813") == "c1060813"
    assert webtoon.parse_ref("https://www.webtoons.com/en/fantasy/tower-of-god/list?title_no=95") == "95"
    assert webtoon.parse_ref("hello") == ""
    with pytest.raises(SourceError):
        webtoon.title("../etc")


def test_webtoon_store_tabs(client, on):
    fw, _ = on
    assert webtoon.parse_genres(WT_GENRES) == [{"key": "drama", "name": "Drama"}, {"key": "fantasy", "name": "Fantasy"}]
    # 默认是排行 › 趋势；四个分段都在，canvas 作品不进发现页。/ Rankings › Trending by default; all four segments
    # show and canvas titles stay out of the store.
    r = client.get("/sources/webtoon", params={"lang": "en"})
    assert r.status_code == 200
    for seg in ("seg=rank", "seg=day", "seg=done", "seg=genre"):
        assert seg in r.text
    assert "key=popular" in r.text and "Test Tower" in r.text and "Small &amp; Canvas" not in r.text
    assert fw.lists[-1].endswith("/en/ranking/trending")
    r = client.get("/sources/webtoon", params={"lang": "en", "seg": "day", "key": "friday"})
    assert fw.lists[-1].endswith("/en/originals/friday?sortOrder=MANA") and "key=sunday" in r.text
    client.get("/sources/webtoon", params={"lang": "en", "seg": "done"})
    assert fw.lists[-1].endswith("/en/originals/complete?sortOrder=MANA")
    r = client.get("/sources/webtoon", params={"lang": "en", "seg": "genre"})
    assert fw.lists[-1].endswith("/en/genres/drama?sortOrder=MANA") and "key=fantasy" in r.text
    client.get("/sources/webtoon", params={"lang": "en", "seg": "genre", "key": "fantasy"})
    assert fw.lists[-1].endswith("/en/genres/fantasy?sortOrder=MANA")
    # 链接和下拉框带的是来源语言，不是面板界面语言。/ Links and the dropdown carry the source language, not the
    # panel's UI language.
    r = client.get("/sources/webtoon", params={"lang": "zh-hant", "seg": "done"})
    assert "?lang=zh-hant&seg=genre" in r.text and '<option value="zh-hant" selected>' in r.text
    client.get("/sources/webtoon", params={"lang": "en"})
    # 不认识的分段和标签退回默认。/ Unknown segments and tabs fall back to the defaults.
    assert webtoon.store("en", "nope", "x")["key"] == "trending"
    assert webtoon.store("en", "rank", "../x")["key"] == "trending"


def test_strip_pager_cuts_in_gutters():
    pages = []
    p = Pager(684, 1216, pages.append)
    for _ in range(3):
        p.feed(strip_png())
    p.finish()
    assert len(pages) >= 5 and all(pg.width == 684 for pg in pages)
    assert all(pg.height <= 1216 * 1.15 for pg in pages)
    # 切点在留白里：每页第一行和最后一行都是白的。/ Cuts land in gutters: each page's first and last rows are white.
    for pg in pages[:-1]:
        assert min(pg.crop((0, pg.height - 1, 684, pg.height)).tobytes()) > 200


def test_webtoon_download_flow(client, on):
    fw, _ = on
    r = client.get("/sources/webtoon", params={"q": "tower"})
    assert r.status_code == 200 and "Test Tower" in r.text and "/sources/webtoon/title?id=95" in r.text
    r = client.get("/sources/webtoon/title", params={"id": "95"})
    assert r.status_code == 200 and "Ep. 2 &amp; more" in r.text

    r = client.post("/sources/webtoon/download", data={"csrf": client.csrf, "id": "95", "no": ["1", "2"]},
                    follow_redirects=False)
    assert r.status_code == 303 and "queued=2" in r.headers["location"]
    # 再排一次不会重复。/ Queueing again adds nothing.
    r = client.post("/sources/webtoon/download", data={"csrf": client.csrf, "id": "95", "all": "1"},
                    follow_redirects=False)
    assert "queued=0" in r.headers["location"]
    run_downloads()
    assert fw.no_referer == 0

    d = client.get("/api/sources/downloads").json()["downloads"]
    assert [x["status"] for x in d] == ["done", "done"]
    rows, _ = db.query_items(kind="comic", series="Test Tower", order="series")
    assert [r["number"] for r in rows] == [1, 2]
    row, names, info, jpgs = cbz_names(rows[0]["id"])
    assert row["author"] == "SIU" and row["title"] == "Test Tower 第001话"
    assert "<Writer>SIU</Writer>" in info and "<Series>Test Tower</Series>" in info and "<Number>1</Number>" in info
    assert "<Manga>No</Manga>" in info and "title_no=95" in info
    # 两张 2600 高的长条切成好几页屏幕高的页。/ Two 2600-high strips become several screen-high pages.
    assert len(jpgs) >= 4
    for data in jpgs:
        im = Image.open(io.BytesIO(data))
        assert im.mode == "L" and im.width == 684 and im.height <= 1216 * 1.15

    # 下好的话在作品页上显示“查看”。/ Finished episodes show a link on the title page.
    r = client.get("/sources/webtoon/title", params={"id": "95"})
    assert f'/item/{rows[0]["id"]}' in r.text

    # 封面代取：只认图片服务器的主机。/ The cover proxy accepts the image servers' hosts only.
    assert client.get("/sources/webtoon/img", params={"u": "https://webtoon-phinf.pstatic.net/c/95.jpg"}).status_code == 200
    assert client.get("/sources/webtoon/img", params={"u": "https://127.0.0.1/x.jpg"}).status_code == 400
    assert client.get("/sources/webtoon/img", params={"u": "http://webtoon-phinf.pstatic.net/x.jpg"}).status_code == 400


def test_webtoon_subscription(client, on):
    fw, _ = on
    r = client.post("/sources/webtoon/subscribe", data={"csrf": client.csrf, "id": "95"}, follow_redirects=False)
    assert r.status_code == 303
    assert downloads.is_subscribed("webtoon", "95")
    assert downloads._next() is None           # 不勾“已有的话”就不下旧话 / No backlog unless asked
    fw.episodes = 3
    assert downloads.check_subs(force=True) == 1
    row = downloads._next()
    assert row["no"] == 3
    assert downloads.check_subs(force=True) == 0
    assert "Test Tower" in client.get("/sources/downloads").text
    r = client.post("/sources/webtoon/subscribe", data={"csrf": client.csrf, "id": "95", "off": "1"},
                    follow_redirects=False)
    assert not downloads.is_subscribed("webtoon", "95")


# ---- E-Hentai ----

def test_ehentai_ids_and_parsing():
    tid = ehentai.make_id(GID, TOKEN)
    assert len(tid) == 15 and ehentai.split_id(tid) == (GID, TOKEN)
    assert ehentai.parse_ref(f"https://e-hentai.org/g/{GID}/{TOKEN}/") == tid
    with pytest.raises(SourceError):
        ehentai.split_id("me../../x")
    pairs, nxt = ehentai.parse_list(f'<a href="https://e-hentai.org/g/1/{TOKEN}/"></a><a id="dnext" href="https://e-hentai.org/?next=777">')
    assert pairs == [(1, TOKEN)] and nxt == "777"
    img, nl = ehentai.parse_viewer('<img id="img" src="https://a.b/c.jpg?x=1&amp;y=2" style=""><a onclick="return nl(\'9-1\')">')
    assert img == "https://a.b/c.jpg?x=1&y=2" and nl == "9-1"
    assert ehentai.is_quota("https://ehgt.org/g/509.gif")
    # cookie 只发给本站。/ Cookies only go to the site itself.
    assert ehentai.cookies("evil.example.org") == ""
    assert ehentai.cookies("e-hentai.org").startswith("nw=1")
    assert ehentai.cookies("e-hentai.org.evil.com") == ""


def test_ehentai_download_flow(client, on, monkeypatch):
    _, fe = on
    config.update(sources={"eh_chunk": 20, "eh_jpn_title": False})
    tid = ehentai.make_id(GID, TOKEN)
    r = client.get("/sources/ehentai", params={"q": "test"})
    assert r.status_code == 200 and "Test Gallery" in r.text
    info = ehentai.title(tid)
    assert [e["no"] for e in info["episodes"]] == [1, 2] and info["author"] == "alice"
    assert len(ehentai.images(tid, 2)) == 5

    r = client.post("/sources/ehentai/download", data={"csrf": client.csrf, "id": tid, "no": "2"},
                    follow_redirects=False)
    assert "queued=1" in r.headers["location"]
    run_downloads()
    d = client.get("/api/sources/downloads").json()["downloads"]
    assert d[0]["status"] == "done", d
    rows, _ = db.query_items(kind="comic", series="Test Gallery", order="series")
    assert [r["number"] for r in rows] == [2]
    row, names, info_xml, jpgs = cbz_names(rows[0]["id"])
    assert len(jpgs) == 5 and "<Writer>alice</Writer>" in info_xml
    assert all(c.startswith("nw=1") for c in fe.cookies)

    # 509：这一话失败，整个来源暂停，别的来源不受影响。/ 509: the episode fails and the source pauses; others go on.
    fe.quota = True
    ehentai.forget()
    downloads.enqueue("ehentai", ehentai.title(tid), [1])
    run_downloads()
    d = client.get("/api/sources/downloads").json()["downloads"]
    failed = [x for x in d if x["status"] == "failed"]
    assert len(failed) == 1 and "509" in failed[0]["message"]
    assert "ehentai" in downloads._paused
    # 换中文界面也能翻。/ Messages follow the panel language.
    client.cookies.set("lang", "en")
    d = client.get("/api/sources/downloads").json()["downloads"]
    assert "quota used up" in [x for x in d if x["status"] == "failed"][0]["message"]
    client.cookies.delete("lang")
    config.update(sources={"eh_chunk": 80})


def test_ehentai_settings_hide_cookies(client, on):
    r = client.post("/settings/sources", data={"csrf": client.csrf, "check_hours": "12", "eh_member_id": "12345",
                                                "eh_pass_hash": "abcdef0123456789", "eh_site": "e", "eh_chunk": "60"},
                    follow_redirects=False)
    assert r.status_code == 303
    s = config.load()["sources"]
    assert s["check_hours"] == 12 and s["eh_member_id"] == "12345" and s["eh_chunk"] == 60
    page = client.get("/settings").text
    assert "abcdef0123456789" not in page and "12345" not in page
    assert "ipb_member_id=12345" in ehentai.cookies("e-hentai.org")
    client.post("/settings/sources", data={"csrf": client.csrf, "eh_clear": "1", "check_hours": "6"})
    assert config.load()["sources"]["eh_member_id"] == ""


def test_ehentai_tall_strips_are_cut(client, on):
    # E-Hentai 画廊是长条图时按 WEBTOON 那样切页，不是整张缩进一屏。/ A gallery of tall strips is cut into pages like
    # WEBTOON instead of each image being shrunk into one screen.
    from app.convert.strip import looks_like_strip
    _, fe = on
    fe.tall = True
    fe.bad_server = False
    config.update(sources={"eh_chunk": 20})
    tid = ehentai.make_id(GID, TOKEN)
    downloads.enqueue("ehentai", ehentai.title(tid), [2])
    run_downloads()
    rows, _ = db.query_items(kind="comic", series="Test Gallery", order="series")
    row = [r for r in rows if r["number"] == 2][-1]
    _, _, info_xml, jpgs = cbz_names(row["id"])
    assert len(jpgs) > 5                         # 5 张长条切成更多页 / 5 strips become more pages
    for data in jpgs:
        im = Image.open(io.BytesIO(data))
        assert im.width == 684 and im.height <= 1216 * 1.15
    assert "<Manga>No</Manga>" in info_xml
    config.update(sources={"eh_chunk": 80})


def test_looks_like_strip(tmp_path):
    from app.convert.strip import looks_like_strip
    files = []
    for k, (w, h) in enumerate([(800, 1100), (800, 3000), (800, 2800), (800, 3200)]):
        f = tmp_path / f"{k}.png"
        Image.new("L", (w, h), 255).save(f)
        files.append(f)
    assert looks_like_strip(files)              # 第一张是普通封面也不影响 / An ordinary cover first does not matter
    assert not looks_like_strip(files[:1])
    assert not looks_like_strip([])


def test_cancel_downloads(client, on):
    info = webtoon.title("95")
    assert downloads.enqueue("webtoon", info, [1, 2]) == 2
    rows = {r["no"]: r for r in downloads.list_dl()}
    # 排着的直接取消掉。/ A queued download is cancelled at once.
    r = client.post(f"/api/sources/downloads/{rows[2]['id']}/cancel", headers={"X-CSRF": client.csrf})
    assert r.status_code == 200 and downloads.get_dl(rows[2]["id"]) is None
    # 正在下的：标记后在下一张图之前停下，这一行和临时文件都删掉，书库里不多东西。/ A running one stops before its
    # next image; the row and files go and nothing reaches the library.
    before = db.counts()["comic"]
    row = downloads.get_dl(rows[1]["id"])
    downloads._set(row["id"], status="running")
    r = client.post(f"/api/sources/downloads/{row['id']}/cancel", headers={"X-CSRF": client.csrf})
    assert r.status_code == 200 and row["id"] in downloads._cancel
    downloads.run(row)
    assert downloads.get_dl(row["id"]) is None and db.counts()["comic"] == before
    assert not downloads.work_dir(row["id"]).exists() and not downloads._cancel
    # 全部取消；完成的不能取消。/ Cancel all; finished downloads cannot be cancelled.
    downloads.enqueue("webtoon", info, [1, 2])
    r = client.post("/api/sources/downloads/cancel-all", headers={"X-CSRF": client.csrf})
    assert r.json()["cancelled"] == 2 and downloads.list_dl() == []
    downloads.enqueue("webtoon", info, [1])
    run_downloads()
    done = downloads.list_dl()[0]
    assert done["status"] == "done"
    r = client.post(f"/api/sources/downloads/{done['id']}/cancel", headers={"X-CSRF": client.csrf})
    assert r.status_code == 409
    assert "全部取消" in client.get("/sources/downloads").text
