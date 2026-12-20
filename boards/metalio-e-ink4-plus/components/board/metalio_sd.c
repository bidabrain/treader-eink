/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：Metalio 的 TF 卡（tr_board.h 的 TF 卡部分）：后台探测挂载、失效锁存、重挂、格式化、卸载。状态机照小纸 Pico 的
 * read_pico_sd.c；卡的接法照 TreaderOS（实机验过）：1 线 20 MHz，PSRAM 里的数据一律经 4 KB 片内中转缓冲。这块板没有
 * 卡检测脚：挂载时卡不应答就当没卡，挂着的卡不应答 CMD13 就当拔了。
 *
 * English: Metalio's TF card (the TF card part of tr_board.h): background probe and mount, latched invalidation,
 * remount, format and unmount. The state machine follows Read Pico's read_pico_sd.c; the wiring follows TreaderOS
 * (tested on hardware): 1-bit at 20 MHz, with PSRAM data always passing through a 4 KB internal bounce buffer. The
 * board has no card-detect pin: no answer while mounting counts as no card, and a mounted card that stops answering
 * CMD13 counts as removed.
 */
#include <errno.h>
#include <string.h>
#include <sys/stat.h>

#include "driver/sdmmc_host.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_memory_utils.h"
#include "esp_vfs_fat.h"
#include "ff.h"
#include "diskio_sdmmc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdmmc_cmd.h"
#include "tr_board.h"
#include "metalio_usb.h"

#define SD_MOUNT_POINT "/sdcard"
#define PIN_SD_CLK GPIO_NUM_24
#define PIN_SD_CMD GPIO_NUM_25
#define PIN_SD_D0 GPIO_NUM_20

static const char* TAG = "sd_card";
static sdmmc_card_t* card;
static int probe_state;   // 0 没探测，1 忙，2 有结果 / 0 never probed, 1 busy, 2 result ready
static portMUX_TYPE state_lock = portMUX_INITIALIZER_UNLOCKED;
static bool media_invalidated;
// 没有检测脚：最近一次挂载看到卡就算在。/ No detect pin: present when the last mount saw a card.
static bool s_present = true;
static tr_sd_info_t cached_info;
static volatile uint32_t s_generation;

uint32_t tr_board_sd_generation(void) { return s_generation; }

// 卡不应答的几种错误算没插卡。/ The errors for a card that does not answer count as no card.
static bool no_card_error(esp_err_t err) {
    return err == ESP_ERR_TIMEOUT || err == ESP_ERR_NOT_FOUND || err == ESP_ERR_INVALID_RESPONSE ||
           err == ESP_ERR_INVALID_CRC;
}

static void observe_media_locked(void) {
    if (!s_present && (cached_info.mounted || probe_state == 1)) {
        if (!media_invalidated) s_generation++;
        media_invalidated = true;
    }
    cached_info.present = s_present;
    if (!s_present || media_invalidated) {
        memset(&cached_info, 0, sizeof(cached_info));
        cached_info.present = s_present;
        cached_info.error = s_present ? ESP_ERR_INVALID_STATE : ESP_ERR_NOT_FOUND;
    }
}

static void publish_info(const tr_sd_info_t* info) {
    portENTER_CRITICAL(&state_lock);
    cached_info = *info;
    observe_media_locked();
    probe_state = 2;
    portEXIT_CRITICAL(&state_lock);
}

static void fill_info(tr_sd_info_t* info, esp_err_t mount_err) {
    memset(info, 0, sizeof(*info));
    info->present = s_present;
    info->error = mount_err;
    info->needs_format = info->present && mount_err != ESP_OK && !no_card_error(mount_err) &&
                         mount_err != ESP_ERR_NOT_FINISHED;
    if (mount_err != ESP_OK || card == NULL) return;
    info->mounted = true;
    info->needs_format = false;
    strlcpy(info->name, card->cid.name, sizeof(info->name));
    info->capacity_bytes = (uint64_t)card->csd.capacity * card->csd.sector_size;
    uint64_t total_bytes = 0;
    info->error = esp_vfs_fat_info(SD_MOUNT_POINT, &total_bytes, &info->free_bytes);
}

static void ensure_font_dirs(void) {
    const char* dirs[] = {"/sdcard/assets", "/sdcard/assets/fonts", "/sdcard/fonts"};
    for (unsigned i = 0; i < 3; i++)
        if (mkdir(dirs[i], 0777) != 0 && errno != EEXIST) ESP_LOGW(TAG, "mkdir %s: %d", dirs[i], errno);
}

// 片内中转缓冲：文件缓冲在 PSRAM，每次读写本来都要临时借一块内部 DMA 内存再还，内部内存会被切碎；第一次挂载时拿
// 4 KB 一直留着。/ The internal bounce buffer: file buffers live in PSRAM, so every transfer would otherwise borrow
// internal DMA memory and give it back, fragmenting internal RAM; 4 KB is taken on the first mount and kept.
#define SD_DMA_BOUNCE 4096
static void* sd_dma_bounce(void) {
    static void* buf;
    if (!buf) buf = heap_caps_aligned_alloc(64, SD_DMA_BOUNCE, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    return buf;
}

// 只有片内缓冲直接给 DMA：S31 上 DMA 和缓存同时访问 PSRAM 不稳（照 Metalio 官方固件）。/ Only internal buffers go
// straight to DMA: DMA and the cache touching PSRAM together is not reliable on the S31 (after the vendor firmware).
static bool sd_buffer_ok(int slot, const void* buf, size_t size) {
    return esp_ptr_internal(buf) && sdmmc_host_check_buffer_alignment(slot, buf, size);
}

static void host_slot(sdmmc_host_t* host, sdmmc_slot_config_t* slot) {
    *host = (sdmmc_host_t)SDMMC_HOST_DEFAULT();
    // 1 线 20 MHz：同型号板子 4 线写入测过失败（CrossMux 记录）。/ 1-bit at 20 MHz: 4-bit writes failed on this
    // board model (CrossMux notes).
    host->max_freq_khz = SDMMC_FREQ_DEFAULT;
    host->dma_aligned_buffer = sd_dma_bounce();
    host->check_buffer_alignment = sd_buffer_ok;
    host->unaligned_multi_block_rw_max_chunk_size = SD_DMA_BOUNCE / 512;
    *slot = (sdmmc_slot_config_t)SDMMC_SLOT_CONFIG_DEFAULT();
    slot->width = 1;
    slot->clk = PIN_SD_CLK;
    slot->cmd = PIN_SD_CMD;
    slot->d0 = PIN_SD_D0;
    slot->d1 = slot->d2 = slot->d3 = GPIO_NUM_NC;
    slot->cd = slot->wp = GPIO_NUM_NC;
    slot->flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
}

static esp_err_t mount_card(bool format_if_failed) {
    if (card != NULL) return ESP_OK;
    sdmmc_host_t host;
    sdmmc_slot_config_t slot;
    host_slot(&host, &slot);
    const esp_vfs_fat_sdmmc_mount_config_t mount_config = {
        .format_if_mount_failed = format_if_failed,
        .max_files = 8,
        .allocation_unit_size = 16 * 1024,
    };
    esp_err_t err = esp_vfs_fat_sdmmc_mount(SD_MOUNT_POINT, &host, &slot, &mount_config, &card);
    // 上电后第一次协商常超时，等一下再挂一次。/ The first negotiation after power-up often times out; wait and retry.
    if (err == ESP_ERR_TIMEOUT) {
        card = NULL;
        vTaskDelay(pdMS_TO_TICKS(200));
        err = esp_vfs_fat_sdmmc_mount(SD_MOUNT_POINT, &host, &slot, &mount_config, &card);
    }
    s_present = err == ESP_OK || !no_card_error(err);
    if (err != ESP_OK) {
        card = NULL;
        ESP_LOGW(TAG, "Mount failed: %s", esp_err_to_name(err));
    } else {
        s_generation++;
    }
    return err;
}

int tr_board_sd_fat_drive(void) {
    if (card == NULL) return -1;
    const BYTE pdrv = ff_diskio_get_pdrv_card(card);
    return pdrv == 0xFF ? -1 : pdrv;
}

static void close_card(void) {
    s_generation++;
    if (card != NULL) {
        const esp_err_t err = esp_vfs_fat_sdcard_unmount(SD_MOUNT_POINT, card);
        if (err != ESP_OK) ESP_LOGW(TAG, "unmount %s", esp_err_to_name(err));
        card = NULL;
    }
}

static void probe_task(void* arg) {
    (void)arg;
    tr_sd_info_t info = {0};
    const esp_err_t err = mount_card(false);
    fill_info(&info, err);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Mounted %s, capacity=%llu MB, free=%llu MB", info.name,
                 (unsigned long long)(info.capacity_bytes / (1024 * 1024)),
                 (unsigned long long)(info.free_bytes / (1024 * 1024)));
    }
    publish_info(&info);
    if (info.needs_format) ESP_LOGW(TAG, "SD present but no FAT, ask user to format");
    vTaskDelete(NULL);
}

esp_err_t tr_board_sd_start_probe(void) {
    portENTER_CRITICAL(&state_lock);
    observe_media_locked();
    esp_err_t err = ESP_OK;
    if (probe_state == 1) err = ESP_ERR_NOT_FINISHED;
    else if (media_invalidated) err = cached_info.error;
    else if (probe_state == 2) err = cached_info.mounted ? ESP_OK : cached_info.error != ESP_OK ? cached_info.error : ESP_FAIL;
    else {
        memset(&cached_info, 0, sizeof(cached_info));
        cached_info.present = true;
        cached_info.error = ESP_ERR_NOT_FINISHED;
        probe_state = 1;
    }
    const bool start = err == ESP_OK && probe_state == 1;
    portEXIT_CRITICAL(&state_lock);
    if (!start) return err;
    if (xTaskCreate(probe_task, "sd_probe", 4096, NULL, 5, NULL) != pdPASS) {
        portENTER_CRITICAL(&state_lock);
        probe_state = 0;
        cached_info.error = ESP_ERR_NO_MEM;
        portEXIT_CRITICAL(&state_lock);
        return ESP_ERR_NO_MEM;
    }
    return ESP_ERR_NOT_FINISHED;
}

esp_err_t tr_board_sd_get_info(tr_sd_info_t* info) {
    if (info == NULL) return ESP_ERR_INVALID_ARG;
    portENTER_CRITICAL(&state_lock);
    observe_media_locked();
    *info = cached_info;
    const esp_err_t err = !s_present || media_invalidated ? info->error
                        : probe_state == 0 ? ESP_ERR_INVALID_STATE
                        : probe_state == 1 ? ESP_ERR_NOT_FINISHED : info->error;
    portEXIT_CRITICAL(&state_lock);
    return err;
}

esp_err_t tr_board_sd_check(void) {
    portENTER_CRITICAL(&state_lock);
    const bool live = probe_state == 2 && cached_info.mounted && !media_invalidated && card != NULL;
    portEXIT_CRITICAL(&state_lock);
    if (!live) return ESP_OK;
    // 挂着的卡会回应 CMD13，换过的新卡还没初始化不会；错一次再问一次。/ The mounted card answers CMD13, a freshly
    // swapped one does not; ask twice so a one-off glitch does not count.
    esp_err_t err = sdmmc_get_status(card);
    if (err != ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(20));
        err = sdmmc_get_status(card);
    }
    if (err == ESP_OK) return ESP_OK;
    ESP_LOGW(TAG, "card stopped answering (%s): treat as removed", esp_err_to_name(err));
    portENTER_CRITICAL(&state_lock);
    if (probe_state == 2 && cached_info.mounted) {
        if (!media_invalidated) s_generation++;
        media_invalidated = true;
        memset(&cached_info, 0, sizeof(cached_info));
        cached_info.present = true;
        cached_info.error = ESP_ERR_INVALID_STATE;
    }
    portEXIT_CRITICAL(&state_lock);
    return err;
}

// 驱动操作期间占着忙状态，I/O 不在临界区里做。/ Hold the busy state across driver I/O, outside the critical section.
static bool begin_operation(void) {
    portENTER_CRITICAL(&state_lock);
    const bool ready = probe_state != 1;
    if (ready) probe_state = 1;
    portEXIT_CRITICAL(&state_lock);
    return ready;
}

esp_err_t tr_board_sd_remount(void) {
    if (!begin_operation()) return ESP_ERR_NOT_FINISHED;
    close_card();
    portENTER_CRITICAL(&state_lock);
    memset(&cached_info, 0, sizeof(cached_info));
    media_invalidated = false;
    s_present = true;
    probe_state = 0;
    portEXIT_CRITICAL(&state_lock);
    return tr_board_sd_start_probe();
}

esp_err_t tr_board_sd_sync(void) {
    if (!begin_operation()) return ESP_ERR_NOT_FINISHED;
    close_card();
    const tr_sd_info_t info = {.error = ESP_ERR_INVALID_STATE};
    publish_info(&info);
    return ESP_OK;
}

esp_err_t tr_board_sd_format(void) {
    portENTER_CRITICAL(&state_lock);
    const bool invalid = media_invalidated;
    const bool busy = probe_state == 1;
    if (!invalid && !busy) probe_state = 1;
    portEXIT_CRITICAL(&state_lock);
    if (invalid) return s_present ? ESP_ERR_INVALID_STATE : ESP_ERR_NOT_FOUND;
    if (busy) return ESP_ERR_NOT_FINISHED;
    esp_err_t err;
    if (card == NULL) {
        err = mount_card(true);
    } else {
        err = esp_vfs_fat_sdcard_format(SD_MOUNT_POINT, card);
        if (err != ESP_OK) ESP_LOGW(TAG, "format %s", esp_err_to_name(err));
    }
    tr_sd_info_t info = {0};
    fill_info(&info, err);
    if (err == ESP_OK) {
        ensure_font_dirs();
        fill_info(&info, ESP_OK);
        ESP_LOGI(TAG, "formatted %s", info.name);
    }
    publish_info(&info);
    return err;
}

/* ---- USB 传书 / USB transfer ---- */

// 把卡从文件系统拿下来、按同样的总线设置重新初始化成裸卡交给 USB（metalio_usb.c）。之后只能重启恢复。照小纸 Pico 的
// read_pico_sd_take_for_usb。/ Take the card off the filesystem and initialise it again as a raw card with the same
// bus settings for USB (metalio_usb.c). Only a restart recovers. Follows Read Pico's read_pico_sd_take_for_usb.
esp_err_t metalio_sd_take_for_usb(sdmmc_card_t** out) {
    static sdmmc_card_t raw;
    if (!out) return ESP_ERR_INVALID_ARG;
    if (!s_present) return ESP_ERR_NOT_FOUND;
    if (!begin_operation()) return ESP_ERR_NOT_FINISHED;
    close_card();
    sdmmc_host_t host;
    sdmmc_slot_config_t slot;
    host_slot(&host, &slot);
    esp_err_t err = host.init();
    if (err == ESP_OK || err == ESP_ERR_INVALID_STATE) err = sdmmc_host_init_slot(host.slot, &slot);
    if (err == ESP_OK) {
        memset(&raw, 0, sizeof(raw));
        err = sdmmc_card_init(&host, &raw);
        if (err == ESP_ERR_TIMEOUT) {
            vTaskDelay(pdMS_TO_TICKS(200));
            err = sdmmc_card_init(&host, &raw);
        }
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "usb take: %s", esp_err_to_name(err));
        return err;   // 卡已卸载，调用方重启恢复 / The card is unmounted; the caller restarts to recover
    }
    *out = &raw;
    ESP_LOGI(TAG, "card handed to usb");
    return ESP_OK;
}
