# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
# 中文：OPDS 书库宣传片的素材。make 生成一套演示书库（公版书名的 EPUB 和自己画的漫画 CBZ，漫画和固件演示页同名同画风），
# load 把它们传进一个正在跑的面板（桌面模式，用 data/desktop.json 里的令牌登录），等转换完。
# English: Material for the OPDS library promo. make builds a demo library (EPUBs with public-domain titles and
# comics drawn here, named and drawn like the firmware demo pages); load uploads them into a running panel (desktop
# mode, signing in with the token from data/desktop.json) and waits for the conversions.
#
#   python tools/promo/opds_demo.py make build/promo-opds/src
#   python tools/promo/opds_demo.py load build/promo-opds/src <panel data dir>
#   python tools/promo/opds_demo.py extra build/promo-opds/extra   （片中现场上传的文件和新封面 / files uploaded on screen and the new cover）
import io
import json
import math
import os
import random
import re
import sys
import time
import urllib.parse
import urllib.request
import http.cookiejar
import zipfile
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont, ImageOps

ROOT = Path(__file__).resolve().parents[2]
FONT = "C:/Windows/Fonts/msyhbd.ttc" if os.name == "nt" else "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc"
SERIF = "C:/Windows/Fonts/simsun.ttc" if os.name == "nt" else FONT

# 书：公版作品。/ Books: public-domain works.
BOOKS = [
    ("红楼梦", "曹雪芹", (176, 52, 48)), ("西游记", "吴承恩", (214, 140, 42)), ("三国演义", "罗贯中", (44, 84, 140)),
    ("水浒传", "施耐庵", (52, 108, 84)), ("呐喊", "鲁迅", (32, 32, 36)), ("聊斋志异", "蒲松龄", (98, 70, 128)),
    ("A Tale of Two Cities", "Charles Dickens", (120, 40, 40)), ("Pride and Prejudice", "Jane Austen", (190, 120, 140)),
    ("The Adventures of Sherlock Holmes", "Arthur Conan Doyle", (40, 60, 70)), ("Moby-Dick", "Herman Melville", (30, 90, 130)),
    ("Frankenstein", "Mary Shelley", (70, 90, 60)), ("Dracula", "Bram Stoker", (90, 20, 30)),
]
# 简介，自己写的一两句。/ Blurbs, a line or two of our own.
BLURB = {
    "红楼梦": "贾府由盛而衰，宝玉、黛玉、宝钗之间的爱情与命运，写尽一个大家族的日常与人情。",
    "西游记": "唐僧师徒四人西行取经，一路降妖除魔，历经八十一难。",
    "三国演义": "东汉末年群雄并起，魏、蜀、吴三分天下的故事。",
    "水浒传": "一百单八位好汉聚义梁山泊的故事。",
    "呐喊": "鲁迅的第一部小说集，收《狂人日记》《孔乙己》《阿Q正传》等。",
    "聊斋志异": "近五百篇短篇志怪故事，写狐鬼花妖，也写人间世情。",
    "A Tale of Two Cities": "London and Paris before and during the French Revolution.",
    "Pride and Prejudice": "Elizabeth Bennet and Mr Darcy, and the manners of the English gentry.",
    "儒林外史": "清代读书人在科举与功名里的众生相。",
    "The Time Machine": "A Victorian inventor travels to the year 802,701.",
}
# 片中现场上传的几本，和换封面用的新封面。/ The files uploaded on screen in the film, and the replacement cover.
EXTRA_BOOKS = [("儒林外史", "吴敬梓", (150, 110, 60)), ("The Time Machine", "H. G. Wells", (60, 70, 110))]
# 漫画：和 tools/page_render/harness_demo_comic.c 一样的系列。/ Comics: the series of harness_demo_comic.c.
EPISODES = ["初夏", "转学生", "防波堤", "旧相机", "雨天的约定", "夜市", "灯塔下", "潮声"]
COMICS = [("海边的少年", 8), ("星辰旅馆", 0), ("山间食堂", 3), ("纸飞机日记", 0), ("猫咪侦探社", 3), ("雪国列车员", 0)]


def font(size, path=FONT):
    return ImageFont.truetype(path, size)


def wrap(draw, text, f, width):
    # 按宽度折行（中文逐字，英文按词）。/ Wrap to a width (per character for Chinese, per word for English).
    words = text.split(" ") if " " in text else list(text)
    sep = " " if " " in text else ""
    lines, cur = [], ""
    for w in words:
        t = (cur + sep + w) if cur else w
        if draw.textlength(t, font=f) <= width:
            cur = t
        else:
            lines.append(cur); cur = w
    return lines + [cur]


def book_cover(title, author, color):
    W, H = 600, 900
    im = Image.new("RGB", (W, H), color)
    d = ImageDraw.Draw(im)
    light = tuple(min(255, c + 70) for c in color)
    # 折纸角：右上一个浅色三角，压一道折痕。/ A folded corner: a light triangle top right with a crease.
    d.polygon([(W, 0), (W - 260, 0), (W, 260)], fill=light)
    d.line([(W - 260, 0), (W, 260)], fill=(255, 255, 255), width=3)
    d.rectangle([28, 28, W - 28, H - 28], outline=(255, 255, 255), width=2)
    cjk = not title.isascii()
    if cjk:
        f = font(118, SERIF)
        y = 120
        for ch in title:
            d.text((90, y), ch, font=f, fill=(255, 255, 255)); y += 132
        d.text((90 + 4, H - 150), author, font=font(36, SERIF), fill=(255, 255, 255))
    else:
        f = font(76, SERIF)
        y = 300
        for line in wrap(d, title, f, W - 140):
            d.text((70, y), line, font=f, fill=(255, 255, 255)); y += 92
        d.text((70, H - 150), author, font=font(34, SERIF), fill=(255, 255, 255))
    d.text((70, H - 90), "TREADER  OPDS", font=font(18), fill=light)
    return im


def epub(path, title, author, cover):
    buf = io.BytesIO(); cover.save(buf, "JPEG", quality=88)
    lang = "zh" if not title.isascii() else "en"
    opf = f"""<?xml version="1.0" encoding="utf-8"?>
<package xmlns="http://www.idpf.org/2007/opf" version="3.0" unique-identifier="id"><metadata xmlns:dc="http://purl.org/dc/elements/1.1/">
<dc:identifier id="id">urn:treader-demo:{abs(hash(title))}</dc:identifier><dc:title>{title}</dc:title><dc:creator>{author}</dc:creator>
<dc:language>{lang}</dc:language><dc:description>{BLURB.get(title, "")}</dc:description><meta property="dcterms:modified">2026-01-01T00:00:00Z</meta><meta name="cover" content="cover"/></metadata>
<manifest><item id="cover" href="cover.jpg" media-type="image/jpeg" properties="cover-image"/>
<item id="nav" href="nav.xhtml" media-type="application/xhtml+xml" properties="nav"/>
<item id="c1" href="c1.xhtml" media-type="application/xhtml+xml"/></manifest><spine><itemref idref="c1"/></spine></package>"""
    page = lambda body: f'<?xml version="1.0" encoding="utf-8"?><html xmlns="http://www.w3.org/1999/xhtml" xmlns:epub="http://www.idpf.org/2007/ops"><head><title>{title}</title></head><body>{body}</body></html>'
    with zipfile.ZipFile(path, "w") as z:
        z.writestr("mimetype", "application/epub+zip", compress_type=zipfile.ZIP_STORED)
        z.writestr("META-INF/container.xml", '<?xml version="1.0"?><container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container"><rootfiles><rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/></rootfiles></container>')
        z.writestr("OEBPS/content.opf", opf)
        z.writestr("OEBPS/cover.jpg", buf.getvalue())
        z.writestr("OEBPS/nav.xhtml", page('<nav epub:type="toc"><ol><li><a href="c1.xhtml">1</a></li></ol></nav>'))
        z.writestr("OEBPS/c1.xhtml", page(f"<h1>{title}</h1><p>{author}</p><p>Demo copy. / 演示用样书。</p>"))


# ---- 漫画画法，照 harness_demo_comic.c / Comic drawing after harness_demo_comic.c ----
def vgrad(d, box, a, b):
    x0, y0, x1, y1 = box
    for y in range(y0, y1):
        v = round(a + (b - a) * (y - y0) / max(1, y1 - y0 - 1))
        v = v // 24 * 24 + 12   # 一档档的色带，像网点纸 / Banded, like screentone
        d.line([(x0, y), (x1 - 1, y)], fill=v)


def tone(d, box, step, r, v):
    x0, y0, x1, y1 = box
    for y in range(y0 + step // 2, y1, step):
        for x in range(x0 + step // 2 + (y // step % 2) * step // 2, x1, step):
            d.ellipse([x - r, y - r, x + r, y + r], fill=v)


def figure(d, x, y, h, v):
    hr = h * 0.13
    d.ellipse([x - hr, y - h, x + hr, y - h + 2 * hr], fill=v)
    d.polygon([(x, y - h + hr * 1.4), (x - h * 0.2, y), (x + h * 0.2, y)], fill=v)


def comic_cover(name, i, W=600, H=860):
    im = Image.new("L", (W, H), 255); d = ImageDraw.Draw(im)
    top, bottom = 70 + (i * 47) % 120, 200 + (i * 13) % 50
    vgrad(d, (0, 0, W, H), bottom if i % 2 else top, top if i % 2 else bottom)
    cx, cy, r = W * (30 + (i * 23) % 40) / 100, H * 0.38, W * 0.22
    d.ellipse([cx - r, cy - r, cx + r, cy + r], fill=60 if i % 2 else 248)
    if i % 3 == 0:
        d.rectangle([0, H * 0.7, W, H], fill=200); tone(d, (0, int(H * 0.7), W, H), W // 15 + 3, W // 60 + 1, 90)
    else:
        d.rectangle([0, H * 0.74, W, H], fill=50 + (i * 31) % 60)
    figure(d, W * (55 + (i * 17) % 25) / 100, H * 0.88, H * 0.46, 15)
    if i % 2 == 0:
        figure(d, W * 0.28, H * 0.9, H * 0.36, 40)
    d.rectangle([0, 40, W, 150], fill=32)
    f = font(64); tw = d.textlength(name, font=f)
    d.text(((W - tw) / 2, 52), name, font=f, fill=255)
    d.rectangle([0, 0, W - 1, H - 1], outline=0, width=3)
    return im


LINES = ["今天的浪，好像特别大。", "明天也来吗？", "嗯，约好了！", "你听，是潮声。", "等等我！", "这张照片……",
         "原来你也在这里。", "要下雨了。", "一起回去吧。", "灯塔亮了。", "谢谢你。", "再见啦！"]


def bubble(d, x, y, text, f):
    lines = wrap(d, text, f, 230)
    w = max(d.textlength(t, font=f) for t in lines) + 70
    h = len(lines) * 46 + 50
    d.polygon([(x + w * 0.45, y + h - 8), (x + w * 0.55, y + h - 8), (x + w * 0.35, y + h + 34)], fill=255, outline=0)
    d.ellipse([x, y, x + w, y + h], fill=255, outline=0, width=4)
    for k, t in enumerate(lines):
        d.text((x + (w - d.textlength(t, font=f)) / 2, y + 25 + k * 46), t, font=f, fill=0)


def comic_page(seed, W=1000, H=1440):
    rnd = random.Random(seed)
    im = Image.new("L", (W, H), 255); d = ImageDraw.Draw(im)
    f = font(36)
    rows = [(30, 470), (500, 980), (1010, 1410)]
    for ri, (y0, y1) in enumerate(rows):
        split = rnd.random() < 0.6 and ri != 2
        cols = [(30, 480), (510, 970)] if split else [(30, 970)]
        for X0, X1 in cols:
            # 每格单独画再贴上，线条不会越过画框。/ Each panel is drawn on its own and pasted, so nothing crosses the frame.
            pw, ph = X1 - X0, y1 - y0
            sub = Image.new("L", (pw, ph), 255); d = ImageDraw.Draw(sub)
            x0, y0p, x1, y1p = 0, 0, pw, ph
            kind = rnd.choice(["sea", "face", "lines", "sea"])
            if kind == "sea":
                vgrad(d, (x0, y0p, x1, y1p), 230, 150)
                sx, sr = rnd.randint(x0 + 80, x1 - 80), rnd.randint(50, 80)
                d.ellipse([sx - sr, 80 - sr, sx + sr, 80 + sr], fill=250)
                sea = int(ph * 0.62)
                vgrad(d, (x0, sea, x1, y1p), 120, 60)
                for k in range(6):
                    wx = rnd.randint(20, pw - 100); wy = rnd.randint(sea + 15, ph - 20)
                    d.line([(wx, wy), (wx + 70, wy)], fill=235, width=3)
                for k in range(rnd.randint(1, 2)):
                    figure(d, rnd.randint(90, pw - 90), ph - 10, ph * 0.6, 10)
            elif kind == "face":
                d.rectangle([0, 0, pw, ph], fill=235); tone(d, (0, 0, pw, ph), 22, 3, 200)
                cx, cy, r = pw / 2, ph * 0.7, ph * 0.3
                d.ellipse([cx - r, cy - r, cx + r, cy + r], fill=255, outline=0, width=4)
                d.pieslice([cx - r * 1.1, cy - r * 1.25, cx + r * 1.1, cy + r * 0.5], 180, 360, fill=20)
                for ex in (-0.32, 0.32):
                    d.ellipse([cx + ex * r - 14, cy + 4, cx + ex * r + 14, cy + 40], fill=0)
                d.line([(cx - 25, cy + r * 0.55), (cx + 25, cy + r * 0.55)], fill=0, width=4)
            else:
                cx, cy = pw / 2, ph / 2
                for k in range(90):
                    a = k / 90 * math.tau
                    d.line([(cx + math.cos(a) * 90, cy + math.sin(a) * 90), (cx + math.cos(a) * 900, cy + math.sin(a) * 900)], fill=0, width=2)
                d.ellipse([cx - 110, cy - 110, cx + 110, cy + 110], fill=255)
                figure(d, cx, ph - 20, ph * 0.7, 0)
            if rnd.random() < 0.75:
                bubble(d, rnd.randint(20, max(21, pw // 3)), 24, rnd.choice(LINES), f)
            im.paste(sub, (X0, y0))
            ImageDraw.Draw(im).rectangle([X0, y0, X1, y1], outline=0, width=5)
    return im


def cbz(path, pages):
    with zipfile.ZipFile(path, "w") as z:
        for k, im in enumerate(pages, 1):
            b = io.BytesIO(); im.save(b, "JPEG", quality=85); z.writestr(f"{k:03d}.jpg", b.getvalue())


def make(out: Path):
    (out / "books").mkdir(parents=True, exist_ok=True)
    for title, author, color in BOOKS:
        epub(out / "books" / f"{title}.epub", title, author, book_cover(title, author, color))
    # 海边的少年第 8 话第一页用固件演示页里那一张（tools/page_render 画出的）。/ Episode 8's first page of the seaside
    # series is the firmware demo page drawn by tools/page_render.
    demo = ROOT / "build/page-render-demo/demo_comic/reader_100.png"
    for i, (name, n) in enumerate(COMICS):
        d = out / "comics" / name; d.mkdir(parents=True, exist_ok=True)
        cover = comic_cover(name, i).resize((1000, 1433))
        if n == 0:
            cbz(d / f"{name}.cbz", [cover] + [comic_page(i * 100 + k) for k in range(5)])
            continue
        for e in range(1, n + 1):
            pages = [comic_page(i * 1000 + e * 10 + k) for k in range(5)]
            if name == "海边的少年" and e == 8 and demo.exists():
                pages[0] = Image.open(demo).convert("L").crop((0, 0, 684, 1150)).resize((1000, 1681))
            ep = f"第{e}话 {EPISODES[e - 1]}" if name == "海边的少年" else f"第{e}话"
            cbz(d / f"{ep}.cbz", ([cover] if e == 1 else []) + pages)
    print("made", out)


def extra(out: Path):
    out.mkdir(parents=True, exist_ok=True)
    for title, author, color in EXTRA_BOOKS:
        epub(out / f"{title}.epub", title, author, book_cover(title, author, color))
    i = [n for n, _ in COMICS].index("猫咪侦探社")
    cbz(out / "猫咪侦探社 第4话.cbz", [comic_page(i * 1000 + 40 + k) for k in range(5)])
    cover = out / "cover"; cover.mkdir(exist_ok=True)
    # 浅底深字，和原来的深色封面一眼能分开。/ Dark on light, plainly different from the dark original.
    ImageOps.invert(book_cover("红楼梦", "曹雪芹", (40, 40, 44))).save(cover / "红楼梦-新封面.jpg", quality=90)
    print("made", out)


# ---- 传进面板 / Load into a panel ----
def load(src: Path, data: Path):
    st = json.loads((data / "desktop.json").read_text())
    base = f"http://127.0.0.1:{st['port']}"
    op = urllib.request.build_opener(urllib.request.HTTPCookieProcessor(http.cookiejar.CookieJar()))
    page = op.open(f"{base}/desktop/login?token={st['token']}").read().decode()
    csrf = re.search(r'data-csrf="([0-9a-f]+)"', page).group(1)

    def post(url, data, ctype):
        return json.loads(op.open(urllib.request.Request(base + url, data=data, method="POST",
                                                         headers={"X-CSRF": csrf, "Content-Type": ctype})).read())

    def upload(files, opts):
        uid = os.urandom(10).hex()
        for f in files:
            post(f"/api/upload/{uid}?path={urllib.parse.quote(f.name)}&offset=0", f.read_bytes(), "application/octet-stream")
        print(post(f"/api/upload/{uid}/done", json.dumps(opts).encode(), "application/json"))

    upload(sorted((src / "books").glob("*.epub")), {})
    for d in sorted((src / "comics").iterdir()):
        files = sorted(d.glob("*.cbz"), key=lambda p: int(re.search(r"\d+", p.stem).group()) if re.search(r"\d+", p.stem) else 0)
        upload(files, {"series": d.name})
    for _ in range(300):
        jobs = json.loads(op.open(base + "/api/jobs").read())["jobs"]
        if all(j["status"] not in ("queued", "running") for j in jobs):
            break
        time.sleep(1)
    print([(j["name"], j["status"], j["message"]) for j in jobs if j["status"] != "done"] or "all done")


if __name__ == "__main__":
    if sys.argv[1] == "make":
        make(Path(sys.argv[2]))
    elif sys.argv[1] == "extra":
        extra(Path(sys.argv[2]))
    else:
        load(Path(sys.argv[2]), Path(sys.argv[3]))
