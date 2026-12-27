#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 mindreset
# SPDX-License-Identifier: Apache-2.0
"""驻留字宽测量回归，不允许访问字形轮廓。/ Resident advance regression without outline access."""
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SOURCE = (ROOT / 'main/font/ttf_font.c').read_text(encoding='utf-8')

def function(name):
    match = re.search(r'^static [^\n]+\b' + name + r'\([^\n]*\) \{', SOURCE, re.M)
    assert match
    at, depth = match.end(), 1
    while depth:
        depth += (SOURCE[at] == '{') - (SOURCE[at] == '}')
        at += 1
    return SOURCE[match.start():at]

unit = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#include <math.h>
#include <stdbool.h>
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
static stbtt_fontinfo font_info;
// 常规字重、没有可变字体字重表：不加粗。测试字符串里没有韩文，韩文回退一律不用。
// Regular weight and no variable-weight table: no emboldening. The strings hold no Hangul, so the Korean fallback
// never applies.
static bool gvar_ready;
static int current_weight = 400, intrinsic_weight = 400;
static stbtt_fontinfo ko_info;
static int ko_glyph(uint32_t codepoint) { (void)codepoint; return 0; }
'''
# 窄弯引号的码位和表照源码取。/ The narrow curly quote code points and table come from the sources.
HEADER = (ROOT / 'main/font/ttf_font.h').read_text(encoding='utf-8')
unit += '\n'.join(re.findall(r'^#define TTF_NARROW_\w+.*$', HEADER, re.M)) + '\n'
unit += re.search(r'^typedef struct \{[^}]*\} narrow_quote_t;\n.*\n.*\n', SOURCE, re.M).group(0)
for name in ['decode_utf8', 'narrow_quote', 'glyph_index', 'bitmap_weight_strength', 'ko_bold_px', 'measure_width']:
    unit += function(name) + '\n'
unit += r'''
int main(int argc,char** argv) {
    for(int a=1;a<argc;++a) {
        FILE* f=fopen(argv[a],"rb");assert(f);fseek(f,0,SEEK_END);long len=ftell(f);rewind(f);
        unsigned char* data=malloc((size_t)len);assert(data);assert(fread(data,1,(size_t)len,f)==(size_t)len);fclose(f);
        assert(stbtt_InitFont(&font_info,data,0));
        const char* strings[]={"","Wi 0123","甲乙丙丁 世界 小纸 Pico","继续上次阅读？"};
        for(int px=12;px<=80;px+=4) for(unsigned i=0;i<sizeof(strings)/sizeof(strings[0]);++i) {
            int expected=0;float scale=stbtt_ScaleForPixelHeight(&font_info,(float)px);
            const char* at=strings[i];
            while(*at){int advance,lsb;stbtt_GetCodepointHMetrics(&font_info,(int)decode_utf8(&at),&advance,&lsb);expected+=(int)lroundf(advance*scale);}
            int glyf=font_info.glyf,loca=font_info.loca;
            font_info.glyf=font_info.loca=INT_MAX;
            assert(measure_width(px,strings[i])==expected);
            font_info.glyf=glyf;font_info.loca=loca;
        }
        // 窄弯引号：有裁好的宽度就用它，没有就用换到的字形的宽度。/ Narrow quotes: the trimmed width when set, else the
        // swapped glyph's own.
        const char* narrow="\xF4\x8F\xBC\x81";   // U+10FF01，窄的 ’ / the narrow ’
        const float scale=stbtt_ScaleForPixelHeight(&font_info,48.0f);
        int advance,lsb;
        s_narrow[1]=(narrow_quote_t){.gid=stbtt_FindGlyphIndex(&font_info,'i')};
        stbtt_GetCodepointHMetrics(&font_info,'i',&advance,&lsb);
        assert(measure_width(48,narrow)==(int)lroundf(advance*scale));
        s_narrow[1].advance=200;
        assert(measure_width(48,narrow)==(int)lroundf(200*scale));
        s_narrow[1]=(narrow_quote_t){0};
        free(data);
    }
    puts("resident font metrics: builtin/full fonts, mixed text and 18 sizes pass without outline access");
}
'''
with tempfile.TemporaryDirectory(prefix='font-metrics-') as temp:
    path = Path(temp)
    (path / 'test.c').write_text(unit, encoding='utf-8')
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-Imain/font',str(path / 'test.c'),'-lm','-o',str(path / 'test')],cwd=ROOT,check=True)
    subprocess.run([str(path / 'test'),str(ROOT / 'main/assets/builtin.ttf'),str(ROOT / 'sdcard/fonts/ChillDuanSansVF.ttf')],check=True)
