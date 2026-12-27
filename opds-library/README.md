# OPDS Library

[中文](README.md) · [English](README.en.md) · [한국어](README.ko.md)

一个用 Docker 部署的书库面板：上传小说和漫画，转成适合 4.7 寸 16 级灰墨水屏的格式，整理好以后用 OPDS 书源提供出去。Treader（书库右上角的网上书源，或 设置 › 内容来源）、KOReader 等阅读器都能直接浏览和下载。内置 cloudflared，在外网也能用。不想用 Docker 的话，还有解压就能用的 [Windows 版](#windows-版不用-docker)。

![书库](../docs/images/opds-library/zh-library.webp)

## 能做什么

| | |
| --- | --- |
| 小说 | EPUB、MOBI、AZW3、TXT 直接入库；PDF 转成 EPUB 再入库 |
| TXT | 自动识别编码（GBK、GB18030、Big5、UTF-16 等），统一存成 UTF-8；按“第…章”、Chapter N 等标题行分章（和 Treader 一样，可加自定义正则）；可以选择转成 EPUB，顺便上传封面 |
| 书里的图 | EPUB、MOBI、AZW3 入库时，大图缩到 684×1216 以内并转灰阶，书变小；MOBI、AZW3 经 Calibre 往返一次，省得不多就保留原文件 |
| PDF | 有文字的 PDF 提取文字、去页眉页脚和页码、接回段落、按书签或标题分章，生成 EPUB；扫描版 PDF（没有文字）停下来让你确认，可以转成漫画 |
| 漫画 | CBZ、CBR、ZIP、RAR、7Z、PDF、图片文件夹，以及上传时勾了“当漫画”的 MOBI、AZW3（要 Calibre），统一转成 CBZ：拆跨页、切白边、缩放到屏幕、色阶和 gamma、16 级灰抖动、基线灰度 JPEG（处理和 [pdf2cbz](https://github.com/bidabrain/pdf2cbz) 一样）；整卷 PDF 按书签或目录页自动分话 |
| 书库 | 改书名、作者、封面、系列和话数，改动写回文件（EPUB、MOBI、AZW3 经 Calibre，CBZ 写 ComicInfo.xml）；系列整体改名、删除 |
| OPDS 1.2 | 最近添加、小说（按书名、按作者）、漫画（按系列）、搜索；每页 50 条（Treader 一页最多 60 条），链接都很短；封面和缩略图 |
| 访问 | 面板一个密码，OPDS 另一个（可以不设）；内置 Cloudflare Tunnel，面板和 `/opds` 用同一个域名 |
| 漫画下载（可选） | 从 WEBTOON（和 E-Hentai）搜索、选话下载、订阅新话，下完按上面的漫画流程转 CBZ、按系列入库 |
| 界面 | 中文、English、한국어 |

Calibre 只在后台当命令行工具用，不需要打开它的界面。

## 部署

需要 Docker。镜像同时支持 amd64 和 arm64（群晖、威联通、树莓派等）。

```yaml
# compose.yaml
services:
  opds-library:
    image: ghcr.io/bidabrain/opds-library:latest
    container_name: opds-library
    restart: unless-stopped
    ports:
      - "8080:8080"
    volumes:
      - ./data:/data
    environment:
      - TZ=Asia/Shanghai
      # 可选的漫画下载来源，见下文“漫画下载”
      - OPDS_LIBRARY_SOURCES=${OPDS_LIBRARY_SOURCES:-}
```

```sh
docker compose up -d
```

也可以只用一行：

```sh
docker run -d --name opds-library --restart unless-stopped -p 8080:8080 -v "$PWD/data:/data" ghcr.io/bidabrain/opds-library:latest
```

想固定版本时，把 `latest` 换成版本号（比如 `0.1.0`）。升级：`docker compose pull && docker compose up -d`，书库和设置都在 `data/` 里，不受影响。

## Windows 版（不用 Docker）

**Treader OPDS书库** 是同一个面板的 Windows 程序：解压就能用，不用装 Docker、Python 或 Calibre。

1. 下载[最新的 Windows 版 zip](https://github.com/bidabrain/treader-eink/releases/download/opds-library-windows-latest/treader-opds-library-windows-x64.zip)（这个链接总是最新版，以前的版本在 [Releases](https://github.com/bidabrain/treader-eink/releases?q=opds-library) 里），解压到一个单独的文件夹，双击 `Treader OPDS书库.exe`。第一次运行如果 Windows 防火墙询问，勾“专用网络”并允许。没有代码签名，SmartScreen 提示“未知发布者”时点“更多信息 › 仍要运行”。
2. 打开的是一个独立窗口，操作和网页面板一样，不用登录。窗口顶上一直显示局域网书源地址（`http://<这台电脑的局域网 IP>:8080/opds`），点一下复制，填到 Treader 里。
3. 关窗口只是缩到右下角托盘，书源照常能用；在托盘图标上点“退出”才停。再双击 exe 会把窗口叫出来。
4. 设置 › 启动：可以勾“登录 Windows 时自动启动”和“启动时不开窗口，只在右下角托盘”。

和 Docker 版的不同：

- 功能和 Docker 版一样（上传、转换、OPDS、WEBTOON 下载和订阅），没有 E-Hentai 和 Cloudflare 隧道。
- 数据都在 exe 旁边的 `data\`，整个文件夹拷走就是搬家；文件夹不能写（比如放在 `C:\Program Files`）时改存 `%LOCALAPPDATA%\Treader OPDS书库`。
- 面板密码可以不设，这时只有这台电脑上的窗口能管理书库，局域网里别的电脑用浏览器打不开面板（OPDS 书源不受影响）。要在别的电脑上管理，就在 设置 › 面板密码 里设一个。
- `calibre\` 里是自带的 Calibre 命令行部分（GPLv3，只留了 `ebook-meta`、`ebook-convert` 和它们要用的库），用来处理 MOBI、AZW3。

## 第一次使用

1. 浏览器打开 `http://<NAS 的地址>:8080`，设一个面板密码。
2. 在“上传”页拖入文件或整个文件夹。漫画的图片文件夹按“系列名/第1话/图片”放，会自动认出系列和话数。填了“漫画系列名”时，这次上传的漫画都归到这个系列（只传一个文件也一样），话数从文件名猜，猜不到就接在系列最后一话后面。
   MOBI、AZW3 默认当小说；勾“MOBI、AZW3 当漫画”就取出里面的图片转成 CBZ。勾了但文件里几乎没有图片、文字很多，任务会停下来提示它像一本书，可以选“当小说入库”或“仍然转漫画”。
3. 在“设置 › OPDS 书源”里看到书源地址 `http://<地址>:8080/opds`，需要的话设一个 OPDS 用户名和密码。
4. 在 Treader 里：书库右上角的网上书源（或 设置 › 内容来源）→ 添加，填名称、地址和刚才的用户名、密码。小说下载到书库，漫画下载到 TF 卡的 `comics/`。

## 漫画下载（可选）

面板可以直接从网站下载漫画。下完和上传的漫画走同一套处理：转成 CBZ（竖长条先在分镜之间的空白处按屏幕高度切页，再做色阶和 16 级灰抖动），写好 ComicInfo（系列、话数、作者、网址），按系列进漫画书库，OPDS 里马上能看到。默认不开；不开时面板没有入口，也不会访问这些网站。

### WEBTOON

打开：在 `compose.yaml` 同目录建一个 `.env` 文件：

```sh
OPDS_LIBRARY_SOURCES=webtoon
```

再 `docker compose up -d`（用 `docker run` 就加 `-e OPDS_LIBRARY_SOURCES=webtoon`）。顶栏会多出“漫画下载”。关掉就删了这一行再 `docker compose up -d`，已经下好的漫画留在书库里。

使用：

1. 漫画下载 › WEBTOON：选语言，搜索作品，或者直接粘贴作品链接（`https://www.webtoons.com/…/list?title_no=…`）。不搜时按排行（趋势、人气、原创）、星期（周一到周日连载）、完结、类型分页浏览。
2. 打开作品：勾选要下的话点“下载选中”，或者“全部下载”；“选没下的”一次勾上还没下过的话。
3. “订阅新话”：之后每隔几小时（设置 › 漫画下载，默认 6 小时）检查一次，有新话就自动下载入库。勾上“把已有的话也全部下载”会把现有的话一起排上。
4. 漫画下载 › 下载队列 看进度：排着的和正在下的可以取消（正在下的在下一张图之前停下），失败的可以重试。下好的话在 书库 › 漫画 里，系列名是作品名，每话标题是“作品名 第001话”，ComicInfo 里还有那一话自己的标题。

说明：

- 只下网页上公开免费的话，不登录，不碰付费和抢先看的话。一次只发一个请求，图片之间随机等 0.4～1.2 秒；图片服务器要 `Referer`，面板会带上。
- 设置 › 漫画处理 的参数对下载的话同样生效；竖长条不切白边、不拆跨页，从左往右读。
- 只给自己用，请遵守 WEBTOON 的使用条款。

### E-Hentai

只给成年人自己用。打开：`.env` 里写 `OPDS_LIBRARY_SOURCES=ehentai`（两个都要就写 `webtoon,ehentai`），再 `docker compose up -d`。

- 漫画下载 › E-Hentai：搜索关键词（空着是最新上传），或粘贴画廊链接（`https://e-hentai.org/g/<gid>/<token>/`），打开画廊下载。一部画廊按“一话几张图”（默认 80）切成几话入库；只有一话时作为单本入库。画廊是竖长条图时自动认出来（图片高宽比的中位数超过 2），像 WEBTOON 一样切页，不会整张缩进一屏。
- 登录是可选的：在 设置 › 漫画下载 填浏览器里 e-hentai.org 的 `ipb_member_id` 和 `ipb_pass_hash` 两个 cookie，或者在 `compose.yaml` 的 `environment` 里加 `- EH_MEMBER_ID=…`、`- EH_PASS_HASH=…`（环境变量优先）。登录后图片额度更多；站点选 exhentai.org（或 `EH_SITE=ex`）就从 ExHentai 下。cookie 只发给 e-hentai.org / exhentai.org，面板不回显。
- 图片额度用完（509）、服务器 IP 被暂时封禁、ExHentai 没登录上时，这一话标成失败，E-Hentai 的队列暂停 10 分钟，WEBTOON 照常下。额度恢复后在下载队列里点重试。
- 一次只发一个请求，图片之间随机等 1～2.5 秒，请不要改小。请遵守站点条款和当地法律。

## 外网访问（Cloudflare Tunnel）

1. 在 Cloudflare Zero Trust 的 Networks › Tunnels 里新建一个隧道（类型 cloudflared），复制安装命令里的 token。
2. 给隧道加一个公网主机名，比如 `books.example.com`，服务填 `http://localhost:8080`。
3. 在面板“设置 › Cloudflare Tunnel”里填 token，保存；或者在 compose 里加环境变量 `TUNNEL_TOKEN=...`。
4. 之后面板是 `https://books.example.com`，书源是 `https://books.example.com/opds`。

注意：

- 不要给这个域名开 Cloudflare Access 和 Bot Fight Mode，否则阅读器会被挡住。面板有自己的密码，OPDS 用自己的账号。
- 放到公网上建议给 OPDS 设密码。Treader 的书源支持用户名和密码（HTTP Basic），经 HTTPS 传，不会明文暴露。
- Cloudflare 免费版单个请求最多 100 MB。面板按 32 MB 分块上传，所以大文件也能经隧道传。

## 数据目录

```
data/
  library/books/<作者>/<书名>.<格式>
  library/comics/<系列>/<系列> 第001话.cbz
  covers/                封面和缩略图
  db.sqlite              书库
  config.json            设置（密码只存哈希）
  tmp/                   上传和处理中的临时文件
```

`library/` 是普通文件夹，可以直接备份，也可以挂给别的程序只读使用。

## 环境变量

| 变量 | 说明 |
| --- | --- |
| `TUNNEL_TOKEN` | Cloudflare 隧道 token；设了以后面板里不能改 |
| `OPDS_LIBRARY_WORKERS` | 同时处理漫画页的进程数，默认 CPU 核数减一 |
| `TZ` | 时区 |
| `OPDS_LIBRARY_SOURCES` | 打开的漫画下载来源，逗号分隔：`webtoon`、`ehentai`；默认不开 |
| `EH_MEMBER_ID`、`EH_PASS_HASH`、`EH_SITE` | E-Hentai 的登录 cookie 和站点（`e` 或 `ex`），可选；设了以后面板里的同名设置不起作用 |

## 限制

- 带 DRM 的书处理不了。
- AZW3、MOBI 文件存不了系列信息，系列只记在书库里（OPDS 里照样按系列显示）。
- 扫描版 PDF 不做文字识别，只能当漫画。
- 设置里的漫画参数只影响以后的上传；已经入库的不会重新处理。
- 单用户，没有多账号。

## 开发

```sh
cd opds-library
docker build -t opds-library:dev .
# 在镜像里跑测试；OPDS_FEED_DIR 存下每种 OPDS 页面
docker run --rm -v "$PWD:/src" -v "$PWD/../feeds:/feeds" -w /src -e OPDS_FEED_DIR=/feeds \
  --entrypoint sh opds-library:dev -c "pip install -q pytest && python -m pytest -q tests"
# 用 Treader 固件自己的 OPDS 解析器检查这些页面（需要 gcc）
tools/treader_check.sh ../feeds
# 界面文字的英文、韩文对照
python tools/i18n_check.py
```

界面文字写成 `t("中文")`，英文和韩文在 `app/i18n/en.json`、`ko.json`。`app/convert/autosplit.py` 照搬自 pdf2cbz。

CI（`.github/workflows/opds-library.yml`）在 `opds-library/` 有改动时跑这些检查；推到 `main` 时构建 amd64 和 arm64 镜像，推到 `ghcr.io/<所有者>/opds-library`，标签是 `latest`、`VERSION` 里的版本号（已发布过的版本号不会覆盖）和提交短哈希。发新版就改 `VERSION`。Windows 版也在 CI 的 Windows 机器上跑测试，推到 `main` 时用 `desktop/build.py --calibre` 打包，新版本号发成 Release `opds-library-v<版本>`。本机打包：`pip install -r requirements.txt -r desktop/requirements.txt` 后在 `opds-library/` 里运行 `python desktop/build.py [--calibre]`。

## 许可

Apache-2.0。镜像里的 Calibre（GPL-3.0）和 cloudflared（Apache-2.0）、Windows 版里的 Calibre 都是独立程序，通过命令行调用。
