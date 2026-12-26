# 板型 / Boards

Treader 的界面和功能代码与硬件分开：`main/`（`main/pico/` 除外）只经板级接口 `tr_board.h` 碰硬件，每块板在
`boards/<板型>/` 里实现一份。现在有小纸 Pico（`read-pico`，默认）和 Metalio E-Ink4-Plus（`metalio-e-ink4-plus`）两块板。

Treader keeps the UI and feature code apart from the hardware: `main/` (except `main/pico/`) reaches hardware only
through the board interface `tr_board.h`, implemented once per board under `boards/<board>/`. There are two boards
today: Read Pico (`read-pico`, the default) and the Metalio E-Ink4-Plus (`metalio-e-ink4-plus`).

## 目录 / Layout

| 路径 / Path | 放什么 / Holds |
| --- | --- |
| `components/` | 系统组件，和硬件无关；`tr_board/` 是板级接口（只有头文件）/ System components, hardware-independent; `tr_board/` is the board interface (a header only) |
| `drivers/` | 芯片驱动，一颗芯片一个，不知道自己在哪块板上 / Chip drivers, one per chip, unaware of the board they sit on |
| `boards/<板型>/board.cmake` | 目标芯片 `BOARD_TARGET` 和显示用的板名 `BOARD_DISPLAY_NAME`；可选 `BOARD_RAILS_IDLE_MS`（高压轨空闲多久断电，默认 8000）、`BOARD_GC16_EVERY`（几次差分刷升一次 GC16，默认 14）和 `BOARD_IMAGE_GAMMA`（图片压暗的伽马，默认不调）/ The target chip `BOARD_TARGET` and the display name `BOARD_DISPLAY_NAME`; optional `BOARD_RAILS_IDLE_MS` (how long idle rails stay up, default 8000), `BOARD_GC16_EVERY` (soft updates per GC16, default 14) and `BOARD_IMAGE_GAMMA` (picture darkening gamma, unset by default) |
| `boards/<板型>/sdkconfig.defaults` | 这块板的配置（芯片、flash 和 PSRAM 时序、缓存、CPU、控制台、USB），叠在仓库根的共用配置之后 / The board's configuration (chip, flash and PSRAM timing, cache, CPU, console, USB), applied after the shared one at the root |
| `boards/<板型>/components/board/` | 板级接口的实现；在 `PRIV_REQUIRES` 里列出用到的驱动 / The interface implementation; lists the drivers it uses in `PRIV_REQUIRES` |
| `boards/<板型>/components/…` | 只有这块板有的东西（BSP、板上单片机的协议、USB 传书）/ What only this board has (BSP, the on-board MCU protocol, USB transfer) |
| `main/pico/` | 小纸 Pico 自己的页（概览、设备自检、出厂 VCOM 标定），只在 `read-pico` 上编，经 `main/board_pages.h` 接进来；别的板编 `main/board_pages_none.c` / Read Pico's own pages (overview, self-test, factory VCOM), built on `read-pico` only and wired in through `main/board_pages.h`; other boards build `main/board_pages_none.c` |

编译只带 `main` 用到的组件（`MINIMAL_BUILD`）：`drivers/` 里这块板没用的驱动不编译、不进固件。

A build includes only what `main` needs (`MINIMAL_BUILD`): drivers this board does not use are neither compiled nor
linked.

## 编译 / Build

```
idf.py build                                  # 小纸 Pico，和以前一样 / Read Pico, as before
python tools/build_board.py --list
python tools/build_board.py <板型 / board>
python tools/build_board.py <板型 / board> --fanqie   # 番茄版 / Fanqie edition
```

板型按 `-DBOARD=<板型>`、环境变量 `TREADER_BOARD`、默认 `read-pico` 的顺序定。`build_board.py` 每块板一个构建目录
`build-<板型>/`，配置文件也在里面，换板子编不用 `set-target`。ESP32-S31 的板子编之前由 `prepare_idf()` 给 IDF 打两个补丁
（`tools/idf_s31_flash_guard.py`、`tools/idf_s31_sleep_clock.py`，照搬 TreaderOS），所以 S31 板子要用 `build_board.py` 编。

`--fanqie` 编番茄版，目录是 `build-<板型>-fanqie/`，主程序叫 `Read_Pico_Fanqie.bin`。默认服务器在编译时从项目根目录的
`local.properties`（已忽略，不入库）或同名环境变量读 `DOWNLOADER_URL`、`DOWNLOADER_PASSWORD`、`STORE_URL`，混淆后放进固件；
都不给也能编，只是没有默认下载器。CI 用仓库里同名的 secrets。放进公开固件的值能被人取出来，别用重要密码。

`--fanqie` builds the Fanqie edition into `build-<board>-fanqie/`, with the app named `Read_Pico_Fanqie.bin`. Its default
servers are read at build time from `DOWNLOADER_URL`, `DOWNLOADER_PASSWORD` and `STORE_URL` in `local.properties` in the
project root (ignored by Git) or environment variables of the same names, and stored obfuscated; without them it builds
with no default downloader. CI uses repository secrets of the same names. Values in a public firmware can be extracted,
so never use an important password.

The board comes from `-DBOARD=<board>`, then the `TREADER_BOARD` environment variable, then the default `read-pico`.
`build_board.py` gives each board its own build directory `build-<board>/` with its sdkconfig inside, so switching
boards needs no `set-target`. Before an ESP32-S31 board builds, `prepare_idf()` applies two IDF patches
(`tools/idf_s31_flash_guard.py`, `tools/idf_s31_sleep_clock.py`, taken from TreaderOS), so S31 boards build through
`build_board.py`.

## 板级接口 / The board interface

见 [`components/tr_board/include/tr_board.h`](../components/tr_board/include/tr_board.h)。分几块：

See the header for details. It covers:

- 能力：`tr_board_caps()` 报这块板有什么（电源键、RTC、加速度计、软睡、关机、USB 传书、出厂 VCOM、开机原因）。
  / Capabilities: `tr_board_caps()` reports what the board has (power key, RTC, accelerometer, soft sleep, power-off,
  USB transfer, factory VCOM, boot reason).
- 开机：`tr_board_init()` 带起整块板，交回 EPDiy 的高层状态和帧缓冲；读 VCOM、屏幕轨打开后的板级收尾、是不是按键开机。
  / Bring-up, handing back EPDiy's state and framebuffer; loading VCOM, board work once the rails are on, and whether
  this was a key power-on.
- 墨水屏：日常、跟手、8 灰阶波形，每次推屏前的扫描时序和预填行数，撤驱动，供数不足时退回安全像素时钟。/ Panel:
  everyday, follow and 8-gray waveforms, scan timing and prefill before each update, drive release and the pixel clock
  fallback on underrun.
- 触摸和按键：一帧触摸（屏幕坐标）、屏外三键（返回 / 主页 / 下一个）、电源键短按、实体翻页键（交给页面的
  `on_page`）和前光键。/ Touch, the three keys outside the panel (back / home / next), the power key, physical page
  keys (handed to a page's `on_page`) and a frontlight key.
- 前光：开关、亮度、冷暖；板子睡前熄灯、醒来恢复，设置存在 NVS。/ Frontlight: on/off, brightness and warmth; the
  board turns it off for sleep and restores it on waking, and the setting lives in NVS.
- 电源：电量和充电、外部供电、开机原因和闹钟、浅睡（可选拿起唤醒）、软睡、关机、睡前停声音。/ Battery and charging,
  external power, boot reason and alarm, light sleep (optional pickup wake), soft sleep, power-off, stopping sound
  before sleep.
- 时钟、晃动翻页、TF 卡（探测、挂载信息、重挂、格式化、落盘、挂载代数）、USB 传书。/ The clock, shake page turns,
  the TF card (probe, mount info, remount, format, sync, mount generation) and USB transfer.

板子没有的能力不报错，按“没有”回答：没有屏外按键区就总是 -1，没有 RTC 时 `tr_board_rtc_get()` 返回 false，没有加速度
计就不能晃动翻页、只等电源键唤醒，没有 USB 传书时传书页不显示那一行，没有自带页时设置 › 关于不显示设备信息和自检。

A missing capability is not an error; it answers none: no key strip means always -1, no RTC means
`tr_board_rtc_get()` returns false, no accelerometer means no shake turns and key-only wake, no USB transfer hides
that row on the transfer page, and no board pages hide the device and self-test rows in Settings › About.

## Metalio E-Ink4-Plus

ESP32-S31，1216×684 墨水屏（8 位总线，20 MHz，供数不足退 16 MHz），TPS65185 屏幕电源，TCA9555 扩展口（屏幕电源控制、
电源键、音量键、触摸复位、关机脉冲），FT6336U 触摸（屏下边框三个虚拟键：主页、返回、下一个），BQ27220 电量计，
CX25601N 充电芯片（只读），PCF8563 时钟，SC7A20H 加速度计，冷暖两路前光。板级代码照搬 TreaderOS 的同名板子，那边在真机上
验过；USB 传书照 Metalio 官方固件。

ESP32-S31, a 1216x684 panel (8-bit bus at 20 MHz, 16 MHz after an underrun), the TPS65185 panel PMIC, a TCA9555
expander (panel power control, power key, volume keys, touch reset, power-off pulses), FT6336U touch (three virtual
keys on the bezel below the panel: home, back, next), the BQ27220 gauge, the CX25601N charger (read only), the PCF8563
clock, the SC7A20H accelerometer and a two-channel (cool / warm) frontlight. The board code is taken from TreaderOS's
board of the same name, tested on hardware there; USB transfer follows the Metalio stock firmware.

- VCOM：出厂值在主板的一颗小单片机里，开机后台走串口读（`metalio_vcom.c`），读到就缓存在 RTC 内存和 NVS，下次冷上电
  换上；没读到用缓存或默认 1.20 V。这块板没有 PMU，是 AGENTS.md 里“VCOM 只在 PMU、不写 NVS”的例外。/ VCOM: the factory
  value sits in a small MCU on the board and is read over UART in the background at boot (`metalio_vcom.c`), cached in
  RTC memory and NVS and adopted at the next cold power-up; without it the cache or the 1.20 V default is used. The
  board has no PMU and is the exception to AGENTS.md's "VCOM only in the PMU, never in NVS".
- 软睡是深睡：电源键经扩展口中断叫醒后重新开机。关机给电源芯片发两串脉冲，没关掉就退到深睡。/ Soft sleep is deep
  sleep: the power key wakes it through the expander interrupt and it boots again. Power-off pulses the power IC twice
  and falls back to deep sleep if power stays.
- 按键：音量加上一页、音量减下一页（看书、看漫画时；书架和目录翻一屏），侧面 BOOT 键短按开关前光，亮度和冷暖在
  设置 › 显示与阅读 › 前光（照 TreaderOS）。/ Keys: volume up is the previous page and volume down the next (in books and
  comics; a screen on the shelf and TOC), and a short press of the side BOOT key switches the frontlight, with brightness
  and warmth in Settings › Display & reading › Front light (as in TreaderOS).
- USB 传书：TF 卡经 TinyUSB 当 U 盘，走 S31 的高速 USB；Type-C 口由 GPIO36 的模拟开关在串口 / JTAG（高，开机默认）和
  U 盘（低）之间切换，结束时拨回串口再重启（照 Metalio 官方固件，`metalio_usb.c`）。传书期间没有调试串口。/ USB
  transfer: TinyUSB exposes the TF card as a drive on the S31's high-speed USB; the GPIO36 analog switch routes the
  Type-C port to Serial/JTAG (high, the boot default) or the drive (low), and returns it to Serial/JTAG before the
  restart that ends a session (after the Metalio stock firmware, `metalio_usb.c`). There is no debug console during a
  transfer.
- 图片压暗：`BOARD_IMAGE_GAMMA 1.6`（照 TreaderOS），图片解码后先压暗中间调再抖动。/ Picture darkening:
  `BOARD_IMAGE_GAMMA 1.6` (as in TreaderOS) darkens mid tones after decoding, before dithering.
- 不做晃动翻页（产品里没有入口）。/ No shake page turns (the product has no entry for them).

## 检查 / Checks

`python tools/check_board_includes.py` 查 `main/`（`main/pico/` 除外）有没有直接包含板级或芯片驱动的头文件。

`python tools/check_board_includes.py` checks that nothing in `main/` (except `main/pico/`) includes a board or chip
driver header directly.

## 加一块板 / Adding a board

1. 新建 `boards/<板型>/board.cmake`（`BOARD_TARGET`、`BOARD_DISPLAY_NAME`）和 `sdkconfig.defaults`。/ Create
   `boards/<board>/board.cmake` and `sdkconfig.defaults`.
2. 在 `boards/<板型>/components/board/` 实现 `tr_board.h`，`REQUIRES tr_board`，`PRIV_REQUIRES` 列出用到的驱动。
   / Implement `tr_board.h` in `boards/<board>/components/board/`, with `REQUIRES tr_board` and the drivers it uses in
   `PRIV_REQUIRES`.
3. 新芯片的驱动放 `drivers/`。/ Put drivers for new chips in `drivers/`.
4. `python tools/build_board.py <板型>`。/ Build it.
