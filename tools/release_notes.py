#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
"""把 docs/CHANGELOG.md 最上面一段拆成中文和英文，写成发布说明里的一段；设备的系统升级页从那里读更新内容。
Split the top section of docs/CHANGELOG.md into Chinese and English for the release notes, where the device's system upgrade
page reads what changed.

用法 / Usage: release_notes.py [版本 / version]
格式 / Format (components/treader_net/notes.c): <!--notes-zh--> ... <!--notes-en--> ... <!--notes-end-->
"""
import pathlib
import re
import sys


def sections(text):
    """[(标题 / heading, [条目 / entry])]，条目不带开头的“- ” / entries without the leading dash."""
    out = []
    for line in text.replace("\r\n", "\n").split("\n"):
        if line.startswith("## "):
            out.append((line[3:].strip(), []))
        elif out and line.startswith("- "):
            out[-1][1].append(line[2:].strip())
    return [s for s in out if s[1]]


def split(entry):
    """“中文。/ English.” → (中文, English)；没有英文就两边都用原文 / the whole entry on both sides without an English half."""
    m = re.search(r"(?<=[。！？）])\s*/ (?=[A-Z\"“(])", entry)
    return (entry[: m.start()].strip(), entry[m.end():].strip()) if m else (entry, entry)


def main():
    version = sys.argv[1] if len(sys.argv) > 1 else ""
    root = pathlib.Path(__file__).resolve().parent.parent
    entries = [split(e) for e in sections((root / "docs/CHANGELOG.md").read_text(encoding="utf-8"))[0][1]]
    lines = []
    for lang, i, title in (("zh", 0, "更新内容"), ("en", 1, "What's new")):
        lines += [f"<!--notes-{lang}-->", f"### {title} {version}".rstrip(), ""] + [f"- {e[i]}" for e in entries] + [""]
    lines.append("<!--notes-end-->")
    sys.stdout.reconfigure(encoding="utf-8", newline="\n")
    print("\n".join(lines))


if __name__ == "__main__":
    main()
