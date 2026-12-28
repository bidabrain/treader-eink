/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：Metalio E-Ink4-Plus 的 tr_board.h 实现（TF 卡在 metalio_sd.c，USB 传书在 metalio_usb.c，出厂 VCOM 在
 * metalio_vcom.c）：I2C 和 TCA9555、墨水屏（EPDiy 板子定义加 TPS65185 上电顺序）、FT6336U 触摸和边框三个虚拟键、电源键、
 * 音量键（翻页）、BOOT 键（开关前光）、冷暖前光、BQ27220 电量和 CX25601N 充电状态、PCF8563 时钟、浅睡 / 深睡 / 关机。
 * 引脚、上下电顺序、睡眠和刷屏的板级部分照搬 TreaderOS 的 boards/metalio-e-ink4-plus（实机验过，源自 Metalio 官方
 * 固件（MIT）和 Free-Ink SDK）；这里去掉了 Treader 用不到的声音和 4G。
 *
 * English: Metalio E-Ink4-Plus implementation of tr_board.h (the TF card is in metalio_sd.c, USB transfer in
 * metalio_usb.c, the factory VCOM in metalio_vcom.c): I2C and the TCA9555, the panel (EPDiy board definition plus the
 * TPS65185 power-up order), FT6336U touch and the three bezel virtual keys, the power key, the volume keys (page
 * turns), the BOOT key (frontlight switch), the cool / warm frontlight, BQ27220 battery and CX25601N charge state, the
 * PCF8563 clock, light sleep / deep sleep / power-off. Pins, power sequences, sleep and the board side of refreshes
 * are taken from TreaderOS boards/metalio-e-ink4-plus (tested on hardware, derived from the Metalio stock firmware
 * (MIT) and the Free-Ink SDK); sound and 4G, which Treader does not use, are left out.
 *
 * 冻结：不写充电芯片的充电参数和私有寄存器；VCOM 只用出厂值、缓存或默认值，不提供修改入口；功放（PA_EN）一直关着。
 * Frozen: no charger settings or private registers are written; VCOM uses the factory, cached or default value with no
 * way to change it; the amplifier (PA_EN) stays off.
 */

#include "tr_board.h"

#include <stdio.h>
#include <string.h>

#include "bq27220.h"
#include "cx25601n.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "e0470_epaper_waveform.h"
#include "epd_board.h"
#include "epd_display.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_memory_utils.h"
#include "esp_private/regi2c_ctrl.h"
#include "esp_rom_sys.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "fca9555.h"
#include "frontlight_pwm.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "ft6336u.h"
#include "hal/gpio_ll.h"
#include "metalio_keys.h"
#include "metalio_power.h"
#include "metalio_sleep.h"
#include "metalio_usb.h"
#include "metalio_vcom.h"
#include "metalio_wake_snapshot.h"
#include "output_lcd/lcd_driver.h"
#include "pcf8563.h"
#include "sc7a20h.h"
#include "soc/gpio_struct.h"
#include "soc/regi2c_bias.h"
#include "tps65185.h"
#include "treader_net.h"

static const char* TAG = "metalio";

/* ---- 引脚 / Pins ---- */

#define PIN_I2C_SDA GPIO_NUM_0
#define PIN_I2C_SCL GPIO_NUM_1
// TCA9555 的中断，和加速度计 INT1 线与。/ TCA9555 interrupt, wired-AND with the accelerometer INT1.
#define PIN_EXP_INT GPIO_NUM_2
#define I2C_HZ 100000

static const gpio_num_t PIN_DATA[8] = {GPIO_NUM_8,  GPIO_NUM_9,  GPIO_NUM_10, GPIO_NUM_11,
                                       GPIO_NUM_12, GPIO_NUM_13, GPIO_NUM_14, GPIO_NUM_15};
#define PIN_XCL GPIO_NUM_16
#define PIN_XLE GPIO_NUM_17
#define PIN_XOE GPIO_NUM_18
#define PIN_XSTL GPIO_NUM_4
#define PIN_MODE GPIO_NUM_19
#define PIN_SPV GPIO_NUM_35
#define PIN_BORDER GPIO_NUM_37
#define PIN_CKV GPIO_NUM_40
// 前光冷暖两路（PWM）。/ The frontlight's cool and warm channels (PWM).
#define PIN_LIGHT_A GPIO_NUM_6
#define PIN_LIGHT_B GPIO_NUM_7
// BOOT 键（官方固件拿它当 AI 键）：短按开关前光。按着超过 1 秒不算短按。/ The BOOT key (the stock firmware's AI key): a
// short press switches the frontlight. A hold over 1 s is not a short press.
#define PIN_BOOT_KEY GPIO_NUM_61
#define BOOT_SHORT_MS 1000
#define PIN_SD_CLK GPIO_NUM_24
#define PIN_SD_CMD GPIO_NUM_25
#define PIN_SD_D0 GPIO_NUM_20

// TCA9555 各脚（FCA9555 驱动兼容）。/ TCA9555 pins (the FCA9555 driver is compatible).
#define X_VCOM_CTRL FCA9555_P00
#define X_PWRUP FCA9555_P01
#define X_WAKEUP FCA9555_P02
#define X_PA_EN FCA9555_P04
#define X_SCREEN_EN FCA9555_P05  // 屏幕和摄像头电源 / Screen and camera rail
#define X_PWR_GOOD FCA9555_P07   // 输入 / Input
#define X_TOUCH_RST FCA9555_P12  // 高 = 运行（和 4G、摄像头共用）/ High = run (shared with 4G and camera)
#define X_POWER_OFF FCA9555_P13  // 关机脉冲给电源芯片 / Power-off pulses to the power IC
#define X_SHARED_EN FCA9555_P14  // 共享外围电源；TPS 应答依赖此轨 / Shared peripheral rail; required for TPS ACK
#define X_POWER_KEY FCA9555_P17  // 输入，低有效 / Input, active low
#define X_INPUT_MASK METALIO_INPUT_MASK

/* ---- 面板 / Panel ---- */

// E0470A14-AF：1216×684，8 位总线，20 MHz。/ E0470A14-AF: 1216x684, 8-bit bus, 20 MHz.
static const EpdDisplay_t METALIO_DISPLAY = {
    .width = 1216,
    .height = 684,
    .bus_width = 8,
    .bus_speed = 20,
    .default_waveform = NULL,
};
// 一行 340 个像素钟（17.0 µs）：304 数据 + LE 9 + 前沿 4 + 行尾 23；CKV 高 15.9 µs。照官方固件的行时序。
// A 340-clock line (17.0 us): 304 data + LE 9 + porch 4 + end 23; CKV high 15.9 us. The stock firmware's line timing.
#define LINE_LE 9
#define LINE_PORCH 4
#define LINE_END 23
#define LINE_CKV_HIGH 159
// 没有出厂值也没有缓存时用 1.20 V。/ 1.20 V when there is neither a factory value nor a cache.
#define DEFAULT_VCOM_MV 1200
// TPS65185 上电顺序（官方固件）。/ TPS65185 power-up order (stock firmware).
#define TPS_UPSEQ0 0xE4
#define TPS_UPSEQ1 0x55
#define PANEL_PCLK_SAFE_MHZ 16

/* ---- 触摸与按键 / Touch and keys ---- */

// 边框虚拟键在触摸坐标 y≈1600，x 在 100 / 200 / 300 附近；从左到右：主页、返回、下一个（和官方固件的键位一样）。
// Bezel virtual keys at touch y about 1600, x near 100 / 200 / 300; left to right: home, back, next (the vendor
// layout).
#define VKEY_Y 1600
#define VKEY_TOL 40
static const int VKEY_X[3] = {100, 200, 300};
static const int VKEY_KEY[3] = {TR_KEY_HOME, TR_KEY_BACK, TR_KEY_NEXT};

/* ---- 电量 / Battery ---- */

// 放电曲线（mV，每 10 % 一点），照官方固件的实测。/ Discharge curve (mV, one point per 10 %), from the stock
// firmware's measurement.
static const uint16_t DISCHARGE_MV[11] = {3300, 3481, 3565, 3624, 3663, 3702, 3757, 3828, 3919, 4021, 4211};

/* ---- 状态 / State ---- */

static i2c_master_bus_handle_t s_bus;
static fca9555_handle_t s_exp;
static tps65185_handle_t s_tps;
static ft6336u_handle_t s_touch;
static bq27220_handle_t s_gauge;
static cx25601n_handle_t s_charger;
static sc7a20h_handle_t s_acc;
static pcf8563_handle_t s_rtc;
static metalio_panel_state_t s_panel;
static SemaphoreHandle_t s_io_lock, s_key_gate, s_key_sem;
static portMUX_TYPE s_event_lock = portMUX_INITIALIZER_UNLOCKED;
static uint16_t s_out;   // TCA9555 输出脚当前值 / Current TCA9555 output levels
static int s_vcom_mv = DEFAULT_VCOM_MV;
static bool s_vcom_known;
// 上电时换成了新读到的 VCOM（见 tr_board_epd_vcom_changed）。/ VCOM switched to a newly read value at power-on (see
// tr_board_epd_vcom_changed).
static volatile bool s_vcom_changed;
static metalio_keys_t s_keys;
static bool s_keys_paused = true;
static bool s_key_irq_ready;
static char s_wake_snapshot[200];
static frontlight_pwm_t s_light;
static bool s_boot_ready;
static int s_boot_idle;
static bool s_boot_candidate, s_boot_down, s_boot_click;
static int64_t s_boot_candidate_at, s_boot_down_at;

/* ---- TCA9555 ---- */

static bool exp_write(uint16_t mask, uint16_t value) {
    if (s_exp == NULL) return false;
    xSemaphoreTake(s_io_lock, portMAX_DELAY);
    const uint16_t next = (uint16_t)((s_out & ~mask) | (value & mask));
    for (int attempt = 0; attempt < 3; attempt++) {
        if (fca9555_set_output(s_exp, 0, next & 0xFF) == ESP_OK && fca9555_set_output(s_exp, 1, next >> 8) == ESP_OK) {
            s_out = next;
            xSemaphoreGive(s_io_lock);
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    ESP_LOGE(TAG, "TCA9555 write failed");
    xSemaphoreGive(s_io_lock);
    return false;
}

static bool exp_read(uint16_t* in) {
    uint8_t p0 = 0, p1 = 0;
    if (!s_exp) return false;
    xSemaphoreTake(s_io_lock, portMAX_DELAY);
    const bool ok = fca9555_read_input(s_exp, 0, &p0) == ESP_OK && fca9555_read_input(s_exp, 1, &p1) == ESP_OK;
    xSemaphoreGive(s_io_lock);
    if (!ok) return false;
    *in = (uint16_t)(p0 | (p1 << 8));
    // 读任何端口都会清 INT，按键采样要在这里记下。/ Any port read clears INT, so key observations are kept here.
    bool changed = false;
    const int64_t now = esp_timer_get_time() / 1000;
    portENTER_CRITICAL(&s_event_lock);
    if (!s_keys_paused && s_key_sem) {
        changed = !s_keys.valid || ((s_keys.candidate ^ *in) & METALIO_KEYS_MASK) != 0;
        metalio_keys_sample(&s_keys, *in, now);
    }
    portEXIT_CRITICAL(&s_event_lock);
    if (changed) xSemaphoreGive(s_key_sem);
    return true;
}

/* ---- EPDiy 板子定义 / EPDiy board definition ---- */

static void drive_low(gpio_num_t pin) {
    gpio_reset_pin(pin);
    gpio_set_direction(pin, GPIO_MODE_OUTPUT);
    gpio_set_level(pin, 0);
}

static void epd_board_init(uint32_t row_width) {
    (void)row_width;
    drive_low(PIN_XOE);
    drive_low(PIN_MODE);
    drive_low(PIN_BORDER);
    lcd_bus_config_t bus = {0};
    // 8 位面板：用不到的高 8 根重复 D7（同官方固件）。/ 8-bit panel: the unused upper lanes repeat D7 (as in the stock
    // firmware).
    for (int i = 0; i < 16; i++) bus.data[i] = PIN_DATA[i < 8 ? i : 7];
    bus.clock = PIN_XCL;
    bus.ckv = PIN_CKV;
    bus.start_pulse = PIN_XSTL;
    bus.leh = PIN_XLE;
    bus.stv = PIN_SPV;
    const LcdEpdConfig_t config = {
        .pixel_clock = (size_t)METALIO_DISPLAY.bus_speed * 1000 * 1000,
        .line = {.le_high_time = LINE_LE, .line_front_porch = LINE_PORCH, .line_end = LINE_END,
                 .ckv_high_time = LINE_CKV_HIGH},
        .bus_width = METALIO_DISPLAY.bus_width,
        .bus = bus,
    };
    epd_lcd_init(&config, METALIO_DISPLAY.width, METALIO_DISPLAY.height);
}

// 浅睡时屏幕总线的停放（照 Metalio 官方固件）：浅睡时没锁住的脚一律悬空，面板逻辑电还开着，门极移位寄存器会被毛刺
// 打进乱数，醒来第一次刷新出细灰横线。睡前拆掉 LCD 驱动、把这些脚拉低锁住，醒来再重建。
// Parking the panel bus over light sleep (after the Metalio vendor firmware): unheld pins float in light sleep while
// the panel logic supply stays on, so glitches clock junk into the gate shift register and the first refresh after
// waking shows thin grey lines. Tear down the LCD driver and hold these pins low before sleeping; rebuild on waking.
static const gpio_num_t EPD_BUS_PINS[] = {GPIO_NUM_8, GPIO_NUM_9, GPIO_NUM_10, GPIO_NUM_11, GPIO_NUM_12, GPIO_NUM_13,
                                          GPIO_NUM_14, GPIO_NUM_15, PIN_XCL, PIN_XLE, PIN_XOE, PIN_XSTL, PIN_SPV,
                                          PIN_CKV, PIN_MODE, PIN_BORDER};
#define EPD_BUS_PIN_COUNT (sizeof(EPD_BUS_PINS) / sizeof(EPD_BUS_PINS[0]))
static bool s_bus_parked;

static void epd_bus_park(void) {
    if (s_bus_parked) return;
    epd_lcd_deinit();
    for (size_t i = 0; i < EPD_BUS_PIN_COUNT; i++) {
        const gpio_num_t pin = EPD_BUS_PINS[i];
        gpio_hold_dis(pin);
        gpio_reset_pin(pin);
        gpio_set_pull_mode(pin, GPIO_FLOATING);
        gpio_set_direction(pin, GPIO_MODE_OUTPUT);
        gpio_set_level(pin, 0);
        gpio_hold_en(pin);
    }
    s_bus_parked = true;
}

static void epd_bus_restore(int pclk_mhz) {
    if (!s_bus_parked) return;
    for (size_t i = 0; i < EPD_BUS_PIN_COUNT; i++) gpio_hold_dis(EPD_BUS_PINS[i]);
    epd_board_init(0);
    if (pclk_mhz != METALIO_DISPLAY.bus_speed) epd_set_lcd_pixel_clock_MHz(pclk_mhz);
    s_bus_parked = false;
}

static void epd_board_deinit(void) {
    gpio_set_level(PIN_XOE, 0);
    gpio_set_level(PIN_MODE, 0);
    epd_lcd_deinit();
    exp_write(X_VCOM_CTRL | X_PWRUP | X_WAKEUP, 0);
}

static void epd_board_set_ctrl(epd_ctrl_state_t* state, const epd_ctrl_state_t* const mask) {
    if (mask->ep_output_enable) gpio_set_level(PIN_XOE, state->ep_output_enable ? 1 : 0);
    if (mask->ep_mode) gpio_set_level(PIN_MODE, state->ep_mode ? 1 : 0);
}

static bool wait_power_good_pin(int timeout_ms) {
    for (int t = 0; t < timeout_ms; t++) {
        uint16_t in = 0;
        if (exp_read(&in) && (in & X_PWR_GOOD)) return true;
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    return false;
}

static bool wait_rails_good(int timeout_ms) {
    for (int t = 0; t < timeout_ms; t++) {
        bool good = false;
        if (tps65185_rails_good(s_tps, &good) == ESP_OK && good) return true;
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    return false;
}

// 断电后隔够这么久才能再上电或进睡眠。原来断完就地等，每次刷屏后主循环都停这么久；现在记下时刻，用到时补等。
// After power-off this long must pass before powering up again or sleeping. It used to be waited out on the spot, stalling
// the main loop after every update; now the time is noted and the remainder waited where it matters.
#define PANEL_OFF_SETTLE_MS 100
static int64_t s_off_us = -1;

static void panel_off_settle(void) {
    if (s_off_us < 0) return;
    const int64_t left_us = s_off_us + PANEL_OFF_SETTLE_MS * 1000 - esp_timer_get_time();
    if (left_us > 0) vTaskDelay(pdMS_TO_TICKS((left_us + 999) / 1000));
    s_off_us = -1;
}

static bool panel_stop(void* context) {
    epd_ctrl_state_t* state = context;
    const epd_ctrl_state_t mask = {.ep_output_enable = true, .ep_mode = true, .ep_stv = true};
    state->ep_stv = false;
    state->ep_output_enable = false;
    state->ep_mode = false;
    epd_board_set_ctrl(state, &mask);
    // 面板手册：XOE 拉低至少 12 µs 后才能断高压。/ Panel datasheet: XOE low for at least 12 us before the rails drop.
    esp_rom_delay_us(12);
    bool ok = exp_write(X_VCOM_CTRL | X_PWRUP, 0);
    bool down = false;
    for (int i = 0; i < 40; i++) {
        uint16_t in;
        if (exp_read(&in) && !(in & X_PWR_GOOD)) {
            down = true;
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    ok = exp_write(X_WAKEUP, 0) && ok;
    // 控制脚写成功就算关了；PWR_GOOD 没落下只记一笔（官方固件根本不等它，芯片没电时这个脚也是高）。/ Off once the
    // control pins are written; PWR_GOOD still high is only logged (the vendor firmware never waits for it, and the
    // pin also reads high when the chip has no power).
    if (!ok) ESP_LOGE(TAG, "panel power-off unconfirmed; next refresh will retry");
    else if (!down) ESP_LOGW(TAG, "panel power-off: PWR_GOOD still high");
    s_off_us = esp_timer_get_time();
    return ok;
}

static void epd_board_poweroff(epd_ctrl_state_t* state) {
    const metalio_panel_io_t io = {.context = state, .stop = panel_stop};
    (void)metalio_panel_poweroff(&s_panel, &io);
}

// WAKEUP 拉高、PWRUP 低时芯片待机，能走 I2C；PWRUP 的上升沿开升压。/ WAKEUP high with PWRUP low is standby, where I2C
// works; the rising edge of PWRUP starts the boost converters.
static bool epd_power_on_once(epd_ctrl_state_t* state) {
    const epd_ctrl_state_t mask = {.ep_output_enable = true, .ep_mode = true, .ep_stv = true};
    panel_off_settle();
    gpio_set_level(PIN_BORDER, 0);
    state->ep_output_enable = false;
    state->ep_stv = true;
    state->ep_mode = false;
    epd_board_set_ctrl(state, &mask);
    if (!exp_write(X_WAKEUP | X_PWRUP | X_VCOM_CTRL, X_WAKEUP)) {
        ESP_LOGE(TAG, "panel on: WAKEUP write failed");
        return false;
    }
    // 唤醒后等 50 ms 再走 I2C（官方固件同样）：芯片没就绪时上电顺序可能写不进。/ Wait 50 ms after WAKEUP before I2C (as
    // the stock firmware does): the power-up sequence may not take before the chip is ready.
    vTaskDelay(pdMS_TO_TICKS(50));
    if (s_tps == NULL && tps65185_init(s_bus, TPS65185_ADDR_DEFAULT, I2C_HZ, &s_tps) != ESP_OK) {
        ESP_LOGE(TAG, "TPS65185 does not answer");
        return false;
    }
    esp_err_t err = tps65185_set_power_up_sequence(s_tps, TPS_UPSEQ0, TPS_UPSEQ1);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "panel on: TPS65185 power-up sequence: %s", esp_err_to_name(err));
        return false;
    }
    if (!exp_write(X_PWRUP | X_VCOM_CTRL, X_PWRUP | X_VCOM_CTRL)) {
        ESP_LOGE(TAG, "panel on: PWRUP write failed");
        return false;
    }
    if (!wait_power_good_pin(200)) {
        ESP_LOGE(TAG, "TPS65185 PWR_GOOD did not rise");
        return false;
    }
    err = tps65185_set_enable(s_tps, TPS65185_ENABLE_ALL);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "panel on: TPS65185 enable: %s", esp_err_to_name(err));
        return false;
    }
    // 串口任务读到的出厂值只在冷上电、出画面之前换上，刷到一半不换。/ The factory value from the UART task is
    // adopted only at a full power-on before any output, never in the middle of a refresh.
    unsigned factory;
    if (metalio_vcom_factory(&factory) && (int)factory != s_vcom_mv) {
        ESP_LOGI(TAG, "VCOM %d -> %u mV", s_vcom_mv, factory);
        s_vcom_mv = (int)factory;
        s_vcom_known = true;
        // 高压轨每刷一次就断，新值下一次上电就生效；再让系统整屏 GC16 一次（照 Metalio 官方固件）。/ The rails drop
        // after every update, so the new value takes effect at the next power-on; also have the system do one full
        // GC16 (after the Metalio vendor firmware).
        s_vcom_changed = true;
    }
    err = tps65185_set_vcom_mv(s_tps, (unsigned)s_vcom_mv);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "panel on: TPS65185 VCOM: %s", esp_err_to_name(err));
        return false;
    }
    if (!wait_rails_good(200)) {
        ESP_LOGE(TAG, "TPS65185 rails not good");
        return false;
    }
    state->ep_output_enable = true;
    const epd_ctrl_state_t oe = {.ep_output_enable = true};
    epd_board_set_ctrl(state, &oe);
    return true;
}

static bool warm_power_good(void* context) {
    (void)context;
    return wait_power_good_pin(50);
}
static bool warm_rails_good(void* context) {
    (void)context;
    return wait_rails_good(50);
}
static bool warm_vcom(void* context) {
    (void)context;
    return tps65185_set_enable(s_tps, TPS65185_ENABLE_ALL) == ESP_OK && exp_write(X_VCOM_CTRL, X_VCOM_CTRL);
}
static void warm_output(void* context) {
    epd_ctrl_state_t* state = context;
    state->ep_output_enable = true;
    gpio_set_level(PIN_XOE, 1);
}
static bool panel_resume(void* context) {
    const metalio_power_io_t io = {context, warm_power_good, warm_rails_good, warm_vcom, warm_output};
    return metalio_power_resume(&io);
}
static bool panel_start(void* context) { return epd_power_on_once(context); }
static void panel_delay(void* context, unsigned ms) {
    (void)context;
    vTaskDelay(pdMS_TO_TICKS(ms));
}

// 屏开不了电时记下现场：扩展口真实的寄存器（和程序以为的对比），屏幕电源芯片答不答、故障寄存器。/ When the panel will
// not power up, record the scene: the expander's real registers (against what the code believes), and whether the
// panel PMIC answers plus its fault registers.
static void panel_diag(const char* when) {
    fca9555_map_t m = {0};
    esp_err_t e = ESP_ERR_INVALID_STATE;
    if (s_exp) {
        xSemaphoreTake(s_io_lock, portMAX_DELAY);
        e = fca9555_read_all(s_exp, &m);
        xSemaphoreGive(s_io_lock);
    }
    ESP_LOGE(TAG, "panel diag %s: expander %s in=0x%04x out=0x%04x (want 0x%04x) cfg=0x%04x (want 0x%04x)", when,
             esp_err_to_name(e), m.input, m.output, s_out, m.config, (unsigned)X_INPUT_MASK);
    if (!s_tps) {
        ESP_LOGE(TAG, "panel diag %s: TPS65185 never opened", when);
        return;
    }
    uint8_t rev = 0, en = 0, pg = 0, i1 = 0, i2 = 0;
    const esp_err_t er = tps65185_revid(s_tps, &rev);
    const esp_err_t ee = tps65185_read(s_tps, TPS65185_REG_ENABLE, &en);
    const esp_err_t ep = tps65185_read(s_tps, TPS65185_REG_PG, &pg);
    const esp_err_t ef = tps65185_read_faults(s_tps, &i1, &i2);
    ESP_LOGE(TAG, "panel diag %s: TPS65185 rev %s 0x%02x enable %s 0x%02x pg %s 0x%02x int1/int2 %s 0x%02x/0x%02x", when,
             esp_err_to_name(er), rev, esp_err_to_name(ee), en, esp_err_to_name(ep), pg, esp_err_to_name(ef), i1, i2);
}

// 恢复：复位 I2C 总线，重写扩展口方向和输出，屏幕电源芯片下次重新认。/ Recovery: reset the I2C bus, rewrite the
// expander's directions and outputs, and have the panel PMIC probed again next time.
static void panel_recover(void) {
    const esp_err_t br = i2c_master_bus_reset(s_bus);
    bool ok = false;
    if (s_exp) {
        xSemaphoreTake(s_io_lock, portMAX_DELAY);
        ok = fca9555_set_output(s_exp, 0, s_out & 0xFF) == ESP_OK && fca9555_set_output(s_exp, 1, s_out >> 8) == ESP_OK &&
             fca9555_set_config(s_exp, 0, X_INPUT_MASK & 0xFF) == ESP_OK &&
             fca9555_set_config(s_exp, 1, X_INPUT_MASK >> 8) == ESP_OK;
        xSemaphoreGive(s_io_lock);
    }
    if (s_tps) {
        tps65185_deinit(s_tps);
        s_tps = NULL;
    }
    s_panel = (metalio_panel_state_t){0};
    ESP_LOGW(TAG, "panel recover: bus reset %s, expander rewrite %s", esp_err_to_name(br), ok ? "ok" : "failed");
    vTaskDelay(pdMS_TO_TICKS(100));
}

static void epd_board_poweron(epd_ctrl_state_t* state) {
    const metalio_panel_io_t io = {state, panel_resume, panel_start, panel_stop, panel_delay};
    if (metalio_panel_poweron(&s_panel, &io)) return;
    panel_diag("first failure");
    panel_recover();
    if (metalio_panel_poweron(&s_panel, &io)) {
        ESP_LOGW(TAG, "panel power-on recovered");
        return;
    }
    // 恢复了还不行：屏就一直刷不了，按什么都像没反应；照官方固件重启。/ Still failing after recovery: the screen would
    // stay frozen and every key would seem dead; restart as the vendor firmware does.
    panel_diag("after recovery");
    ESP_LOGE(TAG, "panel power-on failed after recovery; restarting");
    vTaskDelay(pdMS_TO_TICKS(200));
    esp_restart();
}

static void epd_board_measure_vcom(epd_ctrl_state_t* state) { (void)state; }

// 官方固件也按 25 °C 选波形。/ The stock firmware also assumes 25 C for the waveform.
static float epd_board_temperature(void) { return 25.0f; }

static void epd_board_set_vcom(int mv) { s_vcom_mv = mv; }
static bool panel_ready(void) { return s_panel.ready && !s_panel.fault; }

static const EpdBoardDefinition METALIO_EPD_BOARD = {
    .init = epd_board_init,
    .deinit = epd_board_deinit,
    .set_ctrl = epd_board_set_ctrl,
    .poweron = epd_board_poweron,
    .measure_vcom = epd_board_measure_vcom,
    .poweroff = epd_board_poweroff,
    .set_vcom = epd_board_set_vcom,
    .get_temperature = epd_board_temperature,
    .gpio_set_direction = NULL,
    .gpio_read = NULL,
    .gpio_write = NULL,
    .power_ready = panel_ready,
};

/* ---- 按键任务 / Key task ---- */

// 扩展口中断一来就读一次按键脚；有键按着、消抖或读失败时每 20 ms 再看。/ When the expander interrupt fires, read the
// key pins once; while a key is held, debouncing or a read failed, look again every 20 ms.
static void IRAM_ATTR exp_isr(void* arg) {
    (void)arg;
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(s_key_sem, &woken);
    if (woken) portYIELD_FROM_ISR();
}

// BOOT 键（照 TreaderOS）：开机按空闲电平定极性，消抖 30 ms，松手时按下不到 1 秒算一次短按。以下三个都在
// s_event_lock 里调。/ The BOOT key (after TreaderOS): polarity from the idle level at boot, 30 ms debounce, and a
// release within 1 s of the press is a short press. The three below are called under s_event_lock.
static bool boot_level_pressed(void) { return s_boot_ready && gpio_get_level(PIN_BOOT_KEY) != s_boot_idle; }
static void boot_reset(int64_t now) {
    s_boot_candidate = s_boot_down = boot_level_pressed();
    s_boot_candidate_at = now;
    s_boot_click = false;
}
static void boot_sample(int64_t now) {
    if (!s_boot_ready) return;
    const bool pressed = boot_level_pressed();
    if (pressed != s_boot_candidate) {
        s_boot_candidate = pressed;
        s_boot_candidate_at = now;
        return;
    }
    if (pressed == s_boot_down || now - s_boot_candidate_at < 30) return;
    if (pressed) s_boot_down_at = now;
    else if (now - s_boot_down_at < BOOT_SHORT_MS) s_boot_click = true;
    s_boot_down = pressed;
}
static bool boot_needs_poll(void) { return s_boot_ready && (s_boot_down || s_boot_candidate != s_boot_down); }

static void key_task(void* arg) {
    (void)arg;
    bool read_ok = true;
    for (;;) {
        portENTER_CRITICAL(&s_event_lock);
        const bool irq_idle = s_key_irq_ready && gpio_get_level(PIN_EXP_INT) != 0;
        unsigned wait_ms = metalio_keys_wait_ms(&s_keys, read_ok, irq_idle);
        // BOOT 键按着或在消抖时也要轮询。/ Poll too while the BOOT key is held or debouncing.
        if (!wait_ms && boot_needs_poll()) wait_ms = 20;
        portEXIT_CRITICAL(&s_event_lock);
        xSemaphoreTake(s_key_sem, wait_ms ? pdMS_TO_TICKS(wait_ms) : portMAX_DELAY);
        xSemaphoreTake(s_key_gate, portMAX_DELAY);
        uint16_t in = 0;
        read_ok = exp_read(&in);
        portENTER_CRITICAL(&s_event_lock);
        if (!s_keys_paused) boot_sample(esp_timer_get_time() / 1000);
        portEXIT_CRITICAL(&s_event_lock);
        xSemaphoreGive(s_key_gate);
    }
}

/* ---- 开机 / Bring-up ---- */

static void release_holds(void) {
    // 深睡时锁住的脚开机后还锁着，会把总线拉死。/ Pins latched for deep sleep stay latched after reset and would pin
    // the bus.
    const gpio_num_t pins[] = {PIN_LIGHT_A, PIN_LIGHT_B, PIN_SD_CLK, PIN_SD_CMD, PIN_SD_D0, GPIO_NUM_21, GPIO_NUM_22,
                               GPIO_NUM_23, PIN_I2C_SDA, PIN_I2C_SCL};
    for (size_t i = 0; i < sizeof(pins) / sizeof(pins[0]); i++) gpio_hold_dis(pins[i]);
    // 屏幕脚解锁后马上拉低，别在扩展口打开屏幕电源、EPDiy 接管之前悬空。/ Drive the panel pins low right after the
    // release so they do not float while the expander powers the panel and before EPDiy takes them over.
    for (size_t i = 0; i < EPD_BUS_PIN_COUNT; i++) {
        gpio_hold_dis(EPD_BUS_PINS[i]);
        gpio_reset_pin(EPD_BUS_PINS[i]);
        gpio_set_pull_mode(EPD_BUS_PINS[i], GPIO_FLOATING);
        gpio_set_direction(EPD_BUS_PINS[i], GPIO_MODE_OUTPUT);
        gpio_set_level(EPD_BUS_PINS[i], 0);
    }
    // 前光先拉低关着，之后由 PWM 接管。/ Hold the frontlight off until the PWM takes over.
    drive_low(PIN_LIGHT_A);
    drive_low(PIN_LIGHT_B);
}

// S31 软重启（包括崩溃后的重启）不复位外设：上次留下的 GPIO 中断使能、唤醒设置和挂着的中断标志还在，装中断服务前先清掉
// （照 Metalio 官方固件）。2 是扩展口中断，3、5、61 是官方用作中断的脚。/ A software reset on the S31 (including after a
// crash) does not reset peripherals: GPIO interrupt enables, wake settings and pending flags from the last run remain,
// so clear them before installing the ISR service (after the vendor firmware). Pin 2 is the expander interrupt; 3, 5
// and 61 are pins the vendor firmware uses for interrupts.
static void clear_retained_irqs(void) {
    const gpio_num_t pins[] = {PIN_EXP_INT, GPIO_NUM_3, GPIO_NUM_5, GPIO_NUM_61};
    uint64_t retained = 0;
    for (size_t i = 0; i < sizeof(pins) / sizeof(pins[0]); i++) {
        const gpio_num_t pin = pins[i];
        if (GPIO.pin[pin].int_ena) retained |= 1ull << pin;
        gpio_intr_disable(pin);
        gpio_wakeup_disable(pin);
        gpio_set_intr_type(pin, GPIO_INTR_DISABLE);
        if (pin < 32) gpio_ll_clear_intr_status(&GPIO, 1u << pin);
        else gpio_ll_clear_intr_status_high(&GPIO, 1u << (pin - 32));
    }
    if (retained) ESP_LOGW(TAG, "boot: cleared retained GPIO interrupts 0x%llx", (unsigned long long)retained);
}

// S31 MPLL 校准要的启动偏置（12/12，乐鑫提交 9726078b；醒来时由 tools/idf_s31_sleep_clock.py 补进 IDF 的代码重写）。
// The startup bias the S31 MPLL calibration needs (12/12, Espressif commit 9726078b; rewritten on every wake by the IDF
// fix in tools/idf_s31_sleep_clock.py).
static void s31_bias_init(void) {
    REGI2C_WRITE_MASK(I2C_BIAS, I2C_BIAS_DREG_1P1, 12);
    REGI2C_WRITE_MASK(I2C_BIAS, I2C_BIAS_DREG_1P1_PVT, 12);
    ESP_LOGI(TAG, "S31 MPLL bias %u/%u", (unsigned)REGI2C_READ_MASK(I2C_BIAS, I2C_BIAS_DREG_1P1),
             (unsigned)REGI2C_READ_MASK(I2C_BIAS, I2C_BIAS_DREG_1P1_PVT));
}

static bool boot_shared(void* context) {
    (void)context;
    return exp_write(X_SHARED_EN, X_SHARED_EN);
}
static bool boot_screen(void* context) {
    (void)context;
    return exp_write(X_SCREEN_EN, X_SCREEN_EN);
}
static void boot_settle(void* context, unsigned ms) {
    (void)context;
    vTaskDelay(pdMS_TO_TICKS(ms));
}

static esp_err_t init_expander(void) {
    fca9555_config_t cfg = FCA9555_CONFIG_DEFAULT();
    cfg.i2c_addr = 0x20;
    cfg.scl_speed_hz = I2C_HZ;
    cfg.int_gpio = PIN_EXP_INT;
    esp_err_t err = fca9555_init(s_bus, &cfg, &s_exp);
    if (err != ESP_OK) return err;
    // 改输出、方向和电源轨之前先记下醒来时的现场；读两个输入口顺便清 INT。/ Record the wake state before outputs,
    // directions and rails change; reading both inputs also clears INT.
    const int irq_before = gpio_get_level(PIN_EXP_INT);
    fca9555_map_t raw = {0};
    const esp_err_t sampled = metalio_wake_snapshot(s_exp, &raw);
    snprintf(s_wake_snapshot, sizeof(s_wake_snapshot),
             "wake snapshot: causes=0x%lx irq=%d raw=%s in=0x%04x out=0x%04x cfg=0x%04x",
             (unsigned long)esp_sleep_get_wakeup_causes(), irq_before, sampled == ESP_OK ? "ok" : esp_err_to_name(sampled),
             raw.input, raw.output, raw.config);
    // 先定输出值再改方向；先开 P14 再开 P5，然后才碰 TF 卡和 TPS。功放（P4）关着。/ Set latches before directions;
    // P14 before P5, and only then the TF card and TPS. The amplifier (P4) stays off.
    s_out = 0;
    if (!exp_write(0xFFFF, X_TOUCH_RST)) return ESP_FAIL;
    if (fca9555_set_config(s_exp, 0, X_INPUT_MASK & 0xFF) != ESP_OK) return ESP_FAIL;
    if (fca9555_set_config(s_exp, 1, X_INPUT_MASK >> 8) != ESP_OK) return ESP_FAIL;
    const metalio_boot_rails_io_t io = {NULL, boot_shared, boot_screen, boot_settle};
    return metalio_power_boot_rails(&io) ? ESP_OK : ESP_FAIL;
}

// 触摸芯片复位：低 10 ms 再放开，芯片要 300 ms 才起来；这 300 ms 和屏幕驱动的初始化一起过。/ Touch reset: low for
// 10 ms, then released; the chip takes 300 ms to start, which passes alongside the panel driver setup.
#define TOUCH_START_MS 300
static int64_t s_touch_released_us;
static void touch_reset_start(void) {
    exp_write(X_TOUCH_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    exp_write(X_TOUCH_RST, X_TOUCH_RST);
    s_touch_released_us = esp_timer_get_time();
}

static void init_touch(void) {
    const int64_t left_ms = TOUCH_START_MS - (esp_timer_get_time() - s_touch_released_us) / 1000;
    if (left_ms > 0) vTaskDelay(pdMS_TO_TICKS(left_ms) + 1);
    if (ft6336u_init(s_bus, FT6336U_ADDR_DEFAULT, I2C_HZ, &s_touch) != ESP_OK) {
        s_touch = NULL;
        ESP_LOGW(TAG, "FT6336U not ready");
    }
}

static void init_keys(void) {
    s_key_sem = xSemaphoreCreateBinary();
    if (s_key_sem == NULL) return;
    const gpio_config_t io = {
        .pin_bit_mask = 1ull << PIN_EXP_INT,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .intr_type = GPIO_INTR_NEGEDGE,
    };
    gpio_config(&io);
    gpio_install_isr_service(0);
    s_key_irq_ready = gpio_isr_handler_add(PIN_EXP_INT, exp_isr, NULL) == ESP_OK;
    // BOOT 键：上拉输入，两个边沿都叫醒按键任务；浅睡不拿它唤醒。/ BOOT key: pulled-up input, both edges wake the key
    // task; it does not wake the device from light sleep.
    const gpio_config_t boot = {
        .pin_bit_mask = 1ull << PIN_BOOT_KEY,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .intr_type = GPIO_INTR_ANYEDGE,
    };
    if (gpio_config(&boot) == ESP_OK) {
        esp_rom_delay_us(50);
        s_boot_idle = gpio_get_level(PIN_BOOT_KEY);
        s_boot_ready = gpio_isr_handler_add(PIN_BOOT_KEY, exp_isr, NULL) == ESP_OK;
        if (!s_boot_ready) ESP_LOGW(TAG, "BOOT key interrupt unavailable");
        else ESP_LOGI(TAG, "BOOT key idle level %d", s_boot_idle);
    }
    boot_reset(esp_timer_get_time() / 1000);
    uint16_t initial = 0xffff;
    if (exp_read(&initial)) metalio_keys_reset(&s_keys, initial, esp_timer_get_time() / 1000);
    else metalio_keys_reset_unknown(&s_keys, esp_timer_get_time() / 1000);
    if (xTaskCreate(key_task, "metalio_keys", 3072, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "key task allocation failed");
        gpio_isr_handler_remove(PIN_EXP_INT);
        vSemaphoreDelete(s_key_sem);
        s_key_sem = NULL;
        return;
    }
    portENTER_CRITICAL(&s_event_lock);
    s_keys_paused = false;
    portEXIT_CRITICAL(&s_event_lock);
    xSemaphoreGive(s_key_sem);
}

uint32_t tr_board_caps(void) {
    // 深睡当软睡用：电源键经扩展口中断叫醒，醒来重新开机。/ Deep sleep serves as soft sleep: the power key wakes through
    // the expander interrupt and the device boots again.
    uint32_t caps = TR_BOARD_CAP_SOFT_SLEEP | TR_BOARD_CAP_POWER_OFF;
    if (s_exp) caps |= TR_BOARD_CAP_POWER_KEY | TR_BOARD_CAP_PAGE_KEYS;
    if (s_rtc) caps |= TR_BOARD_CAP_RTC;
    if (s_acc) caps |= TR_BOARD_CAP_ACCEL;
    if (s_light.ready) caps |= TR_BOARD_CAP_FRONTLIGHT;
    // TF 卡当 U 盘走 S31 的高速 USB（metalio_usb.c）。/ The TF card as a USB drive over the S31's high-speed USB
    // (metalio_usb.c).
    caps |= TR_BOARD_CAP_USB_MSC;
    return caps;
}

esp_err_t tr_board_init(tr_board_hw_t* out) {
    if (!out) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    s_io_lock = xSemaphoreCreateMutex();
    s_key_gate = xSemaphoreCreateMutex();
    if (!s_io_lock || !s_key_gate) return ESP_ERR_NO_MEM;
    s31_bias_init();
    release_holds();
    // Type-C 口默认接 USB 串口 / JTAG（照官方固件开机拉高 GPIO36）。/ The Type-C port defaults to USB Serial/JTAG (the
    // stock firmware drives GPIO36 high at boot).
    metalio_usb_route_serial(true);
    // 浅睡时射频电源域保持通电（Wi-Fi 照样关着，只是不断电）：断电后射频时钟开关全清零，醒来开 Wi-Fi 时
    // esp_phy_enable 会断言崩溃（TreaderOS 0.0.34）。/ Keep the modem power domain up in light sleep (Wi-Fi still off,
    // just not unpowered): a power-down clears the modem clock gates and starting Wi-Fi after waking asserts in
    // esp_phy_enable (TreaderOS 0.0.34).
    if (esp_sleep_pd_config(ESP_PD_DOMAIN_MODEM, ESP_PD_OPTION_ON) != ESP_OK) ESP_LOGW(TAG, "modem domain pin failed");
    clear_retained_irqs();
    const i2c_master_bus_config_t bus_cfg = {
        .i2c_port = -1,
        .sda_io_num = PIN_I2C_SDA,
        .scl_io_num = PIN_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    esp_err_t err = i2c_new_master_bus(&bus_cfg, &s_bus);
    if (err != ESP_OK) return err;
    if (init_expander() != ESP_OK) {
        // 没有扩展口就开不了屏电源。/ Without the expander the panel cannot be powered.
        ESP_LOGE(TAG, "TCA9555 not found");
        return ESP_FAIL;
    }
    touch_reset_start();

    // 缓存的出厂 VCOM 要在第一次给屏上电前就位；串口读出厂值的任务在后台跑。/ The cached factory VCOM must be in
    // place before the panel's first power-up; the UART task reading the factory value runs in the background.
    const unsigned cached = metalio_vcom_load();
    if (cached) {
        s_vcom_mv = (int)cached;
        s_vcom_known = true;
    }
    metalio_vcom_start();

    epd_init(&METALIO_EPD_BOARD, &METALIO_DISPLAY, EPD_LUT_64K);
    epd_set_rotation(EPD_ROT_INVERTED_PORTRAIT);
    esp_log_level_set("epdiy", ESP_LOG_WARN);
    epd_set_vcom((uint16_t)s_vcom_mv);
    e0470_waveform_init();
    epd_set_leading_skip(true);
    out->hl = epd_hl_init(&E0470_WAVEFORM);
    out->framebuffer = epd_hl_get_framebuffer(&out->hl);
    if (out->framebuffer == NULL) return ESP_ERR_NO_MEM;

    init_touch();
    out->touch_ready = s_touch != NULL;

    // 加速度计 INT1 和扩展口中断线与：设成开漏低有效，关掉晃动路由再断电，免得它误报唤醒。/ The accelerometer INT1 is
    // wired-AND with the expander interrupt: make it open-drain active-low, drop the motion route and power it down so
    // it cannot raise false wakes.
    sc7a20h_config_t acc = {.i2c_addr = SC7A20H_ADDR_DEFAULT, .int1_gpio = GPIO_NUM_NC, .sensor = SC7A20H_CONFIG_IDLE};
    if (sc7a20h_init(s_bus, &acc, &s_acc) == ESP_OK) {
        (void)sc7a20h_set_interrupt_mode(s_acc, true, true);
        const esp_err_t disabled = sc7a20h_disable_motion(s_acc);
        const esp_err_t powered = sc7a20h_power_down(s_acc);
        if (disabled != ESP_OK || powered != ESP_OK) ESP_LOGW(TAG, "IMU park incomplete; sleep will recheck IRQ");
    } else {
        s_acc = NULL;
    }
    out->accel_ready = s_acc != NULL;

    if (bq27220_init(s_bus, BQ27220_ADDR_DEFAULT, I2C_HZ, &s_gauge) != ESP_OK) s_gauge = NULL;
    if (cx25601n_init(s_bus, CX25601N_ADDR_DEFAULT, I2C_HZ, &s_charger) != ESP_OK) s_charger = NULL;
    if (pcf8563_init(s_bus, 0x51, I2C_HZ, &s_rtc) != ESP_OK) s_rtc = NULL;
    if (frontlight_pwm_init(&s_light, PIN_LIGHT_A, PIN_LIGHT_B) != ESP_OK) ESP_LOGW(TAG, "frontlight unavailable");
    init_keys();
    ESP_LOGI(TAG, "peripherals: touch=%d motion=%d gauge=%d charger=%d rtc=%d frontlight=%d", s_touch != NULL,
             s_acc != NULL, s_gauge != NULL, s_charger != NULL, s_rtc != NULL, s_light.ready);
    ESP_LOGI(TAG, "%s", s_wake_snapshot);
    return ESP_OK;
}

bool tr_board_vcom_load(void) {
    epd_set_vcom((uint16_t)s_vcom_mv);
    ESP_LOGI(TAG, "panel VCOM %d mV (%s)", s_vcom_mv, s_vcom_known ? "factory cache" : "default");
    return s_vcom_known;
}

// 先扫一整帧不驱动的空帧，清掉门极移位寄存器：深睡和关机时面板逻辑电断了，重新上电后寄存器里是随机数，第一帧被乱数
// 选中的行会被一起驱动成横条。空帧的数据全是 0，多选中的行也不变。/ Scan one full no-drive frame first to clear the
// gate shift register: deep sleep and power-off cut the panel logic supply, so after power returns the register holds
// random bits and the first frame drives the rows they select into stripes. This frame's data is all 0, so extra
// selected rows do not change.
void tr_board_boot_rails_on(void) {
    if (!panel_ready()) {
        ESP_LOGW(TAG, "panel unavailable at boot; refreshes will retry");
        return;
    }
    const EpdRect native = {.x = 0, .y = 0, .width = METALIO_DISPLAY.width, .height = METALIO_DISPLAY.height};
    epd_push_pixels(native, 20, 2);
}

// 电源键把深睡叫醒（扩展口中断，EXT1）就算按键开机。/ A deep-sleep wake through the expander interrupt (EXT1) counts
// as a power-key boot.
bool tr_board_boot_by_key(void) {
    return esp_reset_reason() == ESP_RST_DEEPSLEEP &&
           (esp_sleep_get_wakeup_causes() & (1u << ESP_SLEEP_WAKEUP_EXT1)) != 0;
}

/* ---- 墨水屏 / Panel ---- */

const EpdWaveform* tr_board_waveform(void) { return &E0470_WAVEFORM; }
const EpdWaveform* tr_board_follow_waveform(void) { return &E0470_FOLLOW_WAVEFORM; }
const EpdWaveform* tr_board_gray8_waveform(void) { return &E0470_GRAY8_WAVEFORM; }
// 补全刷、整屏刷和恢复用完整的 48 相表（照 Metalio 官方固件）：裁剪表省时间，但压残影不如完整表。/ Cleanups, full
// refreshes and recovery use the full 48-phase tables (after the vendor firmware): the trimmed ones save time but
// clear ghosting less well.
const EpdWaveform* tr_board_cleanup_waveform(void) { return &E0470_FULL_WAVEFORM; }
bool tr_board_epd_vcom_changed(void) {
    const bool changed = s_vcom_changed;
    s_vcom_changed = false;
    return changed;
}

// 供数不足退到 16 MHz：这块板行长是固定钟数，16 MHz 下每帧长 25%，每一相多驱动 25%，残影和发灰更重；所以不在联网、
// 又连续 PCLK_RESTORE_AFTER 次刷屏没出事就回 20 MHz，回去后又欠载，下次要等的次数翻倍。
// An underrun drops to 16 MHz: this board's line length is a fixed clock count, so at 16 MHz every frame is 25% longer
// and each phase drives 25% more, with heavier ghosting and graying; so away from networking and after
// PCLK_RESTORE_AFTER clean updates it returns to 20 MHz, and an underrun after that doubles the wait next time.
#define PCLK_RESTORE_AFTER 20
#define PCLK_RESTORE_MAX 320
static bool s_pclk_slow;
static bool s_pclk_restored;
static int s_pclk_clean;
static int s_pclk_wait = PCLK_RESTORE_AFTER;

// 行队列 104 格，预填最多约 200 行；后台读写多时多预填。/ Line queues hold 104 slots, so prefill stays under about
// 200 lines; more with heavy background I/O.
void tr_board_epd_prepare(const EpdWaveform* waveform, enum EpdDrawMode mode, bool bulk_io) {
    (void)waveform;
    (void)mode;
    if (s_pclk_slow) {
        if (bulk_io) {
            s_pclk_clean = 0;
        } else if (++s_pclk_clean > s_pclk_wait) {
            epd_set_lcd_pixel_clock_MHz(METALIO_DISPLAY.bus_speed);
            s_pclk_slow = false;
            s_pclk_restored = true;
            ESP_LOGI(TAG, "pixel clock back to %d MHz after %d clean updates", METALIO_DISPLAY.bus_speed, s_pclk_wait);
        }
    }
    epd_lcd_set_prefill_lines(bulk_io ? 192 : 128);
}

bool tr_board_epd_release_drive(void) {
    epd_ctrl_state_t* state = epd_ctrl_state();
    state->ep_output_enable = false;
    state->ep_mode = false;
    gpio_set_level(PIN_XOE, 0);
    gpio_set_level(PIN_MODE, 0);
    s_panel.ready = false;
    if (!s_panel.rails_on) return !s_panel.fault;
    const bool pin = exp_write(X_VCOM_CTRL, 0);
    const bool reg = tps65185_set_enable(s_tps, TPS65185_ENABLE_ALL & ~TPS65185_ENABLE_VCOM) == ESP_OK;
    return pin && reg;
}

int tr_board_epd_underrun(void) {
    if (!s_pclk_slow && s_pclk_restored && s_pclk_wait < PCLK_RESTORE_MAX) s_pclk_wait *= 2;
    s_pclk_slow = true;
    s_pclk_clean = 0;
    epd_set_lcd_pixel_clock_MHz(PANEL_PCLK_SAFE_MHZ);
    return PANEL_PCLK_SAFE_MHZ;
}

int tr_board_epd_pclk_mhz(void) { return s_pclk_slow ? PANEL_PCLK_SAFE_MHZ : METALIO_DISPLAY.bus_speed; }

/* ---- 触摸和按键 / Touch and keys ---- */

// 芯片坐标本来就是竖屏（0..683 × 0..1215），边框虚拟键在 y≈1600，不截断。/ Chip coordinates are already portrait
// (0..683 x 0..1215); the bezel keys sit at y about 1600, so nothing is clamped.
esp_err_t tr_board_touch_read(tr_touch_t* out) {
    ft6336u_touch_t t;
    const esp_err_t err = ft6336u_read(s_touch, &t);
    if (err != ESP_OK) return err;
    memset(out, 0, sizeof(*out));
    out->touched = t.count > 0;
    out->count = t.count;
    out->x = t.x;
    out->y = t.y;
    out->points[0] = (tr_touch_point_t){t.count > 0, t.x, t.y};
    out->points[1] = (tr_touch_point_t){t.count > 1, t.x2, t.y2};
    return ESP_OK;
}

int tr_board_key_hit(int x, int y) {
    if (y < VKEY_Y - VKEY_TOL || y > VKEY_Y + VKEY_TOL) return -1;
    for (int k = 0; k < 3; k++)
        if (x >= VKEY_X[k] - VKEY_TOL && x <= VKEY_X[k] + VKEY_TOL) return VKEY_KEY[k];
    return -1;
}

bool tr_board_take_power_key(void) {
    portENTER_CRITICAL(&s_event_lock);
    const bool pressed = metalio_keys_take_power(&s_keys);
    portEXIT_CRITICAL(&s_event_lock);
    return pressed;
}

static bool wait_power_key_up(int timeout_ms) {
    for (int t = 0; t < timeout_ms; t += 20) {
        uint16_t in;
        if (!exp_read(&in)) return false;
        if (in & X_POWER_KEY) return true;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    return false;
}

void tr_board_wait_power_key_release(int timeout_ms) { (void)wait_power_key_up(timeout_ms); }

// 音量键：音量加是上一页，音量减是下一页（照 TreaderOS）。/ The volume keys: volume up is the previous page and volume
// down the next (as in TreaderOS).
int tr_board_take_page_key(void) {
    portENTER_CRITICAL(&s_event_lock);
    const int page = metalio_keys_take_page(&s_keys);
    portEXIT_CRITICAL(&s_event_lock);
    return page;
}

bool tr_board_take_light_key(void) {
    portENTER_CRITICAL(&s_event_lock);
    const bool pressed = s_boot_click;
    s_boot_click = false;
    portEXIT_CRITICAL(&s_event_lock);
    return pressed;
}

void tr_board_discard_events(void) {
    portENTER_CRITICAL(&s_event_lock);
    (void)metalio_keys_take_power(&s_keys);
    while (metalio_keys_take_page(&s_keys)) {
    }
    s_boot_click = false;
    portEXIT_CRITICAL(&s_event_lock);
}

/* ---- 电源 / Power ---- */

static int voltage_to_percent(int mv) {
    if (mv <= DISCHARGE_MV[0]) return 0;
    for (int i = 1; i < 11; i++)
        if (mv <= DISCHARGE_MV[i])
            return (i - 1) * 10 + (mv - DISCHARGE_MV[i - 1]) * 10 / (DISCHARGE_MV[i] - DISCHARGE_MV[i - 1]);
    return 100;
}

bool tr_board_battery(int* percent, bool* charging) {
    uint16_t mv = 0;
    if (s_gauge == NULL || bq27220_voltage_mv(s_gauge, &mv) != ESP_OK) return false;
    // 优先用电量计自己累计的百分比（插着线电压被抬到 4.2 V 左右，按电压算一直 100%）；电量计还没学好时可能报 0，电压
    // 明明还高就不信它。/ Prefer the gauge's coulomb-counted percent (a plugged-in cable lifts the voltage to about
    // 4.2 V, which reads 100%); an unlearned gauge may report 0, distrusted while the voltage is clearly above empty.
    uint16_t soc = 0;
    const bool read = bq27220_soc_percent(s_gauge, &soc) == ESP_OK;
    if (read && soc <= 100 && !(soc == 0 && mv > DISCHARGE_MV[1])) *percent = soc;
    else *percent = voltage_to_percent(mv);
    cx25601n_charge_t state = CX25601N_CHARGE_OFF;
    if (s_charger != NULL && cx25601n_charge_state(s_charger, &state) == ESP_OK) {
        *charging = state != CX25601N_CHARGE_OFF;
    } else {
        int16_t ma = 0;
        *charging = bq27220_current_ma(s_gauge, &ma) == ESP_OK && ma > 5;
    }
    return true;
}

int tr_board_battery_percent(void) {
    int percent = -1;
    bool charging = false;
    return tr_board_battery(&percent, &charging) ? percent : -1;
}

// 充电芯片报在充（含充满）或电量计看到电流流入就算插着电；都读不到时算插着。/ Charging per the charger (full
// included) or current flowing in per the gauge counts as external power; unknown counts as present.
bool tr_board_external_power(void) {
    cx25601n_charge_t state = CX25601N_CHARGE_OFF;
    if (s_charger != NULL && cx25601n_charge_state(s_charger, &state) == ESP_OK && state != CX25601N_CHARGE_OFF)
        return true;
    int16_t ma = 0;
    if (s_gauge != NULL && bq27220_current_ma(s_gauge, &ma) == ESP_OK) return ma > 5;
    return s_charger == NULL;
}

esp_err_t tr_board_power_status(bool refresh, tr_board_power_status_t* out) {
    (void)refresh;
    memset(out, 0, sizeof(*out));
    return ESP_ERR_NOT_SUPPORTED;
}

void tr_board_sound_stop(void) {}

/* ---- 前光 / Frontlight ---- */

bool tr_board_frontlight_get(tr_frontlight_t* out) {
    if (!out || !s_light.ready) return false;
    *out = (tr_frontlight_t){s_light.enabled, s_light.brightness, s_light.warmth};
    return true;
}

esp_err_t tr_board_frontlight_set(const tr_frontlight_t* state) {
    if (!state) return ESP_ERR_INVALID_ARG;
    return frontlight_pwm_set(&s_light, state->enabled, state->brightness, state->warmth);
}

/* ---- 睡眠 / Sleep ---- */

typedef struct { bool motion; bool slept; } sleep_context_t;

static void keys_pause(void) {
    // 拿到这个门就说明没有正在进行的按键读取。/ Holding the gate means no key read is in flight.
    xSemaphoreTake(s_key_gate, portMAX_DELAY);
    portENTER_CRITICAL(&s_event_lock);
    s_keys_paused = true;
    portEXIT_CRITICAL(&s_event_lock);
    gpio_isr_handler_remove(PIN_EXP_INT);
}

static void keys_resume(void) {
    uint16_t in = 0xffff;
    const bool sampled = exp_read(&in);
    portENTER_CRITICAL(&s_event_lock);
    if (sampled) metalio_keys_reset(&s_keys, in, esp_timer_get_time() / 1000);
    else metalio_keys_reset_unknown(&s_keys, esp_timer_get_time() / 1000);
    boot_reset(esp_timer_get_time() / 1000);
    s_keys_paused = false;
    portEXIT_CRITICAL(&s_event_lock);
    gpio_set_intr_type(PIN_EXP_INT, GPIO_INTR_NEGEDGE);
    if (s_key_sem) {
        const bool irq_ready = gpio_isr_handler_add(PIN_EXP_INT, exp_isr, NULL) == ESP_OK;
        portENTER_CRITICAL(&s_event_lock);
        s_key_irq_ready = irq_ready;
        portEXIT_CRITICAL(&s_event_lock);
        xSemaphoreGive(s_key_sem);
    }
    xSemaphoreGive(s_key_gate);
}

static bool sleep_read(void* arg, bool* power, bool* motion, bool* idle) {
    sleep_context_t* ctx = arg;
    uint16_t in;
    // 两个来源都在下一次睡之前读到，不让按键任务拿走。/ Both sources are read before the next sleep, without the key
    // task consuming them.
    if (!exp_read(&in)) return false;
    *power = !(in & X_POWER_KEY);
    *motion = false;
    if (ctx->motion && sc7a20h_motion_pending(s_acc, motion) != ESP_OK) return false;
    *idle = gpio_get_level(PIN_EXP_INT) != 0;
    return true;
}

static bool sleep_once(void* arg) {
    sleep_context_t* ctx = arg;
    const bool ok = esp_light_sleep_start() == ESP_OK;
    if (ok) ctx->slept = true;
    return ok;
}

static void sleep_delay(void* arg, unsigned ms) {
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(ms));
}
static bool locked_read(void* context, uint16_t* input) {
    (void)context;
    return exp_read(input);
}
static int64_t locked_now(void* context) {
    (void)context;
    return esp_timer_get_time() / 1000;
}

tr_board_wake_t tr_board_light_sleep(bool pickup_wake) {
    // 进浅睡前确认 Wi-Fi 关了（照 Metalio 官方固件）：射频开着睡下去、醒来时 PHY 和时钟一起恢复，是 S31 上醒后出错的
    // 一个来源。/ Make sure Wi-Fi is off before light sleep (after the vendor firmware): sleeping with the radio up and
    // restoring the PHY together with the clocks on wake is one source of post-wake faults on the S31.
    tr_net_idle_off();
    // 浅睡要在片内栈上进。/ Light sleep must be entered on an internal stack.
    int probe;
    const bool internal_stack = esp_ptr_internal(&probe);
    if (!internal_stack) ESP_LOGE(TAG, "light sleep needs an internal stack");
    keys_pause();
    sleep_context_t ctx = {0};
    metalio_wake_t reason = METALIO_SLEEP_ERROR;
    bool ready = internal_stack && wait_power_key_up(3000);
    // 睡前熄灯，醒来照原样点亮（照 TreaderOS）。/ Lights off before sleeping, restored as they were on waking (after
    // TreaderOS).
    const tr_frontlight_t light = {s_light.enabled, s_light.brightness, s_light.warmth};
    if (s_light.ready && frontlight_pwm_set(&s_light, false, light.brightness, light.warmth) != ESP_OK) ready = false;
    epd_poweroff();
    panel_off_settle();
    if (s_panel.fault) ready = false;
    else epd_bus_park();
    if (s_acc) {
        if (pickup_wake && sc7a20h_set_interrupt_mode(s_acc, true, true) == ESP_OK &&
            sc7a20h_arm_pickup_wake(s_acc, NULL) == ESP_OK)
            ctx.motion = true;
        if (!ctx.motion) {
            const esp_err_t disabled = sc7a20h_disable_motion(s_acc);
            const esp_err_t powered = sc7a20h_power_down(s_acc);
            if (disabled != ESP_OK || powered != ESP_OK) ready = false;
        }
    }
    if (ready && gpio_wakeup_enable(PIN_EXP_INT, GPIO_INTR_LOW_LEVEL) == ESP_OK && esp_sleep_enable_gpio_wakeup() == ESP_OK) {
        const metalio_sleep_io_t io = {&ctx, sleep_read, sleep_once, sleep_delay};
        reason = metalio_sleep_wait(&io, ctx.motion);
    }
    ESP_LOGI(TAG, "light sleep result: %s, pickup armed=%d",
             reason == METALIO_WAKE_KEY ? "power key" : reason == METALIO_WAKE_PICKUP ? "pickup" : "preparation/IRQ error",
             ctx.motion);
    gpio_wakeup_disable(PIN_EXP_INT);
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_GPIO);
    epd_bus_restore(s_pclk_slow ? PANEL_PCLK_SAFE_MHZ : METALIO_DISPLAY.bus_speed);
    if (s_acc) {
        const esp_err_t disabled = sc7a20h_disable_motion(s_acc);
        const esp_err_t powered = sc7a20h_power_down(s_acc);
        if (disabled != ESP_OK || powered != ESP_OK) ESP_LOGW(TAG, "motion shutdown failed");
    }
    if (reason == METALIO_SLEEP_ERROR) {
        // 没睡成也保持锁屏，等一次新的电源键短按。/ Stay locked without sleeping until a fresh power-key short press.
        ESP_LOGW(TAG, "sleep preparation/IRQ failed; remain locked until a new power-key press");
        const metalio_lock_io_t io = {NULL, locked_read, locked_now, sleep_delay};
        metalio_sleep_poll_key(&io);
    }
    (void)wait_power_key_up(3000);
    keys_resume();
    if (s_light.ready && tr_board_frontlight_set(&light) != ESP_OK) ESP_LOGW(TAG, "frontlight wake restore failed");
    // 睡前就按了电源键（没真睡）也算没睡成。/ A power press before it ever slept also counts as never slept.
    if (!ctx.slept) return TR_BOARD_WAKE_NONE;
    return reason == METALIO_WAKE_PICKUP ? TR_BOARD_WAKE_PICKUP : TR_BOARD_WAKE_KEY;
}

static esp_err_t prepare_power_down(void) {
    tr_net_idle_off();
    keys_pause();
    // 先断屏幕高压：后面任何一步失败，调用方都会退到浅睡，而扩展口的输出复位后还保持着。/ Drop the panel rails first:
    // if any later step fails the caller falls back to light sleep, and the expander outputs survive a reset.
    epd_poweroff();
    panel_off_settle();
    if (s_panel.fault) return ESP_FAIL;
    if (!wait_power_key_up(3000)) return ESP_FAIL;
    if (s_light.ready && frontlight_pwm_set(&s_light, false, s_light.brightness, s_light.warmth) != ESP_OK)
        return ESP_FAIL;
    if (s_acc && (sc7a20h_disable_motion(s_acc) != ESP_OK || sc7a20h_power_down(s_acc) != ESP_OK)) return ESP_FAIL;
    return tr_board_sd_sync();
}

static void park_pin(gpio_num_t pin) {
    gpio_hold_dis(pin);
    gpio_reset_pin(pin);
    gpio_set_direction(pin, GPIO_MODE_OUTPUT);
    gpio_set_level(pin, 0);
    gpio_hold_en(pin);
}

static bool deep_configure(void* context, unsigned port, uint8_t inputs) {
    (void)context;
    xSemaphoreTake(s_io_lock, portMAX_DELAY);
    const esp_err_t err = fca9555_set_config(s_exp, port, inputs);
    xSemaphoreGive(s_io_lock);
    return err == ESP_OK;
}
static bool deep_idle(void* context) {
    (void)context;
    uint16_t in;
    // 读两个端口清掉电源轨变化引起的中断。/ Reading both ports acknowledges interrupts from rail changes.
    return exp_read(&in) && (in & X_POWER_KEY) && gpio_get_level(PIN_EXP_INT) != 0;
}
static bool deep_quiet_sample(void* context, uint16_t* input, bool* idle) {
    (void)context;
    const bool before = gpio_get_level(PIN_EXP_INT) != 0;
    if (!exp_read(input)) return false;
    *idle = before && gpio_get_level(PIN_EXP_INT) != 0;
    return true;
}
static bool deep_arm(void* context) {
    (void)context;
    return esp_sleep_enable_ext1_wakeup_io(1ull << PIN_EXP_INT, ESP_EXT1_WAKEUP_ANY_LOW) == ESP_OK;
}
static bool deep_screen_off(void* context) {
    (void)context;
    return exp_write(X_SCREEN_EN | X_TOUCH_RST, 0);
}
static bool deep_shared_off(void* context) {
    (void)context;
    return exp_write(X_SHARED_EN, 0);
}

static esp_err_t enter_deep_sleep(void) {
    int probe;
    if (!esp_ptr_internal(&probe)) {
        ESP_LOGE(TAG, "deep sleep needs an internal stack");
        return ESP_ERR_INVALID_STATE;
    }
    const metalio_deep_io_t io = {NULL, deep_configure, deep_idle, deep_arm, deep_screen_off, deep_shared_off, sleep_delay};
    if (!metalio_power_prepare_deep(&io)) return ESP_FAIL;
    const gpio_num_t pins[] = {PIN_LIGHT_A, PIN_LIGHT_B, PIN_SD_CLK, PIN_SD_CMD, PIN_SD_D0, GPIO_NUM_21, GPIO_NUM_22,
                               GPIO_NUM_23};
    for (unsigned i = 0; i < sizeof(pins) / sizeof(*pins); i++) park_pin(pins[i]);
    for (size_t i = 0; i < EPD_BUS_PIN_COUNT; i++) park_pin(EPD_BUS_PINS[i]);
    // 外围断电后输入可能晚一点才变：要稳 200 ms 才算数，断完电再查一次中断线，卡低就会马上被叫醒。/ Inputs may change
    // a little after peripheral power falls: require 200 ms of stability, then recheck the interrupt line, since a stuck
    // low line would wake at once.
    uint16_t in;
    const metalio_deep_quiet_io_t quiet = {NULL, deep_quiet_sample, sleep_delay, locked_now};
    if (!metalio_power_deep_quiet(&quiet, &in)) return ESP_FAIL;
    if (gpio_get_level(PIN_EXP_INT) == 0) return ESP_FAIL;
    ESP_LOGI(TAG, "entering deep sleep: GPIO2 EXT1 low, in=0x%04x out=0x%04x", in, s_out);
    esp_deep_sleep_start();
    return ESP_FAIL;
}

// 失败返回时外设已经断过电，最稳妥是重启。/ On a failed return the peripherals have lost power; a restart is the safe
// recovery.
static esp_err_t power_down_failed(esp_err_t err) {
    ESP_LOGE(TAG, "power-down failed (%s); restarting", esp_err_to_name(err));
    vTaskDelay(pdMS_TO_TICKS(100));
    esp_restart();
    return err;
}

esp_err_t tr_board_soft_sleep(void) {
    esp_err_t err = prepare_power_down();
    if (err != ESP_OK) {
        keys_resume();
        return err;
    }
    return power_down_failed(enter_deep_sleep());
}

esp_err_t tr_board_power_off(void) {
    esp_err_t err = prepare_power_down();
    if (err != ESP_OK) {
        keys_resume();
        return err;
    }
    // 给电源芯片两串关机脉冲；没关掉就退到深睡。/ Send the power IC two trains of power-off pulses; if power stays, fall
    // back to deep sleep.
    for (int train = 0; train < 2 && err == ESP_OK; train++) {
        for (int i = 0; i < 15; i++) {
            if (!exp_write(X_POWER_OFF, X_POWER_OFF)) { err = ESP_FAIL; break; }
            vTaskDelay(pdMS_TO_TICKS(100));
            if (!exp_write(X_POWER_OFF, 0)) { err = ESP_FAIL; break; }
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    return power_down_failed(enter_deep_sleep());
}

/* ---- 时钟 / Clock ---- */

// PCF8563 存 UTC：读不改时钟，只有可信的校时才写。/ The PCF8563 holds UTC: reads never change it; only trusted time
// sources write it.
bool tr_board_rtc_get(int64_t* unix_sec) {
    if (!s_rtc) return false;
    const esp_err_t err = pcf8563_get(s_rtc, unix_sec);
    if (err != ESP_OK) ESP_LOGW(TAG, "RTC calendar unavailable: %s", esp_err_to_name(err));
    return err == ESP_OK;
}

esp_err_t tr_board_rtc_set(int64_t unix_sec) {
    if (!s_rtc) return ESP_ERR_INVALID_STATE;
    return pcf8563_set(s_rtc, unix_sec);
}

/* ---- 加速度计 / Accelerometer ---- */

// 不做晃动翻页（产品里没有这个功能的入口）；拿起唤醒在浅睡里做。/ No shake page turns (the product has no entry for
// them); pickup wake works in light sleep.
bool tr_board_shake_start(int ths_mg, int duration) {
    (void)ths_mg;
    (void)duration;
    return false;
}
void tr_board_shake_stop(void) {}
bool tr_board_shake_armed(void) { return false; }
int tr_board_shake_read(void) { return -1; }
