# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：面板和 OPDS 的端到端测试：首次设置、登录、CSRF、分块上传、任务（同步跑）、书库编辑、OPDS 目录和认证。
# 测试把每种 OPDS 页面存到 OPDS_FEED_DIR（如果设了），交给 Treader 自己的解析器再检查一遍。
# English: End-to-end tests of the panel and OPDS: first run, login, CSRF, chunked upload, jobs (run synchronously),
# library edits, OPDS catalogs and authentication. Each OPDS page is saved to OPDS_FEED_DIR (when set) so Treader's own
# parser can check it again.
import base64
import io
import os
import re
import shutil
import zipfile
from pathlib import Path

import pytest
from fastapi.testclient import TestClient

from app import config, db, jobs, main
from app.convert import calibre

FEEDS = Path(os.environ["OPDS_FEED_DIR"]) if os.environ.get("OPDS_FEED_DIR") else None


@pytest.fixture(scope="module")
def client():
    jobs._thread = object()   # 测试里不跑后台线程 / No background thread in tests
    with TestClient(main.app) as c:
        yield c


def run_jobs():
    while (j := db.next_job()) is not None:
        jobs._run(j)


def csrf_of(html: str) -> str:
    return re.search(r'data-csrf="([0-9a-f]+)"', html).group(1)


def upload(client, csrf, files: dict, **opts):
    uid = os.urandom(10).hex()
    for path, data in files.items():
        # 分两块传，测接续。/ Two chunks, to test resuming.
        half = len(data) // 2
        r = client.post(f"/api/upload/{uid}", params={"path": path, "offset": 0}, content=data[:half], headers={"X-CSRF": csrf})
        assert r.status_code == 200, r.text
        r = client.post(f"/api/upload/{uid}", params={"path": path, "offset": half}, content=data[half:], headers={"X-CSRF": csrf})
        assert r.json()["size"] == len(data)
    r = client.post(f"/api/upload/{uid}/done", json=opts, headers={"X-CSRF": csrf})
    assert r.status_code == 200, r.text
    run_jobs()
    return r.json()


def save_feed(name, text):
    if FEEDS:
        FEEDS.mkdir(parents=True, exist_ok=True)
        (FEEDS / f"{name}.xml").write_text(text, encoding="utf-8")


def test_flow(client, png):
    # 首次：去设置页。/ First run goes to setup.
    r = client.get("/", follow_redirects=False)
    assert r.status_code == 303 and r.headers["location"] == "/setup"
    r = client.post("/setup", data={"password": "secret1", "password2": "secret1"})
    assert r.status_code == 200 and "data-csrf" in r.text
    csrf = csrf_of(r.text)

    # 没有 CSRF 的 POST 被拒。/ POST without CSRF is refused.
    assert client.post("/api/jobs/clear").status_code == 403

    # 上传：GBK 的 TXT、图片文件夹（系列/话）、ZIP 漫画、扫描版 PDF、不认识的文件。
    # / Upload: a GBK TXT, an image folder (series/episode), a ZIP comic, a scanned PDF and an unknown file.
    txt_body = ("第一章 开始\n天色渐暗。\n第二章 夜\n风很大。\n" * 3).encode("gbk")
    zbuf = io.BytesIO()
    with zipfile.ZipFile(zbuf, "w") as z:
        for i in range(3):
            z.writestr(f"{i}.png", png(f"z{i}"))
    import pymupdf
    doc = pymupdf.open()
    for _ in range(2):
        p = doc.new_page()
        p.insert_image(p.rect, stream=png("scan"))
    scanned = doc.tobytes()
    res = upload(client, csrf, {
        "《测试书》作者：某人.txt": txt_body,
        "海贼王/第1话/001.png": png("a"), "海贼王/第1话/002.png": png("b"),
        "海贼王/第2话/001.png": png("c"),
        "进击的巨人 第3话.zip": zbuf.getvalue(),
        "扫描.pdf": scanned,
        "readme.doc": b"x",
    })
    assert res["skipped"] == ["readme.doc"]
    rows, _ = db.query_items(kind="book")
    assert [(r["title"], r["author"], r["format"]) for r in rows] == [("测试书", "某人", "txt")]
    book = rows[0]
    assert config.LIBRARY.joinpath(book["path"]).read_text(encoding="utf-8").startswith("第一章")
    eps, _ = db.query_items(kind="comic", series="海贼王", order="series")
    assert [(e["number"], e["pages"]) for e in eps] == [(1.0, 2), (2.0, 1)]
    assert eps[0]["path"] == "comics/海贼王/海贼王 第001话.cbz"
    other, _ = db.query_items(kind="comic", series="进击的巨人")
    assert other[0]["number"] == 3.0 and other[0]["has_cover"]

    # 扫描版 PDF 等决定，转为漫画。/ The scanned PDF waits; make it a comic.
    action = [j for j in db.list_jobs() if j["status"] == "action"]
    assert len(action) == 1 and action[0]["message"] == "scanned"
    assert client.post(f"/api/jobs/{action[0]['id']}/comic", headers={"X-CSRF": csrf}).status_code == 200
    run_jobs()
    single, _ = db.query_items(kind="comic", series="")
    assert [s["title"] for s in single] == ["扫描"]

    # 页面能打开。/ Pages render.
    for url in ("/", "/?kind=comic", "/series?name=海贼王", f"/item/{book['id']}", "/upload", "/settings"):
        assert client.get(url).status_code == 200, url
    assert client.get("/api/jobs").json()["jobs"]

    # 编辑元数据：TXT 挪到新作者文件夹。/ Edit metadata: the TXT moves to the new author's folder.
    r = client.post(f"/item/{book['id']}", data={"csrf": csrf, "title": "新书名", "author": "新作者", "series": "",
                                                  "number": "", "description": "简介"})
    assert r.status_code == 200
    row = db.get_item(book["id"])
    assert row["path"] == "books/新作者/新书名.txt" and (config.LIBRARY / row["path"]).exists()
    assert not (config.LIBRARY / "books/某人").exists()

    # TXT 转 EPUB，带封面。/ TXT to EPUB with a cover.
    r = client.post(f"/item/{book['id']}/epub", data={"csrf": csrf},
                    files={"cover": ("c.png", png("cover", color=True), "image/png")})
    assert r.status_code == 200
    run_jobs()
    row = db.get_item(book["id"])
    assert row["format"] == "epub" and row["has_cover"] and row["pages"] == 6
    assert not (config.LIBRARY / "books/新作者/新书名.txt").exists()

    # OPDS：没设密码时直接能看。/ OPDS without a password is open.
    feeds = {
        "root": "/opds", "recent": "/opds/recent", "books": "/opds/books", "authors": "/opds/authors",
        "author": f"/opds/author?of={book['id']}", "comics": "/opds/comics", "series": f"/opds/series?of={eps[0]['id']}",
        "singles": "/opds/series?name=", "search": "/opds/search?q=海贼",
    }
    for name, url in feeds.items():
        r = client.get(url)
        assert r.status_code == 200 and r.headers["content-type"].startswith("application/atom+xml"), url
        save_feed(name, r.text)
    r = client.get("/opds/series?name=海贼王")
    assert "application/vnd.comicbook+zip" in r.text and "海贼王 第001话" in r.text
    href = re.search(r'href="(/opds/download/[^"]+)"', r.text).group(1)
    d = client.get(href)
    assert d.status_code == 200 and d.content[:2] == b"PK"
    assert client.get("/opds/search?q=海贼").text.count("<entry>") == 2
    assert client.get(f"/opds/thumb/{other[0]['id']}.jpg").status_code == 200

    # 设 OPDS 密码后要 Basic 认证；面板会话不能代替。/ With an OPDS password, Basic auth is needed.
    client.post("/settings/opds", data={"csrf": csrf, "user": "reader", "password": "pw123"})
    assert client.get("/opds").status_code == 401
    good = base64.b64encode(b"reader:pw123").decode()
    bad = base64.b64encode(b"reader:nope").decode()
    assert client.get("/opds", headers={"Authorization": "Basic " + bad}).status_code == 401
    assert client.get("/opds", headers={"Authorization": "Basic " + good}).status_code == 200
    client.post("/settings/opds", data={"csrf": csrf, "user": "", "password": ""})
    assert client.get("/opds").status_code == 200

    # 系列改名、删除。/ Rename and delete a series.
    client.post("/series/rename", data={"csrf": csrf, "name": "海贼王", "new": "ONE PIECE"})
    eps, _ = db.query_items(kind="comic", series="ONE PIECE", order="series")
    assert eps[0]["path"] == "comics/ONE PIECE/ONE PIECE 第001话.cbz" and eps[0]["title"] == "ONE PIECE 第001话"
    with zipfile.ZipFile(config.LIBRARY / eps[0]["path"]) as z:
        assert "<Series>ONE PIECE</Series>" in z.read("ComicInfo.xml").decode()
    client.post("/series/delete", data={"csrf": csrf, "name": "ONE PIECE"})
    assert db.query_items(kind="comic", series="ONE PIECE")[1] == 0
    assert not (config.LIBRARY / "comics/ONE PIECE").exists()

    # 退出后要登录；密码错的次数多了锁 5 分钟。/ Logged out needs login; repeated failures lock for 5 minutes.
    client.post("/logout", data={"csrf": csrf})
    assert client.get("/", follow_redirects=False).headers["location"].startswith("/login")
    for _ in range(5):
        client.post("/login", data={"password": "wrong"})
    assert "5" in client.post("/login", data={"password": "secret1"}).text
    main._fails.clear()
    r = client.post("/login", data={"password": "secret1", "next": "/settings"})
    assert r.status_code == 200 and "Cloudflare" in r.text


@pytest.mark.skipif(not calibre.available(), reason="calibre not installed")
def test_kindle_import(client, tmp_path, png):
    # 用 Calibre 造一本带大彩图的 AZW3，入库后元数据和封面都在，图变小。
    # / Make an AZW3 with a large color image with Calibre; after import the metadata and cover are there.
    from app.convert import epub
    src = tmp_path / "k.epub"
    epub.build(src, "Kindle Book", "Writer", [("One", ["Hello"] * 50)], epub.cover_jpeg(png("c", color=True), gray=False))
    big = io.BytesIO()
    from PIL import Image
    Image.effect_noise((2400, 3200), 60).convert("RGB").save(big, "JPEG", quality=95)
    with zipfile.ZipFile(src, "a") as z:
        z.writestr("OEBPS/images/big.jpg", big.getvalue())
    azw3 = tmp_path / "k.azw3"
    calibre.convert(src, azw3)
    r = client.get("/login")
    client.post("/login", data={"password": "secret1"})
    csrf = csrf_of(client.get("/upload").text)
    upload(client, csrf, {"k.azw3": azw3.read_bytes()})
    rows, _ = db.query_items(kind="book", q="Kindle")
    assert rows and rows[0]["format"] == "azw3" and rows[0]["author"] == "Writer" and rows[0]["has_cover"]
    assert rows[0]["size"] <= azw3.stat().st_size
    # 改书名写进文件。/ A title edit is written into the file.
    client.post(f"/item/{rows[0]['id']}", data={"csrf": csrf, "title": "Renamed", "author": "Writer", "series": "S",
                                                "number": "2", "description": ""})
    # AZW3 存不了系列，系列只记在书库里。/ AZW3 cannot hold a series; the series lives in the library only.
    meta = calibre.read_meta(config.LIBRARY / db.get_item(rows[0]["id"])["path"])
    assert meta["title"] == "Renamed" and db.get_item(rows[0]["id"])["series"] == "S"


def test_paging(client):
    # 120 本：每页 50，有下一页，链接短。/ 120 books: 50 a page, a next link, short links.
    long = "很长的书名" * 30
    for i in range(120):
        db.add_item(kind="book", title=f"{long}{i:03d}", author="作者" * 40, format="txt", path=f"books/x/{i}.txt")
    r = client.get("/opds/books")
    assert r.text.count("<entry>") == 50 and 'rel="next"' in r.text
    assert all(len(h) < 120 for h in re.findall(r'href="([^"]+)"', r.text))
    nxt = re.search(r'rel="next" href="([^"]+)"', r.text).group(1).replace("&amp;", "&")
    assert client.get(nxt).text.count("<entry>") == 50
    r = client.get("/opds/authors")
    assert all(len(h) < 120 for h in re.findall(r'href="([^"]+)"', r.text))


def test_sweep_temporary_files(client):
    # 一天没动的上传、没有任务的任务目录、旧的 .part 被清掉；新的和还有任务的留着。
    # / Stale uploads, job folders without a job and old .part files go; fresh ones and live jobs stay.
    import time
    now = time.time()
    old = now - 2 * 86400

    def make(path: Path, mtime: float) -> Path:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b"x")
        os.utime(path, (mtime, mtime))
        os.utime(path.parent, (mtime, mtime))
        return path

    stale_up = make(config.TMP / "up-stale0000" / "f" / "a.txt", old).parent.parent
    os.utime(stale_up, (old, old))
    fresh_up = make(config.TMP / "up-fresh0000" / "f" / "a.txt", now).parent.parent
    orphan = make(config.TMP / "job-999999" / "a.txt", old).parent
    live_id = db.add_job("book", "live", {})
    live = make(jobs.job_dir(live_id) / "a.txt", old).parent
    part = make(config.LIBRARY / "comics" / "x.cbz.part", old)
    assert jobs.sweep(now) == 3
    assert not stale_up.exists() and not orphan.exists() and not part.exists()
    assert fresh_up.exists() and live.exists()
    jobs.remove(live_id)


def _image_epub(path: Path, images: int, text: str = "", color=(40, 40, 40)) -> Path:
    # 造一个固定版式的图片 EPUB（像 KCC 做的 Kindle 漫画转出来的样子），封面页重复第一张图。
    # / Make a fixed-layout image EPUB (like a KCC Kindle comic after conversion); the cover page repeats image one.
    from PIL import Image, ImageDraw
    with zipfile.ZipFile(path, "w") as z:
        z.writestr("mimetype", "application/epub+zip")
        z.writestr("META-INF/container.xml", '<?xml version="1.0"?><container xmlns="urn:oasis:names:tc:opendocument:xmlns:container" version="1.0"><rootfiles><rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/></rootfiles></container>')
        items, refs = [], []
        pages = ["titlepage"] + [f"p{k}" for k in range(images)]
        for k, page in enumerate(pages):
            n = max(0, k - 1)
            if page != "titlepage":
                im = Image.new("RGB", (800, 1200), (255, 255, 255))
                ImageDraw.Draw(im).rectangle((100, 100 + n * 20, 700, 1100), fill=color)
                buf = io.BytesIO()
                im.save(buf, "JPEG")
                z.writestr(f"OEBPS/Images/img{n}.jpg", buf.getvalue())
                items.append(f'<item id="i{n}" href="Images/img{n}.jpg" media-type="image/jpeg"/>')
            body = f'<p>{text}</p>' if text and page != "titlepage" else ""
            src = "Images/img0.jpg" if page == "titlepage" else f"Images/img{n}.jpg"
            z.writestr(f"OEBPS/{page}.xhtml", f'<html xmlns="http://www.w3.org/1999/xhtml"><head><style>p{{x:1}}</style></head><body><div><img src="{src}"/></div>{body}</body></html>')
            items.append(f'<item id="{page}" href="{page}.xhtml" media-type="application/xhtml+xml"/>')
            refs.append(f'<itemref idref="{page}"/>')
        z.writestr("OEBPS/content.opf", '<?xml version="1.0"?><package xmlns="http://www.idpf.org/2007/opf" version="2.0"><metadata xmlns:dc="http://purl.org/dc/elements/1.1/"><dc:title>T</dc:title></metadata><manifest>' + "".join(items) + '</manifest><spine>' + "".join(refs) + '</spine></package>')
    return path


def test_epub_images(tmp_path):
    from app.convert import kindle
    files, chars = kindle.epub_images(_image_epub(tmp_path / "a.epub", 6), tmp_path / "out")
    assert len(files) == 6 and chars == 0          # 封面页的重复图只取一次 / The repeated cover image counts once
    assert not kindle.looks_like_book(len(files), chars)
    files, chars = kindle.epub_images(_image_epub(tmp_path / "b.epub", 2, "字" * 5000), tmp_path / "out2")
    assert kindle.looks_like_book(len(files), chars)
    assert kindle.looks_like_book(4, 4 * 2000) and not kindle.looks_like_book(40, 200)


def test_kindle_comic_upload(client, tmp_path, monkeypatch):
    # 不装 Calibre 也能测：假的 ebook-convert 直接给出准备好的 EPUB。/ Testable without Calibre: a fake ebook-convert
    # hands back a prepared EPUB.
    epubs = {"Hero Academy 03.mobi": _image_epub(tmp_path / "manga.epub", 7),
             "Novel.azw3": _image_epub(tmp_path / "novel.epub", 1, "这是一本小说。" * 800)}
    calls = []

    def fake_convert(src, dst, extra=None):
        calls.append((Path(src).name, extra))
        if Path(dst).suffix == ".epub":
            shutil.copy(epubs[Path(src).name], dst)
        else:
            raise RuntimeError("no calibre here")

    monkeypatch.setattr(calibre, "available", lambda: True)
    monkeypatch.setattr(calibre, "convert", fake_convert)
    monkeypatch.setattr(calibre, "read_meta", lambda p: (_ for _ in ()).throw(RuntimeError("no calibre")))
    client.post("/login", data={"password": "secret1"})
    csrf = csrf_of(client.get("/upload").text)
    assert "opt-kindle-comic" in client.get("/upload").text
    upload(client, csrf, {"Hero Academy 03.mobi": b"MOBI" * 100, "Novel.azw3": b"AZW3" * 100},
           kindle_comic=True, series="我的漫画")
    assert calls[0][1] == ["--no-default-epub-cover"]
    # 漫画：系列用上传时填的，话数从文件名猜，7 页。/ The comic: the series typed at upload, the number from the name.
    rows, _ = db.query_items(kind="comic", series="我的漫画", order="series")
    row = [r for r in rows if r["number"] == 3][0]
    assert row["format"] == "cbz" and row["pages"] == 7 and row["path"].startswith("comics/我的漫画/")
    # 几乎没有图的：停下来警告，可以当小说入库。/ Hardly any images: it stops with a warning and can go in as a book.
    job = [j for j in db.list_jobs(20) if j["name"] == "Novel.azw3"][0]
    assert job["status"] == "action" and job["message"] == "textbook" and job["kind"] == "kindle_comic"
    r = client.post(f"/api/jobs/{job['id']}/book", headers={"X-CSRF": csrf})
    assert r.status_code == 200
    run_jobs()
    job = db.get_job(job["id"])
    assert job["status"] == "done" and db.get_item(job["items"][0])["format"] == "azw3"
    # 也可以坚持转漫画。/ Or convert it as a comic anyway.
    upload(client, csrf, {"Novel.azw3": b"AZW3" * 100}, kindle_comic=True)
    job = [j for j in db.list_jobs(20) if j["name"] == "Novel.azw3" and j["status"] == "action"][0]
    client.post(f"/api/jobs/{job['id']}/comic", headers={"X-CSRF": csrf})
    run_jobs()
    item = db.get_item(db.get_job(job["id"])["items"][0])
    assert item["kind"] == "comic" and item["pages"] == 1
    # 不勾就照旧当小说。/ Unticked, it stays a book.
    upload(client, csrf, {"Other.mobi": b"MOBI" * 100})
    assert [j for j in db.list_jobs(20) if j["name"] == "Other.mobi"][0]["kind"] == "book"


@pytest.mark.skipif(not calibre.available(), reason="calibre not installed")
def test_kindle_comic_real(client, tmp_path):
    # 真的 Calibre：图片 EPUB → AZW3 → 漫画 CBZ。/ Real Calibre: image EPUB -> AZW3 -> comic CBZ.
    azw3 = tmp_path / "Real Manga 05.azw3"
    calibre.convert(_image_epub(tmp_path / "real.epub", 5), azw3)
    client.post("/login", data={"password": "secret1"})
    csrf = csrf_of(client.get("/upload").text)
    upload(client, csrf, {azw3.name: azw3.read_bytes()}, kindle_comic=True)
    rows, _ = db.query_items(kind="comic", series="Real Manga", order="series")
    assert rows and rows[0]["number"] == 5 and rows[0]["pages"] == 5
