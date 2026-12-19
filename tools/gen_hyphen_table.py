#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
# 中文：从 Knuth 的 Plain TeX 英文断词表（hyphen.tex，Debian texlive-base 里有）生成 main/book/hyphen_en_table.h：
# 模式按去掉数字后的字母排序存成一串，另有例外词表。生成的文件改了名字，符合原文件“改动后不得叫 hyphen.tex”的许可。
# English: Generate main/book/hyphen_en_table.h from Knuth's Plain TeX English hyphenation table (hyphen.tex, in
# Debian's texlive-base): patterns sorted by their letters without digits, packed in one string, plus the exception
# words. The output has a different name, as the original's license requires of modified copies.
#
#   apt-get install --no-install-recommends texlive-base
#   python3 tools/gen_hyphen_table.py /usr/share/texlive/texmf-dist/tex/generic/hyphen/hyphen.tex
#
# 冻结：生成产物勿手改。/ Frozen: Do not edit generated output by hand.
import re
import sys
from pathlib import Path

src = Path(sys.argv[1]).read_text(encoding='latin-1')
notice = [line for line in src.splitlines()[:4] if line.startswith('%')]


def block(name):
    m = re.search(r'\\' + name + r'\{(.*?)\}', src, re.S)
    body = re.sub(r'%[^\n]*', '', m.group(1))
    return body.split()


patterns = block('patterns')
exceptions = block('hyphenation')
assert all(re.fullmatch(r'[a-z.0-9]+', p) for p in patterns), 'unexpected pattern characters'
assert all(re.fullmatch(r'[a-z-]+', e) for e in exceptions), 'unexpected exception characters'
letters = lambda p: re.sub(r'\d', '', p)
patterns.sort(key=letters)
keys = [letters(p) for p in patterns]
assert len(set(keys)) == len(keys), 'duplicate pattern letters'
pool, offsets = '', []
for p in patterns:
    offsets.append(len(pool))
    pool += p + '\0'
assert len(pool) < 65536
longest = max(len(k) for k in keys)

out = Path(__file__).resolve().parents[1] / 'main/book/hyphen_en_table.h'
lines = ['/* SPDX-FileCopyrightText: 2026 Treader contributors',
         ' * SPDX-License-Identifier: Apache-2.0',
         ' * 中文：生成的英文断词模式表，运行 tools/gen_hyphen_table.py。来源是 Knuth 的 Plain TeX hyphen.tex，原文件说明：',
         ' * English: Generated English hyphenation patterns; run tools/gen_hyphen_table.py. Derived from Knuth\'s Plain TeX',
         ' * hyphen.tex, whose notice reads:']
lines += [' *   ' + n.lstrip('% ').rstrip() for n in notice]
lines += [' * 冻结：勿手改。/ Frozen: Do not edit by hand.', ' */', '#pragma once', '#include <stdint.h>',
          f'#define HYPHEN_EN_PATTERNS {len(patterns)}', f'#define HYPHEN_EN_LONGEST {longest}',
          f'#define HYPHEN_EN_EXCEPTIONS {len(exceptions)}']


def c_string(s):
    return '"' + s.replace('\0', '\\000') + '"'


lines.append('static const char s_hyphen_pool[] =')
chunk = 96
for i in range(0, len(pool), chunk):
    lines.append('    ' + c_string(pool[i:i + chunk]))
lines[-1] += ';'
lines.append(f'static const uint16_t s_hyphen_offsets[{len(offsets)}] = {{')
for i in range(0, len(offsets), 16):
    lines.append('    ' + ','.join(str(x) for x in offsets[i:i + 16]) + ',')
lines.append('};')
lines.append(f'static const char* const s_hyphen_exceptions[{len(exceptions)}] = {{')
for i in range(0, len(exceptions), 6):
    lines.append('    ' + ', '.join(c_string(e) for e in exceptions[i:i + 6]) + ',')
lines.append('};')
out.write_text('\n'.join(lines) + '\n', encoding='utf-8')
print(f'{out}: {len(patterns)} patterns, {len(exceptions)} exceptions, {len(pool)} pool bytes, longest {longest}')
