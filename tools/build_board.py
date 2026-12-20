#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
"""按板型编译固件：每块板一个构建目录 build-<板型>/，配置文件也放在里面，换板子编不用 set-target、不会互相覆盖。
要先激活 ESP-IDF 环境（export.sh / export.ps1）。后面多给的参数原样交给 idf.py。直接 idf.py build 编的仍是小纸 Pico。

Build the firmware for one board: each board gets its own build directory build-<board>/, with its sdkconfig inside,
so switching boards needs no set-target and nothing overwrites anything. Activate ESP-IDF (export.sh / export.ps1)
first. Extra arguments go to idf.py as they are. A plain idf.py build still builds Read Pico.

  python tools/build_board.py --list               # 列出板型 / list boards
  python tools/build_board.py read-pico            # 编译 / build
  python tools/build_board.py read-pico flash monitor
  python tools/build_board.py read-pico --heap-diag # PSRAM 诊断版，放在 build-<板型>-diag/ / PSRAM diagnostic build in build-<board>-diag/
"""
import os
import shutil
import subprocess
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
BOARDS = os.path.join(ROOT, "boards")


def boards():
    return sorted(d for d in os.listdir(BOARDS) if os.path.isfile(os.path.join(BOARDS, d, "board.cmake")))


def board_target(board):
    with open(os.path.join(BOARDS, board, "board.cmake"), encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if line.startswith("set(BOARD_TARGET "):
                return line[len("set(BOARD_TARGET "):].rstrip(")").strip()
    return ""


def prepare_idf(board):
    # 编之前给 IDF 打的补丁按芯片放这里。ESP32-S31 的板子要补写 Flash 时另一个核的分支预测保护和浅睡醒来的时钟校准
    # （TreaderOS 的 tools/idf_s31_*.py），等第一块 S31 板子进来时一起搬过来；现在的板子都不用补。
    # IDF patches needed before a build go here, by chip. ESP32-S31 boards need the parked-core branch predictor guard
    # for flash writes and the light-sleep wake clock fix (TreaderOS tools/idf_s31_*.py), to be brought over with the
    # first S31 board; the current boards need none.
    target = board_target(board)
    if target == "esp32s31":
        sys.exit("board %r targets esp32s31: bring over the S31 IDF patches first (see prepare_idf)" % board)


def main():
    args = sys.argv[1:]
    if not args or args[0] in ("-h", "--help"):
        print(__doc__)
        return
    if args[0] == "--list":
        print("\n".join(boards()))
        return
    board, rest = args[0], args[1:]
    # PSRAM 诊断版：单独的构建目录，不和正式版的配置混在一起。/ PSRAM diagnostic build: its own build directory, kept apart
    # from the product configuration.
    diag = "--heap-diag" in rest
    rest = [a for a in rest if a != "--heap-diag"] or ["build"]
    if board not in boards():
        sys.exit("unknown board %r; boards: %s" % (board, ", ".join(boards())))
    prepare_idf(board)
    idf = shutil.which("idf.py") or shutil.which("idf.py.exe")
    cmd = ([idf] if idf else [sys.executable, os.path.join(os.environ.get("IDF_PATH", ""), "tools", "idf.py")])
    build_dir = os.path.join(ROOT, "build-" + board + ("-diag" if diag else ""))
    cmd += ["-C", ROOT, "-B", build_dir, "-DBOARD=" + board, "-DSDKCONFIG=" + os.path.join(build_dir, "sdkconfig")]
    if diag:
        cmd += ["-DTREADER_HEAP_DIAG=1"]
    sys.exit(subprocess.call(cmd + rest))


if __name__ == "__main__":
    main()
