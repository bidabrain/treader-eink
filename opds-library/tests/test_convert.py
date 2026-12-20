# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：转换模块的单元测试：TXT 编码和分章、EPUB 生成和压图、漫画页处理和 CBZ、文件名猜系列话数、PDF 判断。
# English: Unit tests for the converters: TXT encodings and chapters, EPUB building and image shrinking, comic pages
# and CBZ, series and episode guesses from names, PDF classification.
import io
import zipfile

import numpy as np
from PIL import Image

from app import config
from app.convert import comic, epub, pdfbook, txt

SAMPLE = "第一章 开始\n　　天色渐渐暗了下来。\n\n\n\n第二章 夜\n　　风很大。\nChapter 3\nIt rained.\n"


def test_decode_encodings():
    trad = "第一章 開始\n　　天色漸漸暗了下來。\n第二章 夜\n　　風很大。\nChapter 3\n"
    for enc in ("gb18030", "big5", "utf-8", "utf-16"):
        src = trad if enc == "big5" else SAMPLE
        text, got = txt.decode(src.encode(enc))
        assert text == src, enc
    text, got = txt.decode(b"\xef\xbb\xbf" + SAMPLE.encode())
    assert text.startswith("第一章") and got == "utf-8-sig"


def test_decode_gbk_long():
    body = ("第%d章 标题\n" % 1) + "这是一段用来测试编码识别的中文小说正文，里面有很多常见的汉字。\n" * 200
    text, enc = txt.decode(body.encode("gbk"))
    assert enc == "gb18030" and text == body


def test_normalize_and_chapters():
    norm = txt.normalize("﻿" + SAMPLE.replace("\n", "\r\n"))
    assert "\r" not in norm and "\n\n\n" not in norm
    chapters = txt.split_chapters(norm, txt.compile_rules(), "书")
    assert [c[0] for c in chapters] == ["第一章 开始", "第二章 夜", "Chapter 3"]
    assert chapters[0][1] == ["天色渐渐暗了下来。"]


def test_custom_rule_and_fallback():
    text = "卷一 起\n内容\n卷二 承\n内容二\n"
    assert len(txt.split_chapters(text, txt.compile_rules(), "x")) == 1
    assert [c[0] for c in txt.split_chapters(text, txt.compile_rules("^卷[一二三]"), "x")] == ["卷一 起", "卷二 承"]
    long = "\n".join(["句子" * 500] * 20)
    assert len(txt.split_chapters(long, txt.compile_rules(), "x")) >= 3


def test_guess_title_author():
    assert txt.guess_title_author("《三体》作者：刘慈欣") == ("三体", "刘慈欣")
    assert txt.guess_title_author("三体 - 刘慈欣") == ("三体", "刘慈欣")
    assert txt.guess_title_author("三体") == ("三体", "")


def test_epub_build_and_optimize(tmp_path, png):
    out = tmp_path / "b.epub"
    cover = epub.cover_jpeg(png("cover", color=True))
    epub.build(out, "书", "作者", [("第一章", ["一", "二"]), ("第二章", ["三"])], cover)
    with zipfile.ZipFile(out) as z:
        assert z.namelist()[0] == "mimetype" and z.getinfo("mimetype").compress_type == zipfile.ZIP_STORED
        opf = z.read("OEBPS/content.opf").decode()
        assert "<dc:title>书</dc:title>" in opf and "cover-image" in opf
        assert Image.open(io.BytesIO(z.read("OEBPS/images/cover.jpg"))).mode == "L"
        # 往里塞一张很大的彩色图，再优化。/ Add a large color image, then optimize.
    big = Image.new("RGB", (3000, 4000), (200, 50, 50))
    buf = io.BytesIO()
    big.save(buf, "JPEG", quality=95)
    with zipfile.ZipFile(out, "a") as z:
        z.writestr("OEBPS/images/big.jpg", buf.getvalue())
    opt = tmp_path / "o.epub"
    changed, before, after = epub.optimize_images(out, opt, config.BOOK_DEFAULTS)
    assert changed >= 1 and after < before
    with zipfile.ZipFile(opt) as z:
        assert z.namelist()[0] == "mimetype"
        im = Image.open(io.BytesIO(z.read("OEBPS/images/big.jpg")))
        assert im.mode == "L" and im.width <= 684 and im.height <= 1216


def test_render_page_levels(png):
    opt = dict(config.COMIC_DEFAULTS)
    data = comic.render_page(comic.open_gray(png("p", color=True)), opt)
    im = Image.open(io.BytesIO(data))
    assert im.mode == "L" and im.width <= 684 and im.height <= 1216
    assert max(im.size[0] / 684, im.size[1] / 1216) > 0.98   # 放大到屏幕 / Fitted to the screen
    opt.update(format="png")
    vals = np.unique(np.asarray(Image.open(io.BytesIO(comic.render_page(comic.open_gray(png("p")), opt)))))
    assert len(vals) <= 16


def test_split_spread(png):
    im = comic.open_gray(png("wide", wide=True))
    assert len(comic.split_spread(im, {"spread": "rtl"})) == 2
    assert len(comic.split_spread(im, {"spread": "none"})) == 1


def test_build_cbz_from_zip(tmp_path, png):
    src = tmp_path / "海贼王 第12话.zip"
    with zipfile.ZipFile(src, "w") as z:
        for i in (10, 2, 1):
            z.writestr(f"x/{i}.png", png(str(i)))
        z.writestr("../evil.png", png("e"))
    files = comic.extract_archive(src, tmp_path / "x")
    assert len(files) == 4
    tasks = [("file", f, None) for f in files]
    dst = tmp_path / "out.cbz"
    n, first = comic.build_cbz(tasks, dst, dict(config.COMIC_DEFAULTS), {"series": "海贼王", "number": 12, "title": "t"})
    assert n == 4 and first
    with zipfile.ZipFile(dst) as z:
        names = z.namelist()
        assert names[:4] == ["001.jpg", "002.jpg", "003.jpg", "004.jpg"]
        assert "<Number>12</Number>" in z.read("ComicInfo.xml").decode()
    assert not (tmp_path / "evil.png").exists()


def test_parse_name():
    assert comic.parse_name("海贼王 第12话") == ("海贼王", 12.0)
    assert comic.parse_name("One Piece v03") == ("One Piece", 3.0)
    assert comic.parse_name("Berserk Ch. 7") == ("Berserk", 7.0)
    assert comic.parse_name("[汉化组] 进击的巨人 05") == ("进击的巨人", 5.0)
    assert comic.parse_name("单行本") == ("单行本", None)


def test_number_from():
    items = [{"label": None, "start": 1}, {"label": 6, "start": 30}, {"label": 7, "start": 60}]
    assert [n for n, _, _ in comic.number_from(items, 0)] == [5.0, 6.0, 7.0]
    items = [{"label": None, "start": 1}, {"label": None, "start": 20}]
    assert [n for n, _, _ in comic.number_from(items, 8)] == [9.0, 10.0]


def _pdf(path, text=True, pages=4):
    import pymupdf
    doc = pymupdf.open()
    for i in range(pages):
        p = doc.new_page(width=420, height=595)
        if text:
            p.insert_text((50, 60), f"Chapter {i + 1}", fontsize=14)
            y = 100
            for k in range(20):
                p.insert_text((50, y), f"This is line {k} of page {i + 1}, a long sentence with words.", fontsize=10)
                y += 18
            p.insert_text((200, 570), str(i + 1), fontsize=9)
        else:
            img = Image.new("L", (840, 1190), 255)
            buf = io.BytesIO()
            img.save(buf, "PNG")
            p.insert_image(p.rect, stream=buf.getvalue())
    doc.save(path)


def test_pdf_classify_and_extract(tmp_path):
    a, b = tmp_path / "a.pdf", tmp_path / "b.pdf"
    _pdf(a, True)
    _pdf(b, False)
    assert pdfbook.classify(a)["text"] is True
    assert pdfbook.classify(b)["text"] is False
    chapters, meta = pdfbook.extract(a, txt.compile_rules())
    assert [c[0] for c in chapters] == ["Chapter 1", "Chapter 2", "Chapter 3", "Chapter 4"]
    joined = " ".join(p for _, ps in chapters for p in ps)
    assert "line 3 of page 2" in joined
    assert not any(p.strip() == "2" for _, ps in chapters for p in ps)   # 页码去掉 / Page numbers dropped
