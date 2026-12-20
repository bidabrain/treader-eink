#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
"""main/ 只经 tr_board.h 碰硬件：查 main/ 下（main/pico/ 除外）有没有直接包含板级或芯片驱动的头文件。
main/pico/ 是小纸 Pico 自己的出厂和设备页，只在这块板上编，可以直接用。有违规就列出来并返回 1。

main/ reaches hardware only through tr_board.h: check that nothing under main/ (except main/pico/) includes a board or
chip driver header directly. main/pico/ holds Read Pico's own factory and device pages, built on that board only, and
may use them. Lists any violation and exits 1.

  python tools/check_board_includes.py
"""
import os
import re
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
MAIN = os.path.join(ROOT, "main")
ALLOWED = [os.path.join(MAIN, "pico")]

# 板级（boards/*/components 里的组件）和 drivers/ 里芯片驱动的头文件；read_pico_transfer、read_pico_search、
# read_pico_wifi_vault 是不碰硬件的系统组件，不算。
# Board headers (components under boards/*/components) and chip driver headers from drivers/; read_pico_transfer,
# read_pico_search and read_pico_wifi_vault are hardware-free system components and do not count.
BANNED = re.compile(
    r'#\s*include\s*[<"]('
    r'read_pico(?!_transfer|_search|_wifi_vault)[^">]*'
    r'|buzzer_[^">]*|pico_board\.h'
    r'|cst836u[^">]*|sc7a20h[^">]*|sy7636a[^">]*|fca9555[^">]*'
    r'|e0470_[^">]*|pwm_audio[^">]*|continuous_du[^">]*'
    r')[">]'
)


def main():
    bad = []
    for root, dirs, files in os.walk(MAIN):
        if any(os.path.commonpath([root, a]) == a for a in ALLOWED):
            continue
        for name in files:
            if not name.endswith((".c", ".h", ".cpp", ".hpp", ".inc")):
                continue
            path = os.path.join(root, name)
            with open(path, encoding="utf-8", errors="replace") as f:
                for n, line in enumerate(f, 1):
                    m = BANNED.search(line)
                    if m:
                        bad.append("%s:%d: %s" % (os.path.relpath(path, ROOT).replace(os.sep, "/"), n, m.group(1)))
    if bad:
        print("main/ must reach hardware through tr_board.h; direct board or driver includes:")
        print("\n".join(bad))
        return 1
    print("board includes ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
