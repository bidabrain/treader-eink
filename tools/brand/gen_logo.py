# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
# 中文：生成 Treader 2.0 logo（竖版、横版 SVG）：书形格架加源样圆体转成曲线的 “treader” 和 Noto Sans CJK 900 的上标 “2.0”。
# 在仓库根运行：python tools/brand/gen_logo.py docs/images/brand（需要 fonttools）。
# English: Generate the Treader 2.0 logo (vertical and horizontal SVG): the book lattice, "treader" outlined from
# Resource Han Rounded and a superscript "2.0" from Noto Sans CJK at 900. Run from the repository root:
# python tools/brand/gen_logo.py docs/images/brand [main/assets] (needs fonttools; with main/assets also cairosvg).
import sys
from fontTools.ttLib import TTFont
from fontTools.pens.svgPathPen import SVGPathPen
from fontTools.pens.boundsPen import BoundsPen
from fontTools.pens.transformPen import TransformPen
from fontTools.varLib.instancer import instantiateVariableFont
out=sys.argv[1]
reg=TTFont('sdcard/fonts/ResourceHanRoundedSC-Medium.ttf')
bold=instantiateVariableFont(TTFont('sdcard/fonts/NotoSansCJKsc-VF.ttf'),{'wght':900})
def run(font,text,track=0.0):
    gs=font.getGlyphSet(); cmap=font.getBestCmap(); upm=font['head'].unitsPerEm
    x=0; items=[]
    for i,ch in enumerate(text):
        g=cmap[ord(ch)]; items.append((g,x)); x+=font['hmtx'][g][0]+(track*upm if i<len(text)-1 else 0)
    bp=BoundsPen(gs)
    for g,ox in items: gs[g].draw(TransformPen(bp,(1,0,0,1,ox,0)))
    return gs,items,bp.bounds,upm   # bounds in font units, y up
def path(font,text,size,x,base,track=0.0):
    gs,items,b,upm=run(font,text,track); s=size/upm
    pen=SVGPathPen(gs)
    for g,ox in items: gs[g].draw(TransformPen(pen,(s,0,0,-s,x+ox*s,base)))
    return pen.getCommands(),(x+b[0]*s,base-b[3]*s,x+b[2]*s,base-b[1]*s)
def size_for_height(font,text,h):
    _,_,b,upm=run(font,'td'); return h*upm/(b[3]-b[1]) if False else h*upm/b[3]   # ascender top above baseline
# mark (lattice) in its own units, bbox incl. stroke
MARK='''<g fill="none" stroke-linecap="round" stroke-linejoin="round" transform="translate({tx},{ty}) scale({s})"><path d="M63 45 L140 22 L217 45" stroke="#8a8a8a" stroke-width="12"/><g stroke="#1a1a1a" stroke-width="18"><path d="M140 42 L46 68 L46 210 L140 184 Z"/><path d="M140 42 L234 68 L234 210 L140 184"/><path d="M46 68 L140 184 L234 68"/></g></g>'''
MX0,MY0,MX1,MY1=37,16,243,219   # lattice incl. half strokes (gray line top 22-6)
MW,MH=MX1-MX0,MY1-MY0
TRACK=-0.01
def word(x,base,asc):
    sz=size_for_height(reg,'t',asc)
    d,bb=path(reg,'treader',sz,x,base,TRACK)
    ss=asc*0.36/ (run(bold,'2')[2][3]/bold['head'].unitsPerEm)   # 2.0 digit height = 34% of ascender
    d2,bb2=path(bold,'2.0',ss,bb[2]+asc*0.06,bb[1]+ (run(bold,'2')[2][3]/bold['head'].unitsPerEm)*ss)
    return f'<path fill="#8a8a8a" d="{d}"/><path fill="#1a1a1a" d="{d2}"/>',bb,bb2
def svg(w,h,body,name):
    # 背景透明；另出一份深色模式用的 -dark（格架和 2.0 换浅色）。/ Transparent background; a -dark copy for dark
    # mode swaps the lattice and 2.0 to a light ink.
    doc=f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w:.0f} {h:.0f}" role="img"><title>Treader 2.0</title>{body}</svg>\n'
    open(f'{out}/{name}.svg','w').write(doc)
    open(f'{out}/{name}-dark.svg','w').write(doc.replace('#1a1a1a','#f2f2f2').replace('#8a8a8a','#9c9c9c'))
# horizontal: mark height H; ascender = 0.66 H, vertically centered on the black lattice; gap 0.16 H
H=240; s=H/MH; pad=24
mark=MARK.format(tx=pad-MX0*s,ty=pad-MY0*s,s=round(s,4))
asc=(219-33)*s; top=pad+(33-MY0)*s; base=top+asc
x=pad+MW*s+MW*s*0.2
wd,bb,bb2=word(x,base,asc)
svg(bb2[2]+pad,H+2*pad,mark+wd,'treader-logo-horizontal')
# vertical: wordmark width = 1.2 x mark width, gap 0.14 H under the mark
MWv=280; s=MWv/MW; Hm=MH*s
asc0=100; _,bbt,bb2t=word(0,asc0,asc0); full=bb2t[2]-bbt[0]
asc=asc0*MWv*1.35/full
tw=full*asc/asc0; W=max(MWv,tw)+2*pad
mark=MARK.format(tx=(W-MWv)/2-MX0*s,ty=pad-MY0*s,s=round(s,4))
top=pad+Hm+Hm*0.14; base=top+asc
wd,bb,bb2=word((W-tw)/2,base,asc)
svg(W,base+asc*0.05+pad+asc*0.25,mark+wd,'treader-logo-vertical')
print('ok')

# ---- 固件用的位图 / Firmware bitmaps ----
# 每像素一个字节：高 4 位灰度（0 黑 15 白）、低 4 位不透明度（0 透明 15 不透明），前面 4 字节是宽、高（u16 小端）。
# 透明背景，画到任何底色上都没有白块。需要 cairosvg（和 libcairo）。
# One byte a pixel: gray in the high nibble (0 black, 15 white), opacity in the low nibble (0 clear, 15 solid), after a
# 4-byte header of width and height (u16 little-endian). The background is transparent, so no white box on any fill.
# Needs cairosvg (and libcairo).
def export_bin(svgfile, width, dest):
    import io, struct, cairosvg
    from PIL import Image
    png = cairosvg.svg2png(url=svgfile, output_width=width)
    im = Image.open(io.BytesIO(png)).convert('RGBA')
    w, h = im.size
    data = bytearray(struct.pack('<HH', w, h))
    for r, g, b, a in im.get_flattened_data():
        gray = (r * 299 + g * 587 + b * 114) // 1000
        data.append(((gray * 15 + 127) // 255) << 4 | ((a * 15 + 127) // 255))
    open(dest, 'wb').write(bytes(data))

if len(sys.argv) > 2:
    assets = sys.argv[2]
    export_bin(f'{out}/treader-logo-vertical.svg', 300, f'{assets}/logo_v.bin')
    export_bin(f'{out}/treader-logo-horizontal.svg', 420, f'{assets}/logo_h.bin')
