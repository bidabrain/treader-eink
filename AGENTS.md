# AGENTS.md

面向 AI agent 的仓库入口。人类也可读。Treader 的介绍、刷机和自建服务器见 [README.md](README.md)；硬件表和引脚见官方原版说明 [docs/official/README.zh-CN.md](docs/official/README.zh-CN.md)。

Agent entry for this tree. Humans can read it too. Treader overview, flashing and server setup live in [README.md](README.md); hardware and pinout are in the original MindReset README under [docs/official/](docs/official/README.md).

新人（人或 agent）上手看 [docs/ONBOARDING.md](docs/ONBOARDING.md)；接手进行中的任务先看 [docs/HANDOFF.md](docs/HANDOFF.md)。

Newcomers (human or agent): read [docs/ONBOARDING.md](docs/ONBOARDING.md). Taking over an in-flight task: read [docs/HANDOFF.md](docs/HANDOFF.md) first.

## 构建 / Build

需要 ESP-IDF v6.1。`boards/read-pico/components/read_pico/read_pico_flash_hpm.c` 依赖 v6 才有的 `esp_flash_chips/spi_flash_override.h`。直接 `idf.py build` 编的是小纸 Pico；按板型编用 `python tools/build_board.py <板型>`（构建目录 `build-<板型>/`），见 [docs/BOARDS.md](docs/BOARDS.md)。

Requires ESP-IDF v6.1. `boards/read-pico/components/read_pico/read_pico_flash_hpm.c` needs `esp_flash_chips/spi_flash_override.h` (v6 only). A plain `idf.py build` builds Read Pico; build per board with `python tools/build_board.py <board>` (build directory `build-<board>/`); see docs/BOARDS.md.

```
idf.py set-target esp32s3
idf.py build
```

- `sdkconfig.defaults`：所有板共用的配置；`boards/read-pico/sdkconfig.defaults` 叠在后面，是真机 120 MHz flash / PSRAM 时序（依赖板上 Zbit 型号）、芯片、缓存、CPU、控制台和 USB 字符串。/ Shared configuration; `boards/read-pico/sdkconfig.defaults` is applied on top with the board timing for 120 MHz flash / PSRAM (depends on the Zbit part), chip, cache, CPU, console and USB strings.
- `sdkconfig.ci`：默认时序，只用来在没有这块 flash 的机器上检查能否编过。CI 编的是产品配置（`sdkconfig.defaults`），一个固件带中文、英文、韩文三种界面，固件改动后自动发布到 Release（`treader2-latest` 和每个新版本号的 `treader-v*`）。/ Default timing for compile checks without the board's flash. CI builds the product configuration (`sdkconfig.defaults`), one firmware with the Chinese, English and Korean UI, and publishes Releases after firmware changes (`treader2-latest`, plus `treader-v*` for each new version).

不要在没有对应 flash 的机器上把 CI 配置当产品默认。/ Do not ship the CI timing as the product default.

PSRAM 占用诊断版：`idf.py -B build-diag -DTREADER_HEAP_DIAG=1 build`，每分钟在串口打 PSRAM 清单（总量、最大连续空闲块、按大小归类、最大的几块和开机后新增仍存活的小块，见 `main/heap_diag.c`）。正式构建里是空函数，不用改源码。/ PSRAM diagnostic build: `idf.py -B build-diag -DTREADER_HEAP_DIAG=1 build` prints a PSRAM report on the serial port every minute (totals, largest free block, usage by size, the biggest blocks and small blocks allocated since boot that are still alive; see `main/heap_diag.c`). It is an empty function in the product build, with no source change.

## 目录职责 / Layout

| 路径 / Path | 职责 / Role |
| --- | --- |
| `main/app_main.c` | 开机装配：板级 init、读设置、定 VCOM、开机图、字体，然后交给 `app_loop`。/ Boot wiring, then `app_loop`. |
| `main/app/app.h` | `app_desc_t` / `app_ctx_t` / `app_redraw_t` 契约。/ Page contract. |
| `main/app/app_loop.c` | 与页面无关的事件循环：触摸去抖、三键与菜单把手（KEY3 / 把手切到下一个功能：阅读 → 书库 → 漫画 → 设置 → 阅读）、切页、刷屏、锁屏、SD 字体延迟加载。/ Shared event loop; KEY3 and the handle go to the next feature (reading → library → comics → settings → reading). |
| `main/app/app_touch.c` | 触摸采样：主循环 20 ms 没来读（刷屏、解码）时由优先级 6 的小任务替它读，按下、抬起带时间排进短队列，主循环先按顺序拿完再读芯片；按下超过 1.5 秒的整笔丢掉，切页、锁屏、密码键盘之后清空；顺带把主循环提到优先级 5（联网后台任务是 4）。页面自己读触摸时要 `app_touch_pause` / `app_touch_resume`。/ Touch sampling: when the loop has not read for 20 ms (presenting, decoding) a priority-6 task reads for it and queues presses and lifts with times; the loop drains the queue in order before reading the chip; strokes pressed over 1.5 s ago are dropped whole and the queue clears after page switches, locks and the PIN pad; it also raises the loop to priority 5 (the network job runs at 4). A page reading touch itself wraps that in `app_touch_pause` / `app_touch_resume`. |
| `main/app/app_registry.c` | 只剩开机首页（阅读首页）和自检页两个入口；功能列表在 `tr_ui` 的 `tr_tab_t`（固定四个：阅读、书库、漫画、设置），切页映射和 KEY3 的下一个功能（`tr_nav_next_app()`）在 `tr_nav.c`。/ Only the boot (the reading home) and self-test entries; features are `tr_tab_t` in `tr_ui` (fixed at four: reading, library, comics, settings), with page mapping and KEY3's next feature (`tr_nav_next_app()`) in `tr_nav.c`. |
| `main/app/app_config.h` | 均衡 / ALL_DU 刷新档位。/ Refresh profile. |
| `main/ui/` | `ui_scale.h` 显示大小（`UI_S`/`TR_S`）；`ui_kit` 排版常量与绘制原语；`tr_ui` 新风格控件与底部标签栏；`ui_menu` 只剩菜单把手和屏下三键区。页面互不引用。/ Shared drawing, the tab bar, and the handle / key strip; pages do not include each other. |
| `main/font/` | stb_truetype 字形缓存。`fallback.h` 是生成位图，勿手改。/ Glyph cache. Do not edit `fallback.h` by hand. |
| `main/pico/` | 小纸 Pico 自己的页：概览（`app_home.c`）、设备功能自检（`app_selftest.c`、`pmu_selftest.c`）与出厂 VCOM 标定（`vcom_setup.c`），经 `pico_pages.c` 接到 `main/board_pages.h`；只在这块板上编，可以直接用板级头文件。别的板编 `main/board_pages_none.c`，设置 › 关于不显示这两行。/ Read Pico's own pages: the overview, device self-test and factory VCOM calibration, wired to `main/board_pages.h` by `pico_pages.c`; built on this board only and free to use its board headers. Other boards build `main/board_pages_none.c` and Settings › About hides those rows. |
| `main/mem_pool.*` | 开机按 PSRAM 和屏幕现算的整屏帧区与图片解码区（各挂成独立的堆，普通 malloc 不进去，释放照常用 `free()`，满了退回普通 PSRAM）；`mem_reclaim.*` 是内存不够时放掉可重建缓存。/ The frame and image decode areas, sized at boot from PSRAM and the panel (each its own heap that plain malloc never uses; release with `free()` as usual; full areas fall back to ordinary PSRAM); `mem_reclaim.*` frees rebuildable caches when memory runs short. |
| `main/display.*` `sleep.*` `settings.*` | 刷屏封装、睡眠/锁屏、NVS 设置。/ Present helpers, sleep/lock, NVS. |
| `components/tr_board/` | 板级接口 `tr_board.h`（只有头文件）：开机、墨水屏时序和波形、触摸、三键、电源键、实体翻页键和前光键、前光、电量、睡眠和下电、RTC、加速度计、TF 卡、USB 传书。`main/`（`main/pico/` 除外）只经它碰硬件，`tools/check_board_includes.py` 检查。缺的能力按“没有”回答，见 `tr_board_caps()`。/ The board interface `tr_board.h` (header only): bring-up, panel timing and waveforms, touch, keys, power key, page and frontlight keys, frontlight, battery, sleep and power-down, RTC, accelerometer, TF card, USB transfer. `main/` (except `main/pico/`) reaches hardware only through it, checked by `tools/check_board_includes.py`. A missing capability answers none; see `tr_board_caps()`. |
| `boards/<板型>/` | 一块板一个目录：`board.cmake`（目标芯片）、`sdkconfig.defaults`（叠在根目录那份之后）、`components/`（板级组件和实现 `tr_board.h` 的 `board`）。`idf.py -DBOARD=<板型>` 或 `tools/build_board.py <板型>` 选板，默认 `read-pico`。见 [docs/BOARDS.md](docs/BOARDS.md)。/ One directory per board: `board.cmake` (target chip), `sdkconfig.defaults` (applied after the root one) and `components/` (board components plus `board`, which implements `tr_board.h`). Pick the board with `idf.py -DBOARD=<board>` or `tools/build_board.py <board>`; the default is `read-pico`. See docs/BOARDS.md. |
| `boards/read-pico/components/board/` | 小纸 Pico 的 `tr_board.h`：`board.c`（开机、VCOM、触摸、PMU、RTC、晃动、TF 卡、USB）、`panel.c`（扫描时序、预填行数、撤驱动、降像素时钟）、`power.c`（浅睡、软睡、关机）、`keys.c`（屏下三键）。/ Read Pico's `tr_board.h`: `board.c` (bring-up, VCOM, touch, PMU, RTC, shake, TF card, USB), `panel.c` (scan timing, prefill, drive release, pixel clock fallback), `power.c` (light sleep, soft sleep, power-off), `keys.c` (the keys below the panel). |
| `boards/metalio-e-ink4-plus/components/board/` | Metalio E-Ink4-Plus（ESP32-S31）的 `tr_board.h`，照搬 TreaderOS 真机验过的代码：`board.c`（开机、屏幕电源、触摸、按键、前光、电量、睡眠、时钟）、`metalio_sd.c`（TF 卡）、`metalio_usb.c`（USB 传书，照 Metalio 官方固件）、`metalio_vcom*.c`（出厂 VCOM）、`metalio_power.h` / `metalio_sleep.c` / `metalio_keys.h`（上下电和睡眠的顺序、按键状态机）。要用 `tools/build_board.py` 编（给 IDF 打 S31 补丁）。/ The Metalio E-Ink4-Plus (ESP32-S31) `tr_board.h`, taken from TreaderOS's hardware-tested code: `board.c` (bring-up, panel power, touch, keys, frontlight, battery, sleep, clock), `metalio_sd.c` (TF card), `metalio_usb.c` (USB transfer, after the Metalio stock firmware), `metalio_vcom*.c` (factory VCOM), `metalio_power.h` / `metalio_sleep.c` / `metalio_keys.h` (power and sleep sequences, key state machine). Build it with `tools/build_board.py` (applies the S31 IDF patches). |
| `boards/read-pico/components/read_pico/` | 板级 BSP：I2C、EPD 板定义与扫描时序、TF 卡、蜂鸣器、flash HPM。/ Board BSP. |
| `components/hangul_ime/` | 韩文两步式（두벌식）组字，键盘在 `main/ui/tr_kbd.c`；输入法跟界面语言走（中文：全拼 + 英文，韩文：韩文 + 英文，英文：只有英文），没有九键。主机测试 `tools/run_hangul_ime_host_test.sh`。/ Korean two-set composition; the keyboard is `main/ui/tr_kbd.c`, with input methods following the UI language (Chinese: pinyin + English, Korean: Korean + English, English: English only) and no T9. Host test `tools/run_hangul_ime_host_test.sh`. |
| `main/book/dict.*` `main/app/tr_dict.*` | 长按查词。`dict` 是引擎：扫描 TF 卡 `dict/` 里的 StarDict 字典、建 `.tdx` 索引、按坐标取词和变形；内存只有一块 PSRAM 工作区，查词反复用它，`dict_release()` 还回。`tr_dict` 是阅读页的弹框。主机测试 `tools/run_dict_host_test.sh`（含泄漏检查），自带字典由 `tools/dict/pack_dicts.py` 生成。/ Long-press lookup. `dict` is the engine: scans the StarDict dictionaries in `dict/` on the TF card, builds the `.tdx` index, and finds words and inflections; it holds one PSRAM work area reused by every lookup and returned by `dict_release()`. `tr_dict` is the reader's popup. Host test `tools/run_dict_host_test.sh` (with a leak check); the bundled dictionaries come from `tools/dict/pack_dicts.py`. |
| `components/read_pico_search/` | 离线拼音/首字母/英文书名匹配，设备和网页共用；字表由工具生成。/ Shared offline pinyin, initials and English matching with a generated table. |
| `components/read_pico_wifi_vault/` | 保存的多个 Wi-Fi：列表和 TF 卡上的 AES-256-GCM 加密文件（PSA Crypto），钥匙由调用方给，不碰 NVS、SD 挂载和界面，主机测试 `tools/run_wifi_vault_host_test.sh`；设备侧在 `main/app/tr_wifi.c`。/ Several saved Wi-Fi networks: the list and its AES-256-GCM file on the TF card (PSA Crypto) under a caller-supplied key; no NVS, SD mounting or UI; host test `tools/run_wifi_vault_host_test.sh`; the device side is `main/app/tr_wifi.c`. |
| `components/treader_net/` | 联网：用保存的 Wi-Fi 连网（`tr_net_try` 试连；连不上时经 `main/app/tr_wifi.c` 的回调换别的保存网络）、HTTP、局域网代理（SOCKS5 / HTTP，链接时包住 lwIP 的 `connect` / `getaddrinfo`）、SNTP 校时、在线升级（读 `treader2-latest` 发布，把升级包下载到 `/sdcard/update`）；同一时间只跑一个后台任务（优先级 4），页面只轮询状态。公开头文件 `include/treader_net.h`，接口前缀 `tr_net_*`；主机测试 `tools/run_proxy_host_test.sh`（`proxy.c`）。/ Networking: joining saved Wi-Fi (`tr_net_try` to try one; on failure a hook in `main/app/tr_wifi.c` tries other saved networks), HTTP, the LAN proxy (SOCKS5 / HTTP by wrapping lwIP `connect` / `getaddrinfo` at link time), SNTP time, and the online upgrade (reads the `treader2-latest` release and downloads the package to `/sdcard/update`); one background job at a time (priority 4), pages only poll the status. Public header `include/treader_net.h`, API prefix `tr_net_*`; host test `tools/run_proxy_host_test.sh` (`proxy.c`). |
| `boards/read-pico/components/read_pico_usb/` | USB 传书：esp_tinyusb MSC 把 SD 卡交给电脑，报告连接、弹出和读写量。/ USB transfer: esp_tinyusb MSC exposes the SD card and reports connection, eject and bytes moved. |
| `boards/read-pico/components/read_pico_pmu/` | CW32L010 协议主机端。线格式在 `read_pico_pmu_protocol.h`。/ PMU host. |
| `drivers/` | 芯片驱动，按板子用到的编进去（MINIMAL_BUILD）。/ Chip drivers, built in when a board uses them (MINIMAL_BUILD). |
| `drivers/epdiy/` | 上游裁剪 fork（LCD 路径）。改动清单在其 LICENSE。不要为注释去改它。/ Trimmed upstream fork. Leave it alone for comment work. |
| `drivers/continuous_du/` | 连续 DU，触摸跟手。/ Continuous DU for finger tracking. |
| `drivers/cst836u/` `sc7a20h/` `fca9555/` `sy7636a/` `tps65185/` `ft6336u/` `bq27220/` `cx25601n/` `pcf8563/` `frontlight_pwm/` | 芯片驱动。/ Chip drivers. |
| `drivers/e0470_epaper_waveform/` | 面板波形与裁剪。`waveforms/*.h` 是数据表。/ Panel waveforms. |
| `drivers/pwm_audio/` | PWM 音频（蜂鸣器底层之一）。/ PWM audio helper. |
| `docs/CHANGELOG.md` | 按版本简述对用户可见的功能变化与修复。/ Brief user-visible changes and fixes by version. |
| `components/tr_i18n/` `i18n/ui.tsv` `tools/i18n/i18n.py` | 界面多语言：源码里的中文界面文字写成 `T("中文")`（静态数组里用 `N_()` 标记、用的地方再 `T()`），运行时按 `tr_lang()` 换成英文或韩文，缺了退到英文再退到中文。对照表 `i18n/ui.tsv`（中文、英文、韩文三列），`i18n.py gen` 生成 `tr_i18n_table.c`。语言存 NVS `lang`，第一次开机先到选语言页（`app_lang.c`），之后在 设置 › 语言 改。内置字体没有韩文，`main/assets/builtin_ko.ttf`（`tools/gen_ko_font.py` 从源样圆体切出，OFL）在主字体缺韩文时补上。设备网页各语言一份（`upload.html` / `_en` / `_ko`，`wall_upload` 同样），按当前语言发。/ UI languages: Chinese UI text in the sources is written `T("中文")` (marked `N_()` in static arrays and passed through `T()` where used) and swapped at run time for English or Korean by `tr_lang()`, falling back to English and then Chinese. The table is `i18n/ui.tsv` (Chinese, English, Korean columns); `i18n.py gen` writes `tr_i18n_table.c`. The language is NVS `lang`; the first boot opens the language page (`app_lang.c`), later changed in Settings › Language. The built-in font has no Hangul; `main/assets/builtin_ko.ttf` (cut from Resource Han Rounded by `tools/gen_ko_font.py`, OFL) fills in when the main font lacks it. The device web pages have one copy per language (`upload.html` / `_en` / `_ko`, likewise `wall_upload`), served by the current language. |

功能操作见 README 和 [docs/TREADER.md](docs/TREADER.md)；页面契约以本文及 `main/app/app.h` 为准。/ See the README and docs/TREADER.md for feature usage; this file and `main/app/app.h` define the page contract.

### 文档交付边界 / Documentation delivery boundary

对外交付功能实现、可复跑测试、功能说明及必要的维护契约。功能变化只在 `docs/CHANGELOG.md` 按版本轻量记录；代码演进由 Git 管理，不另建逐任务变更账本。
Deliver implementation, reproducible tests, feature documentation and necessary maintenance contracts. Summarize feature changes only in `docs/CHANGELOG.md`; Git owns code history, not per-task ledgers.

计划、检查点、过程审查、验收结果和调试日志在 `docs/local/` 或被忽略的构建目录内部闭环，不加入提交。长期有效的行为与限制整理进对应功能文档，不要求读者查内部计划。只有需要交接未完功能或责任时才按 `docs/HANDOFF.md` 提供最小必要摘要；本机账本仍不入库。
Keep plans, checkpoints, review records, acceptance results and debug logs in ignored `docs/local/` or build directories. Put lasting behavior and limits in feature documentation without dependencies on internal plans. Use `docs/HANDOFF.md` for the minimal necessary handoff of unfinished work or responsibility; the local ledger remains untracked.

### demo 页 / Demo pages

每个文件只导出 `app_desc_t`。

One file, one `app_desc_t`.

| 文件 / File | 演示 / Demo | 依赖 / Depends on |
| --- | --- | --- |
| `pico/app_home.c` | 概览（小纸 Pico）：I2C 普查、识别码、电池、构建时间。/ Overview (Read Pico). | `read_pico`, `read_pico_pmu` |
| `app_sleep.c` | 浅睡 / 深睡 / 关机，板子不能软睡或关机就不让选。/ Sleep modes; unavailable ones are not selectable. | `sleep`, `tr_board` |
| `app_font_pick.c` | 卡上 TTF 列表与字重。/ Font picker. | `ttf_font` |
| `pico/app_selftest.c` | 设备功能自检入口（小纸 Pico）。/ Device self-test UI (Read Pico). | `pmu_selftest` |
| `app_comic.c` | 我的漫画（本地 CBZ 封面网格）、系列话列表、一屏一页阅读与工具条；和书库分开，只读 TF 卡 `comics/`。/ Local CBZ comics shelf, series list, one-page reader and toolbar; separate from the library, reads `comics/` only. | `comic_store`, `zip_reader`, `book_image`, `book_cover` |
| `app_book.c` | TXT / EPUB / MOBI / AZW3 书架、目录、字号与逐书进度（MOBI 解析在 `main/book/book_mobi.c`，主机测试 `tools/book_mobi_host_test.c`）；晃动翻页实验默认关。/ TXT / EPUB / MOBI / AZW3 shelf, TOC, size and per-book progress (MOBI parsing is `main/book/book_mobi.c`, host test `tools/book_mobi_host_test.c`); experimental shake defaults off. | `book_*`, `ttf_font` |
| `app_tr_home.c` | 阅读首页（底栏第一格，开机和中键的去处）：大号时钟、继续阅读、阅读统计、最近阅读。/ The reading home (first tab; boot and the home key): large clock, continue reading, statistics, recent books. | `reading_stats`, `book_progress`, `book_cover` |
| `app_tr_stats.c` | 阅读统计详情：累计、这一年的热力图、读得最久的书。/ Reading statistics details: totals, a year heatmap, the books read longest. | `reading_stats` |
| `app_tr_card.c` | 存储管理（设置首页）：TF 卡占用条和图例（书籍、漫画、字体和词库、壁纸、缓存和数据、其他、可用；在 `on_tick` 里分段统计）、文件管理入口、重新挂载、重置（清设备数据和设置，保留用户文件；登记后重启，由 `main/app/tr_reset.c` 在开机时清，主机测试 `tools/run_card_wipe_host_test.sh`）、格式化。/ Storage (settings home): the TF card usage bar and legend (books, comics, fonts and lexicon, wallpaper, cache and data, other, free; summed in slices from `on_tick`), the way into the file manager, remount, reset (clears device data and settings, keeps user files; recorded, then done at boot by `main/app/tr_reset.c`; host test `tools/run_card_wipe_host_test.sh`) and format. | `tr_board`, FatFs |
| `app_tr_files.c` | 文件管理（设置 › 存储管理）：按文件夹浏览整张 TF 卡，改名、删除（两次确认）、新建文件夹；系统文件夹只读，在读的书和字体不能动。/ File manager (Settings › Storage): browse the whole TF card by folder, rename, delete (two confirmations) and create folders; system folders are read-only and the open book and font are locked. | `book_progress`, `page_cache`, `comic_store`, `tr_kbd` |
| `app_opds.c` | 网上书源（OPDS，书库右上角或设置 › 内容来源）：书源列表（加密存 TF 卡）、目录浏览、搜索、下载 EPUB / AZW3 / MOBI / TXT 到书库；解析在 `main/book/opds.c`，主机测试 `tools/opds_host_test.c`。/ Online sources (OPDS, from the library or Settings › Content sources): the source list (encrypted on the TF card), catalog browsing, search and EPUB / AZW3 / MOBI / TXT downloads into the library; parsing is `main/book/opds.c`, host test `tools/opds_host_test.c`. | `opds`, `treader_net`, `tr_wifi`, `book_store`, `tr_kbd` |
| `app_fanqie.c` | 番茄小说（只在番茄版，书源列表第一行）：搜索、榜单、下载 TXT、检查更新、服务器设置、番茄账号（扫码登录、账号书架、进度同步）；数据和联网在 `main/fanqie/`（`fanqie_store.c`、`fanqie_sync.c` 不联网，`fanqie_net.c`、`fanqie_account.c` 是后台任务，`default_server.cmake` 注入默认服务器），主机测试 `tools/run_fanqie_host_test.sh`。番茄版的代码都要在 `TREADER_FANQIE` 下，普通版不能带。/ Fanqie novels (Fanqie edition only, first row of the source list): search, rankings, TXT downloads, update checks, server settings and the Fanqie account (QR login, account shelf, progress sync); data and networking are in `main/fanqie/` (`fanqie_store.c` and `fanqie_sync.c` are offline, `fanqie_net.c` and `fanqie_account.c` the background job, `default_server.cmake` injects the default servers); host test `tools/run_fanqie_host_test.sh`. Everything Fanqie stays under `TREADER_FANQIE`, out of the regular edition. | `treader_net`, `tr_wifi`, `book_store`, `book_cover`, `tr_kbd` |
| `app_guide.c` | 使用指南（第一次开机选完语言后，或 设置 › 电源与设备）：欢迎、显示大小、按键、标签、看书、排版预设、放书、其他功能，写的操作要和固件一致。/ The guide (after the first-boot language choice, or Settings › Power & device): welcome, display size, keys, tabs, reading, layout presets, adding books and more; it must match what the firmware does. | `settings`, `tr_board` |
| `app_dict.c` | 字典（设置 › 内容来源 › 字典）：长按查词开关、每种书译成什么、先用哪一本、卡上的字典和方向、重新扫描、分段建索引。/ Dictionary (Settings › Content sources › Dictionary): the long-press lookup switch, the target per book language, which dictionary comes first, the dictionaries on the card and their directions, rescanning, and indexing in slices. | `tr_dict`, `dict` |
| `app_usb.c` | USB 传书：开始前说明；开始后卸 TF 卡交给电脑当 U 盘，只显示这一页（接管三键、占 PMU、无标签栏）；结束一律重启。板子没有 `TR_BOARD_CAP_USB_MSC` 时传书页不显示这一行。/ USB transfer: intro, then the TF card goes to the computer as a USB drive with only this page shown (owns keys and PMU, no tab bar); ending always restarts. Hidden from the transfer page without `TR_BOARD_CAP_USB_MSC`. | `tr_board` |
| `app_transfer.c` | 设备热点/已有 WiFi 传 TXT/EPUB/MOBI/AZW3 与 TF 卡 TTF 字体，触屏/网页配网与热点二维码，离页停止；停留期间不计空闲自动休眠；停止按钮返回进入前的位置。选网页标出保存过的网络、点了直接连，密码页“保存这个网络”先连后存，“已保存的网络”页逐个忘记（保存列表在 `main/app/tr_wifi.c`）。从设置 › Wi-Fi 进来（`app_transfer_open_wifi`）直接到选网页，不开传书服务，用 `tr_net_try` 试连。/ AP/STA book and TF font upload with touchscreen/web provisioning and hotspot QR; stops on exit; idle auto-sleep does not run while the page is current; the stop button returns to the entry origin. The network list marks saved networks that join on a tap, the password view's "save this network" connects before saving, and the saved-networks view forgets them one by one (the saved list is `main/app/tr_wifi.c`). Opened from Settings › Wi-Fi (`app_transfer_open_wifi`) it goes straight to the network list without the transfer service and tries networks with `tr_net_try`. | `read_pico_transfer`, `book_store`, `tr_wifi`, `treader_net` |

加页：在 `main/apps/` 新建文件，实现需要的回调，加进 `main/CMakeLists.txt`。要作为一个功能出现在底部标签栏，在 `tr_ui.h` 的 `tr_tab_t` 里加一项（标签名、图标在 `tr_ui.c`），在 `tr_nav.c` 的 `tr_nav_tab_app()` 映射到页面，KEY3 按 `tr_tab_t` 的顺序轮换；页面内的子页由所属功能页用 `request_app` 打开。不要改 `app_loop.c`。

To add a page: new file in `main/apps/`, implement the callbacks you need, add it to `main/CMakeLists.txt`. To make it a feature in the tab bar, add a `tr_tab_t` entry (label and icon in `tr_ui.c`) and map it in `tr_nav_tab_app()` in `tr_nav.c`; KEY3 cycles in `tr_tab_t` order; sub-pages are opened by their feature page with `request_app`. Leave `app_loop.c` alone.

## `app_desc_t` 契约 / Contract

定义在 [`main/app/app.h`](main/app/app.h)。主循环按返回值刷屏，见 [`main/app/app_loop.c`](main/app/app_loop.c) 的 `app_present()`。

Defined in [`main/app/app.h`](main/app/app.h). The loop presents via `app_present()` in [`main/app/app_loop.c`](main/app/app_loop.c).

| 返回值 / Return | 主循环做什么 / Loop does |
| --- | --- |
| `APP_REDRAW_NONE` | 不刷。/ No update. |
| `APP_REDRAW_AREA` | 只推 `area_hint()`。回调必须先画好 fb。模式是 `APP_DYNAMIC_REFRESH_MODE`（DU）。/ Push `area_hint()` only. Caller paints fb first. |
| `APP_REDRAW_PAGE` | 调 `render()`，整页 `APP_PAGE_REFRESH_MODE`（均衡档是 GL16）。/ `render()` then page mode. |
| `APP_REDRAW_FULL` | 调 `render()`；`APP_PAGE_FORCE_FULL` 时整屏 GC16，否则仍走页模式。/ `render()`; GC16 when force-full is on. |
| `APP_REDRAW_DONE` | 页面自己已经刷完。/ Page already presented. |

回调纯度：

- `render()`：纯绘制。禁止 I2C 写、蜂鸣、睡眠、改设置。中键长按的整屏强刷会复用它。/ Paint only. No I2C writes, buzzer, sleep, or settings. The middle-key hold refresh reuses it.
- `on_enter()`：上电、唤醒传感器、拉一次数据。/ Power-up and first sample.
- `on_media_lost()` 可选：主循环检测已挂载卡失效时调用，先停止文件/后台消费者，不画屏、不重挂载；返回后主循环回退字体并重绘。/ Optional mounted-media-loss callback: stop file/background consumers without drawing or remounting; the loop then falls back fonts and redraws.
- `on_exit()`：掉电、停传感器。/ Power-down.
- `on_lock()` 可选：每次锁屏前调用（浅睡也调），只存进度这类收尾，不画屏、不切页。/ Optional: before every lock (light sleep too); only wind-down such as saving progress, no drawing or page switch.
- `present()`：自定义推屏。返回 true 表示已经刷过，主循环不再推。/ Custom present; true means done.
- `on_touch()` / `on_gesture()` / `on_key()` / `on_tick()`：可有副作用，用返回值要刷屏。/ Side effects OK; return the redraw.
- `on_page()` 可选：实体翻页键（Metalio 的音量键），+1 下一页、-1 上一页；没有就不理。/ Optional physical page key (the Metalio volume keys), +1 next and -1 previous; ignored without it.
- `on_key_long()` 可选：仅接管三键的页面在同键单指保持500ms后触发一次，原按下动作先执行；滑出、多点、读错、睡眠、字体重载或切页取消。/ Optional owned-key hold callback fires once at 500ms after the normal press; leaving, multitouch, read errors, sleep, font reload and page switches cancel.
- `on_gesture()` 可选；提供后不再接收 `on_touch()`。主循环负责识别与全局中断取消，页面解释动作。/ Optional gesture callback replaces `on_touch`; the loop recognizes and cancels, the page interprets.
- `on_key()` 默认只收 `UI_KEY_1`；`owns_keys` 页面接收 KEY1、KEY3（按下时）和 KEY2（短按松手时）。中键（home）短按默认回主页（阅读首页）、长按 0.5 秒整屏刷新，都由主循环处理。/ Normally KEY1 only; `owns_keys` pages get KEY1/KEY3 on press and KEY2 on a short-press release outside the menu. The middle (home) key goes to the home page (the reading home) on a short press and refreshes on a 500 ms hold, both handled by the loop.

标志：

- `holds_pmu`：长时间独占 PMU（自检）。主循环的锁屏按键轮询让路。/ Page owns the PMU; lock-key poll yields.
- `owns_keys`：接管三键；菜单把手仍归主循环。/ Own all three keys; the handle stays with the loop.
- `enter_full`：进页走 `APP_REDRAW_FULL`，避免差分刷留边。/ Enter with a full refresh.
- `fixed_scale`：不跟显示大小，始终按 100% 画（出厂、演示页）。/ Ignore the display size and draw at 100% (factory and demo pages).

`app_ctx_t.request_app` 非空时，主循环在本轮末尾切页；`request_menu` 请求切到下一个功能（阅读 → 书库 → 漫画 → 设置 → 阅读）。同时设置时切页优先。/ At tick end, `request_app` switches pages and `request_menu` goes to the next feature (reading → library → comics → settings → reading); a page request takes priority.

## 术语表 / Glossary

| 术语 / Term | 中文 | English |
| --- | --- | --- |
| DU | 快速差分刷新，只驱动变化像素，灰阶少、残影多。 | Fast differential update. Drives changed pixels only. |
| GC16 | 16 级灰度全像素刷新。区域内白像素先压黑再擦白，刷新处一条黑带。 | 16-gray full-pixel update. Whites go black then white; a black flash. |
| GL16 | 16 级灰度，白底保持，不先压黑。 | 16-gray update that keeps an already-white background. |
| 跟随 DU / FOLLOW DU | 开机生成的 8 帧短波形，一次刷新连 diff 带扫描，用来跟手数字或读数。 | Boot-built 8-frame short waveform: one refresh does diff + scan. Used for live digits. |
| 连续 DU / continuous DU | 每轮只扫一个相位，软件记每像素剩余相位。帧率与黑度解耦。 | One DU phase per scan; software tracks leftover phases per pixel. |
| 跟手 | 手指或传感器在动时用 DU/连续 DU 追画面。 | Live tracking with DU / continuous DU while the finger or sensor moves. |
| 定稿 | 动作停下后用 GC16/GL16 整页（或指定区）清残影。 | Settle after motion with GC16/GL16 to clear ghosting. |
| 把手 | 没有标签栏的老页面右下角菜单按钮或 KEY3。切到下一个功能，不交给当前页。 | Menu handle (bottom-right on pages without a tab bar, or KEY3). Goes to the next feature; not dispatched to the page. |
| 冻结 / Frozen | 文件头里的产品决策。agent 不得改行为去“优化”它。 | Product decisions in the file banner. Do not “improve” them. |
| 均衡配置 | `APP_REFRESH_BALANCED`：整页 GL16，周期 GC16 压灰底，动态区 DU。 | Default refresh profile: GL16 pages, periodic GC16, DU for motion. |
| ALL_DU | 实验档：整机都走 DU，只看速度。 | Experimental profile: everything is DU. |
| 锁屏 | 电源键短按后的锁页。浅睡按键或拿起回原页。 | Lock face after a short power-key press. |
| 软睡 | `SOFT_SLEEP`：PMU 拉低 EN，再短按开机，不是硬复位。 | Soft sleep: PMU drops EN; a short press powers on without a hard reset. |
| VCOM | 面板公共电压（绝对值 mV）。出厂写入 PMU，主机只读。 | Panel common voltage (absolute mV). Factory-written in the PMU; host is read-only. |

注释里不要再展开这些词。/ Do not re-explain these terms in comments.

## 硬约束 / Hard rules

- 对外产品文案：中文用“小纸 Pico”，英文和日文用“Read Pico”；Read/0 仅可作为内部代号保留。/ Public product copy: use “小纸 Pico” in Chinese and “Read Pico” in English and Japanese; reserve Read/0 for the internal codename.

`冻结 / Frozen:` 段落是产品决策，不是建议。改行为前必须先改这段，并说明为什么决策变了。

A `冻结 / Frozen:` block is a decision, not a hint. Change the behavior only after rewriting that block and saying why the decision changed.

- 面板 VCOM 存在 PMU 里。主机开机读一次，不写 ESP NVS，产品页不提供修改入口。标定页（`vcom_setup.c`）是未标定时的出厂拦住路径。例外：Metalio E-Ink4-Plus 没有 PMU，出厂值走串口从板上单片机读，缓存在 NVS（`boards/metalio-e-ink4-plus/components/board/metalio_vcom*.c`），同样没有修改入口。/ VCOM lives in the PMU. Host reads once. No NVS copy. No product UI to edit it. `vcom_setup.c` is the factory gate when unset. Exception: the Metalio E-Ink4-Plus has no PMU; its factory value is read over UART from an on-board MCU and cached in NVS (`boards/metalio-e-ink4-plus/components/board/metalio_vcom*.c`), still with no way to edit it.
- 不要写 SY7636A 的 VCOM / VLDO / 放电 / 延时 / VCOMCTL。电源页只读。/ Do not write SY7636A VCOM / VLDO / discharge / delay / VCOMCTL. Power page is read-only.
- `boards/read-pico/sdkconfig.defaults` 的 120 MHz 时序依赖真机 Zbit flash。覆盖 HPM 表见 `read_pico_flash_hpm.c`。/ The 120 MHz timing in `boards/read-pico/sdkconfig.defaults` needs the onboard Zbit part. HPM override is `read_pico_flash_hpm.c`.
- `main/`（`main/pico/` 除外）不直接包含板级或芯片驱动的头文件，只经 `tr_board.h`；`python tools/check_board_includes.py` 检查。/ `main/` (except `main/pico/`) includes no board or chip driver header directly, only `tr_board.h`; `python tools/check_board_includes.py` checks it.
- 不要改 `drivers/epdiy/**` 来“整理注释”。/ Do not touch `drivers/epdiy/**` for comment cleanup.
- 不要手改 `main/font/fallback.h`、`main/font/stb_truetype.h`、`drivers/e0470_epaper_waveform/waveforms/*.h`。/ Do not hand-edit generated or vendored tables.
- 不改 UI 字面量或日志字符串，除非任务明确要求。/ Do not change UI strings or log text unless asked.
- 加了或改了界面上的中文字符串：写成 `T("…")`（静态初始化里写 `N_("…")`，用的地方 `T()`），运行 `python tools/i18n/i18n.py extract`，在 `i18n/ui.tsv` 补上英文和韩文（简短，格式符个数顺序不变，字都要在内置字体里），再跑 `gen` 和 `check`（CI 也跑 `check`）；拿中文当解析键、写进文件名或发给服务器的字符串不要包 `T()`。改了设备网页，三种语言的 HTML 一起改。`tools/page_render/run.sh` 默认画中英韩三种语言，长文字在英文、韩文里要看一遍。韩文字表变了重跑 `tools/gen_ko_font.py`。产品名英文和韩文是“Read Pico”。/ After adding or changing UI Chinese strings: write `T("…")` (`N_("…")` in static initializers, `T()` where used), run `python tools/i18n/i18n.py extract`, fill the English and Korean in `i18n/ui.tsv` (short; same format specifiers in the same order; every character in the built-in fonts), then `gen` and `check` (CI runs `check` too); strings used as parsing keys, file names or server text stay outside `T()`. When changing a device web page, change its HTML in all three languages. `tools/page_render/run.sh` draws Chinese, English and Korean by default; look at long text in English and Korean. Rerun `tools/gen_ko_font.py` when the Korean characters change. The English and Korean product name is "Read Pico".
- 界面长度（字号、行高、间距、图标、按钮）一律经 `TR_S()` / `UI_S()` 随显示大小放大，左右边距和细线除外；改页面后用 `tools/page_render`（`run.sh` 画 100% 和设置里的三档 115 / 130 / 145 并检查，`compare.sh` 确认 100% 逐像素不变）。/ UI lengths (font sizes, row heights, gaps, icons, buttons) go through `TR_S()` / `UI_S()` so they follow the display size, except side margins and hairlines; after changing a page, run `tools/page_render` (`run.sh` draws and checks 100% and the three settings sizes 115 / 130 / 145, `compare.sh` proves 100% is pixel-identical).

## 注释规范 / Comment style

全仓中英双语。只改注释，不改逻辑。

Every comment is bilingual. Comments only; no logic changes.

文件头：

```
/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：这个文件负责什么、边界在哪。
 *
 * English: what this file owns and where it stops.
 *
 * 冻结：不得做的事。
 * Frozen: things this file must not do.
 */
```

- 头文件公开 API 与 struct 成员用 `///`。/ Public API and struct fields: `///`.
- `.c` 内部用 `//`。不要 `/** */`。/ `.c` internals: `//`. No `/** */`.
- 单行：`// 中文。/ English.`
- 超过一行：中文一行，英文紧跟一行。/ Multi-line: Chinese line, then English line.
- `enum` 成员短尾注：`///< 中文 / English`
- 大 `.c` 用 `/* ---- 区块名 / Section ---- */` 分区。/ Large `.c` files use section banners.
- 术语见表，不在注释里重复解释。/ Use the glossary; do not redefine terms.
