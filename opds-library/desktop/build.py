# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：打包 Windows 桌面版（Treader OPDS书库）：画图标、PyInstaller 打成一个文件夹、可选放进官方 Calibre（--calibre，
# 从 Calibre 在 GitHub 的发布下 64 位 MSI，用 msiexec /a 只解出文件，不安装）、写说明，最后压成 zip。在 Windows 上、
# opds-library/ 目录里运行：python desktop/build.py [--calibre]。
# English: Package the Windows desktop app (Treader OPDS书库): draw the icon, build a folder with PyInstaller,
# optionally add the official Calibre (--calibre downloads the 64-bit MSI from Calibre's GitHub releases and only extracts it
# with msiexec /a, no install), write a readme and zip it. Run on Windows from opds-library/:
# python desktop/build.py [--calibre].
from __future__ import annotations

import argparse
import json
import os
import shutil
import stat
import subprocess
import sys
import urllib.request
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
NAME = "Treader OPDS书库"
VERSION = (ROOT / "VERSION").read_text(encoding="utf-8").strip()
BUILD = ROOT / "build"
DIST = ROOT / "dist"

README = """Treader OPDS书库 {v}

中文
1. 双击“Treader OPDS书库.exe”。第一次运行如果 Windows 防火墙询问，勾“专用网络”并允许。
2. 窗口顶上显示的书源地址（http://局域网IP:端口/opds）填到 Treader：书库右上角的网上书源，或 设置 › 内容来源。
3. 关窗口只是缩到右下角托盘，书源照常可用；在托盘图标上点“退出”才停。
数据都在这个文件夹的 data\\ 里，整个文件夹拷走就是搬家。calibre\\ 是自带的 Calibre（GPLv3），用来处理 MOBI、AZW3。

English
1. Double-click "Treader OPDS书库.exe". If Windows Firewall asks on first run, allow it on private networks.
2. Enter the catalog address shown at the top of the window (http://LAN-IP:port/opds) in Treader: the online sources
   button in the library, or Settings > Content sources.
3. Closing the window only hides it in the tray and the catalog keeps working; choose Quit on the tray icon to stop.
All data is in data\\ inside this folder; move the whole folder to move the library. calibre\\ is the bundled Calibre
(GPLv3), used for MOBI and AZW3.

한국어
1. "Treader OPDS书库.exe"를 더블클릭합니다. 처음 실행할 때 Windows 방화벽이 물으면 개인 네트워크에서 허용하세요.
2. 창 위쪽에 나오는 서재 주소(http://LAN-IP:포트/opds)를 Treader의 서재 오른쪽 위 온라인 서재, 또는 설정 › 콘텐츠
   소스에 입력합니다.
3. 창을 닫으면 트레이로 숨을 뿐 서재는 계속 동작합니다. 멈추려면 트레이 아이콘에서 '종료'를 고르세요.
데이터는 이 폴더의 data\\에 있으니 폴더째 옮기면 됩니다. calibre\\는 함께 들어 있는 Calibre(GPLv3)로 MOBI, AZW3 처리에
씁니다.

https://github.com/bidabrain/treader-eink/tree/main/opds-library
"""

CALIBRE_NOTE = """This folder holds the command-line part of calibre {v} (https://calibre-ebook.com), by Kovid Goyal and
contributors, licensed under the GNU General Public License v3 (https://www.gnu.org/licenses/gpl-3.0.html). The
files are unmodified; the GUI programs and libraries the command-line tools do not use were left out.
Source code: https://github.com/kovidgoyal/calibre/tree/v{v} and https://download.calibre-ebook.com/{v}/
Treader OPDS书库 only runs its command-line tools (ebook-meta, ebook-convert) as separate programs.
"""


def pyinstaller() -> Path:
    from app.desktop import write_ico
    BUILD.mkdir(exist_ok=True)
    ico = BUILD / "icon.ico"
    write_ico(ico)
    sep = ";"
    args = [
        sys.executable, "-m", "PyInstaller", "--noconfirm", "--clean", "--windowed", "--name", NAME,
        "--icon", str(ico), "--workpath", str(BUILD / "pyi"), "--distpath", str(DIST), "--specpath", str(BUILD),
        "--paths", str(ROOT),
        "--add-data", f"{ROOT / 'app' / 'templates'}{sep}app/templates",
        "--add-data", f"{ROOT / 'app' / 'static'}{sep}app/static",
        "--add-data", f"{ROOT / 'app' / 'i18n'}{sep}app/i18n",
        "--add-data", f"{ROOT / 'VERSION'}{sep}.",
        "--collect-submodules", "app", "--collect-submodules", "uvicorn",
        "--collect-all", "rapidocr_onnxruntime", "--collect-all", "webview", "--collect-all", "pymupdf",
        "--hidden-import", "pystray._win32",
        "--exclude-module", "tkinter",
        str(ROOT / "desktop" / "launcher.py"),
    ]
    subprocess.run(args, check=True, cwd=ROOT)
    out = DIST / NAME
    # 去掉用不到的大文件：OpenCV 的视频解码、pymupdf 的版面分析模型和开发文件。/ Drop large unused parts: OpenCV's
    # video decoding, pymupdf's layout models and development files.
    inner = out / "_internal"
    for f in inner.glob("cv2/opencv_videoio_ffmpeg*.dll"):
        f.unlink()
    for d in ("pymupdf/layout", "pymupdf/mupdf-devel"):
        shutil.rmtree(inner / d, ignore_errors=True)
    return out


def calibre(dest: Path) -> str:
    # 官方 MSI 管理员解包（只出文件）；CALIBRE_MSI 可以指向已经下好的文件。/ Administrative extract of the official MSI
    # (files only); CALIBRE_MSI may point at an already downloaded file.
    msi = os.environ.get("CALIBRE_MSI", "")
    if msi:
        ver = os.environ.get("CALIBRE_VERSION", "") or Path(msi).stem.rsplit("-", 1)[-1]
    else:
        # Calibre 在 GitHub 的正式发布里也放了同样的 MSI。/ Calibre's GitHub releases carry the same MSI.
        req = urllib.request.Request("https://api.github.com/repos/kovidgoyal/calibre/releases/latest",
                                     headers={"Accept": "application/vnd.github+json"})
        with urllib.request.urlopen(req, timeout=30) as r:
            rel = json.load(r)
        ver = rel["tag_name"].lstrip("v")
        asset = next(a for a in rel["assets"] if a["name"] == f"calibre-64bit-{ver}.msi")
        msi = str(BUILD / asset["name"])
        if not Path(msi).exists():
            print("download", asset["browser_download_url"])
            urllib.request.urlretrieve(asset["browser_download_url"], msi)
    target = BUILD / "calibre-msi"
    shutil.rmtree(target, ignore_errors=True)
    subprocess.run(["msiexec", "/a", str(Path(msi).resolve()), "/qn", f"TARGETDIR={target}"], check=True)
    exe = next(target.rglob("ebook-convert.exe"))
    if dest.exists():
        _remove(dest)
    shutil.copytree(exe.parent, dest)
    # 去掉只读属性，不然用户删文件夹会一直弹确认。/ Clear read-only flags, or deleting the folder keeps asking.
    for f in dest.rglob("*"):
        os.chmod(f, stat.S_IWRITE | stat.S_IREAD)
    prune_calibre(dest)
    (dest / "CALIBRE-LICENSE.txt").write_text(CALIBRE_NOTE.format(v=ver), encoding="utf-8")
    return ver


# 只留 ebook-meta、ebook-convert 在 EPUB / MOBI / AZW3 之间要用的：去掉图形界面的程序、编辑器的语法检查
# （LanguageTool）、Qt WebEngine（阅读器和 PDF 输出用）、朗读和音视频的库。测试见 tests/test_app.py 的 kindle 用例。
# / Keep only what ebook-meta and ebook-convert need between EPUB, MOBI and AZW3: drop the GUI programs, the
# editor's grammar checker (LanguageTool), Qt WebEngine (viewer and PDF output) and the speech and audio/video
# libraries. Covered by the kindle tests in tests/test_app.py.
KEEP_EXE = {"ebook-meta.exe", "ebook-convert.exe", "calibre-parallel.exe"}
DROP = ["app/resources/langtool", "app/translations/qtwebengine_locales", "app/resources/qtwebengine_*",
        "app/bin/Qt6WebEngine*", "app/bin/QtWebEngineProcess.exe", "app/bin/pyqt6.QtWebEngine*",
        "app/bin/onnxruntime*", "app/bin/DirectML.dll", "app/bin/avcodec-*", "app/bin/avdevice-*",
        "app/bin/avfilter-*", "app/bin/avformat-*", "app/bin/avutil-*", "app/bin/swresample-*", "app/bin/swscale-*",
        "app/bin/opengl32sw.dll"]


def _remove(path: Path) -> None:
    # MSI 解出来的文件是只读的，先去掉只读再删。/ Files from the MSI are read-only; clear that before deleting.
    def writable(func, p, _exc):
        os.chmod(p, stat.S_IWRITE)
        func(p)
    if path.is_dir():
        shutil.rmtree(path, onexc=writable)
    else:
        os.chmod(path, stat.S_IWRITE)
        path.unlink()


def prune_calibre(dest: Path) -> None:
    for f in dest.glob("*.exe"):
        if f.name not in KEEP_EXE:
            _remove(f)
    for pattern in DROP:
        for f in dest.glob(pattern):
            _remove(f)


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--calibre", action="store_true", help="bundle the official Calibre")
    ap.add_argument("--no-zip", action="store_true")
    a = ap.parse_args()
    if (DIST / NAME).exists():
        _remove(DIST / NAME)
    out = pyinstaller()
    if a.calibre:
        print("calibre", calibre(out / "calibre"))
    (out / "README.txt").write_text(README.format(v=VERSION), encoding="utf-8-sig")
    if a.no_zip:
        return
    zpath = DIST / f"treader-opds-library-windows-x64-{VERSION}.zip"
    zpath.unlink(missing_ok=True)
    with zipfile.ZipFile(zpath, "w", zipfile.ZIP_DEFLATED, compresslevel=6) as z:
        for f in sorted(out.rglob("*")):
            if f.is_file():
                z.write(f, Path(NAME) / f.relative_to(out))
    print(zpath, round(zpath.stat().st_size / 1e6, 1), "MB")


if __name__ == "__main__":
    main()
