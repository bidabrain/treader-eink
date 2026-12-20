# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：测试用临时数据目录，任务在测试里同步跑（不起后台线程）。
# English: A temporary data directory for tests; jobs run synchronously in the test (no background thread).
import io
import os
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
os.environ.setdefault("OPDS_LIBRARY_DATA", tempfile.mkdtemp(prefix="opds-library-test-"))
os.environ.setdefault("OPDS_LIBRARY_WORKERS", "2")

import pytest  # noqa: E402
from PIL import Image, ImageDraw  # noqa: E402


def page_png(text: str, size=(900, 1300), color=False, wide=False) -> bytes:
    w, h = (size[1] * 3 // 2, size[1]) if wide else size
    im = Image.new("RGB", (w, h), (250, 240, 230) if color else (255, 255, 255))
    d = ImageDraw.Draw(im)
    d.rectangle((60, 60, w - 60, h - 60), outline=(20, 20, 20), width=6)
    d.ellipse((w // 4, h // 4, 3 * w // 4, h // 2), fill=(200, 30, 30) if color else (90, 90, 90))
    d.text((100, h - 200), text, fill=(0, 0, 0))
    buf = io.BytesIO()
    im.save(buf, "PNG")
    return buf.getvalue()


@pytest.fixture
def png():
    return page_png
