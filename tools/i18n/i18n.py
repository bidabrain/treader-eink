#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
"""界面多语言：字符串表 i18n/ui.tsv 和生成的 components/tr_i18n/tr_i18n_table.c。

  python tools/i18n/i18n.py extract   扫源码里的 T("…")、N_("…")，新出现的文字加进 i18n/ui.tsv，不再用的标成 (unused)
  python tools/i18n/i18n.py gen       由 i18n/ui.tsv 生成 tr_i18n_table.c（只收源码里用到的）
  python tools/i18n/i18n.py check     查漏译、格式符个数顺序不一致、内置字体缺字、表是否过期；有错误时退出码 1

i18n/ui.tsv：以 # 开头的行是注释；每条一行“中文<TAB>英文<TAB>韩文”。文字照 C 字符串字面量里的样子写（\\n、\\"
照抄）。空着是还没翻，运行时退回英文，再退回中文。“=”表示和原文一样。

UI languages: the string table i18n/ui.tsv and the generated components/tr_i18n/tr_i18n_table.c. extract adds new
text found in T("…") / N_("…") to i18n/ui.tsv and marks entries no longer used as (unused); gen builds
tr_i18n_table.c from it (only entries the sources use); check reports missing translations, printf specifiers that
differ in count or order, characters the built-in fonts lack and a stale table, exiting 1 on errors. ui.tsv: lines
starting with # are comments; one "Chinese<TAB>English<TAB>Korean" entry per line, written as in a C string literal
(\\n and \\" kept). Empty is untranslated and falls back to English, then Chinese, at run time; "=" means the same as
the original.
"""
from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TSV = ROOT / "i18n" / "ui.tsv"
TABLE_C = ROOT / "components" / "tr_i18n" / "tr_i18n_table.c"
FONTS = [ROOT / "main" / "assets" / "builtin.ttf", ROOT / "main" / "assets" / "builtin_ko.ttf"]
LANGS = ["en", "ko"]
# 板子的组件（boards/*/components）也有界面文字。/ Board components (boards/*/components) carry UI text too.
SCAN = ["main", "components/treader_net", "components/read_pico_transfer", "boards"]
SKIP = ("fallback.h", "stb_truetype.h", "gbk_table.h", "/vendor/", "/build/")

CALL = re.compile(r'(?<![\w])(?:T|N_)\(\s*((?:"(?:[^"\\\n]|\\.)*"\s*)+)[,)]')
LIT = re.compile(r'"((?:[^"\\\n]|\\.)*)"')
SPEC = re.compile(r"%[-+ #0]*\d*(?:\.\d+)?(?:hh|h|ll|l|z|j|t|L)?[diouxXeEfgGcsp%]")
HEADER = ("# 界面文字，见 tools/i18n/i18n.py。中文<TAB>英文<TAB>韩文；空着是还没翻，“=”和原文一样。\n"
          "# UI text, see tools/i18n/i18n.py. Chinese<TAB>English<TAB>Korean; empty is untranslated, \"=\" is the same "
          "as the original.\n")


def sources():
    for d in SCAN:
        for p in sorted((ROOT / d).rglob("*")):
            rel = p.relative_to(ROOT).as_posix()
            if p.is_file() and p.suffix in (".c", ".cpp", ".h") and not any(s in rel for s in SKIP):
                yield p


def strip_comments(src: str) -> str:
    out, i, n = [], 0, len(src)
    while i < n:
        if src.startswith("//", i):
            j = src.find("\n", i)
            i = n if j < 0 else j
        elif src.startswith("/*", i):
            j = src.find("*/", i + 2)
            out.append("\n" * src.count("\n", i, n if j < 0 else j))
            i = n if j < 0 else j + 2
        elif src[i] == '"':
            j = i + 1
            while j < n and src[j] != '"':
                j += 2 if src[j] == "\\" else 1
            out.append(src[i:j + 1])
            i = j + 1
        elif src[i] == "'":
            j = i + 1
            while j < n and src[j] != "'":
                j += 2 if src[j] == "\\" else 1
            out.append(src[i:j + 1])
            i = j + 1
        else:
            out.append(src[i])
            i += 1
    return "".join(out)


def collect():
    """源码里 T()/N_() 的文字 → 出现位置。/ Text in T()/N_() → where it occurs."""
    found: dict[str, list[str]] = {}
    for p in sources():
        src = strip_comments(p.read_text(encoding="utf-8", errors="replace"))
        rel = p.relative_to(ROOT).as_posix()
        if rel == "components/tr_i18n/include/tr_i18n.h":
            continue
        for m in CALL.finditer(src):
            text = "".join(LIT.findall(m.group(1)))
            found.setdefault(text, []).append(f"{rel}:{src.count(chr(10), 0, m.start()) + 1}")
    return found


def read_table():
    table: dict[str, list[str]] = {}
    order: list[str] = []
    if TSV.exists():
        for line in TSV.read_text(encoding="utf-8").splitlines():
            if not line or line.startswith("#"):
                continue
            parts = line.split("\t")
            zh = parts[0]
            vals = (parts[1:] + [""] * len(LANGS))[:len(LANGS)]
            if zh not in table:
                order.append(zh)
            table[zh] = vals
    return table, order


def write_table(table, order, found):
    with TSV.open("w", encoding="utf-8", newline="\n") as f:
        f.write(HEADER)
        for k in order:
            where = found.get(k)
            f.write("# " + ((" ".join(where[:3]) + (" …" if len(where) > 3 else "")) if where else "(unused)") + "\n")
            f.write("\t".join([k] + table[k]) + "\n")


def resolve(zh: str, val: str) -> str:
    return zh if val == "=" else val


def cmd_extract():
    found = collect()
    table, order = read_table()
    new = [k for k in found if k not in table]
    for k in new:
        table[k] = [""] * len(LANGS)
    order += new
    write_table(table, order, found)
    unused = sum(1 for k in order if k not in found)
    print(f"ui.tsv: {len(order)} entries, {len(new)} new, {unused} unused")


def gen_text(table, found) -> str:
    keys = sorted((k for k in found if k in table), key=lambda s: c_bytes(s))
    lines = ["/*", " * SPDX-FileCopyrightText: 2026 Treader contributors", " * SPDX-License-Identifier: Apache-2.0", " *",
             " * 由 tools/i18n/i18n.py gen 从 i18n/ui.tsv 生成，别手改。/ Generated by tools/i18n/i18n.py gen from",
             " * i18n/ui.tsv; do not edit.", " */", '#include "tr_i18n_table.h"', "", "#include <stddef.h>", "",
             "const tr_i18n_entry_t TR_I18N_TABLE[] = {"]
    for k in keys:
        vals = []
        for v in table[k]:
            v = resolve(k, v)
            vals.append(f'"{v}"' if v else "NULL")
        lines.append(f'    {{"{k}", {{{", ".join(vals)}}}}},')
    lines += ["};", "", f"const int TR_I18N_COUNT = {len(keys)};", ""]
    return "\n".join(lines)


def c_bytes(s: str) -> bytes:
    """C 字面量的实际字节（排序要和运行时 strcmp 一致）。/ The literal's real bytes (sorting must match strcmp)."""
    raw = s.encode("utf-8")
    out = bytearray()
    i = 0
    simple = {ord("n"): 10, ord("t"): 9, ord("r"): 13, ord("\\"): 92, ord('"'): 34, ord("'"): 39, ord("0"): 0}
    while i < len(raw):
        b = raw[i]
        if b == 92 and i + 1 < len(raw):
            nb = raw[i + 1]
            if nb == ord("x"):
                j = i + 2
                while j < len(raw) and chr(raw[j]) in "0123456789abcdefABCDEF":
                    j += 1
                out.append(int(raw[i + 2:j], 16) & 0xFF)
                i = j
                continue
            out.append(simple.get(nb, nb))
            i += 2
            continue
        out.append(b)
        i += 1
    return bytes(out)


def cmd_gen():
    table, _ = read_table()
    found = collect()
    TABLE_C.write_text(gen_text(table, found), encoding="utf-8", newline="\n")
    print(f"{TABLE_C.relative_to(ROOT).as_posix()}: {sum(1 for k in found if k in table)} entries")


def font_chars():
    try:
        from fontTools.ttLib import TTFont
    except ImportError:
        print("(fontTools not installed: skipping the font check)")
        return None
    cmap = set()
    for f in FONTS:
        if f.exists():
            cmap |= set(TTFont(str(f)).getBestCmap())
    return cmap


def cmd_check() -> int:
    table, _ = read_table()
    found = collect()
    cmap = font_chars()
    bad = missing = 0
    for k in found:
        if k not in table:
            print(f"not in ui.tsv (run extract): {k}")
            bad += 1
            continue
        want = SPEC.findall(k)
        for lang, v in zip(LANGS, table[k]):
            if not v:
                missing += 1
                continue
            v = resolve(k, v)
            if SPEC.findall(v) != want:
                print(f"{lang} format mismatch: {k} -> {v}")
                bad += 1
            if cmap is not None:
                gone = sorted({c for c in c_bytes(v).decode("utf-8", "replace") if ord(c) >= 0x80 and ord(c) not in cmap})
                if gone:
                    print(f"{lang} glyphs missing in built-in fonts: {''.join(gone)}  ({k})")
                    bad += 1
    if TABLE_C.exists() and TABLE_C.read_text(encoding="utf-8") != gen_text(table, found):
        print("tr_i18n_table.c is stale (run gen)")
        bad += 1
    print(f"{bad} problem(s), {missing} untranslated")
    return 1 if bad else 0


if __name__ == "__main__":
    cmd = sys.argv[1] if len(sys.argv) > 1 else ""
    if cmd == "extract":
        cmd_extract()
    elif cmd == "gen":
        cmd_gen()
    elif cmd == "check":
        sys.exit(cmd_check())
    else:
        print(__doc__)
        sys.exit(2)
