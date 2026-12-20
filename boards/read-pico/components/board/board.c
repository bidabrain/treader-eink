/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：小纸 Pico 的 tr_board.h 实现（墨水屏时序和波形在 panel.c，睡眠和下电在 power.c，屏下三键在 keys.c）：开机、VCOM、
 * 触摸、PMU 电源键和电量、RTC、加速度计晃动、TF 卡、USB 传书。代码原样搬自 main/ 下各处，行为不变。
 *
 * English: Read Pico's tr_board.h implementation (panel timing and waveforms are in panel.c, sleep and power-down in
 * power.c, the keys below the panel in keys.c): bring-up, VCOM, touch, the PMU power key and battery, the RTC,
 * accelerometer shakes, the TF card and USB transfer. The code moved as is from across main/, with unchanged behavior.
 *
 * 冻结：VCOM 只从 PMU 读，不写 ESP NVS；不写 SY7636A 的 VCOM / VLDO / 放电 / 延时 / VCOMCTL。
 * Frozen: VCOM is only read from the PMU, with no ESP NVS copy; no writes to the SY7636A VCOM / VLDO / discharge /
 * delay / VCOMCTL.
 */

#include "tr_board.h"

#include <string.h>

#include "board_priv.h"
#include "cst836u.h"
#include "esp_log.h"
#include "pico_board.h"
#include "read_pico_board.h"
#include "read_pico_init.h"
#include "read_pico_pmu.h"
#include "read_pico_pmu_protocol.h"
#include "read_pico_sd.h"
#include "read_pico_usb.h"
#include "sc7a20h_lab.h"

// 日志标签沿用 main/app_main.c 的，日志和搬家前一样。/ Keeps main/app_main.c's log tag so logs read as before the move.
static const char* TAG = "read_pico";

static read_pico_handle_t s_hw;

const read_pico_handle_t* pico_board_hw(void) { return &s_hw; }

uint32_t tr_board_caps(void) {
    // 软睡、关机、USB 传书和开机原因都是这块板本身就有的；PMU 不应答时电源键、RTC 和出厂 VCOM 就没有。
    // Soft sleep, power-off, USB transfer and the boot reason are part of the board itself; without an answering PMU
    // the power key, the RTC and factory VCOM are absent.
    uint32_t caps = TR_BOARD_CAP_SOFT_SLEEP | TR_BOARD_CAP_POWER_OFF | TR_BOARD_CAP_USB_MSC | TR_BOARD_CAP_POWER_STATUS;
    if (read_pico_pmu_ready()) caps |= TR_BOARD_CAP_POWER_KEY | TR_BOARD_CAP_RTC | TR_BOARD_CAP_FACTORY_VCOM;
    if (s_hw.sensor_ready && s_hw.sensor != NULL) caps |= TR_BOARD_CAP_ACCEL;
    return caps;
}

/* ---- 开机 / Bring-up ---- */

esp_err_t tr_board_init(tr_board_hw_t* out) {
    const esp_err_t err = read_pico_init(&s_hw);
    if (err != ESP_OK) return err;
    pico_power_bind(s_hw.touch, s_hw.sensor);
    out->hl = s_hw.hl;
    out->framebuffer = s_hw.framebuffer;
    out->touch_ready = s_hw.touch_ready;
    out->accel_ready = s_hw.sensor_ready && s_hw.sensor != NULL;
    return ESP_OK;
}

// 已标定则开机读一次喂给 epdiy。未标定先用板级默认出开机图，随后拦住进标定页。
// Load VCOM once when set. Otherwise keep the board default for the splash,
// then gate into the setup page.
bool tr_board_vcom_load(void) {
    int mv = 0;
    for (int i = 0; i < 3; i++) {
        if (read_pico_pmu_vcom_get(&mv) == ESP_OK) {
            epd_set_vcom((uint16_t)mv);
            ESP_LOGI(TAG, "panel VCOM loaded from PMU");
            return true;
        }
    }
    ESP_LOGW(TAG, "panel VCOM unset, keeping board default until setup");
    return false;
}

// 屏幕轨打开后 SY7636A 才在线，I2C 普查放在这之后（关于本机页显示它）。/ The SY7636A answers only with the rails on,
// so the I2C census comes after (the device page shows it).
void tr_board_boot_rails_on(void) {
    read_pico_i2c_census_take();
}

bool tr_board_boot_by_key(void) {
    if (!read_pico_pmu_ready()) return false;
    (void)read_pico_pmu_poll();
    const pmu_snapshot_t* s = read_pico_pmu_get();
    return s && s->wake_reason == 2;   // 2 = 按键开机 / key power-on
}

/* ---- 触摸和电源键 / Touch and power key ---- */

esp_err_t tr_board_touch_read(tr_touch_t* out) {
    cst836u_touch_t t = {0};
    const esp_err_t err = cst836u_read(s_hw.touch, &t);
    if (err != ESP_OK) return err;
    out->touched = t.touched;
    out->count = t.count;
    out->x = t.x;
    out->y = t.y;
    for (int i = 0; i < TR_TOUCH_MAX_POINTS; i++) {
        out->points[i].active = t.points[i].active;
        out->points[i].x = t.points[i].x;
        out->points[i].y = t.points[i].y;
    }
    return ESP_OK;
}

bool tr_board_take_power_key(void) { return read_pico_pmu_take_key_short(); }

// 没有实体翻页键、前光键和前光。/ No physical page keys, frontlight key or frontlight.
int tr_board_take_page_key(void) { return 0; }
bool tr_board_take_light_key(void) { return false; }
bool tr_board_frontlight_get(tr_frontlight_t* out) {
    (void)out;
    return false;
}
esp_err_t tr_board_frontlight_set(const tr_frontlight_t* state) {
    (void)state;
    return ESP_ERR_NOT_SUPPORTED;
}

/* ---- 电量 / Battery ---- */

// 电量按电池静置电压查表（和 TreaderOS 同一张），不用芯片的百分比。/ The level comes from the rest-voltage table
// (the same as TreaderOS), not the chip's percentage.
int tr_board_battery_percent(void) { return read_pico_pmu_battery_percent(); }

bool tr_board_battery(int* percent, bool* charging) {
    if (!read_pico_pmu_ready()) return false;
    const pmu_snapshot_t* pmu = read_pico_pmu_get();
    if (!pmu) return false;
    *percent = read_pico_pmu_battery_percent();
    *charging = pmu->charge_state == PMU_CHARGE_CHARGING || pmu->charge_state == PMU_CHARGE_FULL_INFERRED;
    return true;
}

bool tr_board_external_power(void) {
    bool power = true;
    if (read_pico_pmu_ready() && read_pico_pmu_refresh() == ESP_OK) {
        const pmu_snapshot_t* p = read_pico_pmu_get();
        if (p) power = p->charge_state == PMU_CHARGE_CHARGING || p->charge_state == PMU_CHARGE_FULL_INFERRED ||
                       (p->flags & PMU_STATUS_CHARGING_ACTIVE);
    }
    return power;
}

esp_err_t tr_board_power_status(bool refresh, tr_board_power_status_t* out) {
    const esp_err_t err = refresh ? read_pico_pmu_refresh() : read_pico_pmu_poll();
    const pmu_snapshot_t* s = read_pico_pmu_get();
    out->ok = s->present && s->status_ok;
    out->boot_reason = s->wake_reason;
    out->alarm_mode = s->alarm_mode;
    out->wake_on_charge = s->config.wake_on_charge;
    return err;
}

/* ---- 时钟 / Clock ---- */

bool tr_board_rtc_get(int64_t* unix_sec) {
    if (!read_pico_pmu_ready()) return false;
    if (read_pico_pmu_cmd(PMU_CMD_TIME_GET, NULL, 0) != ESP_OK) return false;
    const pmu_snapshot_t* s = read_pico_pmu_get();
    if (!s || !s->time_synced) return false;
    *unix_sec = s->unix_sec;
    return true;
}

esp_err_t tr_board_rtc_set(int64_t unix_sec) {
    if (!read_pico_pmu_ready()) return ESP_ERR_INVALID_STATE;
    uint32_t now = (uint32_t)unix_sec;
    uint8_t payload[4] = {(uint8_t)now, (uint8_t)(now >> 8), (uint8_t)(now >> 16), (uint8_t)(now >> 24)};
    return read_pico_pmu_cmd(PMU_CMD_TIME_SYNC, payload, sizeof(payload));
}

/* ---- 晃动翻页 / Shake page turns ---- */

// 晃动检测开着时先记下传感器原来的配置，停的时候还原。/ Remember the sensor's previous configuration while shake
// sensing is on, and restore it on stop.
static bool s_sensor_saved;
static sc7a20h_sensor_config_t s_sensor_config;

bool tr_board_shake_start(int ths_mg, int duration) {
    sc7a20h_handle_t acc = s_hw.sensor;
    if (!s_hw.sensor_ready || acc == NULL) return false;
    if (!s_sensor_saved) {
        s_sensor_config = *sc7a20h_get_config(acc);
        s_sensor_saved = true;
    }
    sc7a20h_sensor_config_t config = s_sensor_config;
    config.odr = SC7A20H_ODR_100;
    config.fs = SC7A20H_FS_2G;
    const bool on = sc7a20h_apply_config(acc, &config) == ESP_OK &&
        sc7a20h_activity_config(acc, (uint16_t)ths_mg, (uint8_t)duration) == ESP_OK;
    if (!on) {
        sc7a20h_aoi_cfg_t off = {0};
        sc7a20h_aoi_config(acc, SC7A20H_AOI2, &off);
        sc7a20h_apply_config(acc, &s_sensor_config);
        s_sensor_saved = false;
        read_pico_sensor_sleep(acc);
    }
    return on;
}

void tr_board_shake_stop(void) {
    sc7a20h_handle_t acc = s_hw.sensor;
    if (!s_hw.sensor_ready || acc == NULL) return;
    sc7a20h_aoi_cfg_t off = {0};
    sc7a20h_aoi_config(acc, SC7A20H_AOI2, &off);
    if (s_sensor_saved) sc7a20h_apply_config(acc, &s_sensor_config);
    s_sensor_saved = false;
    read_pico_sensor_sleep(acc);
}

bool tr_board_shake_armed(void) { return sc7a20h_powered(s_hw.sensor); }

int tr_board_shake_read(void) {
    sc7a20h_events_t ev;
    if (sc7a20h_read_events(s_hw.sensor, &ev) != ESP_OK) return -1;
    return (ev.aoi2_src & 0x40) ? 1 : 0;
}

/* ---- TF 卡 / TF card ---- */

esp_err_t tr_board_sd_start_probe(void) { return read_pico_sd_start_probe(); }

esp_err_t tr_board_sd_get_info(tr_sd_info_t* info) {
    read_pico_sd_info_t in = {0};
    const esp_err_t err = read_pico_sd_get_info(&in);
    info->present = in.present;
    info->mounted = in.mounted;
    info->needs_format = in.needs_format;
    memcpy(info->name, in.name, sizeof(info->name));
    info->capacity_bytes = in.capacity_bytes;
    info->free_bytes = in.free_bytes;
    info->error = in.error;
    return err;
}

esp_err_t tr_board_sd_check(void) { return read_pico_sd_check(); }
esp_err_t tr_board_sd_remount(void) { return read_pico_sd_remount(); }
esp_err_t tr_board_sd_format(void) { return read_pico_sd_format(); }
esp_err_t tr_board_sd_sync(void) { return read_pico_sd_sync(); }
uint32_t tr_board_sd_generation(void) { return read_pico_sd_generation(); }
int tr_board_sd_fat_drive(void) { return read_pico_sd_fat_drive(); }

/* ---- USB 传书 / USB transfer ---- */

static void* s_usb_card;

esp_err_t tr_board_usb_take_card(void) { return read_pico_sd_take_for_usb(&s_usb_card); }
esp_err_t tr_board_usb_start(void) { return read_pico_usb_start(s_usb_card); }

void tr_board_usb_get_status(tr_usb_status_t* out) {
    read_pico_usb_status_t st;
    read_pico_usb_get_status(&st);
    out->state = st.state == READ_PICO_USB_CONNECTED ? TR_USB_CONNECTED
               : st.state == READ_PICO_USB_GONE ? TR_USB_GONE : TR_USB_WAITING;
    out->ejected = st.ejected;
    out->read_bytes = st.read_bytes;
    out->write_bytes = st.write_bytes;
    out->gone_ms = st.gone_ms;
    out->io_ms = st.io_ms;
}

void tr_board_usb_stop(void) { read_pico_usb_stop(); }
