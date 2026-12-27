# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：Windows 桌面版的面板行为（不开窗口）：局域网书源地址条、只开 WEBTOON、没有隧道、令牌自动登录、不设面板密码时
# 局域网进不来、启动选项。
# English: The Windows desktop app's panel behaviour (no window): the LAN catalog bar, WEBTOON only, no tunnel, token
# sign-in, LAN shut out without a panel password, and the startup options.
import pytest
from fastapi.testclient import TestClient

from app import config, downloads, jobs, lan, main, sources, tunnel

TOKEN = "test-token-123"


@pytest.fixture
def desk(monkeypatch):
    jobs._thread = object()
    monkeypatch.setattr(downloads, "start", lambda: None)   # 测试里不起下载线程 / No download thread in tests
    local = {"on": True}
    monkeypatch.setattr(config, "DESKTOP", True)
    monkeypatch.setenv("OPDS_LIBRARY_DESKTOP", "1")
    monkeypatch.setenv("OPDS_LIBRARY_DESKTOP_TOKEN", TOKEN)
    monkeypatch.setattr(main, "_loopback", lambda request: local["on"])
    monkeypatch.setattr(lan, "addresses", lambda: ["192.168.1.20", "10.0.0.5"])
    saved = config.load()["panel_hash"]
    config.update(panel_hash="")
    with TestClient(main.app) as c:
        yield c, local
    config.update(panel_hash=saved, desktop={"autostart": False, "start_hidden": False})
    main.desktop_hooks.clear()


def test_desktop_window(desk):
    c, local = desk
    assert sources.enabled() == ["webtoon"] and tunnel.binary() is None
    # 令牌不对不让进；对了自动登录，不用设面板密码。/ A wrong token is refused; the right one signs in, no password.
    assert c.get("/desktop/login", params={"token": "nope"}, follow_redirects=False).status_code == 404
    r = c.get("/desktop/login", params={"token": TOKEN})
    assert r.status_code == 200 and "Treader OPDS书库" in r.text
    # 局域网书源地址条，带端口和 /opds；没有退出按钮。/ The LAN catalog bar with port and /opds; no sign-out button.
    assert f"http://192.168.1.20:{config.PORT}/opds" in r.text and f"http://10.0.0.5:{config.PORT}/opds" in r.text
    assert 'action="/logout"' not in r.text
    s = c.get("/settings").text
    assert 'id="tunnel"' not in s and 'id="app"' in s and 'id="sources"' in s and "E-Hentai" not in s
    assert f"http://192.168.1.20:{config.PORT}/opds" in s.split('id="opds"')[1]
    assert c.get("/sources/ehentai").status_code == 404 and c.get("/sources/webtoon").status_code in (200, 502)
    # 首次设置页不用。/ No first-run setup page.
    assert c.get("/setup", follow_redirects=False).status_code == 303


def test_desktop_lan_without_password(desk):
    c, local = desk
    c.get("/desktop/login", params={"token": TOKEN})
    # 同一个会话从局域网来也不认，登录页说明原因，也不能用令牌和 /setup。/ The same session from the LAN is not
    # accepted; the login page explains, and neither the token nor /setup works.
    local["on"] = False
    r = c.get("/", follow_redirects=False)
    assert r.status_code == 303 and "/login" in r.headers["location"]
    assert "只能在电脑上的 Treader OPDS书库 App 里管理" in c.get("/login").text
    assert c.get("/desktop/login", params={"token": TOKEN}).status_code == 404
    c.post("/setup", data={"password": "abcdef", "password2": "abcdef"})
    assert config.load()["panel_hash"] == ""
    assert c.get("/opds").status_code == 200


def test_desktop_password_and_startup(desk):
    c, local = desk
    page = c.get("/desktop/login", params={"token": TOKEN}).text
    import re
    csrf = re.search(r'data-csrf="([0-9a-f]+)"', page).group(1)
    # 不要原密码就能设；设了局域网能用密码登录。/ Set without an old password; LAN browsers can then sign in.
    r = c.post("/settings/password", data={"csrf": csrf, "new": "lanpass1", "new2": "lanpass1"})
    assert r.status_code == 200 and config.load()["panel_hash"]
    page = c.get("/settings").text
    csrf = re.search(r'data-csrf="([0-9a-f]+)"', page).group(1)
    assert "去掉密码" in page
    # 启动选项：写设置，调启动项钩子。/ Startup options: saved and passed to the Run-entry hook.
    calls = []
    main.desktop_hooks["autostart"] = calls.append
    c.post("/settings/desktop", data={"csrf": csrf, "autostart": "on", "start_hidden": "on"})
    assert config.load()["desktop"] == {"autostart": True, "start_hidden": True} and calls == [True]
    # 去掉密码：窗口照样登录着。/ Removing the password keeps the window signed in.
    c.post("/settings/password", data={"csrf": csrf, "clear": "1"})
    assert config.load()["panel_hash"] == ""
    assert c.get("/settings", follow_redirects=False).status_code == 200
    # 局域网来的改不了启动选项。/ The LAN cannot change the startup options.
    local["on"] = False
    config.update(panel_hash=config.hash_password("lanpass1"))
    c.post("/login", data={"password": "lanpass1"})
    csrf = re.search(r'data-csrf="([0-9a-f]+)"', c.get("/settings").text).group(1)
    assert c.post("/settings/desktop", data={"csrf": csrf}).status_code == 403
    assert 'id="app"' not in c.get("/settings").text


def test_lan_addresses():
    ips = lan.addresses()
    assert all(not ip.startswith("127.") for ip in ips)
