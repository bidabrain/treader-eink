/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 系统升级：从 TF 卡的 update 文件夹（或根目录）读固件，写进另一个程序槽，校验通过后重启。
 * 在线升级先由后台任务把 GitHub 上 treader2-latest 的升级包下载到 update 文件夹并校验，再走同一个写入流程；
 * 新固件正常启动后删掉这个升级包。
 * 新固件启动失败时引导程序自动退回旧版本（见 app_main 的 esp_ota_mark_app_valid_cancel_rollback）。
 * 从“关于 Treader”进入，不在菜单里。
 *
 * System upgrade: read firmware from the TF card's update folder (or root), write it to the other app slot,
 * verify and reboot. The online upgrade first has the background task download and verify the treader2-latest
 * package from GitHub into the update folder, then uses the same write flow; the package is deleted once the new
 * firmware boots. If the new app fails to boot, the bootloader rolls back (see app_main). Opened from
 * "About Treader"; not in the menu.
 *
 * Metro 样式：页头写“设置”，点页头返回；当前版本、运行位置、电量是列表项，“在线升级”“TF 卡升级”两段用灰色小
 * 标题；确认是从顶上落下的白条（主要操作黑底在左，“取消”在右），下面的列表压暗。
 * Metro style: the header names "settings" and a tap on it goes back; version, slot and battery are list items, the
 * "online upgrade" and "TF card upgrade" sections carry small gray captions; confirmations are a band dropping from
 * the top (the main action filled on the left, "cancel" on the right) over the dimmed list.
 *
 * 冻结：TF 卡里的文件只在用户确认后写；在线升级在用户点“下载并升级”后下载完自动写，同版本重装要多确认一次
 * （2.0 起没有带内置服务器的本地版本，那一条确认去掉）；只有线上版本号更大才提示升级；电量低于 30% 且没充电时拒绝；只收这台设备芯片的 Read_Pico
 * 镜像（改于 2026-12-20：原来写死 ESP32-S3，Metalio 的 ESP32-S31 包都被拒，在线升级和 TF 卡升级都用不了）；写入在 on_tick 里分块做，本页停留期间不锁屏、不自动睡眠；离开本页就停下下载。
 * Frozen: write a TF card file only after confirmation; the online upgrade writes once its download finishes after
 * the user taps "Download and upgrade", with an extra confirmation for a same-version reinstall (from 2.0 there is no
 * local build with a built-in server, so that confirmation is gone); offer an upgrade only for a higher online version; refuse below 30% battery unless
 * charging; accept only Read_Pico images for this device's chip (changed 2026-12-20: it was hard-wired to ESP32-S3,
 * which rejected every Metalio ESP32-S31 package for both online and TF card upgrades); write in on_tick chunks; no lock or idle sleep while this page is
 * open; leaving the page stops a download.
 */

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "app.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "nvs.h"
#include "sdkconfig.h"
#include "tr_board.h"
#include "treader_net.h"
#include "tr_time.h"
#include "tr_ui.h"
#include "tr_update.h"
#include "ttf_font.h"
#include "ui_kit.h"
#include "ui_menu.h"
#include "tr_i18n.h"

#define TAG "tr_update"
#define FILE_MAX 8
#define NAME_LEN 96
#define CHUNK 4096
#define CHUNKS_PER_TICK 8
#define MERGED_APP_OFFSET 0x10000
#define MIN_BATTERY 30
// 长度随显示大小放大。版本、位置、电量三行矮一些（值在名字右边），给下面两段留地方；放大后 TF 卡文件行收紧一点，
// 多放一行。/ Lengths scale with the display size. The version, slot and battery rows are short (the value right of
// the name) to leave room for the two sections below; at larger sizes TF file rows are a little tighter so one more
// fits.
#define INFO_H TR_S(76)
// 大字时多出“更新内容”一行，就省掉“运行位置”，给 TF 卡文件留一行。/ At large sizes the "What's new" row takes the place of
// "Running from", which keeps a TF card file on screen.
#define INFO_ROWS (s_notes && ui_scale_pct >= 130 ? 2 : 3)
#define ONLINE_Y (TR_HEAD_BOTTOM + INFO_ROWS * INFO_H + TR_S(56))
// 读到更新内容时，在线那一段下面多一行“更新内容 ›”，TF 卡那一段往下让。/ With the changes read, the online section gains a
// "What's new ›" row and the TF card section moves down.
#define NOTES_ROW_Y (ONLINE_Y + TR_S(170))
#define NOTES_ROW_H (s_notes ? TR_S(66) : 0)
#define TF_TITLE_Y (ONLINE_Y + TR_S(180) + NOTES_ROW_H)
#define LIST_TOP (TF_TITLE_Y + TR_S(54))
#define ROW_H (ui_scale_pct == 100 ? 120 : TR_S(108))
#define SHA_KEEP 8   // NVS 里记升级包 ELF 摘要的前几个字节 / Leading ELF digest bytes kept in NVS
#define OTA_NVS_NS "tr_ota"

extern const app_desc_t app_tr_settings;

typedef enum { V_LIST, V_NOTES, V_CONFIRM, V_OTA_CONFIRM, V_WRITING, V_DONE } view_t;
typedef enum { O_IDLE, O_CHECKING, O_LATEST, O_LOCAL_NEWER, O_AVAILABLE, O_DOWNLOADING, O_FAILED } online_t;

typedef struct {
    char path[NAME_LEN + 24];
    char name[NAME_LEN];
    char version[32];
    char date[16];
    char time[16];
    uint8_t elf_sha[SHA_KEEP];
    uint32_t app_offset;
    uint32_t app_size;
    const char* problem;   // 非空就不能用 / Unusable when set
} fw_file_t;

#define ONLINE_BTN ((EpdRect){TR_W - TR_MARGIN - TR_S(250), ONLINE_Y - TR_S(6), TR_S(250), TR_S(72)})

static char* s_notes;           // 最新版的更新内容，PSRAM / The newest version's changes, PSRAM

// 第 i 个文件行是否完整在屏幕里。/ Whether file row i fits on screen.
static bool row_fits(int i) { return LIST_TOP + (i + 1) * ROW_H <= TR_H - 20; }

static view_t s_view;
static fw_file_t* s_files;   // PSRAM
static int s_count;
static fw_file_t* s_fw;      // 要写的那个：列表里的一项或在线下载的 / The one to write: a list entry or the download
static fw_file_t s_online_fw;
static char s_msg[256];      // 韩文提示可超过 96 字节 / Korean messages can exceed 96 bytes
static const esp_partition_t* s_target;

// 写入中的状态。/ In-flight write state.
static FILE* s_fp;
static esp_ota_handle_t s_ota;
static bool s_ota_open;
static uint8_t* s_buf;
static uint32_t s_done;
static int s_drawn_pct = -1;
static int64_t s_done_ms;

// 在线升级的状态。/ Online upgrade state.
static online_t s_on;
static tr_net_ota_info_t s_info;
static bool s_has_info;
static int s_notes_lang, s_notes_page;
static bool s_reinstall;        // 线上与当前版本号相同 / Online and current versions match
static uint32_t s_part;         // 卡上已下载的字节 / Bytes already on the card
static char s_on_msg[256];
static uint32_t s_job;          // 我们发起的后台任务序号 / Sequence of our background job
static bool s_job_dl;           // 那个任务是下载（否则是检查）/ That job downloads (else checks)
static bool s_want_dl;          // 用户最后要做的是下载（失败后“重试”据此）/ The user last asked to download (drives Retry)
static int64_t s_last_try_ms;   // 上次尝试开始的时间 / When a pending start was last tried
static bool s_start_pending;    // 等后台任务停下再开始 / Waiting for the background job to stop
static bool s_pending_dl;
static uint32_t s_dl_done, s_dl_total;
static tr_net_phase_t s_dl_phase;
static int s_dl_drawn = -1;

/* ---- 文件检查 / File checks ---- */

static uint32_t u32le(const uint8_t* p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

// 读 base 处的应用描述；不是 ESP 应用镜像返回 false。/ Read the app description at base; false if not an app image.
static bool read_desc(FILE* f, uint32_t base, fw_file_t* out, uint16_t* chip) {
    uint8_t h[0x80];
    if (fseek(f, (long)base, SEEK_SET) != 0 || fread(h, 1, sizeof(h), f) != sizeof(h)) return false;
    if (h[0] != 0xE9 || u32le(h + 0x20) != 0xABCD5432) return false;
    *chip = (uint16_t)(h[12] | h[13] << 8);
    snprintf(out->version, sizeof(out->version), "%.31s", (const char*)h + 0x30);
    char project[33] = "";
    memcpy(project, h + 0x50, 32);
    project[32] = 0;
    snprintf(out->time, sizeof(out->time), "%.15s", (const char*)h + 0x70);
    // date 在 0x80、ELF 摘要在 0xB0，超出前面读的 0x80 字节，单独再读。
    // date sits at 0x80 and the ELF digest at 0xB0, past the first read.
    uint8_t d[0x38];
    if (fseek(f, (long)base + 0x80, SEEK_SET) == 0 && fread(d, 1, sizeof(d), f) == sizeof(d)) {
        snprintf(out->date, sizeof(out->date), "%.15s", (const char*)d);
        memcpy(out->elf_sha, d + 0x30, SHA_KEEP);
    }
    // 项目名分得清普通版和番茄版（见根目录 CMakeLists.txt），只收和正在跑的一样的。/ The project name tells the regular and
    // Fanqie editions apart (see the root CMakeLists.txt); only the running edition's own is accepted.
    if (!strcmp(project, esp_app_get_description()->project_name)) return true;
#ifdef TREADER_FANQIE
    out->problem = strcmp(project, "Read_Pico") ? T("不是 Treader 固件") : T("这是普通版，番茄版不能用");
#else
    out->problem = strcmp(project, "Read_Pico_Fanqie") ? T("不是 Treader 固件") : T("这是番茄版，普通版不能用");
#endif
    return true;
}

static void inspect(fw_file_t* fw) {
    struct stat st;
    FILE* f = fopen(fw->path, "rb");
    if (!f || stat(fw->path, &st) != 0) {
        fw->problem = T("读不了这个文件");
        if (f) fclose(f);
        return;
    }
    uint16_t chip = 0;
    if (read_desc(f, 0, fw, &chip)) {
        fw->app_offset = 0;
    } else if ((uint32_t)st.st_size > MERGED_APP_OFFSET && read_desc(f, MERGED_APP_OFFSET, fw, &chip)) {
        // 合并镜像：只取 0x10000 之后的主程序。/ Merged image: take only the app after 0x10000.
        fw->app_offset = MERGED_APP_OFFSET;
    } else {
        fw->problem = T("不是 ESP32 固件");
        fclose(f);
        return;
    }
    fclose(f);
    fw->app_size = (uint32_t)st.st_size - fw->app_offset;
    // 芯片号按编译的板子取（小纸 Pico 是 ESP32-S3，Metalio 是 ESP32-S31）。/ The chip id comes from the board being
    // built (ESP32-S3 on Read Pico, ESP32-S31 on Metalio).
    if (chip != CONFIG_IDF_FIRMWARE_CHIP_ID) fw->problem = T("不是这台设备的固件");
    else if (s_target && fw->app_size > s_target->size) fw->problem = T("固件比程序槽还大");
}

static void scan_dir(const char* dir) {
    DIR* d = opendir(dir);
    if (!d) return;
    struct dirent* e;
    while ((e = readdir(d)) && s_count < FILE_MAX) {
        const char* dot = strrchr(e->d_name, '.');
        if (e->d_name[0] == '.' || !dot || strcasecmp(dot, ".bin") || strlen(e->d_name) >= NAME_LEN) continue;
        fw_file_t* fw = &s_files[s_count];
        memset(fw, 0, sizeof(*fw));
        snprintf(fw->name, sizeof(fw->name), "%s", e->d_name);
        snprintf(fw->path, sizeof(fw->path), "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(fw->path, &st) != 0 || !S_ISREG(st.st_mode)) continue;
        inspect(fw);
        s_count++;
    }
    closedir(d);
}

static void scan(void) {
    s_count = 0;
    if (!s_files) return;
    scan_dir(TR_NET_OTA_DIR);
    scan_dir("/sdcard");
}

// 电量够不够：低于 30% 必须在充电。/ Enough battery: below 30% it must be charging.
static bool battery_ok(int* pct) {
    *pct = -1;
    bool charging = false;
    if (!tr_board_battery(pct, &charging)) {
        *pct = -1;
        return true;
    }
    return *pct >= MIN_BATTERY || charging;
}

static bool card_mounted(void) {
    tr_sd_info_t info = {0};
    return tr_board_sd_get_info(&info) == ESP_OK && info.mounted;
}

/* ---- 写入 / Writing ---- */

static void stop_write(void) {
    if (s_ota_open) { esp_ota_abort(s_ota); s_ota_open = false; }
    if (s_fp) { fclose(s_fp); s_fp = NULL; }
    heap_caps_free(s_buf);
    s_buf = NULL;
}

static bool start_write(void) {
    const fw_file_t* fw = s_fw;
    s_buf = heap_caps_malloc(CHUNK, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    s_fp = fopen(fw->path, "rb");
    if (!s_buf || !s_fp || fseek(s_fp, (long)fw->app_offset, SEEK_SET) != 0) {
        snprintf(s_msg, sizeof(s_msg), T("打不开固件文件"));
        stop_write();
        return false;
    }
    // 边写边擦，不在一个 tick 里卡住几十秒。/ Erase as we write so no single tick blocks for seconds.
    esp_err_t err = esp_ota_begin(s_target, OTA_WITH_SEQUENTIAL_WRITES, &s_ota);
    if (err != ESP_OK) {
        snprintf(s_msg, sizeof(s_msg), T("无法开始写入（%s）"), esp_err_to_name(err));
        stop_write();
        return false;
    }
    s_ota_open = true;
    s_done = 0;
    s_drawn_pct = -1;
    ESP_LOGI(TAG, "write %s (%lu bytes) to %s", fw->path, (unsigned long)fw->app_size, s_target->label);
    return true;
}

// 在线下载的升级包写好后记下名字和 ELF 摘要，下次开机确认新固件起来了再删。
// After writing a downloaded package, note its name and ELF digest; the next boot deletes it once the new app is up.
static void remember_package(const fw_file_t* fw) {
    nvs_handle_t h;
    if (nvs_open(OTA_NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    if (nvs_set_str(h, "pkg", fw->name) == ESP_OK && nvs_set_blob(h, "sha", fw->elf_sha, SHA_KEEP) == ESP_OK)
        nvs_commit(h);
    nvs_close(h);
}

// 写一批；返回 1 写完，0 继续，-1 出错。/ Write one batch; 1 done, 0 more, -1 error.
static int write_some(void) {
    const fw_file_t* fw = s_fw;
    for (int i = 0; i < CHUNKS_PER_TICK && s_done < fw->app_size; i++) {
        size_t want = fw->app_size - s_done < CHUNK ? fw->app_size - s_done : CHUNK;
        if (fread(s_buf, 1, want, s_fp) != want) { snprintf(s_msg, sizeof(s_msg), T("读固件文件出错，检查 TF 卡")); return -1; }
        esp_err_t err = esp_ota_write(s_ota, s_buf, want);
        if (err != ESP_OK) { snprintf(s_msg, sizeof(s_msg), T("写入失败（%s）"), esp_err_to_name(err)); return -1; }
        s_done += want;
    }
    if (s_done < fw->app_size) return 0;
    esp_err_t err = esp_ota_end(s_ota);
    s_ota_open = false;
    if (err != ESP_OK) {
        snprintf(s_msg, sizeof(s_msg), err == ESP_ERR_OTA_VALIDATE_FAILED ? T("固件校验失败，文件可能损坏")
                                                                         : T("写入收尾失败（%s）"), esp_err_to_name(err));
        return -1;
    }
    if (fw == &s_online_fw) remember_package(fw);
    err = esp_ota_set_boot_partition(s_target);
    if (err != ESP_OK) { snprintf(s_msg, sizeof(s_msg), T("无法切换启动分区（%s）"), esp_err_to_name(err)); return -1; }
    return 1;
}

/* ---- 在线升级 / Online upgrade ---- */

// 比较 a.b.c 形式的版本号，后缀不计。/ Compare a.b.c versions, ignoring any suffix.
static int ver_cmp(const char* a, const char* b) {
    for (int i = 0; i < 4; i++) {
        unsigned long x = 0, y = 0;
        while (isdigit((unsigned char)*a) && x < 100000000UL) x = x * 10 + (unsigned long)(*a++ - '0');
        while (isdigit((unsigned char)*b) && y < 100000000UL) y = y * 10 + (unsigned long)(*b++ - '0');
        if (x != y) return x < y ? -1 : 1;
        if (*a == '.') a++;
        if (*b == '.') b++;
    }
    return 0;
}

static void part_path(char* out, size_t cap) { snprintf(out, cap, "%s/%s.part", TR_NET_OTA_DIR, s_info.name); }

static void refresh_part(void) {
    s_part = 0;
    if (!s_has_info) return;
    char path[sizeof(TR_NET_OTA_DIR) + sizeof(s_info.name) + 8];
    part_path(path, sizeof(path));
    struct stat st;
    if (stat(path, &st) == 0 && st.st_size > 0 && (uint64_t)st.st_size <= s_info.size) s_part = (uint32_t)st.st_size;
}

// 删掉其他版本没下完的 .part：线上已经换了版本，续不上了。/ Delete unfinished .part files of other versions.
static void drop_stale_parts(void) {
    DIR* d = opendir(TR_NET_OTA_DIR);
    if (!d) return;
    char keep[sizeof(s_info.name) + 8];
    snprintf(keep, sizeof(keep), "%s.part", s_info.name);
    struct dirent* e;
    while ((e = readdir(d))) {
        const size_t len = strlen(e->d_name);
        static const char part[] = TR_NET_OTA_SUFFIX ".part";
        const size_t plen = sizeof(part) - 1;
        static const char pre[] = TR_NET_OTA_PREFIX;
        const size_t pn = sizeof(pre) - 1;
        if (len <= pn + plen || strncmp(e->d_name, pre, pn) || strcmp(e->d_name + len - plen, part) ||
            !strcmp(e->d_name, keep)) continue;
        char path[sizeof(TR_NET_OTA_DIR) + 280];
        snprintf(path, sizeof(path), "%s/%s", TR_NET_OTA_DIR, e->d_name);
        ESP_LOGI(TAG, "drop stale %s", path);
        remove(path);
    }
    closedir(d);
}

static void evaluate_check(void) {
    s_has_info = true;
    const int c = ver_cmp(s_info.version, esp_app_get_description()->version);
    s_reinstall = c == 0;
    s_on = c > 0 ? O_AVAILABLE : c == 0 ? O_LATEST : O_LOCAL_NEWER;
    s_on_msg[0] = 0;
    if (card_mounted()) {
        drop_stale_parts();
        refresh_part();
    }
}

static void fail_online(const char* msg) {
    s_on = O_FAILED;
    snprintf(s_on_msg, sizeof(s_on_msg), "%s", msg);
}

// 开始检查或下载；后台别的联网任务（校时）不打断。返回状态是否变了。
// Start a check or download; another background network job (time sync) is not interrupted. Returns whether state
// changed.
static bool try_start(void) {
    // 我们自己刚暂停的任务还没停下：等它，不算“后台忙”。/ Our own paused job is still stopping: wait, not "busy".
    if (tr_net_busy() && tr_net_seq() == s_job) return false;
    if (tr_net_busy()) {
        s_start_pending = false;
        fail_online(T("后台正在联网，等它结束再试"));
        return true;
    }
    const esp_err_t err = s_pending_dl ? tr_net_start_ota_download(&s_info) : tr_net_start_ota_check();
    if (err == ESP_ERR_INVALID_STATE) return false;   // 刚好又有任务，下个 tick 再试 / Raced; retry next tick
    s_start_pending = false;
    if (err != ESP_OK) { fail_online(T("无法开始，内存不足")); return true; }
    s_job = tr_net_seq();
    s_job_dl = s_pending_dl;
    s_on = s_pending_dl ? O_DOWNLOADING : O_CHECKING;
    s_dl_done = s_part;
    s_dl_total = s_info.size;
    s_dl_phase = TR_NET_CONNECTING;
    s_dl_drawn = -1;
    return true;
}

static void begin_job(bool download) {
    s_want_dl = download;
    s_pending_dl = download;
    s_start_pending = true;
    s_on = download ? O_DOWNLOADING : O_CHECKING;
    s_dl_phase = TR_NET_CONNECTING;
    try_start();
}

// 下载前的检查；不通过就把原因写进状态。/ Pre-download checks; on failure the reason goes into the state.
static bool can_download(void) {
    int pct;
    if (!s_target) { fail_online(T("当前分区表不支持升级，请先用网页刷机做一次“完整安装”")); return false; }
    if (s_info.size > s_target->size) { fail_online(T("固件超过分区大小，需要用网页刷机做“完整安装”")); return false; }
    if (!card_mounted()) { fail_online(T("没有 TF 卡：在线升级要先把升级包下载到卡上")); return false; }
    if (!battery_ok(&pct)) { fail_online(T("电量低于 30%，请先充电")); return false; }
    return true;
}

static void start_download_or_confirm(void) {
    s_want_dl = true;
    if (!can_download()) return;
    // 同版本重装先确认一次。/ Confirm a reinstall first.
    if (s_reinstall) { s_view = V_OTA_CONFIRM; return; }
    begin_job(true);
}

// 下载完成：检查文件，走 TF 卡升级的写入流程。/ Download done: inspect the file and use the TF write flow.
static void flash_download(void) {
    fw_file_t* fw = &s_online_fw;
    memset(fw, 0, sizeof(*fw));
    snprintf(fw->name, sizeof(fw->name), "%s", s_info.name);
    snprintf(fw->path, sizeof(fw->path), "%s/%s", TR_NET_OTA_DIR, s_info.name);
    inspect(fw);
    int pct;
    if (fw->problem) { fail_online(fw->problem); return; }
    if (fw->app_offset || strcmp(fw->version, s_info.version)) { fail_online(T("下载的固件和线上版本对不上")); return; }
    if (!battery_ok(&pct)) { fail_online(T("已下载好，但电量低于 30%，充电后再点升级")); return; }
    s_fw = fw;
    s_msg[0] = 0;
    if (!start_write()) { fail_online(s_msg); return; }
    s_view = V_WRITING;
}

// 后台任务结束后收结果。/ Collect the result once the background job ends.
static void finish_job(const tr_net_status_t* st) {
    if (!s_job_dl) {
        if (st->phase == TR_NET_DONE && tr_net_ota_info(&s_info)) {
            heap_caps_free(s_notes);
            s_notes = tr_net_ota_take_notes();
            s_notes_lang = tr_lang();
            if (s_view == V_NOTES) s_view = V_LIST;   // 正在看的旧内容已换掉 / The text on screen was replaced
            evaluate_check();
        }
        else fail_online(st->message[0] ? st->message : T("检查失败"));
        return;
    }
    if (card_mounted()) refresh_part();
    if (st->phase == TR_NET_DONE) { s_part = 0; flash_download(); return; }
    if (st->error == ESP_ERR_INVALID_STATE) {
        // 暂停：回到可续传状态，提示已下载多少。/ Paused: back to resumable, noting what is on the card.
        s_on = s_reinstall ? O_LATEST : O_AVAILABLE;
        snprintf(s_on_msg, sizeof(s_on_msg), "%s", st->message);
        return;
    }
    fail_online(st->message[0] ? st->message : T("下载失败"));
}

// 离开页面或丢卡时停下我们的任务。/ Stop our job when leaving the page or losing the card.
static void stop_online(void) {
    s_start_pending = false;
    if ((s_on == O_CHECKING || s_on == O_DOWNLOADING) && tr_net_busy() && tr_net_seq() == s_job)
        tr_net_cancel();
    if (s_on == O_CHECKING) s_on = s_has_info ? O_FAILED : O_IDLE;
    if (s_on == O_DOWNLOADING) {
        // 卡上已经有的字节，暂停后照样显示“继续下载”。/ Bytes already on the card still show as resumable.
        if (s_dl_phase != TR_NET_CONNECTING && s_dl_done > s_part && s_dl_done < s_info.size) s_part = s_dl_done;
        s_on = s_reinstall ? O_LATEST : O_AVAILABLE;
    }
}

void tr_update_boot_cleanup(void) {
    nvs_handle_t h;
    if (nvs_open(OTA_NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    char name[NAME_LEN];
    size_t name_len = sizeof(name);
    uint8_t sha[SHA_KEEP];
    size_t sha_len = sizeof(sha);
    if (nvs_get_str(h, "pkg", name, &name_len) == ESP_OK) {
        const bool have_sha = nvs_get_blob(h, "sha", sha, &sha_len) == ESP_OK && sha_len == SHA_KEEP;
        const bool booted = have_sha && !memcmp(esp_app_get_description()->app_elf_sha256, sha, SHA_KEEP);
        // 只删在线升级自己起的名字，不碰别的文件。/ Delete only names the online upgrade made, nothing else.
        bool done = true;
        if (booted && !strchr(name, '/') && !strncmp(name, TR_NET_OTA_PREFIX, sizeof(TR_NET_OTA_PREFIX) - 1)) {
            char path[sizeof(TR_NET_OTA_DIR) + NAME_LEN + 2];
            snprintf(path, sizeof(path), "%s/%s", TR_NET_OTA_DIR, name);
            struct stat st;
            if (stat(path, &st) == 0) {
                ESP_LOGI(TAG, "new firmware is up; removing %s", path);
                remove(path);
            } else {
                // 这张卡上没有，可能换了卡：记录留着，下次开机见到原来的卡再删。
                // Not on this card, maybe a swap: keep the record and delete on a later boot with the original card.
                done = false;
            }
        } else if (!booted) {
            ESP_LOGW(TAG, "running app is not the downloaded one (rolled back?); keeping %s", name);
        }
        if (done) {
            nvs_erase_key(h, "pkg");
            nvs_erase_key(h, "sha");
            nvs_commit(h);
        }
    }
    nvs_close(h);
}

/* ---- 绘制 / Drawing ---- */

// K 版设备信息：同一块浅灰底上，名字靠左、值靠右；值放不下先缩字再截。/ K-style device details: on one light gray
// area, the name on the left and the value on the right; a long value shrinks before it is cut.
static void info_row(uint8_t* fb, int y, const char* label, const char* value) {
    const int px = TR_S(30), name_w = ttf_text_width_px(px, label);
    tr_text_on(fb, TR_MARGIN, y + (INFO_H - px) / 2 - TR_S(4), px, label, EPD_DRAW_ALIGN_LEFT, true, UI_GRAY_BLACK,
               TR_GRAY_SURFACE);
    char v[128];
    snprintf(v, sizeof(v), "%s", value);
    const int vpx = tr_fit_shrink(v, TR_S(26), TR_W - 2 * TR_MARGIN - name_w - TR_S(24));
    tr_text_on(fb, TR_W - TR_MARGIN, y + (INFO_H - vpx) / 2 - TR_S(2), vpx, v, EPD_DRAW_ALIGN_RIGHT, false,
               UI_GRAY_BLACK, TR_GRAY_SURFACE);
}

// 写入中和完成后回不去，页头不写上一层。/ No way back while writing or after it, so the header names no level above.
static void draw_header(uint8_t* fb, bool back) {
    tr_status_bar(fb);
    tr_header(fb, back ? T("设置") : NULL, T("系统升级"));
}

// K 版段落小标题：粗体黑字。/ K-style section caption: bold black text.
static void caption(uint8_t* fb, int y, const char* text) {
    tr_text(fb, TR_MARGIN, y, TR_S(26), text, EPD_DRAW_ALIGN_LEFT, true);
}

static const char* online_button(void) {
    switch (s_on) {
    case O_CHECKING: return NULL;
    case O_DOWNLOADING: return T("暂停");
    case O_LATEST: return T("重新安装");
    case O_AVAILABLE: return s_part ? T("继续下载") : T("下载并升级");
    case O_FAILED: return s_has_info && s_want_dl ? T("重试") : T("检查更新");
    default: return T("检查更新");
    }
}

static void draw_online(uint8_t* fb) {
    caption(fb, ONLINE_Y + TR_S(16), T("在线升级"));
    const char* button = online_button();
    if (button) tr_pill(fb, ONLINE_BTN, button, s_on == O_AVAILABLE, TR_S(28));
    char line[256];
    const char* note = NULL;
    switch (s_on) {
    case O_IDLE: snprintf(line, sizeof(line), T("从 GitHub 下载最新版本，先存到 TF 卡，校验后再写入")); break;
    case O_CHECKING: snprintf(line, sizeof(line), s_dl_phase == TR_NET_CONNECTING ? T("连接 Wi-Fi…") : T("正在检查线上版本…")); break;
    case O_LATEST:
        snprintf(line, sizeof(line), T("已是最新（线上 %s）"), s_info.version);
        note = s_on_msg[0] ? s_on_msg : T("“重新安装”会装上 GitHub 上这个版本号的最新构建");
        break;
    case O_LOCAL_NEWER: snprintf(line, sizeof(line), T("当前版本比线上新（线上 %s）"), s_info.version); break;
    case O_AVAILABLE:
        if (s_part) snprintf(line, sizeof(line), T("发现 %s · %.1f MB · 已下载 %.1f MB"), s_info.version,
                             s_info.size / 1048576.0, s_part / 1048576.0);
        else snprintf(line, sizeof(line), T("发现 %s · %.1f MB"), s_info.version, s_info.size / 1048576.0);
        note = s_on_msg[0] ? s_on_msg : T("先下载到 TF 卡 update 文件夹，校验通过后自动写入并重启");
        break;
    case O_DOWNLOADING: {
        if (s_dl_phase == TR_NET_CONNECTING) { snprintf(line, sizeof(line), T("连接 Wi-Fi…")); break; }
        const int pct = s_dl_total ? (int)((uint64_t)s_dl_done * 100 / s_dl_total) : 0;
        snprintf(line, sizeof(line), T("下载中 %d%% · %.1f / %.1f MB"), pct, s_dl_done / 1048576.0, s_dl_total / 1048576.0);
        tr_progress(fb, TR_MARGIN, ONLINE_Y + TR_S(104), TR_W - 2 * TR_MARGIN, pct);
        break;
    }
    case O_FAILED: snprintf(line, sizeof(line), "%s", s_on_msg); break;
    }
    const int line_px = tr_fit_shrink(line, TR_S(26), TR_W - 2 * TR_MARGIN);
    tr_text(fb, TR_MARGIN, ONLINE_Y + TR_S(62) + (TR_S(26) - line_px) / 2, line_px, line, EPD_DRAW_ALIGN_LEFT, false);
    // 说明放大后一行放不下就折成两行（下载和检查时没有说明，局部刷新不碰第二行）。/ Scaled up, a note that does
    // not fit folds into two lines (there is no note while downloading or checking, so area updates miss nothing).
    if (note) tr_wrap(fb, TR_MARGIN, ONLINE_Y + TR_S(106), TR_W - 2 * TR_MARGIN, TR_S(24), TR_S(30), note, 2);
}

// 更新内容页：一条接一条，放不下就分页。/ The changes, one entry after another, paged when they do not fit.
#define NOTES_PX TR_S(28)
#define NOTES_LH TR_S(44)
#define NOTES_TOP (TR_HEAD_BOTTOM + TR_S(10))
#define NOTES_PAGER_Y (TR_H - TR_S(90))
// 画第 page 页（fb 为 NULL 时只数），返回总页数。/ Draw a page (only count with a NULL fb); returns the page total.
static int draw_notes_page(uint8_t* fb, int page) {
    const int lines = (NOTES_PAGER_Y - TR_S(20) - NOTES_TOP) / NOTES_LH;
    int n = 0;
    for (const char* p = s_notes; p && *p; ++n) {
        while (*p == '\n') ++p;   // 页首不留空行 / No blank lines at a page top
        if (!*p) break;
        p = tr_wrap_page(n == page ? fb : NULL, TR_MARGIN, NOTES_TOP, TR_W - 2 * TR_MARGIN, NOTES_PX, NOTES_LH, p, lines);
    }
    return n;
}
static void draw_notes(uint8_t* fb) {
    char title[64];
    tr_status_bar(fb);
    snprintf(title, sizeof(title), T("%s 更新内容"), s_info.version);
    tr_header(fb, T("系统升级"), title);
    const int pages = draw_notes_page(fb, s_notes_page);
    if (pages > 1) tr_pager(fb, NOTES_PAGER_Y, s_notes_page, pages);
}
static app_redraw_t turn_notes(int dir) {
    const int next = s_notes_page + dir;
    if (next < 0 || next >= draw_notes_page(NULL, -1)) return APP_REDRAW_NONE;
    s_notes_page = next;
    return APP_REDRAW_PAGE;
}

static void draw_list(uint8_t* fb) {
    draw_header(fb, true);
    const esp_app_desc_t* app = esp_app_get_description();
    const esp_partition_t* running = esp_ota_get_running_partition();
    char line[96];
    snprintf(line, sizeof(line), T("%s（%s %s）"), app->version, app->date, app->time);
    tr_surface(fb, (EpdRect){TR_MARGIN - TR_S(16), TR_HEAD_BOTTOM - TR_S(6), TR_W - 2 * TR_MARGIN + 2 * TR_S(16),
                             INFO_ROWS * INFO_H + TR_S(8)});
    info_row(fb, TR_HEAD_BOTTOM, T("当前版本"), line);
    if (INFO_ROWS == 3) info_row(fb, TR_HEAD_BOTTOM + INFO_H, T("运行位置"), running ? running->label : "—");
    int pct;
    bool ok = battery_ok(&pct);
    if (pct >= 0) snprintf(line, sizeof(line), "%d%%%s", pct, ok ? "" : T(" · 低于 30%，请先充电"));
    else snprintf(line, sizeof(line), T("未知"));
    info_row(fb, TR_HEAD_BOTTOM + (INFO_ROWS - 1) * INFO_H, T("电量"), line);
    if (s_msg[0]) tr_text(fb, TR_MARGIN, TR_HEAD_BOTTOM + INFO_ROWS * INFO_H + TR_S(14), TR_S(28), s_msg, EPD_DRAW_ALIGN_LEFT, true);
    draw_online(fb);
    if (s_notes) {
        tr_text(fb, TR_MARGIN, NOTES_ROW_Y + TR_S(14), TR_S(28), T("这一版更新了什么"), EPD_DRAW_ALIGN_LEFT, true);
        tr_text(fb, TR_W - TR_MARGIN, NOTES_ROW_Y + TR_S(14), TR_S(28), "›", EPD_DRAW_ALIGN_RIGHT, true);
    }
    // 浅色细线隔开在线和本地两块。/ A light hairline between the online and local blocks.
    tr_hline(fb, TF_TITLE_Y - TR_S(14), TR_MARGIN, TR_W - 2 * TR_MARGIN, true);
    caption(fb, TF_TITLE_Y, T("TF 卡升级"));
    if (!s_target) {
        tr_wrap(fb, TR_MARGIN, LIST_TOP, TR_W - 2 * TR_MARGIN, TR_S(30), TR_S(46),
                T("当前分区表不支持 TF 卡升级。请先用电脑或网页刷机做一次“完整安装”。"), 3);
        return;
    }
    if (!s_count) {
        tr_wrap(fb, TR_MARGIN, LIST_TOP, TR_W - 2 * TR_MARGIN, TR_S(30), TR_S(46),
                T("把编译出的 Read_Pico.bin（或 treader-full.bin）放进 TF 卡的 update 文件夹，再回到这里。"), 4);
        return;
    }
    for (int i = 0; i < s_count; i++) {
        const fw_file_t* fw = &s_files[i];
        const int y = LIST_TOP + i * ROW_H;
        if (!row_fits(i)) break;
        tr_item_rules(fb, y, ROW_H, 1);
        // 不能用的文件名字变灰，原因写在下面。/ An unusable file has a gray name with the reason below.
        if (fw->problem) snprintf(line, sizeof(line), "%s", fw->problem);
        else snprintf(line, sizeof(line), T("版本 %s · %s · %.1f MB%s"), fw->version, fw->date, fw->app_size / 1048576.0,
                      strcmp(fw->version, app->version) ? "" : T(" · 与当前相同"));
        tr_item(fb, y, ROW_H, fw->name, line, TR_W - TR_MARGIN, false, fw->problem != NULL);
    }
}

/* ---- 确认条 / Confirmation band ---- */

// 从顶上落下的确认条：问一句，两段说明，下面主要操作（黑底，在左）和“取消”；列表压暗。fb 为 NULL 时只量，
// 返回按钮的上沿，band_h 写整条的高度。
// The confirmation band dropping from the top: one question, two paragraphs, then the main action (filled, left) and
// "cancel"; the list below is dimmed. A NULL fb only measures; returns the buttons' top and writes the band height.
#define ASK_W (TR_W - 2 * TR_MARGIN)
#define ASK_PX TR_S(28)
#define ASK_LH TR_S(42)

static const char* write_note(void) {
    return T("写入约 1 分钟，期间不要拔 TF 卡。完成后自动重启。设置、阅读进度和 TF 卡上的书都会保留。"
             "新固件启动失败时会自动退回当前版本。");
}

static int ask_band(uint8_t* fb, int* band_h) {
    const bool online = s_view == V_OTA_CONFIRM;
    char title[160], first[400], second[600];
    if (online) {
        if (s_reinstall) snprintf(title, sizeof(title), T("重新安装 %s？"), s_info.version);
        else snprintf(title, sizeof(title), T("升级到 %s？"), s_info.version);
        snprintf(first, sizeof(first), "%s", s_reinstall ? T("会装上 GitHub 上这个版本号的最新构建，替换当前固件。") : "");
        snprintf(second, sizeof(second),
                 T("先下载 %.1f MB 到 TF 卡 update 文件夹，校验通过后自动写入并重启。网络断了可以接着下。"),
                 s_info.size / 1048576.0);
    } else {
        snprintf(title, sizeof(title), T("升级到 %s？"), s_fw->version);
        snprintf(first, sizeof(first), T("文件：%s（%s %s）"), s_fw->name, s_fw->date, s_fw->time);
        snprintf(second, sizeof(second), "%s", write_note());
    }
    const int n1 = first[0] ? tr_wrap(NULL, TR_MARGIN, 0, ASK_W, ASK_PX, ASK_LH, first, 3) : 0;
    const int n2 = tr_wrap(NULL, TR_MARGIN, 0, ASK_W, ASK_PX, ASK_LH, second, 6);
    const int top = TR_S(96);
    const int y1 = top + TR_S(80), y2 = y1 + (n1 ? n1 * ASK_LH + TR_S(14) : 0);
    const int btn_y = y2 + n2 * ASK_LH + TR_S(30);
    const int h = btn_y + TR_BUTTON_H + TR_S(40);
    if (band_h) *band_h = h;
    if (!fb) return btn_y;
    for (int y = h; y < TR_H; y += 2)
        for (int x = (y / 2) % 2; x < TR_W; x += 2) epd_draw_pixel(x, y, 0x80, fb);
    tr_band(fb, h);
    // 问句按粗体量（加粗的补上的韩文更宽），放不下就缩小。/ The question is measured in bold (the fallback Hangul
    // widens in bold) and shrinks when it does not fit.
    const int old = ttf_get_weight();
    ttf_set_weight(800);
    const int tpx = tr_fit_shrink(title, TR_S(44), ASK_W);
    ttf_set_weight(old);
    tr_text(fb, TR_MARGIN, top + (TR_S(44) - tpx) / 2, tpx, title, EPD_DRAW_ALIGN_LEFT, true);
    if (n1) tr_wrap(fb, TR_MARGIN, y1, ASK_W, ASK_PX, ASK_LH, first, 3);
    tr_wrap(fb, TR_MARGIN, y2, ASK_W, ASK_PX, ASK_LH, second, 6);
    const char* labels[2] = {online ? T("开始") : T("开始升级"), T("取消")};
    const bool filled[2] = {true, false};
    tr_buttons(fb, btn_y, labels, filled, 2);
    return btn_y;
}

static void draw_writing(uint8_t* fb) {
    draw_header(fb, false);
    const fw_file_t* fw = s_fw;
    const int pct = fw->app_size ? (int)((uint64_t)s_done * 100 / fw->app_size) : 0;
    char line[64];
    snprintf(line, sizeof(line), T("正在写入 %s"), fw->version);
    tr_text(fb, TR_MARGIN, TR_S(420), TR_S(40), line, EPD_DRAW_ALIGN_LEFT, true);
    tr_progress(fb, TR_MARGIN, TR_S(520), TR_W - 2 * TR_MARGIN, pct);
    snprintf(line, sizeof(line), "%d%% · %.1f / %.1f MB", pct, s_done / 1048576.0, fw->app_size / 1048576.0);
    tr_text(fb, TR_MARGIN, TR_S(560), TR_S(30), line, EPD_DRAW_ALIGN_LEFT, false);
    tr_text(fb, TR_MARGIN, TR_S(640), TR_S(30), T("不要拔 TF 卡，也不要关机。"), EPD_DRAW_ALIGN_LEFT, false);
}

static void draw_done(uint8_t* fb) {
    draw_header(fb, false);
    tr_text(fb, TR_MARGIN, TR_S(520), TR_S(40), T("升级完成，正在重启…"), EPD_DRAW_ALIGN_LEFT, true);
}

static void render(app_ctx_t* ctx, uint8_t* fb) {
    (void)ctx;
    ui_clear_page(fb);
    switch (s_view) {
    case V_LIST: draw_list(fb); break;
    case V_NOTES: draw_notes(fb); break;
    case V_CONFIRM:
    case V_OTA_CONFIRM:
        draw_list(fb);
        ask_band(fb, NULL);
        break;
    case V_WRITING: draw_writing(fb); break;
    case V_DONE: draw_done(fb); break;
    }
}

/* ---- 事件 / Events ---- */

static app_redraw_t touch_online(void) {
    switch (s_on) {
    case O_CHECKING: return APP_REDRAW_NONE;
    case O_DOWNLOADING:
        stop_online();
        return APP_REDRAW_PAGE;
    case O_AVAILABLE:
    case O_LATEST:
        start_download_or_confirm();
        return APP_REDRAW_PAGE;
    case O_FAILED:
        if (s_has_info && s_want_dl) start_download_or_confirm();
        else begin_job(false);
        return APP_REDRAW_PAGE;
    default:
        begin_job(false);
        return APP_REDRAW_PAGE;
    }
}

static app_redraw_t on_touch(app_ctx_t* ctx, const tr_touch_t* touch) {
    const int x = touch->x, y = touch->y;
    if (s_view == V_WRITING || s_view == V_DONE) return APP_REDRAW_NONE;
    if (s_view == V_NOTES) {
        if (tr_header_hit((uint16_t)x, (uint16_t)y)) { s_view = V_LIST; return APP_REDRAW_PAGE; }
        const int dir = tr_pager_hit(NOTES_PAGER_Y, (uint16_t)x, (uint16_t)y);
        return dir ? turn_notes(dir) : APP_REDRAW_NONE;
    }
    if (s_view == V_LIST && tr_header_hit((uint16_t)x, (uint16_t)y)) {
        ctx->request_app = &app_tr_settings;
        return APP_REDRAW_NONE;
    }
    if (s_view == V_CONFIRM || s_view == V_OTA_CONFIRM) {
        // 条下面（压暗的列表）和“取消”都是取消。/ The dimmed list below the band and "cancel" both cancel.
        int band_h;
        const int b = tr_buttons_hit(ask_band(NULL, &band_h), 2, (uint16_t)x, (uint16_t)y);
        if (b < 0 && y < band_h) return APP_REDRAW_NONE;
        const bool online = s_view == V_OTA_CONFIRM;
        s_view = V_LIST;
        if (b != 0) return APP_REDRAW_PAGE;
        if (online) {
            if (can_download()) begin_job(true);
            return APP_REDRAW_PAGE;
        }
        int pct;
        if (!battery_ok(&pct)) { snprintf(s_msg, sizeof(s_msg), T("电量低于 30%%，请先充电")); return APP_REDRAW_PAGE; }
        if (tr_net_busy()) { snprintf(s_msg, sizeof(s_msg), T("后台还在联网，等它结束再升级")); return APP_REDRAW_PAGE; }
        s_msg[0] = 0;
        if (!start_write()) return APP_REDRAW_PAGE;
        s_view = V_WRITING;
        return APP_REDRAW_PAGE;
    }
    // 按钮热区上下各放宽一点。/ Pad the button's hit area a little.
    const EpdRect btn = ONLINE_BTN;
    const EpdRect hit = {btn.x - TR_S(20), btn.y - TR_S(16), btn.width + TR_S(20), btn.height + TR_S(32)};
    if (ui_rect_hit(hit, (uint16_t)x, (uint16_t)y)) return touch_online();
    if (s_notes && y >= NOTES_ROW_Y && y < NOTES_ROW_Y + NOTES_ROW_H) {
        s_notes_page = 0;
        s_view = V_NOTES;
        return APP_REDRAW_PAGE;
    }
    if (!s_target || y < LIST_TOP) return APP_REDRAW_NONE;
    // 在线升级在跑时不碰 TF 卡列表。/ Leave the TF list alone while the online upgrade runs.
    if (s_on == O_CHECKING || s_on == O_DOWNLOADING) return APP_REDRAW_NONE;
    const int i = (y - LIST_TOP) / ROW_H;
    if (i >= s_count || !row_fits(i) || s_files[i].problem) return APP_REDRAW_NONE;
    s_fw = &s_files[i];
    s_msg[0] = 0;
    s_view = V_CONFIRM;
    return APP_REDRAW_PAGE;
}

static app_redraw_t on_key(app_ctx_t* ctx, int key) {
    if (key != UI_KEY_1 || s_view == V_WRITING || s_view == V_DONE) return APP_REDRAW_NONE;
    if (s_view == V_CONFIRM || s_view == V_OTA_CONFIRM || s_view == V_NOTES) { s_view = V_LIST; return APP_REDRAW_PAGE; }
    ctx->request_app = &app_tr_settings;
    return APP_REDRAW_NONE;
}

static app_redraw_t on_page(app_ctx_t* ctx, int dir) {
    (void)ctx;
    return s_view == V_NOTES ? turn_notes(dir) : APP_REDRAW_NONE;
}

static EpdRect area_hint(app_ctx_t* ctx) {
    (void)ctx;
    // 列表里只刷在线升级的状态行和进度条；写入页刷进度条。
    // On the list refresh the online status line and bar; on the write view, its bar.
    if (s_view == V_LIST) return (EpdRect){0, ONLINE_Y + TR_S(56), TR_W, TR_S(84)};
    return (EpdRect){0, TR_S(500), TR_W, TR_S(120)};
}

static app_redraw_t tick_online(app_ctx_t* ctx) {
    if (s_start_pending) {
        // 抢占会阻塞最多 0.3 秒，隔半秒才试一次，别让界面一直卡着。
        // Preempting can block up to 0.3 s; try every half second so the UI stays responsive.
        if (ctx->now_ms - s_last_try_ms < 500) return APP_REDRAW_NONE;
        s_last_try_ms = ctx->now_ms;
        return try_start() ? APP_REDRAW_PAGE : APP_REDRAW_NONE;
    }
    if (s_on != O_CHECKING && s_on != O_DOWNLOADING) return APP_REDRAW_NONE;
    tr_net_status_t st;
    tr_net_get_status(&st);
    const bool ours = tr_net_seq() == s_job;
    if (ours && tr_net_busy()) {
        const bool phase_changed = st.phase != s_dl_phase;
        s_dl_phase = st.phase;
        if (s_on == O_CHECKING) return phase_changed ? APP_REDRAW_PAGE : APP_REDRAW_NONE;
        if (st.total > 0) { s_dl_done = (uint32_t)st.current; s_dl_total = (uint32_t)st.total; }
        const int pct = s_dl_total ? (int)((uint64_t)s_dl_done * 100 / s_dl_total) : 0;
        // 每 2% 局部刷一次。/ Partial refresh every 2%.
        if (!phase_changed && pct / 2 == s_dl_drawn / 2) return APP_REDRAW_NONE;
        s_dl_drawn = pct;
        // 看更新内容时不为进度刷屏。/ Reading the changes, the progress does not refresh the screen.
        if (s_view == V_NOTES) return APP_REDRAW_NONE;
        render(ctx, ctx->fb);
        return phase_changed ? APP_REDRAW_PAGE : APP_REDRAW_AREA;
    }
    if (ours) finish_job(&st);
    else fail_online(T("后台任务被打断，请重试"));
    return APP_REDRAW_PAGE;
}

static app_redraw_t on_tick(app_ctx_t* ctx) {
    if (s_view == V_DONE) {
        // 让“正在重启”先显示出来再重启。/ Let "restarting" reach the screen first.
        if (ctx->now_ms - s_done_ms >= 1500) esp_restart();
        return APP_REDRAW_NONE;
    }
    if (s_view != V_WRITING) {
        tr_time_poll();
        app_redraw_t r = tick_online(ctx);
        // 下载完成后 flash_download 可能已经切到写入页。/ flash_download may have switched to the write view.
        return r;
    }
    const int r = write_some();
    if (r < 0) {
        ESP_LOGW(TAG, "upgrade failed: %s", s_msg);
        stop_write();
        if (s_fw == &s_online_fw) fail_online(s_msg);
        s_view = V_LIST;
        return APP_REDRAW_PAGE;
    }
    if (r > 0) {
        ESP_LOGI(TAG, "upgrade written; restarting into %s", s_target->label);
        stop_write();
        s_view = V_DONE;
        s_done_ms = ctx->now_ms;
        return APP_REDRAW_PAGE;
    }
    // 每 5% 局部刷一次进度条。/ Refresh the progress bar every 5%.
    const int pct = (int)((uint64_t)s_done * 100 / s_fw->app_size);
    if (pct / 5 == s_drawn_pct / 5) return APP_REDRAW_NONE;
    s_drawn_pct = pct;
    render(ctx, ctx->fb);
    return APP_REDRAW_AREA;
}

static void on_enter(app_ctx_t* ctx) {
    (void)ctx;
    if (!s_files) s_files = heap_caps_calloc(FILE_MAX, sizeof(*s_files), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_view = V_LIST;
    s_fw = NULL;
    s_msg[0] = 0;
    s_target = esp_ota_get_next_update_partition(NULL);
    // 上次离开时停下的检查或下载，回来显示可以接着做的状态。/ A job stopped on the last exit shows as resumable.
    if (s_on == O_CHECKING || s_on == O_DOWNLOADING) stop_online();
    if (s_has_info && card_mounted()) refresh_part();
    // 换了界面语言，旧语言的内容不要，下次检查再读。/ After a language change drop the old text; the next check reads it again.
    if (s_notes && s_notes_lang != (int)tr_lang()) { heap_caps_free(s_notes); s_notes = NULL; }
    scan();
}

static void page_on_exit(app_ctx_t* ctx) {
    (void)ctx;
    // 已经写完并切好启动分区：离页（比如按了 KEY3）也要马上重启，不能留到下次关机才悄悄换版本。
    // Written and the boot slot already switched: leaving (e.g. KEY3) must restart now rather than switch versions
    // silently at the next power-off.
    if (s_view == V_DONE) esp_restart();
    stop_write();
    stop_online();
    s_view = V_LIST;
}

static void on_media_lost(app_ctx_t* ctx) {
    (void)ctx;
    if (s_view == V_WRITING) snprintf(s_msg, sizeof(s_msg), T("TF 卡被拔出，升级已取消，当前版本不受影响"));
    if (s_on == O_DOWNLOADING) {
        stop_online();
        snprintf(s_on_msg, sizeof(s_on_msg), T("TF 卡被拔出，下载已停下；插回后可以接着下"));
    }
    stop_write();
    s_view = V_LIST;
    s_count = 0;
    s_part = 0;
}

const app_desc_t app_tr_update = {
    .title = N_("系统升级"),
    .detail = N_("在线或从 TF 卡升级固件"),
    .enter_full = true,
    .tab_nav = true,
    .holds_pmu = true,           // 升级时电源键不锁屏 / The power key does not lock during an upgrade
    .blocks_idle_sleep = true,   // 也不自动睡眠 / Nor does idle sleep
    .render = render,
    .on_enter = on_enter,
    .on_exit = page_on_exit,
    .on_media_lost = on_media_lost,
    .on_touch = on_touch,
    .on_key = on_key,
    .on_page = on_page,
    .on_tick = on_tick,
    .area_hint = area_hint,
};
