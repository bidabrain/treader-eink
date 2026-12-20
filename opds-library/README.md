# OPDS Library

[中文](README.md) · [English](README.en.md) · [한국어](README.ko.md)

一个用 Docker 部署的书库面板：上传小说和漫画，转成适合 4.7 寸 16 级灰墨水屏的格式，整理好以后用 OPDS 书源提供出去。Treader（书库右上角的网上书源，或 设置 › 内容来源）、KOReader 等阅读器都能直接浏览和下载。内置 cloudflared，在外网也能用。

![书库](../docs/images/opds-library/zh-library.webp)

## 能做什么

| | |
| --- | --- |
| 小说 | EPUB、MOBI、AZW3、TXT 直接入库；PDF 转成 EPUB 再入库 |
| TXT | 自动识别编码（GBK、GB18030、Big5、UTF-16 等），统一存成 UTF-8；按“第…章”、Chapter N 等标题行分章（和 Treader 一样，可加自定义正则）；可以选择转成 EPUB，顺便上传封面 |
| 书里的图 | EPUB、MOBI、AZW3 入库时，大图缩到 684×1216 以内并转灰阶，书变小；MOBI、AZW3 经 Calibre 往返一次，省得不多就保留原文件 |
| PDF | 有文字的 PDF 提取文字、去页眉页脚和页码、接回段落、按书签或标题分章，生成 EPUB；扫描版 PDF（没有文字）停下来让你确认，可以转成漫画 |
| 漫画 | CBZ、CBR、ZIP、RAR、7Z、PDF、图片文件夹，统一转成 CBZ：拆跨页、切白边、缩放到屏幕、色阶和 gamma、16 级灰抖动、基线灰度 JPEG（处理和 [pdf2cbz](https://github.com/bidabrain/pdf2cbz) 一样）；整卷 PDF 按书签或目录页自动分话 |
| 书库 | 改书名、作者、封面、系列和话数，改动写回文件（EPUB、MOBI、AZW3 经 Calibre，CBZ 写 ComicInfo.xml）；系列整体改名、删除 |
| OPDS 1.2 | 最近添加、小说（按书名、按作者）、漫画（按系列）、搜索；每页 50 条（Treader 一页最多 60 条），链接都很短；封面和缩略图 |
| 访问 | 面板一个密码，OPDS 另一个（可以不设）；内置 Cloudflare Tunnel，面板和 `/opds` 用同一个域名 |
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
```

```sh
docker compose up -d
```

也可以只用一行：

```sh
docker run -d --name opds-library --restart unless-stopped -p 8080:8080 -v "$PWD/data:/data" ghcr.io/bidabrain/opds-library:latest
```

想固定版本时，把 `latest` 换成版本号（比如 `0.1.0`）。升级：`docker compose pull && docker compose up -d`，书库和设置都在 `data/` 里，不受影响。

## 第一次使用

1. 浏览器打开 `http://<NAS 的地址>:8080`，设一个面板密码。
2. 在“上传”页拖入文件或整个文件夹。漫画的图片文件夹按“系列名/第1话/图片”放，会自动认出系列和话数。
3. 在“设置 › OPDS 书源”里看到书源地址 `http://<地址>:8080/opds`，需要的话设一个 OPDS 用户名和密码。
4. 在 Treader 里：书库右上角的网上书源（或 设置 › 内容来源）→ 添加，填名称、地址和刚才的用户名、密码。小说下载到书库，漫画下载到 TF 卡的 `comics/`。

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
  --entrypoint sh opds-library:dev -c "pip install -q pytest httpx && python -m pytest -q tests"
# 用 Treader 固件自己的 OPDS 解析器检查这些页面（需要 gcc）
tools/treader_check.sh ../feeds
# 界面文字的英文、韩文对照
python tools/i18n_check.py
```

界面文字写成 `t("中文")`，英文和韩文在 `app/i18n/en.json`、`ko.json`。`app/convert/autosplit.py` 照搬自 pdf2cbz。

CI（`.github/workflows/opds-library.yml`）在 `opds-library/` 有改动时跑这些检查；推到 `main` 时构建 amd64 和 arm64 镜像，推到 `ghcr.io/<所有者>/opds-library`，标签是 `latest`、`VERSION` 里的版本号（已发布过的版本号不会覆盖）和提交短哈希。发新版就改 `VERSION`。

## 许可

Apache-2.0。镜像里的 Calibre（GPL-3.0）和 cloudflared（Apache-2.0）是独立程序，通过命令行调用。
