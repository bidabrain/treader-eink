#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
"""把下载来的 StarDict 字典整理成 TF 卡模板里的默认字典（sdcard/dict/）。

用法：python tools/dict/pack_dicts.py <放四个 zip 的文件夹> [输出文件夹]
下载地址和 SHA-256 见 SOURCES。做的改动写进每本的 ATTRIBUTION：去掉源数据里的错误标记，英中释义里繁简并列时只留简体，
中英字典去掉拼音词头；.dict 按 dictzip 压缩，并写好固件用的索引 .tdx（格式见 main/book/dict.c）。

Turn downloaded StarDict dictionaries into the card template's defaults (sdcard/dict/).
Usage: python tools/dict/pack_dicts.py <folder with the four zips> [output folder]
SOURCES lists the downloads and their SHA-256. The changes are recorded in each ATTRIBUTION: error markers from the
source data are dropped, English-Chinese definitions keep only the simplified form where both are given, and the
Chinese-English dictionary loses its pinyin headwords; .dict is compressed with dictzip and the firmware's .tdx index
(format in main/book/dict.c) is written.
"""
import gzip
import hashlib
import io
import re
import struct
import sys
import zipfile
import zlib
from pathlib import Path

KOREADER = "https://github.com/DanielGregorini/koreader-dicts/releases/download/v1.5.0/"
CEDICT = "https://github.com/scillidan/share_cc-cedict/releases/download/20261130/"
# 语言代码同 dict_lang_t：1 英 2 中 3 韩。/ Language codes as in dict_lang_t: 1 English, 2 Chinese, 3 Korean.
EN, ZH, KO = 1, 2, 3
SOURCES = {
    "en-zh": ("en-zh.zip", KOREADER, "910d8fc3bf054f7a36f5db134f0624619711e5b414ebf7de45a3c0e04e98232c",
              "WordNet + Wiktionary EN-ZH", EN, ZH),
    "en-ko": ("en-ko.zip", KOREADER, "219eacf3f57e93da993a9ba438d3c3eaf3fa3b94de745847fe74826cb776ccf1",
              "Wiktionary EN-KO", EN, KO),
    "ko-en": ("ko-en.zip", KOREADER, "e7befaa56c774de9f6b83bf61d43b8303b8061dacadf474b9ce089e46b9916bf",
              "Wiktionary KO-EN", KO, EN),
    "zh-en": ("CC-CEDICT-20261130-stardict-mergesyns.zip", CEDICT,
              "88aba169f817d7ad4f66bc04fa901602ecfa01d83b73d5e08a1d1b896c3193b2", "CC-CEDICT", ZH, EN),
}
CHUNK = 58315   # dictzip 惯用的分块 / dictzip's usual chunk size
STEP = 32       # 索引每隔几条记一个位置 / One index position every so many entries


def low(b: bytes) -> bytes:
    return bytes(c + 32 if 65 <= c <= 90 else c for c in b)


def key(b: bytes):
    """StarDict 的顺序：先不分大小写，再按字节。/ StarDict order: case-insensitive, then by bytes."""
    return low(b), b


def read_dict(z: zipfile.ZipFile):
    names = {Path(n).suffix: n for n in z.namelist() if Path(n).suffix in (".idx", ".syn", ".dict", ".dz", ".ifo")}
    idx = z.read(names[".idx"])
    data = gzip.decompress(z.read(names[".dz"])) if ".dz" in names else z.read(names[".dict"])
    entries, p = [], 0
    while p < len(idx):
        e = idx.index(b"\0", p)
        off, size = struct.unpack(">II", idx[e + 1:e + 9])
        entries.append((idx[p:e], off, size))
        p = e + 9
    syns, p = [], 0
    syn = z.read(names[".syn"]) if ".syn" in names else b""
    while p < len(syn):
        e = syn.index(b"\0", p)
        syns.append((syn[p:e], struct.unpack(">I", syn[e + 1:e + 5])[0]))
        p = e + 5
    ifo = dict(line.split("=", 1) for line in z.read(names[".ifo"]).decode().splitlines() if "=" in line)
    return entries, syns, data, ifo


def clean_labels(m):
    """“(error-unknown-tag, transitive)”去掉出错的标签。/ Drop broken labels from "(error-unknown-tag, transitive)"."""
    kept = [t.strip() for t in m.group(2).split(",") if not t.strip().startswith("error-")]
    return f"{m.group(1)}({', '.join(kept)})</i> " if kept else ""


def simplified(m):
    """“鵝 /鹅, 雁”只留简体，并去掉重复。/ Keep the simplified form of "鵝 /鹅, 雁" and drop repeats."""
    seen = []
    for part in m.group(1).split(", "):
        part = part.split(" /", 1)[1] if " /" in part else part
        part = re.sub(r"(?<=[\u3400-\u9fff])\+(?=[\u3400-\u9fff])", "", part).strip()
        if part and part not in seen:
            seen.append(part)
    return "<b>" + ", ".join(seen) + "</b>"


def clean(name: str, word: str, text: str) -> str:
    if name == "zh-en":
        # 第一行是逐字隔开的词头：只有一种写法时不要，有繁体时合起来。/ The first line spells the headword with spaces:
        # drop it when there is one form, join it when a traditional form follows.
        head, sep, rest = text.partition("<br>")
        forms = [f.replace(" ", "") for f in head.split(", ")]
        return rest if len(set(forms)) == 1 and sep else ", ".join(forms) + sep + rest
    text = re.sub(r"(<i[^>]*>)\(([^()<]*error-[^()<]*)\)</i> ?", clean_labels, text)
    return re.sub(r"<b>([^<]*)</b>", simplified, text) if name == "en-zh" else text


def dictzip(data: bytes) -> bytes:
    chunks = [data[i:i + CHUNK] for i in range(0, len(data), CHUNK)]
    c = zlib.compressobj(9, zlib.DEFLATED, -15)
    packed = [c.compress(x) + c.flush(zlib.Z_FULL_FLUSH) for x in chunks]
    tail = c.flush(zlib.Z_FINISH)
    extra = struct.pack("<HHH", 1, CHUNK, len(chunks)) + b"".join(struct.pack("<H", len(x)) for x in packed)
    field = b"RA" + struct.pack("<H", len(extra)) + extra
    return (b"\x1f\x8b\x08\x04\0\0\0\0\x02\x03" + struct.pack("<H", len(field)) + field + b"".join(packed) + tail +
            struct.pack("<II", zlib.crc32(data), len(data) & 0xffffffff))


def build(name: str, src: Path, out: Path):
    file, url, sha, title, lang_from, lang_to = SOURCES[name]
    raw = (src / file).read_bytes()
    if hashlib.sha256(raw).hexdigest() != sha:
        sys.exit(f"{file}: SHA-256 对不上 / mismatch")
    with zipfile.ZipFile(io.BytesIO(raw)) as z:
        entries, syns, data, ifo = read_dict(z)
        texts = {Path(n).name: z.read(n).decode() for n in z.namelist() if Path(n).name in ("LICENSE", "ATTRIBUTION")}
    if name == "zh-en":
        assert not syns
        entries = [e for e in entries if re.search(r"[\u3007\u3400-\u9fff\U00020000-\U0003ffff]", e[0].decode())]
    # 释义清理后重新排位置，同一份只存一次。/ Clean the definitions and lay them out again, each stored once.
    body, placed, idx, idx_at = bytearray(), {}, bytearray(), []
    for word, off, size in entries:
        if (off, size) not in placed:
            new = clean(name, word.decode(), data[off:off + size].decode()).encode()
            placed[(off, size)] = (len(body), len(new))
            body += new
        idx_at.append(len(idx))
        idx += word + b"\0" + struct.pack(">II", *placed[(off, size)])
    syn, syn_at = bytearray(), []
    for word, i in syns:
        syn_at.append(len(syn))
        syn += word + b"\0" + struct.pack(">I", i)
    for seq in ([e[0] for e in entries], [s[0] for s in syns]):
        assert all(key(a) <= key(b) for a, b in zip(seq, seq[1:])), name
    dz = dictzip(bytes(body))
    assert gzip.decompress(dz) == bytes(body)
    d = out / name
    d.mkdir(parents=True, exist_ok=True)
    (d / f"{name}.idx").write_bytes(idx)
    if syns:
        (d / f"{name}.syn").write_bytes(syn)
    (d / f"{name}.dict.dz").write_bytes(dz)
    lines = ["StarDict's dict ifo file", "version=2.4.2", f"bookname={title}", f"wordcount={len(entries)}"]
    if syns:
        lines.append(f"synwordcount={len(syns)}")
    lines += [f"idxfilesize={len(idx)}", "website=" + ("https://github.com/DanielGregorini/koreader-dicts" if syns else
              "https://www.mdbg.net/chinese/dictionary?page=cedict"), "description=CC BY-SA 4.0, see ATTRIBUTION",
              "date=" + ifo.get("date", "2026.11.30"), "sametypesequence=" + ifo["sametypesequence"]]
    (d / f"{name}.ifo").write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    head = struct.pack("<4sHBBBBHIIIII", b"TRDX", 1, lang_from, lang_to, 0, 0, STEP, len(idx), len(syn), len(entries),
                       len(syns), len(dz))
    at = idx_at[::STEP] + syn_at[::STEP]
    (d / f"{name}.tdx").write_bytes(head + struct.pack(f"<{len(at)}I", *at))
    if name == "zh-en":
        texts["LICENSE"] = ("Creative Commons Attribution-ShareAlike 4.0 International\n"
                            "https://creativecommons.org/licenses/by-sa/4.0/\n")
        texts["ATTRIBUTION"] = ("CC-CEDICT, the community-maintained Chinese-English dictionary published by MDBG\n"
                                "https://www.mdbg.net/chinese/dictionary?page=cedict\n"
                                "Licensed under Creative Commons Attribution-ShareAlike 4.0 International (CC BY-SA 4.0).\n"
                                "StarDict conversion: https://github.com/scillidan/share_cc-cedict\n")
    note = {"zh-en": "pinyin headwords removed, spaced headword lines joined or dropped",
            "en-zh": "broken labels (error-*) removed; where traditional and simplified forms were listed together only "
                     "the simplified one is kept"}.get(name, "broken labels (error-*) removed")
    texts["ATTRIBUTION"] = texts["ATTRIBUTION"].rstrip() + (
        f"\n\nSource archive: {url}{file}\nChanges made for Treader (tools/dict/pack_dicts.py): {note}; "
        "bookname changed; recompressed; .tdx index added.\nThis modified version is licensed under CC BY-SA 4.0 too.\n")
    if name == "en-zh":
        # 中文 WordNet 的许可要求随每份副本附上原文。/ The Chinese Open Wordnet licence must accompany every copy.
        cow = "LICENSE-ChineseOpenWordnet.txt"
        texts[cow] = (Path(__file__).parent / cow).read_text(encoding="utf-8")
    for f, t in texts.items():
        (d / f).write_text(t, encoding="utf-8", newline="\n")
    total = sum(p.stat().st_size for p in d.iterdir())
    print(f"{name}: {len(entries)} entries, {len(syns)} forms, {total / 1048576:.1f} MB")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    root = Path(__file__).resolve().parents[2]
    for each in SOURCES:
        build(each, Path(sys.argv[1]), Path(sys.argv[2]) if len(sys.argv) > 2 else root / "sdcard/dict")
