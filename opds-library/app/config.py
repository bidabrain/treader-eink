# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：数据目录和设置文件（/data/config.json）：面板密码、OPDS 账号、漫画和书内图片参数、TXT 分章规则、隧道 token、
# 可选下载来源的设置。
# English: The data directory and the settings file (/data/config.json): panel password, OPDS account, comic and
# in-book image parameters, TXT chapter rules, the tunnel token and the optional download sources' settings.
from __future__ import annotations

import copy
import hashlib
import hmac
import json
import os
import secrets
import threading
from pathlib import Path

DATA = Path(os.environ.get("OPDS_LIBRARY_DATA", "/data"))
# Windows 桌面版（desktop.py 设置）：只开 WEBTOON，没有 Cloudflare 隧道，页面顶上显示局域网书源地址。
# / The Windows desktop app (set by desktop.py): WEBTOON only, no Cloudflare tunnel, and the LAN catalog address on
# top of every page.
DESKTOP = os.environ.get("OPDS_LIBRARY_DESKTOP", "") == "1"
PORT = int(os.environ.get("OPDS_LIBRARY_PORT", "8080") or 8080)
# Windows 上调命令行工具不弹黑窗口。/ Command-line tools open no console window on Windows.
NO_WINDOW = {"creationflags": 0x08000000} if os.name == "nt" else {}
LIBRARY = DATA / "library"
COVERS = DATA / "covers"
TMP = DATA / "tmp"
DB_PATH = DATA / "db.sqlite"
CONFIG_PATH = DATA / "config.json"

VERSION = (Path(__file__).resolve().parent.parent / "VERSION").read_text(encoding="utf-8").strip() \
    if (Path(__file__).resolve().parent.parent / "VERSION").exists() else "dev"

# 漫画处理默认值照 pdf2cbz（684×1216、16 级灰）。/ Comic defaults follow pdf2cbz (684x1216, 16 grays).
COMIC_DEFAULTS = {
    "width": 684, "height": 1216, "levels": 16, "upscale": True, "pad": False,
    "gamma": 1.2, "black_pct": 0.5, "white_pct": 0.5, "dither": "fs",
    "trim": True, "trim_white": 235, "trim_max": 0.12, "spread": "rtl",
    "format": "jpg", "quality": 85, "autosplit": True,
}
# 书里的图：超过这个大小就缩小，转灰阶。/ In-book images: shrink past this size, convert to gray.
BOOK_DEFAULTS = {"max_width": 684, "max_height": 1216, "grayscale": True, "quality": 80}

DEFAULTS = {
    "lang": "",                 # 空 = 跟浏览器 / Empty follows the browser
    "panel_hash": "",           # 面板密码（PBKDF2）/ Panel password (PBKDF2)
    "secret": "",               # 会话签名钥匙 / Session signing key
    "opds_user": "", "opds_hash": "",
    "comic": COMIC_DEFAULTS, "book": BOOK_DEFAULTS,
    "txt_rules": "",            # 额外的分章正则，一行一条 / Extra chapter regexes, one per line
    "tunnel_token": "",
    # Windows 桌面版：开机自动启动、启动时只在托盘。/ Windows desktop app: start at sign-in, start in the tray only.
    "desktop": {"autostart": False, "start_hidden": False},
    # 可选下载来源（OPDS_LIBRARY_SOURCES 打开时才用）。/ Optional download sources (used only when
    # OPDS_LIBRARY_SOURCES turns them on).
    "sources": {
        "webtoon_lang": "en",       # 排行和搜索用的语言 / Language for rankings and search
        "check_hours": 6,           # 多久查一次订阅的新话 / How often subscriptions are checked for new episodes
        "eh_member_id": "", "eh_pass_hash": "", "eh_igneous": "",
        "eh_site": "e",             # e = e-hentai.org，ex = exhentai.org（要 cookie）/ ex needs the cookies
        "eh_chunk": 80,             # 一话几张图 / Images per episode
        "eh_jpn_title": False,      # 优先用日文标题 / Prefer the Japanese title
    },
}

_lock = threading.Lock()
_cfg: dict | None = None


def ensure_dirs() -> None:
    for d in (DATA, LIBRARY / "books", LIBRARY / "comics", COVERS, TMP):
        d.mkdir(parents=True, exist_ok=True)


def _merge(base: dict, over: dict) -> dict:
    out = copy.deepcopy(base)
    for k, v in over.items():
        if isinstance(v, dict) and isinstance(out.get(k), dict):
            out[k] = _merge(out[k], v)
        elif k in out:
            out[k] = v
    return out


def load() -> dict:
    global _cfg
    with _lock:
        if _cfg is None:
            raw = {}
            if CONFIG_PATH.exists():
                try:
                    raw = json.loads(CONFIG_PATH.read_text(encoding="utf-8"))
                except (OSError, ValueError):
                    raw = {}
            _cfg = _merge(DEFAULTS, raw)
            if not _cfg["secret"]:
                _cfg["secret"] = secrets.token_hex(32)
                _write(_cfg)
        return copy.deepcopy(_cfg)


def _write(cfg: dict) -> None:
    DATA.mkdir(parents=True, exist_ok=True)
    tmp = CONFIG_PATH.with_suffix(".tmp")
    tmp.write_text(json.dumps(cfg, ensure_ascii=False, indent=1), encoding="utf-8")
    os.replace(tmp, CONFIG_PATH)
    try:
        os.chmod(CONFIG_PATH, 0o600)
    except OSError:
        pass


def update(**changes) -> dict:
    global _cfg
    load()
    with _lock:
        _cfg = _merge(_cfg, changes)
        _write(_cfg)
        return copy.deepcopy(_cfg)


def tunnel_token() -> str:
    # 环境变量优先，便于 compose 里直接写。/ The environment wins, so compose files can set it.
    return os.environ.get("TUNNEL_TOKEN", "").strip() or load()["tunnel_token"].strip()


# ---- 密码 / Passwords ----

def hash_password(pw: str) -> str:
    salt = secrets.token_bytes(16)
    dk = hashlib.pbkdf2_hmac("sha256", pw.encode(), salt, 200_000)
    return f"pbkdf2${salt.hex()}${dk.hex()}"


def check_password(pw: str, stored: str) -> bool:
    try:
        kind, salt, dk = stored.split("$")
    except ValueError:
        return False
    if kind != "pbkdf2":
        return False
    got = hashlib.pbkdf2_hmac("sha256", pw.encode(), bytes.fromhex(salt), 200_000)
    return hmac.compare_digest(got.hex(), dk)
