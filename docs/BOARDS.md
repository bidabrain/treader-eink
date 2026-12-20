# 板型 / Boards

Treader 的界面和功能代码与硬件分开：`main/`（`main/pico/` 除外）只经板级接口 `tr_board.h` 碰硬件，每块板在
`boards/<板型>/` 里实现一份。现在只有小纸 Pico（`read-pico`）一块板。

Treader keeps the UI and feature code apart from the hardware: `main/` (except `main/pico/`) reaches hardware only
through the board interface `tr_board.h`, implemented once per board under `boards/<board>/`. Read Pico (`read-pico`)
is the only board today.

## 目录 / Layout

| 路径 / Path | 放什么 / Holds |
| --- | --- |
| `components/` | 系统组件，和硬件无关；`tr_board/` 是板级接口（只有头文件）/ System components, hardware-independent; `tr_board/` is the board interface (a header only) |
| `drivers/` | 芯片驱动，一颗芯片一个，不知道自己在哪块板上 / Chip drivers, one per chip, unaware of the board they sit on |
| `boards/<板型>/board.cmake` | 目标芯片 `BOARD_TARGET` 和显示用的板名 `BOARD_DISPLAY_NAME` / The target chip `BOARD_TARGET` and the display name `BOARD_DISPLAY_NAME` |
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
```

板型按 `-DBOARD=<板型>`、环境变量 `TREADER_BOARD`、默认 `read-pico` 的顺序定。`build_board.py` 每块板一个构建目录
`build-<板型>/`，配置文件也在里面，换板子编不用 `set-target`；ESP32-S31 的板子编之前要给 IDF 打的补丁在它的
`prepare_idf()` 里接。

The board comes from `-DBOARD=<board>`, then the `TREADER_BOARD` environment variable, then the default `read-pico`.
`build_board.py` gives each board its own build directory `build-<board>/` with its sdkconfig inside, so switching
boards needs no `set-target`; the IDF patches ESP32-S31 boards will need before a build hook into its `prepare_idf()`.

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
- 触摸和按键：一帧触摸（屏幕坐标）、屏外三键（返回 / 主页 / 下一个）、电源键短按。/ Touch, the three keys outside
  the panel (back / home / next) and the power key.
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
