/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 存储管理：TF 卡用了多少、各类文件各占多少（一条分段的占用条加图例），进入文件管理，重新挂载，格式化。格式化前有
 * 两步确认，做完建好 Treader 用的文件夹。从设置首页进入，不在菜单里。Metro 样式：页头写“设置”，点页头返回；按钮在
 * 屏幕底部一排；格式化的确认是从顶上落下的白条，下面的页面压暗。
 * 重置：清掉进度、缓存、保存的 Wi-Fi、书源和全部设置，书和自己放的文件都留着；同样两步确认，设了锁屏密码还要输对，
 * 然后登记并重启，由开机时的 tr_reset 来清。
 * 占用统计：已用和可用问文件系统；各类文件用 FatFs 逐个目录加起来（按簇取整），分在每次 on_tick 里做一小段，不挡
 * 触摸；“其他”是已用减去各类。结果记在内存里，卡没换、可用空间没变就不重算。
 *
 * Storage: how much of the TF card is used and by what (a segmented usage bar with a legend), the way into the file
 * manager, remount and format. Formatting needs two confirmations and then creates the folders Treader uses. Opened
 * from the settings home; not in the menu. Metro style: the header names "settings" and a tap on it goes back; the
 * buttons are a row at the screen bottom; the format confirmation is a band dropping from the top over the dimmed page.
 * Reset: clears progress, caches, saved Wi-Fi, sources and every setting while books and the user's own files stay; the
 * same two confirmations plus the lock PIN when one is set, then the request is recorded and tr_reset clears at boot.
 * Usage: used and free come from the filesystem; each kind is summed folder by folder through FatFs (rounded up to
 * clusters), a short slice per on_tick so touches are not held up; "other" is used minus the kinds. The result stays in
 * memory and is not recomputed while the card and its free space are unchanged.
 *
 * 冻结：格式化和重置只在用户两次确认后执行；后台联网任务在跑时拒绝；格式化前先切回内置字体，不留卡上的句柄；统计打开的
 * 目录在重新挂载、格式化、锁屏、拔卡和离页前都要关掉。
 * Frozen: format and reset only after two user confirmations; refuse while a background network job runs; switch to the
 * built-in font first so no card handle stays open; folders opened by the usage scan are closed before remounting,
 * formatting, locking, media loss and leaving the page.
 */

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "app.h"
#include "book_cover.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "ff.h"
#include "pinyin_ime.h"
#include "settings.h"
#include "sleep.h"
#include "tr_board.h"
#include "tr_lock.h"
#include "tr_pin.h"
#include "tr_reset.h"
#include "tr_time.h"
#include "tr_ui.h"
#include "treader_net.h"
#include "ttf_font.h"
#include "ui_kit.h"
#include "ui_menu.h"
#include "tr_i18n.h"

#define TAG "tr_card"
// 底部一排按钮（这一页没有标签栏）。/ The bottom button row (this page has no tab bar).
#define BTN_Y TR_BOTTOM_BUTTON_Y(false)

extern const app_desc_t app_tr_settings;
extern const app_desc_t app_tr_files;

typedef enum { V_INFO, V_ASK, V_WORKING } view_t;
// 底部的按钮；卡没挂上时没有“重置”。/ The bottom buttons; "reset" needs a mounted card.
typedef enum { B_REMOUNT, B_RESET, B_FORMAT } button_t;

static view_t s_view;
static bool s_armed;          // 确认条的主要操作已经点过一次 / The band's main action tapped once already
static bool s_ask_reset;      // 确认的是重置，不是格式化 / The band asks about the reset, not the format
static bool s_remounting;
static char s_msg[96];
static tr_sd_info_t s_info;
static esp_err_t s_info_err;

// Treader 在卡上用到的文件夹。/ Folders Treader uses on the card.
static const char* const DIRS[] = {
    "/sdcard/books", "/sdcard/comics", "/sdcard/fonts", "/sdcard/ime", "/sdcard/wallpapers",
    "/sdcard/update", "/sdcard/dict",
};

static void refresh(void) {
    memset(&s_info, 0, sizeof(s_info));
    s_info_err = tr_board_sd_get_info(&s_info);
}

static bool card_ok(void) {
    return s_info_err == ESP_OK && s_info.mounted;
}

/* ---- 占用统计 / Usage scan ---- */

typedef enum { K_BOOKS, K_COMICS, K_FONTS, K_WALL, K_DATA, K_OTHER, K_COUNT } kind_t;

// 图例的名字、对应的文件夹和占用条上的灰度，从深到浅。/ Legend names, their folders and the bar grays, dark to light.
static const struct { const char* label; const char* dirs; uint8_t gray; } KINDS[K_COUNT] = {
    [K_BOOKS] = {N_("书籍"), "books", 0x00},
    [K_COMICS] = {N_("漫画"), "comics", 0x40},
    [K_FONTS] = {N_("字体和词库"), "fonts, ime, dict", 0x70},
    [K_WALL] = {N_("壁纸"), "wallpapers", 0x90},
    [K_DATA] = {N_("缓存和数据"), ".treader", 0xB0},
    [K_OTHER] = {N_("其他"), "", 0xD0},
};

// 要走的文件夹；不在这里的都归“其他”，不用走。/ Folders to walk; anything else is "other" and needs no walk.
static const struct { const char* dir; kind_t kind; } ROOTS[] = {
    {"/books", K_BOOKS}, {"/comics", K_COMICS}, {"/fonts", K_FONTS}, {"/assets", K_FONTS}, {"/ime", K_FONTS}, {"/dict", K_FONTS},
    {"/wallpapers", K_WALL}, {"/.treader", K_DATA}, {"/treader", K_DATA},
};
#define ROOT_COUNT ((int)(sizeof(ROOTS) / sizeof(ROOTS[0])))
#define SCAN_DEPTH 8
// 每次 on_tick 最多统计这么久。/ Longest slice per on_tick.
#define SCAN_SLICE_US 30000

typedef struct {
    bool running;
    int drive, root, depth;          // depth 是打开着几层目录 / How many folder levels are open
    kind_t kind[SCAN_DEPTH];
    int path_len[SCAN_DEPTH];        // 每层目录路径的长度 / Path length at each level
    FF_DIR dir[SCAN_DEPTH];
    FILINFO info;
    char path[520];
    uint64_t sum[K_COUNT];
} scan_t;
EXT_RAM_BSS_ATTR static scan_t s_scan;

// 上次的结果；total、used 每次都问文件系统，sized 为真时 size 有效。/ The last result: total and used always come from
// the filesystem; size is valid while sized is true.
static struct {
    uint64_t total, free, size[K_COUNT];
    uint64_t scanned_free;           // 统计时的可用空间 / Free space when scanned
    uint32_t gen;                    // 统计时的挂载代数 / Mount generation when scanned
    bool sized;
} s_usage;

static uint64_t used_bytes(void) { return s_usage.total > s_usage.free ? s_usage.total - s_usage.free : 0; }

// 挂载时记下的可用空间不会更新，这里问文件系统。/ The free space noted at mount goes stale; ask the filesystem.
static void usage_refresh(void) {
    uint64_t total = 0, free_bytes = 0;
    if (!card_ok()) { s_usage.total = s_usage.free = 0; return; }
    if (esp_vfs_fat_info("/sdcard", &total, &free_bytes) != ESP_OK || !total) {
        total = s_info.capacity_bytes;
        free_bytes = s_info.free_bytes;
    }
    s_usage.total = total;
    s_usage.free = free_bytes;
}

static bool usage_current(void) {
    return s_usage.sized && s_usage.gen == tr_board_sd_generation() && s_usage.scanned_free == s_usage.free;
}

static void scan_stop(void) {
    while (s_scan.depth > 0) f_closedir(&s_scan.dir[--s_scan.depth]);
    s_scan.running = false;
}

static uint64_t cluster_bytes(const FF_DIR* d) {
#if FF_MAX_SS != FF_MIN_SS
    return (uint64_t)d->obj.fs->csize * d->obj.fs->ssize;
#else
    return (uint64_t)d->obj.fs->csize * FF_MIN_SS;
#endif
}

// 打开 s_scan.path 这个文件夹；打不开就跳过（它占的归进“其他”）。/ Open the folder at s_scan.path; one that fails is
// skipped and its space ends up in "other".
static void scan_push(kind_t kind) {
    if (s_scan.depth >= SCAN_DEPTH || f_opendir(&s_scan.dir[s_scan.depth], s_scan.path) != FR_OK) return;
    s_scan.kind[s_scan.depth] = kind;
    s_scan.path_len[s_scan.depth] = (int)strlen(s_scan.path);
    // 文件夹自己至少占一簇。/ A folder itself takes at least one cluster.
    s_scan.sum[kind] += cluster_bytes(&s_scan.dir[s_scan.depth]);
    s_scan.depth++;
}

static void scan_start(void) {
    scan_stop();
    s_scan.drive = tr_board_sd_fat_drive();
    s_scan.root = 0;
    memset(s_scan.sum, 0, sizeof(s_scan.sum));
    s_usage.gen = tr_board_sd_generation();
    s_scan.running = s_scan.drive >= 0;
}

// 统计一小段；全部做完返回真。/ Scan one slice; true once everything is done.
static bool scan_step(void) {
    const int64_t until = esp_timer_get_time() + SCAN_SLICE_US;
    while (esp_timer_get_time() < until) {
        if (!s_scan.depth) {
            if (s_scan.root == ROOT_COUNT) return true;
            snprintf(s_scan.path, sizeof(s_scan.path), "%d:%s", s_scan.drive, ROOTS[s_scan.root].dir);
            scan_push(ROOTS[s_scan.root++].kind);
            continue;
        }
        const int top = s_scan.depth - 1;
        FF_DIR* d = &s_scan.dir[top];
        if (f_readdir(d, &s_scan.info) != FR_OK || !s_scan.info.fname[0]) {
            f_closedir(d);
            s_scan.depth--;
            continue;
        }
        const kind_t kind = s_scan.kind[top];
        if (!(s_scan.info.fattrib & AM_DIR)) {
            const uint64_t unit = cluster_bytes(d);
            s_scan.sum[kind] += ((uint64_t)s_scan.info.fsize + unit - 1) / unit * unit;
            continue;
        }
        const int len = s_scan.path_len[top];
        const int n = snprintf(s_scan.path + len, sizeof(s_scan.path) - (size_t)len, "/%s", s_scan.info.fname);
        // 点开头的文件夹是设备自己的缓存（比如 comics/.treader 里的漫画封面）。/ Dot folders are the device's own cache
        // (such as the comic covers in comics/.treader).
        if (n < (int)sizeof(s_scan.path) - len) scan_push(s_scan.info.fname[0] == '.' ? K_DATA : kind);
    }
    return false;
}

static void scan_finish(void) {
    scan_stop();
    usage_refresh();
    uint64_t known = 0;
    for (int i = 0; i < K_OTHER; i++) known += s_usage.size[i] = s_scan.sum[i];
    s_usage.size[K_OTHER] = used_bytes() > known ? used_bytes() - known : 0;
    s_usage.scanned_free = s_usage.free;
    s_usage.sized = true;
    ESP_LOGI(TAG, "usage: %llu of %llu KB, other %llu KB", (unsigned long long)(used_bytes() / 1024),
             (unsigned long long)(s_usage.total / 1024), (unsigned long long)(s_usage.size[K_OTHER] / 1024));
}

/* ---- 绘制 / Drawing ---- */

static const char* state_text(void) {
    if (s_info_err == ESP_ERR_NOT_FINISHED) return T("正在检测…");
    if (!s_info.present) return T("没有插卡");
    if (s_info.mounted) return T("正常");
    if (s_info.needs_format) return T("无法读取，可能需要格式化");
    return T("已插入，未挂载");
}

static void format_size(uint64_t bytes, char* out, size_t cap) {
    if (bytes >= 1024ull * 1024 * 1024) snprintf(out, cap, "%.2f GB", bytes / 1073741824.0);
    else if (bytes >= 1024 * 1024) snprintf(out, cap, "%.1f MB", bytes / 1048576.0);
    else snprintf(out, cap, "%u KB", (unsigned)((bytes + 1023) / 1024));
}

typedef struct { int line, bar, bar_h, legend, step, files, files_h, note; } geo_t;

// 从上往下：已用一行、占用条、图例（各类加“可用”）、文件管理、提示。放不下时图例行距收紧，给提示留两行；
// 最大两档再把文件管理收成一行、占用条压矮，省下的高度给图例。
// Top to bottom: the used line, the bar, the legend (the kinds plus "free"), the file manager row and the message. When
// it does not fit, the legend tightens so the message keeps two lines; at the two
// largest sizes the file manager row drops its second line and the bar gets thinner, giving the legend that height.
static geo_t geo(void) {
    geo_t g;
    const bool big = ui_scale_pct >= 130;
    g.line = TR_HEAD_BOTTOM;
    g.bar = g.line + TR_S(big ? 46 : 54);
    g.bar_h = TR_S(big ? 30 : 38);
    g.legend = g.bar + g.bar_h + TR_S(big ? 14 : 24);
    g.files_h = TR_S(big ? 72 : 100);
    const int room = BTN_Y - TR_S(16) - 2 * TR_S(36) - TR_S(12) - g.files_h - TR_S(12) - g.legend;
    g.step = room / (K_COUNT + 1) < TR_S(54) ? room / (K_COUNT + 1) : TR_S(54);
    g.files = g.legend + (K_COUNT + 1) * g.step + TR_S(12);
    g.note = g.files + g.files_h + TR_S(12);
    return g;
}

// 占用条：两头是圆的，从左起按比例一段一段，段间留白缝；很小的一类也画出一小段。没统计完时已用的整段画一种灰。
// The usage bar: round ends, proportional segments from the left with white gaps; a tiny kind still gets a sliver. Until
// the scan is done the used part is one plain gray.
static void draw_bar(uint8_t* fb, EpdRect r) {
    const int gap = 2, sliver = TR_S(6), rad = r.height / 2;
    int x = 0;
    for (int i = 0; i < K_COUNT; i++) {
        const uint64_t bytes = s_usage.sized ? s_usage.size[i] : i ? 0 : used_bytes();
        const uint8_t gray = s_usage.sized ? KINDS[i].gray : 0x90;
        if (!bytes || !s_usage.total) continue;
        int w = (int)((double)bytes / (double)s_usage.total * r.width + 0.5);
        if (w < sliver) w = sliver;
        for (int k = 0; k < w && x < r.width; k++, x++) {
            if (k >= w - gap) continue;
            // 圆头：越靠两端这一列越矮。/ Round ends: columns get shorter toward either end.
            const int edge = x < rad ? rad - x : x >= r.width - rad ? x - (r.width - rad) + 1 : 0;
            const int half = edge ? (int)sqrtf((float)(rad * rad - edge * edge)) : rad;
            if (half > 0) epd_fill_rect((EpdRect){r.x + x, r.y + rad - half, 1, 2 * half}, gray, fb);
        }
    }
    ui_draw_round_rect(fb, r, rad, UI_GRAY_BLACK);
    ui_draw_round_rect(fb, (EpdRect){r.x + 1, r.y + 1, r.width - 2, r.height - 2}, rad - 1, UI_GRAY_BLACK);
}

// 图例一行：同色圆点、名字、文件夹名（放得下才写）、大小。/ A legend row: a dot in the segment's gray, the name, the
// folder names when they fit, and the size.
static void draw_legend(uint8_t* fb, int y, int h, uint8_t gray, const char* label, const char* dirs, const char* size) {
    const int px = TR_S(28), sub = TR_S(24), r = TR_S(9), cy = y + h / 2, tx = TR_MARGIN + TR_S(34);
    epd_fill_circle(TR_MARGIN + r, cy, r, UI_GRAY_BLACK, fb);
    epd_fill_circle(TR_MARGIN + r, cy, r - 2, gray, fb);
    tr_text(fb, tx, cy - px / 2 - TR_S(2), px, label, EPD_DRAW_ALIGN_LEFT, false);
    tr_text(fb, TR_W - TR_MARGIN, cy - px / 2 - TR_S(2), px, size, EPD_DRAW_ALIGN_RIGHT, false);
    const int dx = tx + ttf_text_width_px(px, label) + TR_S(16);
    const int right = TR_W - TR_MARGIN - ttf_text_width_px(px, size) - TR_S(16);
    if (dirs[0] && dx + ttf_text_width_px(sub, dirs) <= right)
        tr_text_dim(fb, dx, cy - sub / 2, sub, dirs, EPD_DRAW_ALIGN_LEFT);
}

static void draw_usage(uint8_t* fb, const geo_t* g) {
    char used[24], total[24], line[96];
    format_size(used_bytes(), used, sizeof(used));
    snprintf(total, sizeof(total), "%.1f GB", s_usage.total / 1073741824.0);
    snprintf(line, sizeof(line), T("已使用 %s / %s"), used, total);
    const int px = TR_S(30), left = TR_MARGIN + ttf_text_width_px(px, T("TF 卡")) + TR_S(24);
    tr_text(fb, TR_MARGIN, g->line, px, T("TF 卡"), EPD_DRAW_ALIGN_LEFT, false);
    const int fit = tr_fit_shrink(line, px, TR_W - TR_MARGIN - left);
    tr_text(fb, TR_W - TR_MARGIN, g->line + (px - fit), fit, line, EPD_DRAW_ALIGN_RIGHT, true);
    draw_bar(fb, (EpdRect){TR_MARGIN, g->bar, TR_W - 2 * TR_MARGIN, g->bar_h});
    char size[24];
    for (int i = 0; i < K_COUNT; i++) {
        if (s_usage.sized) format_size(s_usage.size[i], size, sizeof(size));
        else snprintf(size, sizeof(size), "…");
        draw_legend(fb, g->legend + i * g->step, g->step, KINDS[i].gray, T(KINDS[i].label), KINDS[i].dirs, size);
    }
    format_size(s_usage.free, size, sizeof(size));
    draw_legend(fb, g->legend + K_COUNT * g->step, g->step, UI_GRAY_WHITE, T("可用"), "", size);
    tr_item_rules(fb, g->files - TR_S(6), g->files_h + TR_S(6), 1);
    tr_item(fb, g->files, g->files_h, T("文件管理"),
            ui_scale_pct >= 130 ? NULL : T("改名、删除、新建文件夹"), TR_W - TR_MARGIN - TR_S(30), false, false);
    tr_chevron_small(fb, TR_W - TR_MARGIN - TR_S(6), g->files + g->files_h / 2, TR_S(8), TR_GRAY_SECONDARY);
}

static int info_buttons(button_t ids[3]) {
    int n = 0;
    ids[n++] = B_REMOUNT;
    if (card_ok()) ids[n++] = B_RESET;
    ids[n++] = B_FORMAT;
    return n;
}

static void draw_info(uint8_t* fb) {
    const geo_t g = geo();
    int note = g.note;
    if (card_ok()) {
        draw_usage(fb, &g);
    } else {
        tr_item_rules(fb, TR_HEAD_BOTTOM, TR_ITEM_H, 1);
        tr_item(fb, TR_HEAD_BOTTOM, TR_ITEM_H, T("TF 卡"), state_text(), TR_W - TR_MARGIN, false, false);
        note = TR_HEAD_BOTTOM + TR_ITEM_H + TR_S(16);
        tr_text_dim(fb, TR_MARGIN, note, TR_S(26), T("书、图片和缓存只存在 TF 卡上，不占系统存储。"), EPD_DRAW_ALIGN_LEFT);
        note += TR_S(46);
    }
    const char* msg = s_msg[0] ? s_msg : card_ok() && !s_usage.sized && s_scan.running ? T("正在统计各类文件…") : "";
    if (msg[0]) tr_wrap(fb, TR_MARGIN, note, TR_W - 2 * TR_MARGIN, TR_S(26), TR_S(36), msg, 2);
    if (s_info.present) {
        // 格式化删掉所有东西，不用黑底强调。/ Formatting erases everything, so it is not emphasized in black.
        button_t ids[3];
        const char* labels[3];
        bool filled[3];
        const int n = info_buttons(ids);
        for (int i = 0; i < n; i++) {
            labels[i] = ids[i] == B_REMOUNT ? T("重新挂载") : ids[i] == B_RESET ? T("重置") : T("格式化 TF 卡");
            filled[i] = ids[i] == B_FORMAT && s_info.needs_format;
        }
        tr_buttons(fb, BTN_Y, labels, filled, n);
    }
}

// 格式化和重置共用的确认条：从顶上落下，两段说明，“清空并格式化”或“清除并重启”（黑底，在左）和“取消”；点过一次后按钮下面提醒不能撤销。
// 高度按说明的行数算，提醒那一行总是留着，点第一次时条不变高。
// The band shared by format and reset drops from the top with two paragraphs, "erase and format" or "clear and restart" (filled, left) and "cancel"; after the
// first tap a line under the buttons warns it cannot be undone. Its height follows the paragraphs; the warning line
// is always reserved so the band keeps its size on the first tap.
static const char* ask_text1(void) {
    if (s_ask_reset) return T("会清掉：阅读进度和统计、封面和其他缓存、保存的 Wi-Fi、网上书源、锁屏密码和全部设置，无法恢复。");
    return T("TF 卡上的所有文件都会被删除，无法恢复：书籍和阅读用的文件、字体、拼音词库、壁纸。");
}
static const char* ask_text2(void) {
    if (s_ask_reset) return T("会保留：书、漫画、字体、拼音词库、字典和壁纸图片。清完自动重启，从选语言开始。");
    return T("格式化后会建好 Treader 需要的文件夹。字体和拼音词库要从电脑重新复制到 fonts 和 ime。");
}
#define ASK_W (TR_W - 2 * TR_MARGIN)
#define ASK_PX TR_S(28)
#define ASK_LH TR_S(42)

static void ask_layout(int* p2_y, int* btn_y, int* band_h) {
    const int top = TR_S(96);
    const int n1 = tr_wrap(NULL, TR_MARGIN, 0, ASK_W, ASK_PX, ASK_LH, ask_text1(), 5);
    const int n2 = tr_wrap(NULL, TR_MARGIN, 0, ASK_W, ASK_PX, ASK_LH, ask_text2(), 4);
    *p2_y = top + TR_S(80) + n1 * ASK_LH + TR_S(14);
    *btn_y = *p2_y + n2 * ASK_LH + TR_S(30);
    *band_h = *btn_y + TR_BUTTON_H + TR_S(24) + TR_S(28) + TR_S(40);
}

static void draw_ask(uint8_t* fb) {
    int p2_y, btn_y, band_h;
    ask_layout(&p2_y, &btn_y, &band_h);
    // 下面的页面压暗，只是提示它点不到。/ Dim the page underneath to show it is out of reach.
    for (int y = band_h; y < TR_H; y += 2)
        for (int x = (y / 2) % 2; x < TR_W; x += 2) epd_draw_pixel(x, y, 0x80, fb);
    const int y = tr_band(fb, band_h);
    tr_text(fb, TR_MARGIN, y, TR_S(44), s_ask_reset ? T("恢复成全新状态？") : T("格式化 TF 卡？"), EPD_DRAW_ALIGN_LEFT, true);
    tr_wrap(fb, TR_MARGIN, y + TR_S(80), ASK_W, ASK_PX, ASK_LH, ask_text1(), 5);
    tr_wrap(fb, TR_MARGIN, p2_y, ASK_W, ASK_PX, ASK_LH, ask_text2(), 4);
    const char* labels[2] = {s_armed ? T("再点一次确认") : s_ask_reset ? T("清除并重启") : T("清空并格式化"), T("取消")};
    const bool filled[2] = {true, false};
    tr_buttons(fb, btn_y, labels, filled, 2);
    if (s_armed)
        tr_text(fb, TR_MARGIN, btn_y + TR_BUTTON_H + TR_S(24), TR_S(28), T("这一步不能撤销"), EPD_DRAW_ALIGN_LEFT, true);
}

static void render(app_ctx_t* ctx, uint8_t* fb) {
    (void)ctx;
    ui_clear_page(fb);
    tr_status_bar(fb);
    // 格式化进行中不能返回，页头不写上一层。/ No way back while formatting, so the header names no level above.
    tr_header(fb, s_view == V_WORKING ? NULL : T("设置"), T("存储管理"));
    if (s_view == V_WORKING)
        tr_text(fb, TR_W / 2, TR_S(560), TR_S(36), T("正在格式化，请勿拔卡…"), EPD_DRAW_ALIGN_CENTER, true);
    else draw_info(fb);
    if (s_view == V_ASK) draw_ask(fb);
}

/* ---- 操作 / Actions ---- */

static bool make_dirs(void) {
    bool ok = true;
    for (size_t i = 0; i < sizeof(DIRS) / sizeof(DIRS[0]); i++) {
        struct stat st;
        if (mkdir(DIRS[i], 0775) != 0 && !(stat(DIRS[i], &st) == 0 && S_ISDIR(st.st_mode))) ok = false;
    }
    FILE* f = fopen("/sdcard/README.txt", "w");
    if (f) {
        fputs("Treader TF card\n\n"
              "books/       TXT and EPUB books\n"
              "comics/      CBZ comics; one subfolder per series\n"
              "fonts/       Chinese TTF font (copy sdcard/fonts from the repo)\n"
              "ime/         pinyin lexicon (copy sdcard/ime from the repo)\n"
              "dict/        StarDict dictionaries, one unpacked folder each\n"
              "wallpapers/  lock-screen wallpapers, JPG or PNG\n"
              "update/      firmware for TF-card updates (Read_Pico.bin or treader-full.bin)\n"
              ".treader/    reading progress and other data kept by the device\n", f);
        fclose(f);
    }
    return ok;
}

// 格式化：先让出所有卡上的句柄和缓存，再格式化、建目录。/ Release card handles and caches, then format and create folders.
static void do_format(void) {
    scan_stop();
    s_usage.sized = false;
    if (ttf_font_ready() && !ttf_font_is_builtin()) ttf_font_open_builtin();
    book_cover_release();
    pinyin_ime_unload();
    esp_err_t err = tr_board_sd_format();
    if (err == ESP_OK) {
        bool dirs = make_dirs();
        tr_lock_wallpaper_set(NULL);   // 原壁纸已被删除 / The old wallpaper is gone
        snprintf(s_msg, sizeof(s_msg), dirs ? T("格式化完成，文件夹已建好。请从电脑复制字体和词库。")
                                            : T("格式化完成，但有文件夹没建好，请重新挂载后再试。"));
    } else {
        snprintf(s_msg, sizeof(s_msg), T("格式化失败（%s），请检查卡或换一张卡。"), esp_err_to_name(err));
    }
    ESP_LOGI(TAG, "format: %s", esp_err_to_name(err));
    refresh();
    usage_refresh();
}

// 重置：设了锁屏密码先输对，免得拿到设备的人用它绕过密码；登记好就重启，清除在开机时做。
// Reset: with a lock PIN set it must be entered first, so nobody holding the device gets around it; once recorded,
// restart, and the clearing happens at boot.
static void do_reset(app_ctx_t* ctx) {
    if (app_settings_pin_enabled()) {
        char pin[5];
        if (tr_pin_pad(ctx->hl, T("重置"), T("输入当前密码"), true, 60000, 0, pin) != TR_PIN_ENTERED) return;
        const bool ok = app_settings_pin_check(pin);
        memset(pin, 0, sizeof(pin));
        if (!ok) { snprintf(s_msg, sizeof(s_msg), "%s", T("密码不对，没有重置")); return; }
    }
    refresh();
    if (!card_ok() || tr_reset_request(s_info.capacity_bytes) != ESP_OK) {
        snprintf(s_msg, sizeof(s_msg), "%s", T("没能开始重置，请再试一次"));
        return;
    }
    scan_stop();
    app_restart_now();
}

/* ---- 事件 / Events ---- */

static app_redraw_t on_touch(app_ctx_t* ctx, const tr_touch_t* touch) {
    const int x = touch->x, y = touch->y;
    if (s_view == V_WORKING) return APP_REDRAW_NONE;
    if (s_view == V_ASK) {
        // 条下面（压暗的页面）和“取消”都是取消；左边的主要操作要点两次。/ The dimmed page below the band and
        // "cancel" both cancel; the main action on the left takes two taps.
        int p2_y, btn_y, band_h;
        ask_layout(&p2_y, &btn_y, &band_h);
        const int b = tr_buttons_hit(btn_y, 2, x, y);
        if (b == 1 || (b < 0 && y >= band_h)) { s_view = V_INFO; s_armed = false; return APP_REDRAW_PAGE; }
        if (b != 0) return APP_REDRAW_NONE;
        if (!s_armed) { s_armed = true; return APP_REDRAW_PAGE; }
        s_armed = false;
        if (s_ask_reset) {
            s_view = V_INFO;
            do_reset(ctx);
            return APP_REDRAW_FULL;
        }
        s_view = V_WORKING;
        return APP_REDRAW_PAGE;
    }
    if (tr_header_hit(x, y)) {
        ctx->request_app = &app_tr_settings;
        return APP_REDRAW_NONE;
    }
    const geo_t g = geo();
    if (card_ok() && y >= g.files && y < g.files + g.files_h) {
        ctx->request_app = &app_tr_files;
        return APP_REDRAW_NONE;
    }
    button_t ids[3];
    const int b = tr_buttons_hit(BTN_Y, info_buttons(ids), x, y);
    if (b < 0) return APP_REDRAW_NONE;
    if (!s_info.present) return APP_REDRAW_NONE;
    if (tr_net_busy()) {
        snprintf(s_msg, sizeof(s_msg), T("后台联网还在进行，等它结束再操作。"));
        return APP_REDRAW_PAGE;
    }
    if (ids[b] == B_REMOUNT) {
        scan_stop();
        s_usage.sized = false;
        // 重新挂载前同样先放开卡上的字体。/ Release the card font before remounting too.
        if (ttf_font_ready() && !ttf_font_is_builtin()) ttf_font_open_builtin();
        book_cover_release();
        pinyin_ime_unload();
        s_remounting = tr_board_sd_remount() == ESP_ERR_NOT_FINISHED;
        snprintf(s_msg, sizeof(s_msg), s_remounting ? T("正在挂载…") : T("挂载失败"));
        refresh();
        usage_refresh();
        return APP_REDRAW_PAGE;
    }
    s_msg[0] = 0;
    s_ask_reset = ids[b] == B_RESET;
    s_view = V_ASK;
    return APP_REDRAW_PAGE;
}

static app_redraw_t on_key(app_ctx_t* ctx, int key) {
    if (key != UI_KEY_1 || s_view == V_WORKING) return APP_REDRAW_NONE;
    if (s_view == V_ASK) { s_view = V_INFO; s_armed = false; return APP_REDRAW_PAGE; }
    ctx->request_app = &app_tr_settings;
    return APP_REDRAW_NONE;
}

static app_redraw_t on_tick(app_ctx_t* ctx) {
    (void)ctx;
    tr_time_poll();
    if (s_view == V_WORKING) {
        do_format();
        s_view = V_INFO;
        return APP_REDRAW_FULL;
    }
    // 插拔卡或挂载结束时更新状态。/ Update when the card is inserted, removed or finishes mounting.
    tr_sd_info_t before = s_info;
    esp_err_t before_err = s_info_err;
    refresh();
    if (s_remounting && s_info_err != ESP_ERR_NOT_FINISHED) {
        s_remounting = false;
        usage_refresh();
        snprintf(s_msg, sizeof(s_msg), card_ok() ? T("已挂载") : T("挂载失败，可以试试格式化"));
        return APP_REDRAW_PAGE;
    }
    if (before.present != s_info.present || before.mounted != s_info.mounted || before_err != s_info_err) {
        usage_refresh();
        return s_view == V_INFO ? APP_REDRAW_PAGE : APP_REDRAW_NONE;
    }
    // 卡在、结果过期就接着统计；锁屏打断的醒来后从头来。/ With a card and a stale result keep scanning; a scan cut
    // short by the lock starts over after waking.
    if (!card_ok() || s_remounting) return APP_REDRAW_NONE;
    if (s_scan.running && s_usage.gen != tr_board_sd_generation()) scan_stop();
    if (!s_scan.running) {
        if (usage_current()) return APP_REDRAW_NONE;
        scan_start();
        if (!s_scan.running) return APP_REDRAW_NONE;
    }
    if (!scan_step()) return APP_REDRAW_NONE;
    scan_finish();
    return s_view == V_INFO ? APP_REDRAW_PAGE : APP_REDRAW_NONE;
}

static void on_enter(app_ctx_t* ctx) {
    (void)ctx;
    s_view = V_INFO;
    s_armed = false;
    s_remounting = false;
    s_msg[0] = 0;
    refresh();
    usage_refresh();
    // 换过卡或可用空间变了，旧的分类就不对了。/ A changed card or free space makes the old breakdown wrong.
    if (!usage_current()) s_usage.sized = false;
    if (card_ok() && !s_usage.sized) scan_start();
}

static void on_lock(app_ctx_t* ctx) {
    (void)ctx;
    scan_stop();
}

static void on_media_lost(app_ctx_t* ctx) {
    (void)ctx;
    scan_stop();
    s_usage.sized = false;
    refresh();
    usage_refresh();
}

static void page_on_exit(app_ctx_t* ctx) {
    (void)ctx;
    scan_stop();
    s_view = V_INFO;
    s_armed = false;
}

const app_desc_t app_tr_card = {
    .title = N_("存储管理"),
    .detail = N_("空间占用、文件管理与格式化"),
    .enter_full = true,
    .tab_nav = true,
    .render = render,
    .on_enter = on_enter,
    .on_exit = page_on_exit,
    .on_lock = on_lock,
    .on_media_lost = on_media_lost,
    .on_touch = on_touch,
    .on_key = on_key,
    .on_tick = on_tick,
};
