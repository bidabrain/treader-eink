# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：本机的局域网地址，桌面版用来显示阅读器该填的书源地址。不发任何数据包（UDP connect 只选路由）。
# English: This machine's LAN addresses, used by the desktop app to show the catalog address readers should use. No
# packet is sent (a UDP connect only picks a route).
from __future__ import annotations

import ipaddress
import socket
import time

_cache: tuple[float, list[str]] = (0.0, [])


def _usable(ip: str) -> bool:
    try:
        a = ipaddress.ip_address(ip)
    except ValueError:
        return False
    return a.version == 4 and not (a.is_loopback or a.is_link_local or a.is_unspecified or a.is_multicast)


def addresses() -> list[str]:
    # 默认路由那块网卡排第一，其余私网地址跟在后面；30 秒缓存。/ The default route's address first, then other
    # private addresses; cached for 30 s.
    global _cache
    if time.time() - _cache[0] < 30:
        return _cache[1]
    out: list[str] = []
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.connect(("10.255.255.255", 1))
            ip = s.getsockname()[0]
            if _usable(ip):
                out.append(ip)
    except OSError:
        pass
    try:
        for info in socket.getaddrinfo(socket.gethostname(), None, socket.AF_INET):
            ip = info[4][0]
            # 172.16/12 多半是 WSL、Hyper-V、Docker 的虚拟网卡，阅读器连不上，不列。/ 172.16/12 is mostly the
            # WSL, Hyper-V and Docker virtual adapters that readers cannot reach; leave them out.
            if _usable(ip) and ip not in out and ipaddress.ip_address(ip).is_private \
                    and ipaddress.ip_address(ip) not in ipaddress.ip_network("172.16.0.0/12"):
                out.append(ip)
    except OSError:
        pass
    _cache = (time.time(), out)
    return out
