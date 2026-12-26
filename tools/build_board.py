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
  python tools/build_board.py read-pico --fanqie   # 番茄版，放在 build-<板型>-fanqie/ / Fanqie edition in build-<board>-fanqie/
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
    # 编之前给 IDF 打的补丁按芯片放这里。ESP32-S31 的板子补上写 Flash 时另一个核的分支预测保护
    # （idf_s31_flash_guard.py）和浅睡醒来的 PSRAM 时钟、MPLL 校准（idf_s31_sleep_clock.py），都照搬 TreaderOS。补丁只
    # 在 S31 上生效，重复运行不会重复改。
    # IDF patches needed before a build go here, by chip. ESP32-S31 boards get the parked-core branch predictor guard
    # for flash writes (idf_s31_flash_guard.py) and the light-sleep wake PSRAM clock and MPLL calibration fix
    # (idf_s31_sleep_clock.py), both taken from TreaderOS. The patches apply to the S31 only, and running them again
    # changes nothing.
    if board_target(board) == "esp32s31":
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        import idf_s31_flash_guard
        import idf_s31_sleep_clock
        print("S31 flash guard:", idf_s31_flash_guard.apply(os.environ["IDF_PATH"]))
        print("S31 sleep clock:", idf_s31_sleep_clock.apply(os.environ["IDF_PATH"]))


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
    # 番茄版：同一份代码多编进番茄小说，也用单独的构建目录。/ The Fanqie edition: the same code plus Fanqie novels, in its
    # own build directory too.
    fanqie = "--fanqie" in rest
    rest = [a for a in rest if a not in ("--heap-diag", "--fanqie")] or ["build"]
    if board not in boards():
        sys.exit("unknown board %r; boards: %s" % (board, ", ".join(boards())))
    prepare_idf(board)
    idf = shutil.which("idf.py") or shutil.which("idf.py.exe")
    cmd = ([idf] if idf else [sys.executable, os.path.join(os.environ.get("IDF_PATH", ""), "tools", "idf.py")])
    build_dir = os.path.join(ROOT, "build-" + board + ("-fanqie" if fanqie else "") + ("-diag" if diag else ""))
    cmd += ["-C", ROOT, "-B", build_dir, "-DBOARD=" + board, "-DSDKCONFIG=" + os.path.join(build_dir, "sdkconfig")]
    if fanqie:
        cmd += ["-DTREADER_FANQIE=1"]
    if diag:
        cmd += ["-DTREADER_HEAP_DIAG=1"]
    sys.exit(subprocess.call(cmd + rest))


if __name__ == "__main__":
    main()
