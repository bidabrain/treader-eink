/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：板级接口。产品代码（main/）只经这里碰硬件：开机、墨水屏的板级时序和波形、触摸和屏外按键、电源键、电量、睡眠和
 * 关机、时钟、加速度计、TF 卡、USB 传书。每块板在 boards/<板型>/components/board/ 里实现一份，芯片驱动在 drivers/，由板子
 * 自己挑。墨水屏统一走 EPDiy，屏幕尺寸、旋转和帧缓冲都经 EPDiy 拿。
 *
 * English: The board interface. Product code (main/) touches hardware only through here: bring-up, the panel's board
 * timing and waveforms, touch and the keys outside the panel, the power key, battery, sleep and power-off, the clock,
 * the accelerometer, the TF card and USB transfer. Each board implements it once in boards/<board>/components/board/,
 * picking its chip drivers from drivers/. Every panel goes through EPDiy, so the screen size, rotation and framebuffer
 * come from EPDiy.
 *
 * 冻结：接口只说要做什么，不出现芯片名和引脚；板子没有的能力按各函数说明返回“没有”，不报错。
 * Frozen: the interface says what to do, never naming chips or pins; a capability a board lacks answers "none" as
 * each function describes, never an error.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "epd_highlevel.h"
#include "epdiy.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 能力 / Capabilities ---- */

/// 板子有哪些可选能力，tr_board_caps() 返回它们的或。设置页据此隐藏板子没有的行。
/// The optional capabilities of a board; tr_board_caps() returns them OR-ed. Settings hides rows a board lacks.
typedef enum {
    TR_BOARD_CAP_POWER_KEY = 1 << 0,     ///< 电源键事件能读 / Power-key events can be read
    TR_BOARD_CAP_RTC = 1 << 1,           ///< 断电也走的时钟 / A clock that runs without power
    TR_BOARD_CAP_ACCEL = 1 << 2,         ///< 加速度计：晃动翻页、拿起唤醒 / Accelerometer: shake turns, pickup wake
    TR_BOARD_CAP_SOFT_SLEEP = 1 << 3,    ///< 断主机电、短按开机 / Host power cut, short press boots
    TR_BOARD_CAP_POWER_OFF = 1 << 4,     ///< 关机、长按开机 / Power off, hold to boot
    TR_BOARD_CAP_USB_MSC = 1 << 5,       ///< USB 传书（TF 卡当 U 盘）/ USB transfer (the TF card as a USB drive)
    TR_BOARD_CAP_FACTORY_VCOM = 1 << 6,  ///< VCOM 未标定时开机进出厂标定 / Boot gates into factory VCOM when unset
    TR_BOARD_CAP_POWER_STATUS = 1 << 7,  ///< 能报开机原因和唤醒设置 / Reports the boot reason and wake settings
    TR_BOARD_CAP_PAGE_KEYS = 1 << 9,     ///< 实体翻页键（音量键）/ Physical page keys (volume keys)
    TR_BOARD_CAP_FRONTLIGHT = 1 << 8,    ///< 前光（背光），能调亮度和冷暖 / A frontlight with brightness and warmth
} tr_board_cap_t;

/// 现在有的能力（tr_board_cap_t 的或）。开机后某个外设失败，对应的能力就没有。/ The capabilities present now (tr_board_cap_t
/// OR-ed). A peripheral that failed at bring-up leaves its capability out.
uint32_t tr_board_caps(void);

/* ---- 开机 / Bring-up ---- */

/// 开机后板子交给系统的东西。/ What the board hands the system after bring-up.
typedef struct {
    EpdiyHighlevelState hl;   ///< 墨水屏高层状态，已经装好默认波形 / Panel high-level state with the default waveform
    uint8_t* framebuffer;     ///< 帧缓冲（EPDiy 的） / The framebuffer (EPDiy's)
    bool touch_ready;         ///< 触摸能用 / Touch works
    bool accel_ready;         ///< 加速度计能用 / The accelerometer works
} tr_board_hw_t;

/// 把整块板带起来：墨水屏、TF 卡探测、加速度计、电源管理、触摸。只有墨水屏起不来才返回错误，别的外设失败只是对应能力
/// 没有。VCOM 由 tr_board_vcom_load() 另外装。/ Bring the whole board up: the panel, the TF card probe, the
/// accelerometer, power management and touch. Fails only when the panel cannot start; other peripherals that fail just
/// leave that capability absent. VCOM is loaded separately by tr_board_vcom_load().
esp_err_t tr_board_init(tr_board_hw_t* hw);

/// 读出面板标定的 VCOM 交给 EPDiy。返回 false 表示没标定过（还用板子默认值）；有 TR_BOARD_CAP_FACTORY_VCOM 的板子随后
/// 开机进出厂标定，别的板子照常开机。/ Load the panel's calibrated VCOM into EPDiy. false means it was never set (the
/// board default stays); boards with TR_BOARD_CAP_FACTORY_VCOM then gate boot into factory calibration, others boot as
/// usual.
bool tr_board_vcom_load(void);

/// 开机时高压轨第一次打开之后调一次：板子可以在这时普查要轨上电才应答的芯片。/ Called once at boot right after the
/// rails first come on: the board may survey chips that answer only with the rails up.
void tr_board_boot_rails_on(void);

/// 这次开机是不是按电源键开的（可能是软睡后按键唤醒）。不知道时返回 false。/ Whether this boot came from a power-key
/// press (possibly a key wake after soft sleep). false when unknown.
bool tr_board_boot_by_key(void);

/* ---- 墨水屏 / Panel ---- */

/// 默认波形（整页、局部刷新都用它）。/ The default waveform, for page and partial refreshes.
const EpdWaveform* tr_board_waveform(void);

/// 跟手用的短波形；板子没有就返回 NULL。/ The short waveform for live tracking; NULL when the board has none.
const EpdWaveform* tr_board_follow_waveform(void);

/// 只分 8 级灰的快一点的波形（GL16 少几相），快速翻页用；板子没有就返回 NULL。/ A faster waveform with only 8 gray
/// steps (GL16 with fewer phases), for fast page turns; NULL when the board has none.
const EpdWaveform* tr_board_gray8_waveform(void);

/// GC16 补全刷、整屏刷和出错恢复用的波形；返回 NULL 就和日常一样用 tr_board_waveform()。/ The waveform for GC16
/// cleanups, full refreshes and recovery; NULL means the everyday tr_board_waveform().
const EpdWaveform* tr_board_cleanup_waveform(void);

/// 上次问过之后，板子是否在上电时换成了新读到的 VCOM；问一次就清掉。为真时系统把这次推屏升成整屏 GC16。没有这回事的板子
/// 返回 false。/ Whether the board switched to a newly read VCOM at power-on since the last call; reading clears it.
/// When true the system makes this update a full-screen GC16. Boards without this return false.
bool tr_board_epd_vcom_changed(void);

/// 每次推屏、打开高压轨之前调：按这次的波形和模式调好板级扫描时序。bulk_io 为真表示后台在大量读写 PSRAM（读卡、联网），
/// 喂行要多留余量。/ Call before every update, before the rails go on: set the board's scan timing for this waveform
/// and mode. bulk_io means the background is moving a lot through PSRAM (card I/O, networking), so line feeding needs
/// more margin.
void tr_board_epd_prepare(const EpdWaveform* waveform, enum EpdDrawMode mode, bool bulk_io);

/// 每次推屏之后调：撤掉面板驱动和 VCOM（高压轨由系统按空闲超时关）。返回 false 表示没撤掉，系统稍后再调。
/// Call after every update: release the panel drive and VCOM (the system drops the rails on its idle timeout).
/// false means it did not take; the system calls again shortly.
bool tr_board_epd_release_drive(void);

/// 推屏供数不足（EPD_DRAW_EMPTY_LINE_QUEUE）时调：退回确定安全的像素时钟。返回退回后的 MHz。
/// Call on an update underrun (EPD_DRAW_EMPTY_LINE_QUEUE): fall back to the known-safe pixel clock. Returns the MHz
/// in use afterwards.
int tr_board_epd_underrun(void);

/// 现在的像素时钟（MHz）。/ The pixel clock in use (MHz).
int tr_board_epd_pclk_mhz(void);

/* ---- 触摸和按键 / Touch and keys ---- */

/// 一帧触摸最多几个点。/ The most points in one touch frame.
#define TR_TOUCH_MAX_POINTS 2

/// 一个触摸点。/ One touch point.
typedef struct {
    bool active;   ///< 这个点按着 / This point is down
    uint16_t x;
    uint16_t y;
} tr_touch_point_t;

/// 一帧触摸，坐标是触摸面板坐标（已按显示旋转换好；屏外按键区在显示区外）。/ One touch frame in touch-panel
/// coordinates (display rotation applied; key areas outside the panel lie beyond the display area).
typedef struct {
    bool touched;    ///< 有手指按着 / A finger is down
    uint8_t count;   ///< 按着的点数 / Number of points down
    uint16_t x;      ///< 第一个点 / First point
    uint16_t y;
    tr_touch_point_t points[TR_TOUCH_MAX_POINTS];
} tr_touch_t;

/// 读一帧触摸。板子没有触摸时不会被调用（tr_board_hw_t.touch_ready 为假）。/ Read one touch frame. Not called when
/// the board has no touch (tr_board_hw_t.touch_ready is false).
esp_err_t tr_board_touch_read(tr_touch_t* out);

/// 屏外按键，和 ui_menu.h 的 UI_KEY_1/2/3 同号。/ Keys outside the panel, numbered as UI_KEY_1/2/3 in ui_menu.h.
typedef enum {
    TR_KEY_BACK = 0,   ///< 左键：返回 / Left: back
    TR_KEY_HOME = 1,   ///< 中键：回首页，长按整屏刷新 / Middle: home; hold for a full refresh
    TR_KEY_NEXT = 2,   ///< 右键：下一个功能、阅读时下一页 / Right: next feature, next page while reading
} tr_key_t;

/// 触摸点落在屏外按键区就返回是哪个键（tr_key_t），否则 -1。板子没有这种按键区就总是 -1。
/// If a touch point falls on a key area outside the panel, return which key (tr_key_t); otherwise -1. Always -1
/// on a board without such an area.
int tr_board_key_hit(int x, int y);

/// 电源键短按过一次就返回 true（读走就清掉）。系统每 200 ms 问一次；没有 TR_BOARD_CAP_POWER_KEY 时不问。
/// True once per short press of the power key (cleared when read). The system asks every 200 ms, and not at all
/// without TR_BOARD_CAP_POWER_KEY.
bool tr_board_take_power_key(void);

/// 实体翻页键（比如音量键）按了一下：+1 下一页，-1 上一页，没有就是 0（读走就清掉）。系统每轮问一次；没有这种键的板子
/// 总是 0。/ A physical page key (such as a volume key) was pressed: +1 next page, -1 previous, 0 for none (cleared when
/// read). The system asks every tick; always 0 on boards without such keys.
int tr_board_take_page_key(void);

/// 前光键短按过一次就返回 true（读走就清掉），系统拿它开关前光。没有这种键的板子总是 false。/ True once per short
/// press of the frontlight key (cleared when read); the system switches the frontlight with it. Always false on boards
/// without such a key.
bool tr_board_take_light_key(void);

/// 等电源键松开（最多 timeout_ms），免得进睡那一下被同一次按压叫醒。没有电源键就马上返回。/ Wait for the power key to
/// be released (timeout_ms at most) so the same press does not wake the sleep it starts. Returns at once without one.
void tr_board_wait_power_key_release(int timeout_ms);

/// 丢掉锁屏期间排着的按键等事件。/ Drop key and other events queued while locked.
void tr_board_discard_events(void);

/* ---- 电源 / Power ---- */

/// 电量 0..100；读不到返回 -1。/ Battery 0..100; -1 when unknown.
int tr_board_battery_percent(void);

/// 电量和是不是在充电（充满但还插着电也算）；读不到返回 false。/ Battery level and whether it is charging (full while
/// still plugged in counts); false when unknown.
bool tr_board_battery(int* percent, bool* charging);

/// 现在插着外部电源没有（会现读一次）。读不到时算有。/ Whether external power is present now (read fresh). Unknown
/// counts as present.
bool tr_board_external_power(void);

/// 电源管理报的开机原因和唤醒设置（TR_BOARD_CAP_POWER_STATUS）。/ The boot reason and wake settings reported by power
/// management (TR_BOARD_CAP_POWER_STATUS).
typedef struct {
    bool ok;                  ///< 电源管理应答了 / Power management answered
    uint8_t boot_reason;      ///< 0 未知、1 冷启动、2 按键、3 主机、4 看门狗、5 来电、6 闹钟 / 0 unknown, 1 cold, 2 key,
                              ///< 3 host, 4 watchdog, 5 charger, 6 alarm
    uint8_t alarm_mode;       ///< 闹钟开着就非 0 / Non-zero when an alarm is set
    uint8_t wake_on_charge;   ///< 来电开机开着就非 0 / Non-zero when power-on by charger is on
} tr_board_power_status_t;

/// 读开机原因和唤醒设置。refresh 为真时整个重读一遍，否则只轮询变化。出错时 *out 仍按上次的值填好。/ Read the boot
/// reason and wake settings. With refresh everything is read again; otherwise only changes are polled. On error *out
/// is still filled with the last values.
esp_err_t tr_board_power_status(bool refresh, tr_board_power_status_t* out);

/// 浅睡怎么醒的。/ How a light sleep ended.
typedef enum {
    TR_BOARD_WAKE_NONE = 0,   ///< 没睡成 / Never slept
    TR_BOARD_WAKE_KEY,        ///< 按电源键醒 / Woken by the power key
    TR_BOARD_WAKE_PICKUP,     ///< 拿起醒 / Woken by a lift
} tr_board_wake_t;

/// 浅睡：确认屏轨已断，停外设，睡到按电源键（pickup_wake 为真且板子有加速度计时，拿起也行）才返回，回来时外设已恢复。
/// 调用前锁屏画面要画好、高压轨要关。/ Light sleep: make sure the panel rails are off, park peripherals and sleep until
/// the power key (or a lift, when pickup_wake is set and the board has an accelerometer); peripherals are back on
/// return. Draw the lock face and drop the rails first.
tr_board_wake_t tr_board_light_sleep(bool pickup_wake);

/// 软睡：断主机电，短按电源键重新开机。只在失败时返回，返回时外设已恢复。调用前锁屏画面要画好。没有
/// TR_BOARD_CAP_SOFT_SLEEP 返回 ESP_ERR_NOT_SUPPORTED。/ Soft sleep: cut host power; a short press of the power key boots
/// again. Returns only on failure, with peripherals restored. Draw the lock face first. ESP_ERR_NOT_SUPPORTED without
/// TR_BOARD_CAP_SOFT_SLEEP.
esp_err_t tr_board_soft_sleep(void);

/// 关机：断主机电，长按电源键开机。约定同 tr_board_soft_sleep()。/ Power off: cut host power; holding the power key
/// boots. Same contract as tr_board_soft_sleep().
esp_err_t tr_board_power_off(void);

/// 停掉正在放的声音（锁屏整屏刷新前）。没有发声硬件什么也不做。/ Stop any sound playing (before the lock-face full
/// refresh). Does nothing without sound hardware.
void tr_board_sound_stop(void);

/* ---- 前光 / Frontlight ---- */

/// 前光状态。亮度、冷暖都是 0..100（冷暖 0 是全冷、100 是全暖）。/ Frontlight state. Brightness and warmth are 0..100
/// (warmth 0 is fully cool, 100 fully warm).
typedef struct {
    bool enabled;     ///< 开着 / On
    int brightness;   ///< 亮度 / Brightness
    int warmth;       ///< 暖光占比 / Share of warm light
} tr_frontlight_t;

/// 读前光现在的状态；没有 TR_BOARD_CAP_FRONTLIGHT 返回 false。/ Read the frontlight's current state; false without
/// TR_BOARD_CAP_FRONTLIGHT.
bool tr_board_frontlight_get(tr_frontlight_t* out);

/// 设前光。板子锁屏、睡眠时自己熄灯，醒来恢复到最后设的状态。/ Set the frontlight. The board turns it off for locks and
/// sleep and restores the last state on waking.
esp_err_t tr_board_frontlight_set(const tr_frontlight_t* state);

/* ---- 时钟 / Clock ---- */

/// 读断电也在走的时钟（UTC 秒）。板子没有这种时钟或它还没设过时返回 false。只在主循环里调。/ Read the clock that keeps
/// running without power (UTC seconds). false when the board has none or it was never set. Call from the main loop
/// only.
bool tr_board_rtc_get(int64_t* unix_sec);

/// 把这个时间写进那个时钟。没有时钟返回 ESP_ERR_INVALID_STATE。只在主循环里调。/ Write this time to that clock.
/// ESP_ERR_INVALID_STATE without one. Call from the main loop only.
esp_err_t tr_board_rtc_set(int64_t unix_sec);

/* ---- 加速度计 / Accelerometer ---- */

/// 开始检测晃动：阈值 ths_mg 毫 g，连续 duration 个采样。返回是否开起来了；没有加速度计返回 false。/ Start sensing
/// shakes: threshold ths_mg milli-g over duration samples. Returns whether it started; false without an
/// accelerometer.
bool tr_board_shake_start(int ths_mg, int duration);

/// 停止检测晃动，传感器回到原来的配置并断电。/ Stop sensing shakes; the sensor returns to its previous configuration and
/// powers down.
void tr_board_shake_stop(void);

/// 传感器还开着（锁屏会把它断电）。/ Whether the sensor is still powered (a lock powers it down).
bool tr_board_shake_armed(void);

/// 读一次晃动状态：1 在晃，0 没晃，-1 读不到。/ Read the shake state once: 1 shaking, 0 still, -1 unreadable.
int tr_board_shake_read(void);

/* ---- TF 卡 / TF card ---- */

/// TF 卡状态。/ TF card state.
typedef struct {
    bool present;              ///< 插着卡 / A card is inserted
    bool mounted;              ///< 挂在 /sdcard / Mounted at /sdcard
    bool needs_format;         ///< 卡上没有能用的文件系统 / No usable filesystem on the card
    char name[8];              ///< 卡名 / Card name
    uint64_t capacity_bytes;
    uint64_t free_bytes;
    esp_err_t error;           ///< 最近一次挂载的结果 / Result of the last mount
} tr_sd_info_t;

/// 开始在后台探测并挂载 TF 卡。/ Start probing and mounting the TF card in the background.
esp_err_t tr_board_sd_start_probe(void);

/// 查询实时卡状态并锁存失效，不卸载卡；拔卡后容量清零，重新插入也须显式 remount。探测没完返回 ESP_ERR_NOT_FINISHED，
/// 失效返回 ESP_ERR_INVALID_STATE。/ Sample the live card state and latch invalidation without unmounting; removal
/// clears capacity and reinsertion requires an explicit remount. ESP_ERR_NOT_FINISHED while probing,
/// ESP_ERR_INVALID_STATE once invalidated.
esp_err_t tr_board_sd_get_info(tr_sd_info_t* info);

/// 问挂着的卡还在不在；不回应就和拔卡一样锁存失效。没挂载、正在探测或交给 USB 时什么也不做。/ Ask whether the mounted
/// card still answers; no answer latches invalidation like a removal. Does nothing when unmounted, probing or handed to
/// USB.
esp_err_t tr_board_sd_check(void);

/// 重新挂载（拔卡失效后恢复的唯一入口）。调用前关闭所有卡上句柄。/ Remount (the only recovery after removal
/// invalidation). Close every card handle first.
esp_err_t tr_board_sd_remount(void);

/// 格式化，仅在用户明确确认后调用。/ Format; only after an explicit user confirmation.
esp_err_t tr_board_sd_format(void);

/// 已挂载则卸载落盘。探测未完成返回 ESP_ERR_NOT_FINISHED。/ Unmount if mounted so writes land. ESP_ERR_NOT_FINISHED
/// while probing.
esp_err_t tr_board_sd_sync(void);

/// 挂载代数：挂上、卸下或发现卡失效时变化。/ Mount generation: changes on mount, unmount or detected invalidation.
uint32_t tr_board_sd_generation(void);

/// 挂着的卡在 FatFs 里的盘号，没挂载时 -1。/ The mounted card's FatFs drive number, or -1 when unmounted.
int tr_board_sd_fat_drive(void);

/* ---- USB 传书 / USB transfer ---- */

/// USB 连接状态。/ USB connection state.
typedef enum {
    TR_USB_WAITING = 0,   ///< 等电脑连上 / Waiting for a computer
    TR_USB_CONNECTED,     ///< 电脑已连上 / Connected to a computer
    TR_USB_GONE,          ///< 连过又没信号了：拔线或总线挂起（看供电区分）/ Was connected, now detached or suspended
                          ///< (tell them apart by external power)
} tr_usb_state_t;

/// USB 传书的状态。/ USB transfer status.
typedef struct {
    tr_usb_state_t state;
    bool ejected;          ///< 电脑弹出过，且没再挂回 / The computer ejected and has not taken the drive back
    uint64_t read_bytes;   ///< 电脑读走的字节 / Bytes the computer read
    uint64_t write_bytes;  ///< 电脑写入的字节 / Bytes the computer wrote
    int64_t gone_ms;       ///< 进入 GONE 的时间（esp_timer 毫秒）/ When GONE began (esp_timer ms)
    int64_t io_ms;         ///< 最近一次读写的时间 / Time of the last read or write
} tr_usb_status_t;

/// 把 TF 卡从文件系统拿下来准备交给 USB。之后卡不再归设备，只能重启恢复；调用前关闭所有卡上句柄。没卡返回
/// ESP_ERR_NOT_FOUND，卡正忙返回 ESP_ERR_NOT_FINISHED，没有 TR_BOARD_CAP_USB_MSC 返回 ESP_ERR_NOT_SUPPORTED。/ Take the
/// TF card off the filesystem for USB. The card no longer belongs to the device and only a restart recovers; close
/// every card handle first. ESP_ERR_NOT_FOUND without a card, ESP_ERR_NOT_FINISHED while it is busy,
/// ESP_ERR_NOT_SUPPORTED without TR_BOARD_CAP_USB_MSC.
esp_err_t tr_board_usb_take_card(void);

/// 把拿下来的卡当 U 盘交给电脑。/ Expose the taken card to the computer as a USB drive.
esp_err_t tr_board_usb_start(void);

/// 读 USB 传书状态。/ Read the USB transfer status.
void tr_board_usb_get_status(tr_usb_status_t* out);

/// 结束前调用，之后调用方立刻重启。/ Call before ending; the caller restarts right after.
void tr_board_usb_stop(void);

#ifdef __cplusplus
}
#endif
