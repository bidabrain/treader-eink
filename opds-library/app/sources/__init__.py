# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：可选的漫画下载来源（WEBTOON、E-Hentai）。环境变量 OPDS_LIBRARY_SOURCES 列出要开的来源（逗号分隔），
# 不设就一个都不开：面板不显示入口、相关地址都是 404、不起下载线程。每个来源模块提供同一组函数：
# search / title / images / fetch_image，下载和入库在 downloads.py。
# English: Optional comic download sources (WEBTOON, E-Hentai). The OPDS_LIBRARY_SOURCES environment variable lists the
# sources to turn on (comma separated); unset means none: the panel shows no entry, the routes answer 404 and no
# download thread starts. Each source module offers the same functions: search / title / images / fetch_image;
# downloading and importing live in downloads.py.
from __future__ import annotations

import os
from types import ModuleType

KNOWN = ("webtoon", "ehentai")


def t(s: str) -> str:
    # 标记要翻译的错误文字（i18n_check 认 t("…")），显示时再翻。/ Marks error text for translation (i18n_check reads
    # t("…")); it is translated when shown.
    return s


class SourceError(Exception):
    # key 是可翻译的中文短句，detail 是不翻的细节（HTTP 状态、异常名）。/ key is a translatable Chinese phrase;
    # detail holds untranslated specifics (HTTP status, exception name).
    def __init__(self, status: int, key: str, detail: str = ""):
        super().__init__(key + (f" ({detail})" if detail else ""))
        self.status = status
        self.key = key
        self.detail = detail


def enabled() -> list[str]:
    # Windows 桌面版只有 WEBTOON。/ The Windows desktop app has WEBTOON only.
    if os.environ.get("OPDS_LIBRARY_DESKTOP", "") == "1":
        return ["webtoon"]
    raw = os.environ.get("OPDS_LIBRARY_SOURCES", "")
    want = {p.strip().lower() for p in raw.replace(";", ",").split(",") if p.strip()}
    return [k for k in KNOWN if k in want]


def is_on(name: str) -> bool:
    return name in enabled()


def get(name: str) -> ModuleType:
    if name == "webtoon":
        from . import webtoon
        return webtoon
    if name == "ehentai":
        from . import ehentai
        return ehentai
    raise KeyError(name)
