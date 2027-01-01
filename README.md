**中文** | [English](README.en.md) | [한국어](README.ko.md)

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/images/brand/treader-logo-vertical-dark.svg">
    <img src="docs/images/brand/treader-logo-vertical.svg" alt="Treader 2.0" width="200">
  </picture>
</p>

# Treader

![ESP-IDF](https://img.shields.io/badge/ESP--IDF-v6.1-E7352C?style=for-the-badge&logo=espressif&logoColor=white)
![Target](https://img.shields.io/badge/target-ESP32--S3-E7352C?style=for-the-badge&logo=espressif&logoColor=white)
[![License](https://img.shields.io/badge/license-Apache--2.0-blue?style=for-the-badge)](LICENSE)

**Treader 是给小纸 Pico（Read Pico）和 Metalio E-Ink4-Plus 用的墨水屏本地阅读固件**：TXT / EPUB / MOBI 书库、CBZ 漫画、Wi-Fi 和 USB 传书、锁屏壁纸与今日塔罗、在线升级，全部为 4.7 寸 16 级灰度墨水屏重新设计。

它基于 MindReset 官方的 [Read Pico 示例固件](https://github.com/MindReset/read_pico_firmware)，把演示页换成了一套完整的阅读系统。

> Treader is a local e-paper reading firmware for the Read Pico (ESP32-S3, 4.7" 16-gray panel) and the Metalio E-Ink4-Plus: a TXT/EPUB/MOBI library, CBZ comics, Wi-Fi and USB transfer, lock wallpapers with a daily tarot, and online upgrades. It is built on MindReset's Read Pico demo firmware. See [README.en.md](README.en.md) for the English documentation.

> **Treader 2.0 只做本地阅读。** 1.x 里的番茄小说、书城、微信读书、小红书、微博、X、虎扑、WEBTOON、验证器和 WebDAV 同步在 2.0 里都去掉了，联网内容由另一个项目 TreaderOS 承担。1.x 归档在 [`treader-1.x`](https://github.com/bidabrain/treader-eink/tree/treader-1.x) 分支（最后一版 1.2.21）；1.x 设备的在线升级停在 1.2.21，不会自动换成 2.0。

> ⚠️ 非官方固件，与 MindReset 没有隶属关系。刷机前请备份原固件。

## 功能

**阅读**
- 书库：TF 卡 `books/` 里的 TXT、EPUB、MOBI、AZW3，列表或封面网格两种排法（右上角切换），按书名或最近阅读排序，拼音首字母或韩文初声搜索，可以批量管理；TXT 认 UTF-8、GBK、CP949（韩文）和 UTF-16
- 图片封面：EPUB、MOBI / AZW3 自带封面；书库、锁屏都显示
- MOBI / AZW3：旧版 MOBI 和 KF8 都能读，目录、插图、脚注、样式和 EPUB 一样；有 DRM 的书打不开
- 阅读器：目录、字号、逐书记住进度；排版可调行距、段距、页边距、首行缩进、章节标题样式、首字下沉、每行下划线和是否忽略空行，另有密排、纸书、疏朗三套预设；正文按语言断行（中文避头尾，英文、韩文在空格处断）并两端对齐；EPUB 照书里的样式排版：标题、粗体、斜体、上下标、居中靠右、引用和列表缩进、分隔线、分页，句子里的小图跟字排、靠边的图文字绕着排，点脚注弹出注释，看图可放大；点屏幕翻页的区域可选左右、中下翻页或点哪都翻；工具条上一键跳上一章 / 下一章；局部 DU 快刷翻页，周期性 GC16 压灰底，长按中键整屏刷新
- 定时自动翻页：阅读和漫画的工具条里都能开，3～30 秒、每档 3 秒；碰屏幕重新计时，翻到最后一页停下，期间不自动锁屏
- 阅读首页：开机先到这里。大号时钟和这一周的星期、“继续阅读”卡片（点一下接着读）、阅读统计（这周七天的柱子）、最近读过的几本封面；点统计进详情页，看今天读了几分钟、连续几天、本月几小时、本月读完几本、累计时长、这一年的热力图和读得最久的书。底部标签固定四格：阅读、书库、漫画、设置
- 阅读统计只在看书、看漫画页开着并且在翻页、点屏幕时计时，隔 3 分钟没动作就不算，锁屏和睡眠不算；记在 TF 卡 `.treader/stats.bin`，没插卡不记。时钟没设好时只记总时长，不按天记
- 网上书源（OPDS）：书库右上角或“设置 → 内容来源”添加 Calibre、Kavita、Komga、Project Gutenberg 等 OPDS 书源，一层层浏览目录、搜索，把 EPUB、AZW3、MOBI 或 TXT 下载进书库；账号密码加密存在 TF 卡上
- 番茄小说（番茄版固件）：搜索、按榜单找书、把 TXT 下载进书库、检查更新；登录番茄账号后可以看账号书架、和番茄小说 App 同步读到第几章；用自己部署的 Tomato-Novel-Downloader，或者默认服务器。番茄版和普通版同步发布，文件名多 `fanqie-`，在线升级各升各的
- 长按查词：在“设置 → 内容来源 → 字典”打开后，读书时长按一个词就弹出释义，离线可用；支持中、英、韩文的书，字典用 StarDict 格式，TF 卡模板里自带英译中、英译韩、中译英、韩译英四本
- 1.x 里用番茄或微信读书下载的书还在 `books/` 里的话，照常按普通 TXT / EPUB 打开

**漫画**

- 和书库分开管理：TF 卡 `comics/` 里的 CBZ，一个子文件夹算一部系列（多话按文件名自然排序），单个 CBZ 算单本
- 封面网格、“继续看”、系列的话列表；一屏一页，左右点按或滑动翻页，一话看完自动接下一话，可切换从右往左
- 用传书网页上传时，手机浏览器先把每页转成灰度 JPEG、缩到屏幕大小（WebP、PNG 都行，太长的条漫按屏切开），体积约为原来的 1/5，设备翻页快
- 每部漫画记住看到第几页和翻页方向，长按可清进度或删除

**传书**
- Wi-Fi 传书：设备热点或已有 Wi-Fi，浏览器上传书、字体、漫画
- USB 传书：数据线连电脑，TF 卡当 U 盘直接拷；传输期间设备暂停，结束后重启恢复。平时插线还是串口，刷机照常
- 传书和上传漫画给 TF 卡留出预留空间（100 MB 和卡容量 5% 取大的），不会把卡写满

**锁屏**
- 书卡样式（在读的书和进度）或 TF 卡 `wallpapers/` 里的壁纸，在设置里选图、全屏预览、删除，也能用手机浏览器上传（自动缩成屏幕大小的灰度图）
- 今日塔罗：设了壁纸时，锁屏下半部悬浮显示今天的塔罗牌（牌面、牌名、正逆位、关键词、今日讯息和建议）；牌义内置、不联网，同一天同一台设备始终是同一张，可以在设置里关掉
- 自动锁屏：1、2、5、10 分钟或从不；锁屏密码：4 位数字，默认关，开了以后开机和每次解锁都要输

**系统**
- 设置首页一行一项：显示与阅读、语言、壁纸、传书、在线升级、Wi-Fi、代理、内容来源、存储管理、电源与设备
- Wi-Fi 能保存多个网络，像手机一样点一下就连；当前网络连不上时自动换试别的保存网络
- 局域网代理（设置 → 代理）：开启后在线升级等联网经你局域网里的 SOCKS5 或 HTTP 代理；局域网地址直连，校时不走代理，详见 [docs/TREADER.md](docs/TREADER.md#局域网代理--lan-proxy)
- 显示大小：正常 / 大 / 特大（100% / 115% / 130%），像安卓一样放大字、图标和按钮；阅读正文字号另外设；文字深浅可调
- 输入法跟着界面语言走：中文界面是全拼（离线词库在 TF 卡上）和英文，韩文界面是韩文两步式（두벌식）和英文，英文界面只有英文；都能切数字符号
- TF 卡管理：状态、重新挂载、两步确认的格式化（格式化后自动建好文件夹）
- 拔卡不崩，重新插卡自动挂载；**书、图片和缓存只存 TF 卡**，系统 flash 只放固件和设置
- 在线升级：在“关于 Treader → 系统升级”里检查 GitHub 上的最新版本，先下载到 TF 卡（断了能接着下），校验通过再写入
- TF 卡升级：把新固件放进 `update/`，在“关于 Treader”里升级；两个 7 MB 程序槽，新固件起不来自动退回旧版本
- 时间与时区：默认自动校时（联网时用 SNTP 对时）、北京时间；也可以关掉自动校时手动调时间，或换成东京、伦敦、纽约等十几个时区。时间存在电源管理芯片的 RTC 里，断电后仍在
- 联网失败时提示具体原因（Wi-Fi、DNS、HTTPS、超时、HTTP 状态），见[联网排查](#联网排查)

## 界面预览

用固件真实的界面代码在电脑上按设备像素（684×1216）画出来的截图（`tools/page_render`），内容是演示数据，图片封面和照片用灰度渐变示意。

**书库与阅读**

![书库与阅读](docs/images/screens-reading.png)

**漫画与传书**

![漫画与传书](docs/images/screens-comics.png)

**设置与显示大小**

![设置与显示大小](docs/images/screens-settings.png)

**自动锁屏与锁屏密码**

![自动锁屏与锁屏密码](docs/images/screens-lock.png)

更多界面见[项目主页](https://bidabrain.github.io/treader-eink/#highlights)，小纸 Pico 和 Metalio 的都有。

## 硬件

| 项目 | 小纸 Pico | Metalio E-Ink4-Plus |
| --- | --- | --- |
| 设备 | 小纸 Pico（Read Pico，RDP-G01-W） | Metalio E-Ink4-Plus |
| 主控 | ESP32-S3，16 MB flash，8 MB PSRAM | ESP32-S31，16 MB flash，16 MB PSRAM |
| 屏幕 | 4.7 寸墨水屏，1216 × 684，16 级灰度，触摸 | 同左，另有冷暖两路前光 |
| 按键 | 屏下三键、电源键 | 边框三个触摸键、电源键、音量键（翻页）、BOOT 键（开关前光） |
| 存储 | TF 卡（FAT32，书和资源都放这里） | 同左 |
| 发布文件 | `treader-版本号-…` | `treader-metalio-版本号-…`（TF 卡文件通用） |

完整的硬件表、引脚和底层组件说明见官方固件的原版说明：[docs/official/README.zh-CN.md](docs/official/README.zh-CN.md)。

**Metalio E-Ink4-Plus**：Treader 也有给 Metalio E-Ink4-Plus（ESP32-S31，同样是 4.7 寸 684×1216 屏）的固件，界面和小纸 Pico 一样，另有前光、音量键翻页。板级代码照搬 TreaderOS 在 Metalio 真机上验过的部分，Treader 也已在 Metalio 真机上刷机实测。发布文件叫 `treader-metalio-版本号-full.bin` / `-upgrade.bin`（TF 卡文件两块板通用），在线升级只认自己板子的包。刷机页先选设备再刷；**第一次刷之前先在刷机页“备份整片”**，那是恢复原厂固件的唯一办法，也不要整片擦除（会擦掉原厂校准）。自己编译用 `python tools/build_board.py metalio-e-ink4-plus`，见 [docs/BOARDS.md](docs/BOARDS.md)。

## 快速开始

### 1. 准备 TF 卡

格式化成 FAT32，把仓库 [`sdcard/`](sdcard/README.md) 文件夹里的**全部内容**复制到卡的根目录，结构就齐了。不想下载整个仓库的话，[Releases](https://github.com/bidabrain/treader-eink/releases/tag/treader2-latest) 里的 `treader-版本号-sdcard.zip` 就是同样的内容，解压后复制里面的全部内容（刷机网页上也有“TF 卡文件”按钮）：

| 卡上路径 | 来源 | 说明 |
| --- | --- | --- |
| `fonts/` | 仓库 `sdcard/fonts/` | 默认字体源样圆体（中、英、韩全字，29 MB），**必需**，否则书名和正文会缺字；另带寒蝉端黑体和 Noto Sans CJK 可选。自己的 TTF 字体也放这里 |
| `ime/` | 仓库 `sdcard/ime/` | 拼音词库（约 1 MB），要输入中文就必需 |
| `dict/` | 仓库 `sdcard/dict/` | StarDict 字典（约 50 MB），要用长按查词才需要；自己的字典解压后一本一个文件夹放进来 |
| `books/` | 自己放或网页上传 | TXT、EPUB、MOBI、AZW3 |
| `comics/` | 自己放或网页上传 | CBZ 漫画；一部漫画的多话放进同一个子文件夹。网页上传会自动转换，自己拷进来的要是 JPEG / PNG 图片 |
| `wallpapers/` | 自己放或网页上传 | 锁屏壁纸，JPG/PNG，单张不超过 2 MB，建议 684×1216 竖图 |
| `update/` | 自己放 | TF 卡升级用的固件；在线升级下载的升级包也先放这里 |

设备会自己生成 `.treader/`（书的阅读进度、封面、壁纸和分页缓存；删了会丢书的阅读进度）、`comics/.treader/`（漫画进度和封面）、`treader/wifi/`（保存的 Wi-Fi，加密）和 `treader/opds/`（网上书源，加密）、番茄版的 `treader/fanqie/`（服务器设置和账号登录，加密）。已经刷好 Treader 的话，也可以在“设置 → 存储管理”里格式化，它会建好上面这些文件夹。

从 1.x 升级上来的卡上可能还有 `tomato/`、`hupu/`、`rednote/`、`weibo/`、`x/`、`webtoon/`、`weixin/`、`treader/totp/`、`.treader/cache/`、`.treader/trash/`，2.0 不再用它们，可以在电脑上整个删掉。

### 2. 编译

需要 [ESP-IDF v6.1](https://docs.espressif.com/projects/esp-idf/)：

```bash
idf.py set-target esp32s3
idf.py build
```

**不想自己编译**：GitHub Actions 在固件每次改动后自动编译并发布到 [Releases](https://github.com/bidabrain/treader-eink/releases)：“最新构建”（`treader2-latest`）随时是最新的，每个新版本号另有一个 `treader-v版本号`。用的是和真机一样的配置，可以直接刷；`treader-版本号-full.bin` 第一次刷或分区表有变化时用，`treader-版本号-upgrade.bin` 用来升级，`treader-版本号-sdcard.zip` 是第一次刷机要放进 TF 卡的字体和拼音词库。刷机网页上也有下载按钮。

**界面语言**：2.0 起一个固件带中文、English、한국어 三种界面，第一次开机选，之后在 设置 › 语言 里改，传书和壁纸上传的网页也跟着换。界面文字的对照表在 `i18n/ui.tsv`，韩文字形来自内置的韩文字体（`main/assets/builtin_ko.ttf`，源样圆体，SIL OFL 1.1）。1.x 的 `-en` 英文版不再单独发布。

### 3. 刷机

**方式 A：网页刷机（不用装工具）**

用电脑上的 Chrome 或 Edge 打开 [刷机页](https://bidabrain.github.io/treader-eink/flash.html)，把自己编译出的 `build/treader-full.bin` 拖进去，选“升级”或“完整安装”，连接设备开始。固件只在本机读取，不会上传；网页按地址分段写入，默认不碰设置区，Wi-Fi 等设置都保留。网页源码在 [`site/`](site/flash.html)；介绍页的设备图用 `tools/page_render/compose_site.py` 从演示渲染生成。

**方式 B：命令行**

USB-C 连接设备。第一次刷之前先备份原固件（整片 16 MB）：

```bash
python -m esptool --port COM5 read-flash 0 0x1000000 pico-backup.bin
```

刷入并看日志（`Ctrl+]` 退出）：

```bash
idf.py -p COM5 flash monitor
```

- 从官方出厂固件升级不用擦除，Wi-Fi 等设置会保留。从其他第三方固件换过来，先整片擦除：`idf.py -p COM5 erase-flash flash monitor`。
- **不要用 esptool 把合并镜像（`merge-bin` 生成的单文件）从 0x0 整个写进去**：中间的空隙会覆盖设置分区（NVS），清掉 Wi-Fi 等设置（1.2.21 以前的版本还有阅读进度），而且不会重置启动选择区。命令行请用 `idf.py flash`（它会同时写 `ota_data_initial.bin`）；合并镜像交给网页刷机，网页会分段写入。
- 小纸 Pico **没有 BOOT 键**，也不用按任何键：刷机工具通过 USB 自动让设备进入下载模式。Metalio 也一样由刷机工具经 USB 进下载模式；第一次刷之前先备份整片，不要整片擦除（见上面硬件一节）。设备要先开机（锁屏选“关机”时 USB 不工作）。
- 连不上时依次试：换一根能传数据的线（官方建议 USB-A 转 C）；关掉占用串口的程序（串口监视器、别的刷机页）；拔插 USB；让设备睡眠再唤醒一次，或关机重开。Windows 上端口写 `COM5`，不要写成 `\\.\COM5`。

合并镜像这样生成（网页刷机用）：

```bash
cd build
python -m esptool --chip esp32s3 merge-bin -o treader-full.bin --flash-mode dio --flash-freq 80m --flash-size 16MB 0x0 bootloader/bootloader.bin 0x8000 partition_table/partition-table.bin 0x10000 Read_Pico.bin
```

### 以后升级：在线或 TF 卡

有了 Treader 之后，不用再连电脑。两种方式都在系统升级页：设置首页的“在线升级”，或者 设置 → 电源与设备 → 关于 Treader → 点“版本”那一行。

**在线升级**（用 GitHub 上的公开版）：

1. 点“检查更新”。设备连上已保存的 Wi-Fi，读 GitHub 上“最新构建”（`treader2-latest`）的版本号。
2. 线上版本比当前新，会显示“发现 x.y.z”，点“下载并升级”。一样的版本显示“已是最新”，需要时可以点“重新安装”；当前版本更新（自己编译的）则不提示。
3. 升级包先下载到 TF 卡 `update/`，有进度条；网络断了会自动接着下，离开页面再回来按钮变成“继续下载”。下完大小和 SHA-256 都核对通过才写入，然后自动重启；新版本起来后自动删掉下载的升级包。

需要插着 TF 卡（空闲空间够放升级包）。

**TF 卡升级**（自己编译的固件）：

1. 改 `CMakeLists.txt` 里的 `PROJECT_VER`（方便在设备上分辨新旧），编译。
2. 把 `build/Read_Pico.bin`（或 `treader-full.bin`）复制到 TF 卡的 `update/` 文件夹。
3. 在系统升级页的“TF 卡升级”列表里选文件 → 开始升级。

写入约 1 分钟，完成后自动重启；设置、进度和书都保留。电量低于 30% 且没在充电时不让升级。新固件写在另一个程序槽里，起不来会自动退回当前版本。

### 4. 第一次开机

1. 插好 TF 卡开机，选界面语言，跟着使用指南看一遍（可以跳过，以后在 设置 → 电源与设备 → 使用指南 再看），然后进阅读首页。
2. 正文默认用卡上的源样圆体，不用设置；想换字体到 设置 → 显示与阅读 → 字体，或在书里点中间打开 排版 → 字体。
3. 设置 → Wi-Fi，连上 2.4 GHz 网络（在线升级和自动校时要用）。第一次联网时会顺便对时。
4. 设置 → 传书 → Wi-Fi 传书，用手机或电脑浏览器给设备传书；或者 USB 传书，把 TF 卡当 U 盘直接拷。

### 更换 TF 卡

把旧卡的内容原样搬到新卡就行，书、阅读进度、漫画进度、保存的 Wi-Fi 都会跟过去。下面以 Mac 为例。

**1. 新卡格式化成 FAT32**（固件不认 exFAT；64 GB 以上的新卡出厂多是 exFAT，必须重新格式化）。最省事的是把新卡插进设备，在“设置 → 存储管理”里格式化。想把分配单元设成 32 KB（大文件读写更快）就在电脑上做：

```
diskutil list                                              # 按容量找到新卡，比如 /dev/disk4，务必确认没认错
diskutil eraseDisk FAT32 PICO MBRFormat /dev/disk4         # 整张卡格式化成 FAT32，卷名 PICO
diskutil unmount /dev/disk4s1
sudo newfs_msdos -F 32 -c 64 -v PICO /dev/rdisk4s1         # 每簇 64 扇区 = 32 KB
diskutil mount /dev/disk4s1
```

> ⚠️ 磁盘编号填错会清空那块盘，无法恢复。拿不准就用 Mac 的“磁盘工具”或 [SD 卡格式化工具](https://www.sdcard.org/downloads/formatter/)（选 FAT32）。Windows 自带的格式化不能把 32 GB 以上的卡格式化成 FAT32，可以用 SD 卡格式化工具。

**2. 连隐藏文件夹一起复制**（`.treader/` 等是隐藏的，在访达里全选拖过去会漏）：

```
rsync -a --exclude='.Spotlight-V100' --exclude='.fseventsd' --exclude='.Trashes' /Volumes/旧卡名/ /Volumes/PICO/
```

**3. 清掉 macOS 生成的 `._` 文件**（Mac 往 FAT 卡上写文件会多出 `._书名.txt` 这类附属文件，书库会把它们当成书）：

```
dot_clean -m /Volumes/PICO
```

然后推出新卡，插回设备。

保存的 Wi-Fi 在卡上是加密的，钥匙存在**设备自己**里，所以换卡后插在同一台设备上照常能用；卡拿到别的设备上就解不开。只写程序区的升级刷机不影响这把钥匙，刷机网页的“完整安装 / 擦除整片”会清掉它，那之后要重新连 Wi-Fi。

## 按键

屏幕下方三个触摸按键，加侧面的电源键：

| 按键 | 一般页面 | 阅读时 |
| --- | --- | --- |
| 左 | 返回上一层（四个标签页的第一层没有上一层，不动作） | 退出阅读，回书架或漫画列表；工具条开着时先收起工具条 |
| 中（home） | 短按回阅读首页；**长按 0.5 秒整屏刷新**（清残影） | 同左（先存进度）；工具条点屏幕中间打开 |
| 右 | 在阅读首页、书架、漫画书架、设置首页循环切换四个标签（阅读 → 书库 → 漫画 → 设置 → 阅读）；目录和话列表里翻到下一屏 | 下一页（上一页用滑动或点屏幕） |
| 电源键 | 短按锁屏（设置 → 电源与设备 → 睡眠与锁屏 里选浅睡、深睡或关机；自动锁屏时间和 4 位锁屏密码也在这一页）。按不醒时按住 10 秒强制关机，再长按约 1 秒开机 | 同左 |

在阅读首页短按中键整屏刷新；系统升级和设备自检页上短按也只刷新，不会把正在进行的操作带走。

## 联网排查

设备只在在线升级、校时、连 Wi-Fi 测试时联网。联网失败时，提示后面的括号写着卡在哪一步：

| 提示里的原因 | 意思 | 怎么办 |
| --- | --- | --- |
| 未设置 Wi-Fi | 还没配网 | 设置 → Wi-Fi |
| 密码不对或信号太弱 | 连不上 Wi-Fi | 检查密码；设备只支持 2.4 GHz |
| 连上了但没拿到 IP | 路由器没分配地址 | 重启路由器或换个网络 |
| 传书还在占用 Wi-Fi | 传书页还开着 | 退出传书页再试 |
| 域名解析失败 | 路由器和公共 DNS 都没解析出来 | 检查网络；设备解析失败会自动改用阿里 / 腾讯公共 DNS 再试一次 |
| HTTPS 握手失败 | 证书不被信任或连接被干扰 | 换个网络或稍后再试；也可以在设置 → 代理里走局域网代理 |
| 连接服务器超时 / 连不上服务器 errno N | 拿到地址但连不通 | 国内访问 GitHub 不稳定，可以在设置 → 代理里走局域网代理 |
| HTTP 403 / 404 等 | GitHub 拒绝或找不到 | 稍后再试 |

Wi-Fi 按中国信道（1～13）工作。设备只用 IPv4；电脑能打开而设备打不开时，常见原因是电脑走了 IPv6、代理或加速工具；设备想走同一个代理，在设置 → 代理里填它的地址。

## Flash 分区

| 分区 | 地址 | 大小 | 用途 |
| --- | --- | --- | --- |
| nvs | 0x9000 | 20 KB | 设置、Wi-Fi |
| phy_init | 0xE000 | 4 KB | 射频校准 |
| ota_0 | 0x10000 | 7 MB | 程序槽 1（目前固件约 3.5 MB） |
| ota_1 | 0x710000 | 7 MB | 程序槽 2，在线或 TF 卡升级时写这里，两个槽轮流用 |
| otadata | 0xE10000 | 8 KB | 记录从哪个槽启动 |
| 未分配 | 0xE12000 | 约 1.9 MB | 预留 |

和官方固件相比，NVS 的位置没变，所以从官方固件或旧版 Treader 换成这个分区表时设置可以保留，但要用“完整安装”（写入新分区表），不能只“升级”。书和图片不放内置 flash。

## 文档

| 文档 | 内容 |
| --- | --- |
| [docs/TREADER.md](docs/TREADER.md) | Treader 的行为细节、TF 卡目录、各模块职责、已知限制 |
| [sdcard/README.md](sdcard/README.md) | TF 卡模板和字体许可 |
| [docs/CHANGELOG.md](docs/CHANGELOG.md) | 版本变更 |
| [AGENTS.md](AGENTS.md) | 代码约定：页面契约、注释规范、冻结的产品决策 |
| [docs/official/](docs/official/README.zh-CN.md) | 官方示例固件的原版说明：硬件表、引脚、底层组件 |

## 致谢

| 项目 | 用途 |
| --- | --- |
| [MindReset/read_pico_firmware](https://github.com/MindReset/read_pico_firmware) | 官方示例固件，Treader 的底层（Apache-2.0） |
| [RickyOS](https://dot.mindreset.tech/docs/read_0/start/rickyos)（Ricky AI Studio，[GitHub](https://github.com/chinoryunqin/RickyOS)） | 系统界面风格的参考：状态栏、底部标签页、细线与留白的排版 |
| [Take Easy](https://take-easy.pages.dev/)（[GitHub](https://github.com/takeeasy-cui/take-easy-firmware)） | 功能思路的参考：锁屏壁纸、图片封面、网页刷机、TF 卡升级 |
| [vroland/epdiy](https://github.com/vroland/epdiy) | 墨水屏驱动（LGPL-3.0） |
| [XH View OS For Pico](https://github.com/XHFO/XH-View-OS-For-Pico) | 拼音输入引擎与词库格式（Apache-2.0） |
| jieba、pypinyin | 拼音词库数据（MIT） |
| 源样圆体 Resource Han Rounded | 默认字体，中英韩（SIL OFL-1.1） |
| 寒蝉端黑体 ChillDuanSans | 中文字体、内置界面字体（SIL OFL-1.1） |
| 源样圆体 Resource Han Rounded（Cyano Hao，基于 Adobe 思源黑体） | 内置韩文字形子集 `main/assets/builtin_ko.ttf`（SIL OFL-1.1，许可见 `main/assets/builtin_ko-OFL.txt`） |
| [JPEGDEC](https://github.com/bitbank2/JPEGDEC)（BitBank Software） | 普通基线 JPG 的快速解码，解码时直接转灰度并缩小（Apache-2.0） |
| stb_truetype、stb_image、TJpgDec、cJSON | 字体渲染、图片解码（其余 JPG 和 PNG）、JSON 解析 |

RickyOS 和 Take Easy 都是小纸 Pico 社区的优秀系统，Treader 只参考了它们的设计和功能思路，没有使用它们的代码。

## 许可

代码沿用上游的 [Apache-2.0](LICENSE)；`drivers/epdiy` 为 LGPL-3.0；字体为 SIL OFL-1.1；第三方组件按各自许可。

本项目仅供个人学习与非商业用途。
