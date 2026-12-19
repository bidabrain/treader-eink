#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
"""做内置韩文字体 main/assets/builtin_ko.ttf：从源样圆体（Resource Han Rounded SC Medium，SIL OFL 1.1）里只留韩文。

留下：KS X 1001 的 2350 个韩文音节、韩文兼容字母（U+3130–318F，输入法组字时显示）、韩文字母（U+1100–11FF），再加上
i18n/ui.tsv 里出现的所有韩文字（界面文字一个不缺）。主字体（寒蝉端黑体）没有韩文，ttf_font 在主字体缺字时用它。
去掉排版表和 hinting（stb_truetype 不用）。

Build the built-in Korean font main/assets/builtin_ko.ttf: keep only Hangul from Resource Han Rounded SC Medium
(SIL OFL 1.1). Kept: the 2350 KS X 1001 Hangul syllables, Hangul compatibility jamo (U+3130-318F, shown while the input
method composes), Hangul jamo (U+1100-11FF), plus every Hangul character in i18n/ui.tsv (no UI text is left out). The
main font (Chill Duan Hei) has no Hangul; ttf_font falls back to this one when the main font lacks a glyph. Layout
tables and hinting are dropped (stb_truetype does not use them).

  python tools/gen_ko_font.py <ResourceHanRoundedSC-Medium.ttf 或 TreaderOS 的 builtin.ttf / or TreaderOS builtin.ttf>
"""
from __future__ import annotations

import sys
from pathlib import Path

from fontTools import subset
from fontTools.ttLib import TTFont

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "main" / "assets" / "builtin_ko.ttf"
TSV = ROOT / "i18n" / "ui.tsv"


def ksx1001_hangul() -> set[int]:
    out = set()
    for b1 in range(0xB0, 0xC9):
        for b2 in range(0xA1, 0xFF):
            try:
                c = bytes([b1, b2]).decode("euc_kr")
            except UnicodeDecodeError:
                continue
            if len(c) == 1 and 0xAC00 <= ord(c) <= 0xD7A3:
                out.add(ord(c))
    return out


def ui_hangul() -> set[int]:
    text = TSV.read_text(encoding="utf-8") if TSV.exists() else ""
    return {ord(c) for c in text if 0xAC00 <= ord(c) <= 0xD7A3 or 0x3130 <= ord(c) <= 0x318F}


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    want = ksx1001_hangul() | ui_hangul() | set(range(0x3130, 0x3190)) | set(range(0x1100, 0x1200))
    font = TTFont(sys.argv[1])
    have = set(font.getBestCmap())
    keep = sorted(want & have)
    opts = subset.Options()
    opts.layout_features = []
    opts.hinting = False
    opts.name_IDs = ["*"]
    opts.notdef_outline = True
    opts.drop_tables += ["GSUB", "GPOS", "GDEF", "BASE", "JSTF", "MATH", "DSIG", "vhea", "vmtx", "VORG"]
    sub = subset.Subsetter(opts)
    sub.populate(unicodes=keep)
    sub.subset(font)
    font.save(str(OUT))
    print(f"{OUT.relative_to(ROOT).as_posix()}: {len(keep)} glyphs, {OUT.stat().st_size // 1024} KB "
          f"({len(want - have)} wanted but missing in the source)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
