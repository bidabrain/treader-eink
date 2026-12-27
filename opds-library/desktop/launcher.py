# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：PyInstaller 的入口：Windows 桌面版（Treader OPDS书库），实际逻辑在 app/desktop.py。
# English: The PyInstaller entry point for the Windows desktop app (Treader OPDS书库); the logic is in app/desktop.py.
import multiprocessing

if __name__ == "__main__":
    # 漫画转换的进程池在打包后的 exe 里也能起子进程。/ Lets the comic process pool start workers from the frozen exe.
    multiprocessing.freeze_support()
    from app.desktop import main
    main()
