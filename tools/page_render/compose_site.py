# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
# 网站介绍页的设备图：把演示渲染（build/page-render-demo，真实页面代码画的，三种界面语言）一张张装进设备外框，
# 写成透明底的 WebP，放到 docs/images/gallery/<语言>/（发布网站时拷进 site/img/gallery）。还拼首屏的三台设备（hero）和显示大小的对比（sizes）。
# 先画演示页：OUT=build/page-render-demo bash tools/page_render/run.sh demo_book demo_comic … home stats opds
# 用法（仓库根，需要 Pillow）：python tools/page_render/compose_site.py
# Device pictures for the site's intro page: put each demo render (build/page-render-demo, drawn by the real page
# code in all three UI languages) in a device frame and write it as a transparent WebP into
# docs/images/gallery/<language>/ (copied into site/img/gallery when the site is published), plus the three-device hero and the display size comparison (sizes). Draw the demo
# pages first: OUT=build/page-render-demo bash tools/page_render/run.sh demo_book demo_comic … home stats opds.
# Usage (repository root, needs Pillow): python tools/page_render/compose_site.py
import os

from PIL import Image, ImageDraw

SRC = os.environ.get("SITE_SRC", "build/page-render-demo")
OUT = os.environ.get("SITE_OUT", "docs/images/gallery")
LANGS = ["zh", "en", "ko"]

# 画廊：输出名 → 渲染图。顺序和介绍页一致。/ Gallery: output name → render, in the intro page's order.
GALLERY = {
    "home": "home/normal_100.png",
    "shelf": "demo_book/shelf_100.png",
    "reader": "demo_book/reader_100.png",
    "typeset": "demo_book/ui3_100.png",
    "stats": "stats/year_100.png",
    "comics": "demo_comic/shelf_100.png",
    "comic-reader": "demo_comic/reader_100.png",
    "opds": "opds/feed_100.png",
    "transfer": "demo_transfer/home_100.png",
    "usb": "demo_usb/running_100.png",
    "lock": "demo_lock/ui5_100.png",
    "settings": "demo_settings/home_100.png",
    "update": "demo_update/ui68_100.png",
}
# 同样的界面装进 Metalio E-Ink4-Plus 的机身（屏幕一样是 684×1216），文件名前加 m-。/ The same screens in the Metalio
# E-Ink4-Plus body (the same 684x1216 panel), named with an m- prefix.
METALIO = ["home", "shelf", "reader", "comics", "transfer", "lock", "settings"]
HERO = ["demo_book/shelf_100.png", "home/normal_100.png", "demo_comic/shelf_100.png"]
SIZES = ["demo_book/shelf_100.png", "demo_book/shelf_145.png"]

BODY = (246, 246, 243)
EDGE = (206, 208, 212)


def device(screen, width):
    """一台阅读器：圆角机身、窄边、下巴略宽。/ One reader: rounded body, slim bezel, a slightly wider chin."""
    pad = max(8, width // 26)
    chin = pad * 2
    sw = width - 2 * pad
    sh = round(sw * 1216 / 684)
    h = sh + pad + chin
    radius = max(16, width // 12)
    body = Image.new("RGBA", (width, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(body)
    d.rounded_rectangle((0, 0, width - 1, h - 1), radius, fill=BODY, outline=EDGE, width=max(2, width // 300))
    shot = screen.convert("RGB").resize((sw, sh), Image.LANCZOS)
    body.paste(shot, (pad, pad))
    # 屏幕四周一圈细线，像玻璃下的屏边。/ A hairline around the panel, like its edge under the glass.
    d.rectangle((pad - 1, pad - 1, pad + sw, pad + sh), outline=(196, 198, 202))
    return body


def metalio(screen, width):
    """Metalio E-Ink4-Plus：白机身，屏幕外一圈灰边，下巴宽，左边橙色圆键、右边两个胶囊键，右侧三个橙色侧键。
    Metalio E-Ink4-Plus: a white body, a gray band around the panel, a wide chin with an orange round key on the left
    and two pill keys on the right, and three orange side keys on the right edge."""
    k = width / 250
    keys = round(5 * k)
    w = width - keys
    pad, band = round(11 * k), round(6 * k)
    sw = w - 2 * pad - 2 * band
    sh = round(sw * 1216 / 684)
    chin = round(50 * k)
    h = pad + sh + 2 * band + chin
    body = Image.new("RGBA", (width, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(body)
    for top, hh in [(0.2, 0.08), (0.33, 0.21), (0.6, 0.07)]:
        d.rounded_rectangle((w - keys * 2, round(h * top), width - 1, round(h * (top + hh))), keys, fill=(232, 137, 43))
    d.rounded_rectangle((0, 0, w - 1, h - 1), round(20 * k), fill=(250, 250, 248), outline=EDGE, width=max(2, width // 300))
    d.rounded_rectangle((pad, pad, w - pad - 1, pad + sh + 2 * band - 1), round(6 * k), fill=(226, 228, 232))
    shot = screen.convert("RGB").resize((sw, sh), Image.LANCZOS)
    body.paste(shot, (pad + band, pad + band))
    cy = h - chin // 2
    r = round(10 * k)
    d.ellipse((round(25 * k) - r, cy - r, round(25 * k) + r, cy + r), fill=(232, 137, 43))
    pw, ph = round(36 * k), round(16 * k)
    for i in range(2):
        x1 = w - round(15 * k) - i * (pw + round(8 * k))
        d.rounded_rectangle((x1 - pw, cy - ph // 2, x1, cy + ph // 2), ph // 2, fill=(220, 222, 226))
    return body


def load(lang, path):
    base = SRC if lang == "zh" else os.path.join(SRC, lang)
    return Image.open(os.path.join(base, path))


def save(img, path):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    img.save(path, "WEBP", quality=88, method=6)
    print("wrote", path, os.path.getsize(path) // 1024, "KB")


def hero(lang):
    """三台并排，中间那台在前、高一点；透明底，阴影交给网页。/ Three side by side, the middle one in front and
    higher; transparent, with the shadow left to the page."""
    w_side, w_mid, overlap = 520, 600, 90
    side = [device(load(lang, p), w_mid if i == 1 else w_side) for i, p in enumerate(HERO)]
    W = w_side * 2 + w_mid - 2 * overlap
    H = side[1].height + 40
    canvas = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    canvas.alpha_composite(side[0], (0, 40 + (side[1].height - side[0].height)))
    canvas.alpha_composite(side[2], (W - w_side, 40 + (side[1].height - side[2].height)))
    canvas.alpha_composite(side[1], (w_side - overlap, 0))
    return canvas


def sizes(lang):
    """正常和特大两档并排。/ Normal and largest side by side."""
    a, b = (device(load(lang, p), 520) for p in SIZES)
    canvas = Image.new("RGBA", (a.width + b.width + 60, a.height), (0, 0, 0, 0))
    canvas.alpha_composite(a, (0, 0))
    canvas.alpha_composite(b, (a.width + 60, 0))
    return canvas


def main():
    for lang in LANGS:
        for name, path in GALLERY.items():
            save(device(load(lang, path), 640), os.path.join(OUT, lang, name + ".webp"))
        for name in METALIO:
            save(metalio(load(lang, GALLERY[name]), 640), os.path.join(OUT, lang, "m-" + name + ".webp"))
        save(hero(lang), os.path.join(OUT, lang, "hero.webp"))
        save(sizes(lang), os.path.join(OUT, lang, "sizes.webp"))


if __name__ == "__main__":
    main()
