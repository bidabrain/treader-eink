#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
"""中文：EPUB 目录测试：自带目录没用时从正文认章节，一个文件里有好几章的目录按锚点跳转。
给参数时改为打印这些 EPUB 的目录。
English: EPUB contents test: recognising chapters from the text when the book's own table is useless, and anchors for
several chapters in one file. With arguments, print the contents of those EPUBs instead.
"""
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
WORDS = ('ONE TWO THREE FOUR FIVE SIX SEVEN EIGHT NINE TEN ELEVEN TWELVE THIRTEEN FOURTEEN FIFTEEN SIXTEEN SEVENTEEN '
         'EIGHTEEN NINETEEN TWENTY TWENTY-ONE TWENTY-TWO').split()
BODY = '<p>The train went on through the night and nobody spoke for a long while.</p>\n'
CSS = '.b{font-weight:bold}.c{text-align:center}'


def make(path, bodies, points=(('Start', 'c0.xhtml'),)):
    n = len(bodies)
    items = ''.join(f'<item id="c{i}" href="c{i}.xhtml" media-type="application/xhtml+xml"/>' for i in range(n))
    items += '<item id="ncx" href="toc.ncx" media-type="application/x-dtbncx+xml"/>'
    nav = ''.join(f'<navPoint><navLabel><text>{t}</text></navLabel><content src="{h}"/></navPoint>' for t, h in points)
    files = {
        'META-INF/container.xml': '<container><rootfiles><rootfile full-path="content.opf" '
                                  'media-type="application/oebps-package+xml"/></rootfiles></container>',
        'content.opf': f'<package><manifest>{items}</manifest><spine toc="ncx">'
                       + ''.join(f'<itemref idref="c{i}"/>' for i in range(n)) + '</spine></package>',
        'toc.ncx': f'<ncx><navMap>{nav}</navMap></ncx>', 's.css': CSS}
    for i, body in enumerate(bodies):
        files[f'c{i}.xhtml'] = f'<html><head><link rel="stylesheet" href="s.css"/></head><body>{body}</body></html>'
    with zipfile.ZipFile(path, 'w', zipfile.ZIP_DEFLATED) as z:
        for name, text in files.items():
            z.writestr(name, text)


def cut(text, n):
    """按段落平均切成 n 个文件，不管章节。/ Cut at paragraph ends into n files regardless of chapters."""
    paras = text.splitlines(True)
    size = len(paras) // n + 1
    return [''.join(paras[i:i + size]) for i in range(0, len(paras), size)]


def main():
    with tempfile.TemporaryDirectory(prefix='book-toc-') as temp:
        work = Path(temp)
        exe = work / 'test'
        sources = ['tools/book_toc_host_test.c', 'main/book/book_source.c', 'main/book/book_txt.c', 'main/book/txt_index.c', 'main/book/book_epub.c', 'main/book/toc_detect.c',
                   'main/book/book_mobi.c', 'main/book/text_enc.c', 'main/book/gbk.c', 'main/book/zip_reader.c',
                   'main/book/html_text.c', 'main/book/html_css.c', 'main/book/book_image.c',
                   'tools/book_epub_stubs/book_jpegdec_host.c', 'main/book/vendor/tjpgd.c',
                   'components/tr_i18n/tr_i18n.c', 'components/tr_i18n/tr_i18n_table.c']
        subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-g', '-fsanitize=address,undefined',
                        '-Itools/book_epub_stubs', '-Itools/zip_host_stubs', '-Imain/book', '-Icomponents/tr_i18n/include',
                        *sources, '-lz', '-o', str(exe)], cwd=ROOT, check=True)

        def toc(path, scan=True):
            cache = work / ('cache-' + path.stem)
            cache.mkdir()
            out = subprocess.run([str(exe), str(path), str(cache), str(int(scan))], check=True, stdout=subprocess.PIPE).stdout
            return [line.split('\t') for line in out.decode().splitlines()]

        if len(sys.argv) > 1:
            for name in sys.argv[1:]:
                for row in toc(Path(name)):
                    print(row[0], row[1], '|', row[3][:60])
            return

        def book(name, bodies, scan=True, **kw):
            path = work / (name + '.epub')
            make(path, bodies, **kw)
            return toc(path, scan)

        # 粗体的 ONE、TWO…，页码单独成段，文件从章节中间切开。/ Bold ONE, TWO…, page numbers as paragraphs, files cut
        # mid-chapter.
        page = 1
        text = '<p>Title page</p>\n'
        for w in WORDS:
            text += f'<p><b class="b">{w} </b></p>\n'
            for _ in range(6):
                page += 1
                text += BODY * 25 + f'<p>{page}</p>\n'
        rows = book('words', cut(text, 4))
        assert [r[1] for r in rows[1:]] == WORDS, rows
        assert all(r[3].strip() == r[1] for r in rows[1:]), rows
        # 章节另起一页，除非本来就在文件开头。/ Chapters start a page unless they already open a file.
        assert all(r[2] == '1' for i, r in enumerate(rows) if i and r[0] == rows[i - 1][0]), rows
        # 居中的页码也不能当章节。/ Centered page numbers are not chapters either.
        rows = book('pages', cut(''.join(BODY * 25 + f'<p class="c">{i}</p>\n' for i in range(1, 90)), 3))
        assert len(rows) == 3, rows
        # 居中的数字，隔得够远就是章节。/ Centered numbers far enough apart are chapters.
        rows = book('digits', cut(''.join(f'<p class="c">{i}</p>\n' + BODY * 150 for i in range(1, 13)), 2))
        assert [r[1] for r in rows] == [str(i) for i in range(1, 13)], rows
        # 中文：正文前印了一份目录，有序章和分卷，正文里提到章节的句子不算。/ Chinese: a printed contents page,
        # a prologue and volumes; sentences mentioning chapters do not count.
        han = '一 二 三 四 五 六 七 八 九 十 十一 十二'.split()
        names = [f'第{h}章 夜雨{h}' for h in han]
        zh = '<p>目录</p>\n' + ''.join(f'<p>{n}</p>\n' for n in names)
        zh += '<p>序章</p>\n' + '<p>雨一直下到天亮，谁也没有说话。</p>\n' * 60
        for i, n in enumerate(names):
            if i % 6 == 0:
                zh += f'<p>第{han[i // 6]}卷 风起</p>\n'
            zh += f'<p>{n}</p>\n<p>第三章里提到的那封信，他还留着。</p>\n' + '<p>雨一直下到天亮，谁也没有说话。</p>\n' * 200
        rows = book('chinese', cut(zh, 3))
        assert [r[1] for r in rows[1:]] == ['序章', '第一卷 风起', *names[:6], '第二卷 风起', *names[6:]], rows
        # 韩文。/ Korean.
        ko = ''.join(f'<p>제{i}장 밤비</p>\n<p>3장의 편지를 아직 가지고 있었다.</p>\n' + '<p>비는 새벽까지 내렸다.</p>\n' * 500 for i in range(1, 9))
        rows = book('korean', [ko])
        assert [r[1] for r in rows] == [f'제{i}장 밤비' for i in range(1, 9)], rows
        # 标题标签：章号和章名分成两个标题时并成一条，小节不进目录。/ Headings: number and name in two headings make one
        # entry; subsections stay out.
        hs = '<h1>The Night Train</h1>\n'
        for i in range(1, 11):
            hs += f'<h2>Chapter {i}</h2>\n<h3>Station {i}</h3>\n' + (BODY * 60 + '<h4>Note</h4>\n') * 3
        rows = book('headings', cut(hs, 3))
        assert [r[1] for r in rows] == ['The Night Train', *[f'Chapter {i} Station {i}' for i in range(1, 11)]], rows
        # 什么都认不出时照旧一个文件一条。/ Nothing recognisable: one entry per file as before.
        rows = book('plain', cut(BODY * 2000, 3))
        assert [r[0] for r in rows] == ['0', '1', '2'], rows
        # 自带目录一个文件好几章：不扫正文，按锚点落到段首；没提到的文件留默认名。/ The book's table with several
        # chapters per file: no scan, anchors land on their paragraph; unnamed files keep the default name.
        multi = ''.join(f'<div id="a{i}"><p>Head {i}</p></div>\n' + BODY * 100 for i in range(1, 5))
        inline = f'<p><a name="x%y"></a>First</p>\n{BODY * 100}<p>Second <span id="z">inline</span></p>\n{BODY}'
        rows = book('anchors', [multi, inline, BODY], scan=False,
                    points=[*[(f'Head {i}', f'c0.xhtml#a{i}') for i in range(1, 5)], ('First', 'c1.xhtml#x%25y'), ('Second', 'c1.xhtml#z')])
        assert [r[1] for r in rows[:6]] == ['Head 1', 'Head 2', 'Head 3', 'Head 4', 'First', 'Second'] and len(rows) == 7, rows
        assert [r[3] for r in rows[:6]] == ['Head 1', 'Head 2', 'Head 3', 'Head 4', 'First', 'Second inline'], rows
        # 每个文件一条、带锚点：和以前一样。/ One anchored entry per file: as before.
        rows = book('single', [BODY * 800] * 3, scan=False, points=[(f'S{i}', f'c{i}.xhtml#k') for i in range(3)])
        assert [r[1] for r in rows] == ['S0', 'S1', 'S2'], rows
        # 超大文件切开以后，锚点在哪一份要找对。/ In a split oversized file each anchor is found in the right part.
        big = ''.join(f'<h2 id="b{i}">Big {i}</h2>\n' + BODY * 1500 for i in range(1, 13))
        rows = book('split', [big], scan=False, points=[(f'Big {i}', f'c0.xhtml#b{i}') for i in range(1, 13)])
        named = [r for r in rows if r[1].startswith('Big')]
        assert [r[3] for r in named] == [f'Big {i}' for i in range(1, 13)] and named[-1][0] != '0', rows
        print('book toc: words, page numbers, digits, Chinese, Korean, headings, plain, anchors and split passed')


if __name__ == '__main__':
    main()
