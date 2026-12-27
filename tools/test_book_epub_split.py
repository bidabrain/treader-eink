#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
"""中文：超大章节切分测试：生成正文塞在一章里的 EPUB（压缩、不压缩、没有段落标签三种），交给 book_epub_split_host_test 检查。
English: Oversized chapter split test: build EPUBs with the text in one chapter (deflated, stored, and without
paragraph tags) and let book_epub_split_host_test check them.
"""
from pathlib import Path
import subprocess
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
BIG_TITLE = '一章装下全书'


def make_book(path, paras, flat, method):
    container = ('<container><rootfiles><rootfile full-path="OEBPS/content.opf" '
                 'media-type="application/oebps-package+xml"/></rootfiles></container>')
    items = ''.join(f'<item id="c{i}" href="text/c{i}.xhtml" media-type="application/xhtml+xml"/>' for i in range(3))
    items += '<item id="ncx" href="toc.ncx" media-type="application/x-dtbncx+xml"/>'
    spine = ''.join(f'<itemref idref="c{i}"/>' for i in range(3))
    opf = f'<package><manifest>{items}</manifest><spine toc="ncx">{spine}</spine></package>'
    points = ''.join(f'<navPoint><navLabel><text>{t}</text></navLabel><content src="text/c{i}.xhtml"/></navPoint>'
                     for i, t in enumerate(['Start', BIG_TITLE, 'End']))
    ncx = f'<ncx><navMap>{points}</navMap></ncx>'
    head = ('<?xml version="1.0" encoding="utf-8"?><html xmlns="http://www.w3.org/1999/xhtml"><head><title>x</title>'
            '</head>\n<body class="b">\n<div class="w">\n')
    if flat:
        body = ''.join(f'P{i:06d} 这是没有段落标签的正文，只用换行分开。<br/>\n' for i in range(paras))
    else:
        body = ''.join(f'<p>P{i:06d} 这是一段正文，用来把这一章凑得很长很长。</p>\n' for i in range(paras))
    files = {
        'META-INF/container.xml': container, 'OEBPS/content.opf': opf, 'OEBPS/toc.ncx': ncx,
        'OEBPS/text/c0.xhtml': '<html><body><h1>Start</h1><p>开头</p></body></html>',
        'OEBPS/text/c1.xhtml': head + body + '</div>\n</body></html>\n',
        'OEBPS/text/c2.xhtml': '<html><body><h1>End</h1><p>结尾</p></body></html>',
    }
    assert len(files['OEBPS/text/c1.xhtml'].encode()) > 640 * 1024
    with zipfile.ZipFile(path, 'w', compression=method) as archive:
        archive.writestr('mimetype', 'application/epub+zip')
        for name, content in files.items():
            archive.writestr(name, content)


def main():
    with tempfile.TemporaryDirectory(prefix='book-epub-split-') as temp:
        work = Path(temp)
        exe = work / 'test'
        sources = ['tools/book_epub_split_host_test.c', 'main/book/book_epub.c', 'main/book/toc_detect.c', 'main/book/text_enc.c', 'main/book/gbk.c',
                   'main/book/zip_reader.c', 'main/book/html_text.c', 'main/book/html_css.c', 'main/book/book_image.c',
                   'tools/book_epub_stubs/book_jpegdec_host.c', 'main/book/vendor/tjpgd.c',
                   'components/tr_i18n/tr_i18n.c', 'components/tr_i18n/tr_i18n_table.c']
        subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-g', '-fsanitize=address,undefined',
                        '-Itools/book_epub_stubs', '-Itools/zip_host_stubs', '-Imain/book', '-Icomponents/tr_i18n/include',
                        *sources, '-lz', '-o', str(exe)], cwd=ROOT, check=True)
        # 章数范围：超大章节切成很多份；700 多 KB 的切成两份；700 KB 没有段落结尾的只有一份，整章读。
        # Chapter count bounds: a huge chapter makes many parts; one of 700-odd KB makes two; 700 KB without a
        # paragraph end makes a single part and is read whole.
        for name, paras, flat, method, lo, hi in [('deflate', 48000, False, zipfile.ZIP_DEFLATED, 8, 100),
                                                  ('stored', 48000, False, zipfile.ZIP_STORED, 8, 100),
                                                  ('flat', 52000, True, zipfile.ZIP_DEFLATED, 6, 100),
                                                  ('medium', 11000, False, zipfile.ZIP_DEFLATED, 4, 4),
                                                  ('single', 10000, True, zipfile.ZIP_DEFLATED, 3, 3)]:
            book = work / f'{name}.epub'
            make_book(book, paras, flat, method)
            cache = work / f'cache-{name}'
            cache.mkdir()
            subprocess.run([str(exe), str(book), str(cache), str(paras), BIG_TITLE, str(lo), str(hi)], check=True)


if __name__ == '__main__':
    main()
