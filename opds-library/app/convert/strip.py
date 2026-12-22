# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：竖长条漫画（WEBTOON）切页，照 Treader 1.x 的 WEBTOON 服务器：原图按顺序喂进来，缩到页面宽度、转灰度，在分镜
# 之间的空白处按页面高度切。切点在目标高度往上那段里找：整行几乎一个颜色（纯白或纯黑留白）的算空白，选最宽一条空白带
# 的中间切，没有空白才硬切。页首超过 40 行的空白压到 20 行，整页空白的不要，最后太矮的一截并进上一页。内部只留不到
# 两屏高的缓冲。切好的页再交给 comic.py 照常做色阶、抖动和打包。别的来源的图按形状判断（looks_like_strip）。
# English: Page cutting for tall-strip comics (WEBTOON), after Treader 1.x's WEBTOON server. Source images are fed in
# order, scaled to the page width and turned gray, then cut at the page height in the gaps between panels. The cut is
# searched in the band above the target height: rows of nearly one colour (white or black gutters) count as blank and
# the middle of the widest blank run wins; without one the page is cut hard. Over 40 blank rows at a page top shrink
# to 20, all-blank pages are dropped and a very short tail joins the previous page. Only a buffer under two screens
# tall is kept. The pages then go through comic.py's levels, dithering and packing as usual. Images from other
# sources are judged by their shape (looks_like_strip).
from __future__ import annotations

from pathlib import Path
from typing import Callable

from PIL import Image

from .comic import open_gray

BLANK_COST = 1            # 一行的“墨”不超过它就算空白 / A row with at most this much ink counts as blank
SEARCH_FROM = 0.6         # 从目标高度的 60% 开始找切点 / Search for a cut from 60% of the target height
TOP_KEEP = 20             # 页首空白最多留几行 / Most blank rows kept at a page top
TOP_TRIM_FROM = 40        # 页首空白超过这么多行才压 / Only trim when the top blank run exceeds this
STRIP_RATIO = 2.0         # 高宽比的中位数超过它就当竖长条 / A median height/width ratio above this means tall strips


def looks_like_strip(files: list[Path]) -> bool:
    # 照 1.x 的 AutoPager 按图片形状判断是不是竖长条，但看全部图（只读文件头，很快），封面那种单张普通图不会带偏。
    # / Decide whether images are tall strips by their shape, as 1.x's AutoPager did, but over every image (headers
    # only, so it is quick) so a single ordinary cover cannot tip the result.
    ratios = []
    for f in files:
        try:
            with Image.open(f) as im:
                ratios.append(im.height / max(1, im.width))
        except Exception:
            continue
    if not ratios:
        return False
    ratios.sort()
    return ratios[len(ratios) // 2] > STRIP_RATIO


class Pager:
    # 原图进，页面出。sink 非空时，切好的页（除了最后两页，收尾要合并）马上交给它。/ Source images in, pages out.
    # With a sink, finished pages (all but the last two, which the tail merge may need) go to it at once.

    def __init__(self, width: int, height: int, sink: Callable[[Image.Image], None] | None = None):
        self.w, self.h = width, height
        self.sink = sink
        self.buf: Image.Image | None = None
        self.pages: list[Image.Image] = []
        self.count = 0

    def _costs(self, y0: int, y1: int) -> list[int]:
        # 每行有多少“墨”（0～255）：白底上的深色和黑底上的浅色取少的那个。/ Ink per row (0-255): the smaller of dark
        # pixels on white and light pixels on black.
        y1 = min(y1, self.buf.height)
        if y1 <= y0:
            return []
        strip = self.buf.crop((0, y0, self.w, y1))
        dark = strip.point(lambda v: 255 if v < 225 else 0).resize((1, y1 - y0), Image.Resampling.BOX)
        light = strip.point(lambda v: 255 if v > 30 else 0).resize((1, y1 - y0), Image.Resampling.BOX)
        return [min(a, b) for a, b in zip(dark.tobytes(), light.tobytes())]

    def _trim_top(self) -> None:
        costs = self._costs(0, min(self.buf.height, self.h))
        n = 0
        while n < len(costs) and costs[n] <= BLANK_COST:
            n += 1
        if TOP_TRIM_FROM < n < self.buf.height:
            self.buf = self.buf.crop((0, n - TOP_KEEP, self.w, self.buf.height))

    def _cut_at(self) -> int:
        start = int(self.h * SEARCH_FROM)
        costs = self._costs(start, self.h + 1)
        if not costs:
            return self.h
        limit = min(costs) + 2
        best, best_len, run = self.h, 0, 0
        for i, c in enumerate(costs):
            if c <= limit:
                run += 1
                # 同样宽取更靠下的（页面更满）。/ On a tie take the lower run (a fuller page).
                if run >= best_len:
                    best_len, best = run, start + i - run // 2
            else:
                run = 0
        return max(1, best)

    def _emit(self, cut: int) -> None:
        page = self.buf.crop((0, 0, self.w, cut))
        if max(self._costs(0, cut), default=0) > BLANK_COST:
            self.pages.append(page)
            self.count += 1
            if self.sink and len(self.pages) > 2:
                self.sink(self.pages.pop(0))
        self.buf = self.buf.crop((0, cut, self.w, self.buf.height))

    def feed_image(self, im: Image.Image) -> None:
        im = im.convert("L")
        if im.width != self.w:
            im = im.resize((self.w, max(1, round(im.height * self.w / im.width))), Image.Resampling.LANCZOS)
        if self.buf is None:
            self.buf = im
        else:
            joined = Image.new("L", (self.w, self.buf.height + im.height), 255)
            joined.paste(self.buf, (0, 0))
            joined.paste(im, (0, self.buf.height))
            self.buf = joined
        self._drain(final=False)

    def feed(self, data: bytes) -> None:
        self.feed_image(open_gray(data))

    def _drain(self, final: bool) -> None:
        while self.buf is not None and self.buf.height > 0:
            self._trim_top()
            if not final and self.buf.height < self.h + 4:
                return
            if self.buf.height <= self.h:
                self._emit(self.buf.height)
                return
            self._emit(self._cut_at())

    def finish(self) -> list[Image.Image]:
        # 收尾，返回还没交给 sink 的页。/ Finish and return the pages not yet given to the sink.
        self._drain(final=True)
        if len(self.pages) >= 2 and self.pages[-1].height < self.h * 0.15:
            a, b = self.pages[-2], self.pages.pop()
            merged = Image.new("L", (self.w, a.height + b.height), 255)
            merged.paste(a, (0, 0))
            merged.paste(b, (0, a.height))
            self.pages[-1] = merged
            self.count -= 1
        out, self.pages = self.pages, []
        if self.sink:
            for p in out:
                self.sink(p)
            return []
        return out
