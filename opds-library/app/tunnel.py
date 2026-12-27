# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：cloudflared 命名隧道：有 token 就在容器里跑 `cloudflared tunnel run --token`，保留最近日志，看是否连上。
# 公网主机名在 Cloudflare 后台指到 http://localhost:8080（面板和 /opds 同一个域名）。
# English: The cloudflared named tunnel: with a token, run `cloudflared tunnel run --token` in the container, keep
# recent logs and track whether it connected. The public hostname points at http://localhost:8080 in the Cloudflare
# dashboard (the panel and /opds share one domain).
from __future__ import annotations

import collections
import os
import re
import shutil
import subprocess
import threading
import time

from . import config

_lock = threading.Lock()
_proc: subprocess.Popen | None = None
_logs: collections.deque[str] = collections.deque(maxlen=200)
_state = {"connections": 0, "started": 0.0, "died": 0.0, "error": ""}
_TOKEN = re.compile(r"(--token\s+|token=)\S+")


def binary() -> str | None:
    # Windows 桌面版不带隧道。/ The Windows desktop app has no tunnel.
    return None if config.DESKTOP else shutil.which("cloudflared")


def status() -> dict:
    with _lock:
        running = _proc is not None and _proc.poll() is None
        return {
            "installed": binary() is not None,
            "configured": bool(config.tunnel_token()),
            "from_env": bool(os.environ.get("TUNNEL_TOKEN", "").strip()),
            "running": running,
            "connected": running and _state["connections"] > 0,
            "connections": _state["connections"] if running else 0,
            "error": _state["error"],
            "logs": list(_logs)[-40:],
        }


def _reader(proc: subprocess.Popen) -> None:
    for raw in iter(proc.stdout.readline, ""):
        line = _TOKEN.sub(r"\1***", raw.rstrip())
        with _lock:
            _logs.append(line)
            if "Registered tunnel connection" in line:
                _state["connections"] += 1
                _state["error"] = ""
            elif "Unregistered tunnel connection" in line or "Connection terminated" in line:
                _state["connections"] = max(0, _state["connections"] - 1)
            elif " ERR " in line:
                _state["error"] = line[-200:]
    code = proc.wait()
    with _lock:
        # 非正常退出：把它最后说的话当错误显示。/ An abnormal exit shows its last words as the error.
        if code and _logs and not _state["error"]:
            hits = [ln for ln in _logs if re.search(r"invalid|not valid|error|failed|ERR", ln, re.I)]
            _state["error"] = (hits or list(_logs))[-1][-200:]
        _state["died"] = time.time()
        _logs.append(f"cloudflared exited ({code})")
        _state["connections"] = 0


def start() -> None:
    token = config.tunnel_token()
    exe = binary()
    stop()
    if not token or not exe:
        with _lock:
            _state.update(connections=0, error="")
            _logs.clear()
        return
    global _proc
    with _lock:
        _state.update(connections=0, started=time.time(), error="")
        _logs.clear()
        # token 走环境变量，不出现在进程参数里。/ Pass the token by environment, never on the command line.
        env = dict(os.environ, TUNNEL_TOKEN=token)
        _proc = subprocess.Popen([exe, "tunnel", "--no-autoupdate", "run"], stdout=subprocess.PIPE,
                                 stderr=subprocess.STDOUT, text=True, env=env, bufsize=1)
        threading.Thread(target=_reader, args=(_proc,), daemon=True).start()


def stop() -> None:
    global _proc
    with _lock:
        p, _proc = _proc, None
    if p and p.poll() is None:
        p.terminate()
        try:
            p.wait(10)
        except subprocess.TimeoutExpired:
            p.kill()


def watchdog() -> None:
    # 意外退出就重启：跑过一分钟以上的 30 秒后重启，一启动就退出的（多半是 token 不对）10 分钟后再试。
    # / Restart after an unexpected exit: 30 s later if it had run over a minute, 10 minutes later if it died right
    # away (most likely a bad token).
    def loop():
        while True:
            time.sleep(30)
            with _lock:
                dead = _proc is not None and _proc.poll() is not None
                quick = _state["died"] - _state["started"] < 60
                wait = 600 if quick else 30
                due = time.time() - _state["died"] >= wait
            if dead and due and config.tunnel_token():
                start()
    threading.Thread(target=loop, daemon=True, name="tunnel-watchdog").start()
