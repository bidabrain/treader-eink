# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：Windows 桌面版（Treader OPDS书库）：一个独立窗口（pywebview + 系统自带的 Edge WebView2）里显示和网页一样的面板，后台照常跑
# 面板服务（0.0.0.0，局域网的阅读器用 OPDS 连）。关窗口缩到托盘，托盘“退出”才停服务。数据在 exe 旁边的 data\
# （不能写就放 %LOCALAPPDATA%\Treader OPDS书库），自带的 Calibre 在 calibre\。只开 WEBTOON，没有 E-Hentai 和隧道。
# 窗口用启动时的随机令牌自动登录；再双击 exe 只是把开着的窗口叫出来。
# English: The Windows desktop app (Treader OPDS书库): a window of its own (pywebview on the system's Edge WebView2) shows the same panel
# as the web page, while the panel server runs behind it as usual (0.0.0.0, so LAN readers connect over OPDS).
# Closing the window hides it in the tray; only the tray's Quit stops the server. Data lives in data\ beside the exe
# (or %LOCALAPPDATA%\Treader OPDS书库 when that is not writable), the bundled Calibre in calibre\. WEBTOON only, no
# E-Hentai and no tunnel. The window signs in with a random token from start-up; launching the exe again only brings
# the open window forward.
from __future__ import annotations

import json
import locale
import logging
import multiprocessing
import os
import secrets
import socket
import sys
import threading
import time
import urllib.request
from pathlib import Path

APP_NAME = "Treader OPDS书库"   # exe、窗口、启动项和数据文件夹都用这个名字 / Name of the exe, window, Run entry and data folder
log = logging.getLogger("opds-library.desktop")


def t(s: str) -> str:
    # 托盘文字，启动后换成界面语言（i18n_check 认 t("…")）。/ Tray text, translated once the language is known.
    return _tr(s)


_tr = lambda s: s  # noqa: E731


def base_dir() -> Path:
    # exe 所在的文件夹；没打包时是 opds-library/。/ The exe's folder; opds-library/ when not frozen.
    if getattr(sys, "frozen", False):
        return Path(sys.executable).resolve().parent
    return Path(__file__).resolve().parent.parent


def _writable(d: Path) -> bool:
    try:
        d.mkdir(parents=True, exist_ok=True)
        probe = d / f".write-test-{os.getpid()}"
        probe.write_bytes(b"")
        probe.unlink()
        return True
    except OSError:
        return False


def data_dir() -> Path:
    if os.environ.get("OPDS_LIBRARY_DATA"):
        # 测试和高级用法：指定别的数据文件夹。/ Tests and advanced use: another data folder.
        return Path(os.environ["OPDS_LIBRARY_DATA"])
    d = base_dir() / "data"
    if _writable(d):
        return d
    d = Path(os.environ.get("LOCALAPPDATA", str(Path.home()))) / APP_NAME
    d.mkdir(parents=True, exist_ok=True)
    return d


def make_icon(size: int = 256):
    # Treader 2.0 logo 的书形格架（tools/brand/gen_logo.py 里的 MARK），白底圆角方块，托盘和 exe 用。
    # / The book lattice of the Treader 2.0 logo (MARK in tools/brand/gen_logo.py) on a white rounded square, for the
    # tray and the exe.
    from PIL import Image, ImageDraw
    S = 1024
    im = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle((0, 0, S - 1, S - 1), radius=S // 5, fill="#ffffff")
    x0, y0, x1, y1 = 37, 16, 243, 219              # 格架连笔画的范围 / Lattice bounds with strokes
    k = S * 0.8 / max(x1 - x0, y1 - y0)
    ox, oy = (S - (x1 - x0) * k) / 2 - x0 * k, (S - (y1 - y0) * k) / 2 - y0 * k

    def P(*pts):
        return [(ox + x * k, oy + y * k) for x, y in pts]

    def line(pts, color, w):
        w = int(round(w * k))
        d.line(pts, fill=color, width=w, joint="curve")
        for x, y in pts:
            d.ellipse((x - w / 2, y - w / 2, x + w / 2, y + w / 2), fill=color)

    line(P((63, 45), (140, 22), (217, 45)), "#8a8a8a", 12)
    for pts in (((140, 42), (46, 68), (46, 210), (140, 184), (140, 42)),
                ((140, 42), (234, 68), (234, 210), (140, 184)),
                ((46, 68), (140, 184), (234, 68))):
        line(P(*pts), "#1a1a1a", 18)
    return im.resize((size, size), Image.LANCZOS)


def write_ico(path: Path) -> None:
    make_icon(256).save(path, sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])


def set_autostart(on: bool) -> None:
    # 当前用户的启动项（HKCU\...\Run），不要管理员权限；路径跟着 exe 走。/ The current user's Run key, no admin
    # rights needed; the path follows the exe.
    import winreg
    key = r"Software\Microsoft\Windows\CurrentVersion\Run"
    with winreg.OpenKey(winreg.HKEY_CURRENT_USER, key, 0, winreg.KEY_SET_VALUE | winreg.KEY_QUERY_VALUE) as k:
        if on and getattr(sys, "frozen", False):
            winreg.SetValueEx(k, APP_NAME, 0, winreg.REG_SZ, f'"{sys.executable}" --autostart')
        else:
            try:
                winreg.DeleteValue(k, APP_NAME)
            except FileNotFoundError:
                pass


# ---- 状态文件 / State file ----

def _state_path(data: Path) -> Path:
    return data / "desktop.json"


def _load_state(data: Path) -> dict:
    try:
        return json.loads(_state_path(data).read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return {}


def _save_state(data: Path, **kw) -> None:
    st = _load_state(data)
    st.update(kw)
    try:
        _state_path(data).write_text(json.dumps(st), encoding="utf-8")
    except OSError:
        pass


def _port_free(port: int) -> bool:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        try:
            s.bind(("0.0.0.0", port))
            return True
        except OSError:
            return False


def _pick_port(preferred: int) -> int:
    # 优先上次用的端口（书源地址不变），被占了再往后找。/ Prefer last time's port so the address stays the same.
    for p in [preferred, 8080, *range(8081, 8100)]:
        if p and _port_free(p):
            return p
    raise SystemExit("no free port between 8080 and 8099")


def _show_running(st: dict) -> bool:
    # 已经有一个在跑：叫它把窗口拿出来。/ One is already running: ask it to show its window.
    port, token = st.get("port"), st.get("token")
    if not port or not token:
        return False
    try:
        req = urllib.request.Request(f"http://127.0.0.1:{port}/desktop/show?token={token}", method="POST", data=b"")
        with urllib.request.urlopen(req, timeout=3) as r:
            return r.status == 200
    except Exception:
        return False


def _ui_lang(cfg_lang: str) -> str:
    if cfg_lang in ("zh", "en", "ko"):
        return cfg_lang
    try:
        import ctypes
        lid = ctypes.windll.kernel32.GetUserDefaultUILanguage() & 0x3FF
        return {0x04: "zh", 0x12: "ko"}.get(lid, "en")
    except Exception:
        code = (locale.getlocale()[0] or "").lower()
        return "zh" if code.startswith(("zh", "chinese")) else "ko" if code.startswith(("ko", "korean")) else "en"


def _copy(text: str) -> None:
    import subprocess
    subprocess.run(["clip"], input=text.encode("utf-16-le"), check=False, creationflags=0x08000000)


def main() -> None:
    multiprocessing.freeze_support()
    data = data_dir()
    (data / "logs").mkdir(parents=True, exist_ok=True)
    if sys.stdout is None or sys.stderr is None:
        # 无控制台的 exe：输出写进日志文件。/ A console-less exe: output goes to the log file.
        f = open(data / "logs" / "app.log", "a", encoding="utf-8", buffering=1)
        sys.stdout = sys.stdout or f
        sys.stderr = sys.stderr or f
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(name)s: %(message)s",
                        stream=sys.stderr, force=True)

    st = _load_state(data)
    if _show_running(st):
        return
    port = _pick_port(int(st.get("port") or 8080))
    token = secrets.token_urlsafe(24)
    _save_state(data, port=port, token=token)
    os.environ.update(OPDS_LIBRARY_DATA=str(data), OPDS_LIBRARY_DESKTOP="1", OPDS_LIBRARY_PORT=str(port),
                      OPDS_LIBRARY_DESKTOP_TOKEN=token)
    calibre_dir = base_dir() / "calibre"
    if (calibre_dir / "ebook-convert.exe").is_file():
        os.environ["OPDS_LIBRARY_CALIBRE"] = str(calibre_dir)

    import uvicorn
    import webview
    from . import config, i18n, lan
    from .main import app, desktop_hooks

    global _tr
    cfg = config.load()
    _tr = i18n.translator(_ui_lang(cfg["lang"]))
    desktop_hooks["autostart"] = set_autostart
    try:
        # 文件夹搬过家也让启动项指向现在的 exe。/ Keep the Run entry on the current exe after the folder moves.
        set_autostart(bool(cfg["desktop"]["autostart"]))
    except OSError as e:
        log.warning("autostart: %s", e)

    # 不记访问日志：自动登录的地址里带着令牌。/ No access log: the sign-in address carries the token.
    server = uvicorn.Server(uvicorn.Config(app, host="0.0.0.0", port=port, log_config=None, server_header=False,
                                           access_log=False))
    threading.Thread(target=server.run, name="server", daemon=True).start()
    for _ in range(300):
        if server.started:
            break
        time.sleep(0.1)
    log.info("panel on port %d, data in %s", port, data)

    def opds_url() -> str:
        ips = lan.addresses()
        return f"http://{ips[0] if ips else '127.0.0.1'}:{port}/opds"

    geo = st.get("window") or {}
    window = webview.create_window(APP_NAME, f"http://127.0.0.1:{port}/desktop/login?token={token}",
                                   width=int(geo.get("w", 1200)), height=int(geo.get("h", 820)),
                                   x=geo.get("x"), y=geo.get("y"), min_size=(760, 560), text_select=True,
                                   hidden=bool(cfg["desktop"]["start_hidden"]))
    quitting = threading.Event()

    def remember() -> None:
        try:
            _save_state(data, window={"w": window.width, "h": window.height, "x": window.x, "y": window.y})
        except Exception:
            pass

    def show() -> None:
        window.show()
        window.restore()

    def on_closing():
        # 关窗口只是藏到托盘，服务照跑。/ Closing only hides to the tray; the server keeps running.
        if quitting.is_set():
            return True
        remember()
        window.hide()
        return False

    window.events.closing += on_closing
    desktop_hooks["show"] = show

    import pystray

    def quit_app(icon, _item=None) -> None:
        quitting.set()
        remember()
        icon.stop()
        server.should_exit = True
        window.destroy()

    icon = pystray.Icon("opds-library", make_icon(64), APP_NAME, menu=pystray.Menu(
        pystray.MenuItem(t("打开 Treader OPDS书库"), lambda i, it: show(), default=True),
        pystray.MenuItem(lambda it: t("复制书源地址") + "  " + opds_url(), lambda i, it: _copy(opds_url())),
        pystray.Menu.SEPARATOR,
        pystray.MenuItem(t("退出（停止书源服务）"), quit_app),
    ))
    icon.run_detached()

    webview.start(private_mode=False, storage_path=str(data / "webview"))
    # 窗口真的关了（退出）：停服务。/ The window is really gone (Quit): stop the server.
    server.should_exit = True
    try:
        icon.stop()
    except Exception:
        pass
    time.sleep(0.5)
    os._exit(0)


if __name__ == "__main__":
    main()
