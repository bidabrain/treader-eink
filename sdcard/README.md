# TF 卡模板 / TF card template

把**本文件夹里的全部内容**（不是 `sdcard` 这个文件夹本身）复制到 FAT32 格式 TF 卡的根目录，就是 Treader 需要的完整结构：

Copy **everything inside this folder** (not the `sdcard` folder itself) to the root of a FAT32 TF card.

```
TF 卡根目录/
├── books/          放 TXT、EPUB
├── comics/         放 CBZ 漫画；一部漫画的多话放进同一个子文件夹
├── fonts/          默认字体 ResourceHanRoundedSC-Medium.ttf（源样圆体，中英韩全字，必需，否则缺字）；ChillDuanSansVF.ttf、NotoSansCJKsc-VF.ttf（可选，在设备“字体”页选用）；自己的 TTF 也放这里
├── ime/            拼音词库 pinyin-v1.bin（输入中文必需）
├── dict/           长按查词用的 StarDict 字典，一本一个文件夹，已带四本（约 50 MB，不用查词可以不复制）
├── wallpapers/     锁屏壁纸，JPG/PNG，单张不超过 2 MB，建议 684×1216 竖图
└── update/         TF 卡升级用，放编译出的 Read_Pico.bin 或 treader-full.bin；在线升级下载的升级包也先放这里
```

- 设备运行时会自己生成这些，不用复制：
  - `.treader/`：书的阅读进度 `progress.bin`、书库封面和壁纸缓存（删了会丢书的阅读进度）；
  - `comics/.treader/`：漫画进度和封面（删了会丢漫画进度）；
  - `treader/wifi/`：保存的 Wi-Fi 列表，用这台设备里的钥匙加密，换到别的设备上读不开。
- 从 Treader 1.x 升级上来的卡上可能还有 `tomato/`、`hupu/`、`rednote/`、`weibo/`、`x/`、`webtoon/`、`weixin/`、`treader/totp/`、`.treader/cache/`、`.treader/trash/`，2.0 不再用它们，可以在电脑上整个删掉；`books/` 里下载过的书照常能读。
- 各文件夹里的 `.gitkeep` 只是为了让 git 保留空文件夹，设备会忽略它，复制过去也没关系。
- 放进本文件夹 `books/`、`comics/`、`wallpapers/`、`update/` 的文件不会被 git 提交。
- 已经刷好 Treader 的话，也可以在 设置 → 存储管理 里格式化，设备会建好同样的文件夹，然后再从这里复制 `fonts/` 和 `ime/`。

## 字体部署 / Font deployment

将本目录的 `fonts/` 整个复制到 TF 卡根目录，包括字体及 `OFL.txt`。也可在设备 WiFi 网页的“上传字体”区选择 `fonts/ChillDuanSansVF.ttf`；保存后停止传书，在设备“字体”页选用。网页仅接受 TTF，许可文本随本部署目录保留。

Copy the entire `fonts/` directory, including `OFL.txt`, to the TF card root. Alternatively, select `fonts/ChillDuanSansVF.ttf` in the device webpage's font upload section, stop transfer after saving, and select the font on the device's Fonts page. The webpage accepts TTF only; keep the license with this deployment package.

此字体不嵌入固件，不占用内置图书分区；运行时按需从 TF 卡读取。没有 TF 卡时，仍使用仅覆盖界面与演示文字的内置子集。

This font is not embedded in firmware and does not consume the internal book partition. It is read from the TF card on demand. Without a card, the built-in subset covers the UI and demo text only.

## 字体来源与许可 / Font source and license

- 字体 / Font: ChillDuanSans VF，寒蝉端黑体。
- 上游发行 / Upstream release: [Warren2060/ChillDuanSans v1.30](https://github.com/Warren2060/ChillDuanSans/releases/tag/v1.30).
- 发行包 / Archive: `ChillDuanSans.v1.30.zip`，原文件 / original entry: `ChillDuanSans v1.3/ChillDuanSansVF.ttf`.
- 文件大小 / File size: 16,320,196 bytes.
- SHA-256: `966286fc44907d4123528e1efb98c08e51fff013cd083140fdad1bf6b593555c`.
- 随附字体逐字节保留上游原文件，未经子集化、重命名或修改；版权声明和 SIL Open Font License 1.1 原文见 [fonts/OFL.txt](fonts/OFL.txt)。
  The bundled font is byte-identical to the upstream original, without subsetting, renaming or modification. Copyright notices and the SIL Open Font License 1.1 are preserved in [fonts/OFL.txt](fonts/OFL.txt).

字体适用 OFL-1.1，不适用本仓库主体的 Apache-2.0。允许随软件部署、嵌入和再分发，但须保留版权和许可，不得单独销售字体；修改版须遵守保留字体名称等条款。以随附许可原文为准。

The font is licensed under OFL-1.1, not the repository's Apache-2.0 license. It may be bundled, embedded and redistributed with software while retaining copyright and license notices; it must not be sold on its own. Modified versions must follow the reserved font name conditions and other terms. The bundled license text governs.

内置 `main/assets/builtin.ttf` 是此字体的界面子集，生成器将其字体名设为 `Read Pico UI`，保留原版权与许可字段，以区别于未修改的上游字体。

The embedded `main/assets/builtin.ttf` is a UI subset. Its generator uses the font name `Read Pico UI` and preserves original copyright and license fields, distinguishing it from the unmodified upstream font.

## 默认字体 源样圆体 / Default font Resource Han Rounded

- 字体 / Font: Resource Han Rounded SC Medium（源样圆体，固定字重 500），思源黑体的圆角版：汉字 20976 个（另有扩展 A 区 6582 个）、韩文音节 11172 个、拉丁字母和日文假名。没在设备“字体”页选过字体时默认用它；卡上没有就用固件内置字体。
  Resource Han Rounded SC Medium (fixed weight 500), a rounded Source Han Sans: 20,976 Han characters (plus 6,582 in Extension A), all 11,172 Hangul syllables, Latin and kana. It is the default when no font was ever picked on the device's Fonts page; without it on the card the built-in font is used.
- 上游发行 / Upstream release: [CyanoHao/Resource-Han-Rounded v0.990](https://github.com/CyanoHao/Resource-Han-Rounded/releases/tag/v0.990)，发行包 / archive `RHR-TTF-0.990.7z`，原文件 / original entry `ResourceHanRoundedSC-Medium.ttf`。
- 文件大小 / File size: 29,350,000 bytes.
- SHA-256: `64376d56c4aeb39f345417860b9fee3cac52accf2d64dd7cab63c4528fcdc2f7`.
- 随附字体逐字节保留上游原文件，未经子集化、重命名或修改；版权 © 2018—2019 Cyano Hao，部分 © 2014, 2015, 2018 Adobe，SIL Open Font License 1.1 原文见 [fonts/OFL-ResourceHanRounded.txt](fonts/OFL-ResourceHanRounded.txt)。
  The bundled font is byte-identical to the upstream original, without subsetting, renaming or modification. Copyright © 2018—2019 Cyano Hao, portions © 2014, 2015, 2018 Adobe; the SIL Open Font License 1.1 is in [fonts/OFL-ResourceHanRounded.txt](fonts/OFL-ResourceHanRounded.txt).
- 它没有字重轴：“文字深浅”和粗体由固件按字重横向加粗。
  It has no weight axis: text darkness and bold are emboldened by the firmware from the weight.

## 自己的字体 / Your own fonts

把 TTF 文件放进 TF 卡的 `fonts/`（或 `assets/fonts/`），或者在 Wi-Fi 传书网页上传，然后到 设置 → 显示与阅读 → 字体 里选。只认 `.ttf`，最多列 24 个。

Put TTF files in the card's `fonts/` (or `assets/fonts/`), or upload them on the Wi-Fi transfer page, then pick one in Settings → Display & reading → Font. Only `.ttf` is listed, up to 24 fonts.

## 中日韩字体 Noto Sans CJK SC / CJK font Noto Sans CJK SC

- 字体 / Font: Noto Sans CJK SC（可变 TTF，字重 100～900），覆盖简体中文、日文假名、韩文谚文和拉丁字母，用于看日文、韩文内容。设备“字体”页里选用；不选就仍用寒蝉端黑体。
- 上游 / Upstream: [notofonts/noto-cjk](https://github.com/notofonts/noto-cjk)，`Sans/Variable/TTF/NotoSansCJKsc-VF.ttf`，Version 2.004。
- 文件大小 / File size: 36,144,788 bytes.
- SHA-256: `990c807e79c25662a5a9ecf7f971baeb2bf2eab9a559e5ecf15cdfdb8561d21f`.
- 随附字体逐字节保留上游原文件，未经子集化、重命名或修改；版权 © 2014-2021 Adobe（保留字体名 “Source”），SIL Open Font License 1.1 原文见 [fonts/OFL-NotoSansCJK.txt](fonts/OFL-NotoSansCJK.txt)。
  The bundled font is byte-identical to the upstream original, without subsetting, renaming or modification. Copyright © 2014-2021 Adobe (Reserved Font Name "Source"); the SIL Open Font License 1.1 is in [fonts/OFL-NotoSansCJK.txt](fonts/OFL-NotoSansCJK.txt).
- 这是简体中文（SC）版：日文假名和韩文谚文都有，但汉字按简体中文的字形画。要日文汉字的字形，换用同一项目的 `NotoSansCJKjp-VF.ttf`（大小相近，自行下载放进 `fonts/`）。
  This is the Simplified Chinese (SC) build: Japanese kana and Korean Hangul are covered, but Han characters use Simplified Chinese forms. For Japanese kanji forms use the same project's `NotoSansCJKjp-VF.ttf` (similar size, download it into `fonts/` yourself).
- 字体文件约 34 MB，TF 卡文件包因此变大；已经刷好的设备不用重刷，把这个文件复制到 TF 卡的 `fonts/` 就行。
  The font is about 34 MB, so the TF card pack grows; devices already set up need no reflash, just copy this file into the card's `fonts/` folder.

## 字典来源与许可 / Dictionary sources and licenses

| 文件夹 / Folder | 方向 / Direction | 来源 / Sources |
| --- | --- | --- |
| `dict/en-zh/` | 英译中 / English-Chinese | Princeton WordNet 3.0, Chinese Open Wordnet, Wiktionary |
| `dict/en-ko/` | 英译韩 / English-Korean | Wiktionary |
| `dict/ko-en/` | 韩译英 / Korean-English | Wiktionary |
| `dict/zh-en/` | 中译英 / Chinese-English | CC-CEDICT |

前三本由 [koreader-dicts](https://github.com/DanielGregorini/koreader-dicts) 的发行包整理而来，中译英来自 [share_cc-cedict](https://github.com/scillidan/share_cc-cedict)；改动、来源和许可写在每个文件夹的 `ATTRIBUTION`、`LICENSE` 里；它们适用 CC BY-SA 4.0，不适用本仓库主体的 Apache-2.0。复制时请连同这些文件一起保留。

The first three are prepared from the [koreader-dicts](https://github.com/DanielGregorini/koreader-dicts) releases and Chinese-English from [share_cc-cedict](https://github.com/scillidan/share_cc-cedict); the changes, sources and licenses are in each folder's `ATTRIBUTION` and `LICENSE`. They are under CC BY-SA 4.0, not the repository's Apache-2.0 license. Keep those files when copying.

自己的字典：要 StarDict 格式，解压后一本一个文件夹放进 `dict/`。 / Your own dictionaries: StarDict format, unpacked, one folder each inside `dict/`.
