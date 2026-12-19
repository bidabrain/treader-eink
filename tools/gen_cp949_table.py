#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
# 中文：用 Python 的 cp949 codec 生成 CP949（KS X 1001 加 UHC 扩展）表，另附一张常用汉字表，给 GBK / CP949 猜编码用。
# English: Generate the CP949 table (KS X 1001 plus the UHC extension) with Python's cp949 codec, and a common Han
# character list used to tell GBK from CP949.
# 冻结：生成产物勿手改。/ Frozen: Do not edit generated output by hand.
from pathlib import Path

out = Path(__file__).resolve().parents[1] / 'main/book/cp949_table.h'
values = []
for lead in range(0x81, 0xff):
    for trail in range(0x41, 0xff):
        try:
            values.append(ord(bytes([lead, trail]).decode('cp949')))
        except UnicodeDecodeError:
            values.append(0xfffd)
assert len(values) == 126 * 190

# 现代中文里最常用的一批汉字（按频率大致排的前几百个），只用来打分。/ The most frequent Han characters in modern Chinese
# (roughly the top few hundred), used only for scoring.
COMMON = (
    '的一是不了人我在有他这中大来上国个到说们为子和你地出道也时年得就那要下以生会自着去之过家学对可她里后小么心多天'
    '而能好都然没日于起还发成事只作当想看文无开手十用主行方又如前所本见经头面公同三已老从动两长知民样现分将外但身些'
    '与高意进把法此实回二理美点月明其种声全工己话儿者向情部正名定女问力机给等几很业最间新什打便位因重被走电四第门相'
    '次东政海口使教西再平真听世气信北少关并内加化由却代军产入先山五太水万市眼体别处总才场师书比住员九笑性通目华报立'
    '马命张活难神数件安表原车白应路期叫死常提感金何更反合放做系计或司利受光王果亲界及今京务制解各任至清物台象记边共'
    '风战干接它许八特觉望直服毛林题建南度统色字请交爱让认算论百吃义科怎元社术结六功指思非流每青管夫连远资队跟带花快'
    '条院变联言权往展该领传近留红治决周保达办运武半候七必城父强步完革深区即求品士转量空甚众技轻程告江语英基派满式李'
    '息写呢识极令黄德收脸钱党倒未持取设始版双历越史商千片容研像找友孩站广改议形委早房音火际则首单据导影失拿网香似斯'
    '专石若兵弟谁校读志飞观争究包组造落视济喜离虽坐集编宝谈府拉黑且随格尽剑讲布杀微怕母调局根曾准团段终乐切级克精哪'
    '官示冷域试照病整阿雪夜春秋冬风云雨花草树鸟鱼走跑跳吗吧啊呀哦嗯着过的地得么呢这那哪谁怎样为什么因为所以但是如果'
    '虽然可是还是或者已经正在曾经将要应该需要可能一定一些一点一下一起一直一样一切起来下去出来回来进去过来上来'
)
common = sorted(set(ord(c) for c in COMMON if '一' <= c <= '鿿'))

header = '''/* SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 中文：生成的 CP949 表和常用汉字表，运行 tools/gen_cp949_table.py。
 * English: Generated CP949 table and common Han list; run tools/gen_cp949_table.py.
 * 冻结：勿手改。/ Frozen: Do not edit by hand.
 */
#pragma once
#include <stdint.h>
'''
body = 'static const uint16_t s_cp949_table[23940] = {\n'
body += ''.join('    ' + ','.join(f'0x{x:04x}' for x in values[i:i + 16]) + ',\n' for i in range(0, len(values), 16))
body += '};\n'
body += f'static const uint16_t s_common_han[{len(common)}] = {{\n'
body += ''.join('    ' + ','.join(f'0x{x:04x}' for x in common[i:i + 16]) + ',\n' for i in range(0, len(common), 16))
body += '};\n'
out.write_text(header + body, encoding='utf-8')
print(f'{out}: {len(values) * 2} table bytes, {len(common)} common Han characters')
