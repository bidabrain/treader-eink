# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：找出模板和源码里 t("中文") 的字符串，检查 en.json、ko.json 都有、没有多余的、{占位符} 一致。
# English: Find t("Chinese") strings in the templates and sources and check en.json and ko.json have each one, have no
# leftovers, and keep the same {placeholders}.
import json
import re
import sys
from pathlib import Path

APP = Path(__file__).resolve().parent.parent / "app"
PAT = re.compile(r"""\bt\(\s*(?:"((?:[^"\\]|\\.)*)"|'((?:[^'\\]|\\.)*)')\s*\)""")
JS = re.compile(r"""\{\{\s*t\("((?:[^"\\]|\\.)*)"\)\|tojson""")


def strings() -> set[str]:
    out = set()
    for p in list(APP.rglob("*.html")) + list(APP.rglob("*.py")):
        text = p.read_text(encoding="utf-8")
        if p.suffix == ".py":
            # 注释里的例子不算。/ Examples in comments do not count.
            text = "\n".join(ln for ln in text.splitlines() if not ln.lstrip().startswith("#"))
        for m in PAT.finditer(text):
            s = m.group(1) if m.group(1) is not None else m.group(2)
            out.add(s.encode().decode("unicode_escape").encode("latin-1").decode("utf-8") if "\\" in s else s)
    return {s for s in out if re.search(r"[一-鿿]", s)}


def main() -> int:
    want = strings()
    bad = 0
    for lang in ("en", "ko"):
        table = json.loads((APP / "i18n" / f"{lang}.json").read_text(encoding="utf-8"))
        for s in sorted(want - table.keys()):
            print(f"{lang}: missing {s!r}")
            bad += 1
        for s in sorted(table.keys() - want):
            print(f"{lang}: unused {s!r}")
            bad += 1
        for s in want & table.keys():
            if sorted(re.findall(r"\{\w*\}", s)) != sorted(re.findall(r"\{\w*\}", table[s])):
                print(f"{lang}: placeholders differ {s!r}")
                bad += 1
    if "--list" in sys.argv:
        print(json.dumps(sorted(want), ensure_ascii=False, indent=1))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
