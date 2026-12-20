/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：Metalio 的 USB 传书：esp_tinyusb 的 MSC 存储接 TF 卡，电脑上看到一个 U 盘。和小纸 Pico 的 read_pico_usb.c
 * 一样数读写量、认弹出；S31 这一块照 Metalio 官方固件（MIT，main/boards/common/storage/usb_virtual_disk.cc）：
 * TinyUSB 走 S31 自己的高速 USB（UTMI PHY，和 USB 串口 / JTAG 是两套硬件），Type-C 口由 GPIO36 的模拟开关决定接哪
 * 一套（高 = 串口 / JTAG，低 = U 盘）。装好驱动先软断开，切开关、等线路稳定再连上，电脑只看到一次干净的插入。
 *
 * English: Metalio USB transfer: esp_tinyusb MSC storage on the TF card, seen by the computer as a USB drive. Bytes
 * and ejects are counted as in Read Pico's read_pico_usb.c; the S31 part follows the Metalio stock firmware (MIT,
 * main/boards/common/storage/usb_virtual_disk.cc): TinyUSB runs on the S31's own high-speed USB (the UTMI PHY, separate
 * hardware from USB Serial/JTAG), and the analog switch on GPIO36 picks which one the Type-C port reaches (high =
 * Serial/JTAG, low = the drive). After the driver installs it soft-disconnects, flips the switch, lets the lines
 * settle and connects, so the computer sees one clean attach.
 *
 * 冻结：开始后调试串口没了、卡不再归设备，结束一律重启；重启前把开关拨回串口。
 * Frozen: once started the debug console is gone and the card no longer belongs to the device; the end is always a
 * restart, with the switch returned to the serial port first.
 */

#include "tr_board.h"

#include <string.h>

#include "class/msc/msc_device.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "metalio_usb.h"
#include "sdmmc_cmd.h"
#include "tinyusb.h"
#include "tinyusb_default_config.h"
#include "tinyusb_msc.h"

#define TAG "usb_msc"

// Type-C 口的模拟开关：高 = USB 串口 / JTAG，低 = 高速 USB（U 盘）。/ The Type-C analog switch: high = USB
// Serial/JTAG, low = high-speed USB (the drive).
#define PIN_ANA_SW GPIO_NUM_36
// 官方固件的时序：软断开后等 250 ms，切开关后等 100 ms。/ The stock firmware's timing: 250 ms after the soft
// disconnect, 100 ms after the switch.
#define USB_DISCONNECT_MS 250
#define USB_ROUTE_SETTLE_MS 100

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static tr_usb_status_t s_status;
static bool s_started, s_ever_connected;
static tinyusb_msc_storage_handle_t s_storage;
static sdmmc_card_t* s_card;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

// 先写电平再开输出，免得切换瞬间拉低把串口断掉（照官方固件）。/ Set the level before enabling the output so the switch
// never dips low and drops the serial port (as in the stock firmware).
void metalio_usb_route_serial(bool serial) {
    static bool ready;
    if (!ready) {
        gpio_reset_pin(PIN_ANA_SW);
        gpio_set_level(PIN_ANA_SW, serial ? 1 : 0);
        gpio_set_direction(PIN_ANA_SW, GPIO_MODE_OUTPUT);
        ready = true;
    }
    gpio_set_level(PIN_ANA_SW, serial ? 1 : 0);
}

static void set_state(tr_usb_state_t st) {
    portENTER_CRITICAL(&s_lock);
    if (st == TR_USB_GONE && s_status.state != TR_USB_GONE) s_status.gone_ms = now_ms();
    s_status.state = st;
    portEXIT_CRITICAL(&s_lock);
}

// 存储事件：电脑弹出时 esp_tinyusb 把卡挂回本机（挂到不用的 /usbmsc），据此认出弹出；重新挂给 USB 才清掉。
// Storage events: on an eject esp_tinyusb mounts the card back locally (at the unused /usbmsc), which marks the eject;
// only mounting back to USB clears it.
static void storage_event(tinyusb_msc_storage_handle_t handle, tinyusb_msc_event_t* event, void* arg) {
    (void)handle;
    (void)arg;
    const bool to_app = event->mount_point == TINYUSB_MSC_STORAGE_MOUNT_APP;
    bool ejected;
    switch (event->id) {
    case TINYUSB_MSC_EVENT_MOUNT_COMPLETE: ejected = to_app; break;
    case TINYUSB_MSC_EVENT_MOUNT_FAILED:
    case TINYUSB_MSC_EVENT_FORMAT_REQUIRED: if (!to_app) return; ejected = true; break;
    default: return;
    }
    portENTER_CRITICAL(&s_lock);
    s_status.ejected = ejected;
    portEXIT_CRITICAL(&s_lock);
}

// 电脑上显示的盘名（SCSI INQUIRY）。/ The drive name the computer shows (SCSI INQUIRY).
uint32_t tud_msc_inquiry2_cb(uint8_t lun, scsi_inquiry_resp_t* resp, uint32_t bufsize) {
    (void)lun;
    if (bufsize < sizeof(*resp)) return 0;
    memcpy(resp->vendor_id, "Metalio ", 8);
    memcpy(resp->product_id, "E-Ink4-Plus TF  ", 16);
    memcpy(resp->product_rev, "1.0 ", 4);
    return sizeof(*resp);
}

static void usb_event(tinyusb_event_t* event, void* arg) {
    (void)arg;
    switch (event->id) {
    case TINYUSB_EVENT_ATTACHED:
    case TINYUSB_EVENT_RESUMED:
        s_ever_connected = true;
        set_state(TR_USB_CONNECTED);
        break;
    case TINYUSB_EVENT_DETACHED:
    case TINYUSB_EVENT_SUSPENDED:
        if (s_ever_connected) set_state(TR_USB_GONE);
        break;
    default:
        break;
    }
}

/* ---- 链接器包装 / Linker wraps ---- */

esp_err_t __real_sdmmc_read_sectors(sdmmc_card_t* card, void* dst, size_t start_sector, size_t sector_count);
esp_err_t __real_sdmmc_write_sectors(sdmmc_card_t* card, const void* src, size_t start_sector, size_t sector_count);

esp_err_t __wrap_sdmmc_read_sectors(sdmmc_card_t* card, void* dst, size_t start_sector, size_t sector_count) {
    const esp_err_t err = __real_sdmmc_read_sectors(card, dst, start_sector, sector_count);
    if (s_started && err == ESP_OK) {
        portENTER_CRITICAL(&s_lock);
        s_status.read_bytes += (uint64_t)sector_count * card->csd.sector_size;
        s_status.io_ms = now_ms();
        portEXIT_CRITICAL(&s_lock);
    }
    return err;
}

esp_err_t __wrap_sdmmc_write_sectors(sdmmc_card_t* card, const void* src, size_t start_sector, size_t sector_count) {
    const esp_err_t err = __real_sdmmc_write_sectors(card, src, start_sector, sector_count);
    if (s_started && err == ESP_OK) {
        portENTER_CRITICAL(&s_lock);
        s_status.write_bytes += (uint64_t)sector_count * card->csd.sector_size;
        s_status.io_ms = now_ms();
        portEXIT_CRITICAL(&s_lock);
    }
    return err;
}

/* ---- 接口 / API ---- */

esp_err_t tr_board_usb_take_card(void) { return metalio_sd_take_for_usb(&s_card); }

esp_err_t tr_board_usb_start(void) {
    if (!s_card || s_started) return ESP_ERR_INVALID_STATE;
    memset(&s_status, 0, sizeof(s_status));
    s_ever_connected = false;
    const tinyusb_msc_driver_config_t drv = {.callback = storage_event};
    esp_err_t err = tinyusb_msc_install_driver(&drv);
    if (err != ESP_OK) return err;
    static char base_path[] = "/usbmsc";   // 结构体成员不是 const / The struct field is not const
    const tinyusb_msc_storage_config_t cfg = {
        .medium.card = s_card,
        .fat_fs = {.base_path = base_path, .do_not_format = true},
        .mount_point = TINYUSB_MSC_STORAGE_MOUNT_USB,
    };
    err = tinyusb_msc_new_storage_sdmmc(&cfg, &s_storage);
    if (err != ESP_OK) {
        tinyusb_msc_uninstall_driver();
        return err;
    }
    s_started = true;
    // S31 上默认配置就是高速口，TinyUSB 自己建 PHY。/ On the S31 the default configuration is the high-speed port,
    // with TinyUSB setting up the PHY itself.
    const tinyusb_config_t usb = TINYUSB_DEFAULT_CONFIG(usb_event);
    err = tinyusb_driver_install(&usb);
    if (err != ESP_OK) {
        s_started = false;
        tinyusb_msc_delete_storage(s_storage);
        tinyusb_msc_uninstall_driver();
        s_storage = NULL;
        return err;
    }
    // 装好驱动控制器就开了：先软断开，切开关、等稳定，再连上。/ The controller starts with the driver: soft-disconnect,
    // flip the switch, let it settle, then connect.
    tud_disconnect();
    vTaskDelay(pdMS_TO_TICKS(USB_DISCONNECT_MS));
    metalio_usb_route_serial(false);
    vTaskDelay(pdMS_TO_TICKS(USB_ROUTE_SETTLE_MS));
    tud_connect();
    ESP_LOGI(TAG, "usb drive started");
    return ESP_OK;
}

void tr_board_usb_get_status(tr_usb_status_t* out) {
    portENTER_CRITICAL(&s_lock);
    *out = s_status;
    portEXIT_CRITICAL(&s_lock);
}

// 不卸驱动、不删存储（弹出挂载失败后那样做会断言）：软断开让电脑看到拔出，再把开关拨回串口；调用方随后重启。
// No driver uninstall or storage delete (they assert after a failed eject mount): soft-disconnect so the computer sees
// the drive unplugged, then return the switch to the serial port; the caller restarts next.
void tr_board_usb_stop(void) {
    if (!s_started) return;
    tud_disconnect();
    vTaskDelay(pdMS_TO_TICKS(USB_DISCONNECT_MS));
    metalio_usb_route_serial(true);
    vTaskDelay(pdMS_TO_TICKS(USB_ROUTE_SETTLE_MS));
}
