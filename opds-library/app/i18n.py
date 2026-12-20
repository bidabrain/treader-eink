# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：界面三种语言：源码和模板里写中文（t("中文")），i18n/en.json、ko.json 是对照表，缺了退回中文。
# English: Three UI languages. Sources and templates hold the Chinese text (t("中文")); i18n/en.json and ko.json map
# it, falling back to the Chinese.
from __future__ import annotations

import json
from functools import lru_cache
from pathlib import Path

LANGS = ("zh", "en", "ko")
DIR = Path(__file__).resolve().parent / "i18n"


@lru_cache(maxsize=None)
def table(lang: str) -> dict:
    p = DIR / f"{lang}.json"
    if lang == "zh" or not p.exists():
        return {}
    return json.loads(p.read_text(encoding="utf-8"))


def translator(lang: str):
    t = table(lang)
    return lambda s: t.get(s) or s


def pick(request, configured: str = "") -> str:
    # 面板 cookie > 设置里的语言 > 浏览器语言 > 中文。/ Panel cookie, then the setting, then the browser, then Chinese.
    c = request.cookies.get("lang", "") if request is not None else ""
    if c in LANGS:
        return c
    if configured in LANGS:
        return configured
    accept = (request.headers.get("accept-language", "") if request is not None else "").lower()
    for part in accept.split(","):
        code = part.split(";")[0].strip()[:2]
        if code in LANGS:
            return code
    return "zh"
