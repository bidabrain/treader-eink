/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 锁屏壁纸：只列 TF 卡 wallpapers 文件夹里的 JPG/PNG，照 TreaderOS 图库的网格排：一行三张 3:4 缩略图，
 * 图下写文件名，当前壁纸右上角一个黑色“当前”标签。点一张先全屏预览，再设为壁纸、删除（点两次）或返回。
 * 选中的路径存 NVS，锁屏时读它（见 tr_lock.c）。从设置页进入，不在菜单里。
 *
 * Lock wallpaper: lists only JPG/PNG in the TF card's wallpapers folder in a grid after TreaderOS's gallery: three
 * 3:4 thumbnails per row with the file name below, the current one marked by a black "current" badge at its top
 * right. Tapping one shows a full-screen preview,
 * then sets it, deletes it (two taps) or goes back. The choice lives in NVS and the lock screen reads it (see
 * tr_lock.c). Opened from Settings; not in the menu.
 *
 * 冻结：不扫描其他目录；解码只在 on_tick 里做，render 只画缓存。
 * Frozen: never scan other folders; decode only in on_tick, render paints caches only.
 * 修订（1.2.8，用户要求）：右上角“手机上传”打开传书的网页服务（壁纸模式），手机浏览器把图缩成屏幕比例的灰度 JPEG
 * 传进 wallpapers；只收图片，点“完成”或离开这一页就停。原因：不用读卡器也能加壁纸。
 * Revision (1.2.8, user request): "Upload from phone" at the top right starts the transfer web service in wallpaper
 * mode; the phone's browser shrinks images to screen-ratio grayscale JPEGs and sends them into wallpapers; images
 * only, stopping on "Done" or leaving the page. Reason: add wallpapers without a card reader.
 *
 * Metro 样式：页头写“设置”（上传页写“锁屏壁纸”），点页头返回；“手机上传”是页头右上角的小方框；预览底栏和上传页的
 * 按钮是 Metro 方框，一屏只有一个黑底（点过一次“删除”后黑底换到“确认删除”）；上传页不画外框和分隔线。
 * Metro style: the header names "settings" ("lock wallpaper" on the upload view) and a tap on it goes back; "Upload
 * from phone" is a small box at the header's top right; the preview band and the upload view use Metro buttons with
 * one filled per screen (after one tap on "delete" the fill moves to "confirm delete"); the upload view has no frame
 * or divider.
 */

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "app.h"
#include "app_loop.h"
#include "book_cover.h"
#include "book_store.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "read_pico_transfer.h"
#include "treader_net.h"
#include "tr_lock.h"
#include "tr_time.h"
#include "tr_ui.h"
#include "ttf_font.h"
#include "ui_gesture.h"
#include "ui_kit.h"
#include "ui_menu.h"
#include "ui_wifi_qr.h"
#include "tr_i18n.h"

#define WALL_DIR "/sdcard/wallpapers"
#define WALL_MAX 60
#define NAME_LEN 128
// 长度随显示大小放大（壁纸预览图本身不放大）；一页几行按翻页按钮上面剩下的高度算。/ Lengths scale with the
// display size (the wallpaper preview itself does not); rows per page follow the height left above the pager.
#define CUR_Y TR_HEAD_BOTTOM
#define MSG_Y (TR_HEAD_BOTTOM + TR_S(64))
#define LIST_TOP (TR_HEAD_BOTTOM + TR_S(108))
#define PAGER_Y (TR_H - TR_S(104))
#define BAND_Y (TR_H - TR_S(152))
#define BAND_BTN_Y (BAND_Y + TR_S(36))
// 网格：三列，缩略图 3:4（和封面缓存同比例，不拉伸），下面一行文件名。/ Grid: three columns, 3:4 thumbnails (the
// cover cache's own ratio, never stretched), with a file-name line below.
#define COLS 3
#define GAP TR_S(20)
#define CELL_W ((TR_W - 2 * TR_MARGIN - (COLS - 1) * GAP) / COLS)
#define IMG_H (CELL_W * 4 / 3)
#define NAME_H TR_S(52)
#define GRID_BOTTOM (PAGER_Y - TR_S(20))

// 右上角“手机上传”：页头上面一行右边的小方框，在大标题上面；上传界面的二维码不随显示大小放大（扫码不受影响）。
// "Upload from phone" at the top right: a small box on the right of the header's top line, above the large title;
// the upload view's QR code keeps its size (scanning is unaffected).
#define UPLOAD_RECT upload_rect()
#define UPLOAD_PX TR_S(24)
#define UP_QR 220
#define UP_BOX_Y TR_HEAD_BOTTOM
#define UP_POLL_MS 500

extern const app_desc_t app_tr_settings;
extern const char wall_upload_start[] asm("_binary_wall_upload_html_start");
extern const char wall_upload_end[] asm("_binary_wall_upload_html_end");
extern const char wall_upload_en_start[] asm("_binary_wall_upload_en_html_start");
extern const char wall_upload_en_end[] asm("_binary_wall_upload_en_html_end");
extern const char wall_upload_ko_start[] asm("_binary_wall_upload_ko_html_start");
extern const char wall_upload_ko_end[] asm("_binary_wall_upload_ko_html_end");

typedef enum { V_LIST, V_LOADING, V_PREVIEW, V_UPLOAD } view_t;

EXT_RAM_BSS_ATTR static char s_names[WALL_MAX][NAME_LEN];
static int s_count;
static int s_page;
static int s_sel = -1;
static view_t s_view;
static bool s_no_card;
static char s_msg[160];   // 韩文提示超过 64 字节 / Korean messages run past 64 bytes
static char s_current[288];
static uint8_t* s_preview;   // 预览用全屏缓冲（PSRAM）/ Full-screen preview buffer (PSRAM)
static bool s_confirm_del;   // “删除”点过一次，再点才删 / "Delete" tapped once; the next tap deletes

// 手机上传：网页服务的状态。/ Upload from phone: the web service state.
static bool s_up_on;
static book_store_root_t s_up_root;   // 算剩余空间用的 TF 卡根 / The TF card root used for free space
static read_pico_transfer_status_t s_up;
static int64_t s_up_poll_ms;

/* ---- 数据 / Data ---- */

static void path_of(int i, char* out, size_t cap) {
    snprintf(out, cap, WALL_DIR "/%.127s", s_names[i]);
}

static int name_cmp(const void* a, const void* b) {
    return strcmp((const char*)a, (const char*)b);
}

static void scan(void) {
    s_count = 0;
    mkdir(WALL_DIR, 0775);   // 第一次进来顺手建好文件夹 / Create the folder on first visit
    DIR* d = opendir(WALL_DIR);
    s_no_card = d == NULL;
    if (!d) return;
    struct dirent* e;
    while ((e = readdir(d)) && s_count < WALL_MAX) {
        if (e->d_name[0] == '.' || !book_image_name(e->d_name) || strlen(e->d_name) >= NAME_LEN) continue;
        snprintf(s_names[s_count++], NAME_LEN, "%s", e->d_name);
    }
    closedir(d);
    qsort(s_names, (size_t)s_count, NAME_LEN, name_cmp);
}

// 一页几行（至少一行）；行间多出来的空分到行与行之间，每道最多多 40。/ Rows per page (at least one); spare height
// goes between the rows, at most 40 more per gap.
static int grid_rows(void) {
    const int n = (GRID_BOTTOM - LIST_TOP + GAP) / (IMG_H + NAME_H + GAP);
    return n < 1 ? 1 : n;
}

static int row_gap(void) {
    const int n = grid_rows();
    if (n < 2) return GAP;
    int extra = (GRID_BOTTOM - LIST_TOP - n * (IMG_H + NAME_H) - (n - 1) * GAP) / (n - 1);
    if (extra > TR_S(40)) extra = TR_S(40);
    return GAP + (extra > 0 ? extra : 0);
}

#define PER_PAGE (COLS * grid_rows())

static EpdRect cell_rect(int k) {
    return (EpdRect){TR_MARGIN + (k % COLS) * (CELL_W + GAP), LIST_TOP + (k / COLS) * (IMG_H + NAME_H + row_gap()),
                     CELL_W, IMG_H + NAME_H};
}

static int pages(void) {
    return s_count ? (s_count + PER_PAGE - 1) / PER_PAGE : 1;
}

// 宽度跟着字走，底边贴着大标题上沿。/ Its width follows the label; its bottom sits just above the large title.
static EpdRect upload_rect(void) {
    const int w = ttf_text_width_px(UPLOAD_PX, T("手机上传")) + TR_S(36);
    const int h = TR_S(48);
    return (EpdRect){TR_W - TR_MARGIN - w, TR_HEAD_TITLE_Y - TR_S(6) - h, w, h};
}

static void free_preview(void) {
    heap_caps_free(s_preview);
    s_preview = NULL;
}

/* ---- 绘制 / Drawing ---- */

static void draw_list(uint8_t* fb) {
    tr_status_bar(fb);
    tr_header(fb, T("设置"), T("锁屏壁纸"));
    if (!s_no_card) tr_pill(fb, UPLOAD_RECT, T("手机上传"), false, UPLOAD_PX);
    char line[160];
    const char* cur = strrchr(s_current, '/');
    snprintf(line, sizeof(line), T("当前：%.120s"), s_current[0] ? (cur ? cur + 1 : s_current) : T("书卡样式（不用壁纸）"));
    tr_fit(line, TR_S(28), TR_W - 2 * TR_MARGIN - (s_current[0] ? TR_S(190) : 0));
    tr_text(fb, TR_MARGIN, CUR_Y + TR_S(12), TR_S(28), line, EPD_DRAW_ALIGN_LEFT, false);
    if (s_current[0])
        tr_pill(fb, (EpdRect){TR_W - TR_MARGIN - TR_S(170), CUR_Y, TR_S(170), TR_S(56)}, T("不用壁纸"), false, TR_S(28));
    if (s_msg[0]) {
        // 长提示（英文、韩文）截到一行。/ Long messages (English, Korean) are cut to one line.
        snprintf(line, sizeof(line), "%s", s_msg);
        tr_fit(line, TR_S(26), TR_W - 2 * TR_MARGIN - TR_S(12));   // 粗体比量的宽一点 / Bold runs a little wider
        tr_text(fb, TR_MARGIN, MSG_Y, TR_S(26), line, EPD_DRAW_ALIGN_LEFT, true);
    }

    if (s_no_card) {
        tr_wrap(fb, TR_MARGIN, LIST_TOP + TR_S(20), TR_W - 2 * TR_MARGIN, TR_S(30), TR_S(46), T("没有检测到 TF 卡。"), 2);
        return;
    }
    if (!s_count) {
        tr_wrap(fb, TR_MARGIN, LIST_TOP + TR_S(20), TR_W - 2 * TR_MARGIN, TR_S(30), TR_S(46),
                T("点右上角“手机上传”，用手机浏览器把图片传上来；也可以把 JPG 或 PNG 放进 TF 卡的 wallpapers 文件夹。建议竖图 684×1216，单张不超过 2 MB。"), 5);
        return;
    }
    for (int k = 0; k < PER_PAGE; k++) {
        const int i = s_page * PER_PAGE + k;
        if (i >= s_count) break;
        const EpdRect c = cell_rect(k);
        char path[NAME_LEN + 24];
        path_of(i, path, sizeof(path));
        // 文件名去掉扩展名，居中放在图下面。/ The file name without its extension, centred under the picture.
        tr_title_from_path(s_names[i], line, sizeof(line));
        const EpdRect img = {c.x, c.y, c.width, IMG_H};
        tr_book_mini_cover(fb, img, path, line, false);
        if (!strcmp(path, s_current)) tr_badge(fb, img.x + img.width - TR_S(8), img.y + TR_S(8), T("当前"), true, TR_S(22));
        tr_fit(line, TR_S(24), c.width - TR_S(8));
        tr_text(fb, c.x + c.width / 2, c.y + IMG_H + TR_S(12), TR_S(24), line, EPD_DRAW_ALIGN_CENTER, false);
    }
    tr_pager(fb, PAGER_Y, s_page, pages());
}

static void draw_preview(uint8_t* fb) {
    book_screen_draw(fb, s_preview);
    epd_fill_rect((EpdRect){0, BAND_Y, TR_W, TR_H - BAND_Y}, UI_GRAY_WHITE, fb);
    tr_hline(fb, BAND_Y, 0, TR_W, true);
    // 三个按钮：设为壁纸、删除（点一次变“确认删除”）、返回。黑底只有一个：平时是“设为壁纸”，点过删除后换到
    // “确认删除”。/ Three buttons: set, delete (one tap turns it into "confirm"), back. Only one is filled: "set"
    // normally, "confirm delete" after the first tap on delete.
    const char* labels[3] = {T("设为壁纸"), s_confirm_del ? T("确认删除") : T("删除"), T("返回")};
    const bool filled[3] = {!s_confirm_del, s_confirm_del, false};
    tr_buttons(fb, BAND_BTN_Y, labels, filled, 3);
}

/* ---- 手机上传 / Upload from phone ---- */

static uint64_t up_free(void* ctx) { return book_store_upload_free_bytes(ctx); }

static void up_qr(void) {
    if (!s_up.network_ready) return;
    if (s_up.mode == READ_PICO_TRANSFER_MODE_AP) ui_wifi_qr_prepare(s_up.ssid, READ_PICO_TRANSFER_PASSWORD);
    else ui_wifi_qr_prepare_url(s_up.url);
}

// 有保存的 Wi-Fi 就连它，否则开设备热点。/ Join the saved Wi-Fi if any, else open the device hotspot.
static app_redraw_t up_start(void) {
    if (tr_net_busy()) {
        snprintf(s_msg, sizeof(s_msg), T("后台正在联网，完成后再试"));
        return APP_REDRAW_PAGE;
    }
    if (book_store_upload_root(&s_up_root) != ESP_OK || s_up_root.is_flash) {
        snprintf(s_msg, sizeof(s_msg), T("没有 TF 卡，传不了壁纸"));
        return APP_REDRAW_PAGE;
    }
    bool configured = false;
    char ssid[33];
    read_pico_transfer_get_saved_wifi(ssid, &configured);
    // 网页跟设备的界面语言。/ The page follows the device's UI language.
    const tr_lang_t lang = tr_lang();
    const char* page = lang == TR_LANG_EN ? wall_upload_en_start : lang == TR_LANG_KO ? wall_upload_ko_start : wall_upload_start;
    const char* page_end = lang == TR_LANG_EN ? wall_upload_en_end : lang == TR_LANG_KO ? wall_upload_ko_end : wall_upload_end;
    const read_pico_transfer_cfg_t cfg = {
        .mode = configured ? READ_PICO_TRANSFER_MODE_STA : READ_PICO_TRANSFER_MODE_AP,
        .root_dir = WALL_DIR,
        .file_limit = 4 * 1024 * 1024,
        .free_bytes_cb = up_free,
        .free_bytes_ctx = &s_up_root,
        .images = true,
        .page_html = page,
        .page_html_len = (size_t)(page_end - page - 1),
    };
    mkdir(WALL_DIR, 0775);
    // 后台任务做完还留着的 Wi-Fi 先断开，热点才开得起来。/ Drop Wi-Fi lingering after a background job so the hotspot
    // can start.
    tr_net_idle_off();
    const esp_err_t err = read_pico_transfer_start(&cfg);
    if (err != ESP_OK) {
        snprintf(s_msg, sizeof(s_msg), T("打不开网页服务（%s）"), esp_err_to_name(err));
        return APP_REDRAW_PAGE;
    }
    s_up_on = true;
    memset(&s_up, 0, sizeof(s_up));
    read_pico_transfer_get_status(&s_up);
    up_qr();
    app_loop_hold_awake(true);
    s_msg[0] = 0;
    s_view = V_UPLOAD;
    return APP_REDRAW_PAGE;
}

static void up_stop(void) {
    if (!s_up_on) return;
    read_pico_transfer_stop();
    ui_wifi_qr_clear();
    s_up_on = false;
    app_loop_hold_awake(false);
}

// 停下服务回列表，告诉收到几张。/ Stop the service, back to the list, saying how many arrived.
static app_redraw_t up_done(void) {
    read_pico_transfer_get_status(&s_up);
    const unsigned got = s_up.done_count;
    up_stop();
    scan();
    s_page = 0;
    if (got) snprintf(s_msg, sizeof(s_msg), T("收到 %u 张新壁纸"), got);
    else s_msg[0] = 0;
    s_view = V_LIST;
    return APP_REDRAW_PAGE;
}

static EpdRect up_done_btn(void) {
    return (EpdRect){TR_MARGIN, TR_BOTTOM_BUTTON_Y(false), TR_W - 2 * TR_MARGIN, TR_BUTTON_H};
}

static void draw_upload(uint8_t* fb) {
    tr_status_bar(fb);
    tr_header(fb, T("锁屏壁纸"), T("手机上传壁纸"));
    // 不带外框：内容直接从页头下面排。/ No frame: content starts right under the header.
    const int bx = TR_MARGIN, by = UP_BOX_Y, bw = TR_W - 2 * TR_MARGIN, pad = 0;
    char line[200];
    int y = by;
    if (!s_up.network_ready) {
        y += tr_wrap(fb, bx + pad, y, bw - 2 * pad, TR_S(28), TR_S(42),
                     s_up.state == READ_PICO_TRANSFER_ERROR ? T("连不上 Wi-Fi。检查设置 › Wi-Fi 里保存的网络，或点“完成”再试。")
                                                           : T("正在打开网页服务…"), 4) * TR_S(42);
    } else {
        const EpdRect qr = {bx + pad, y, UP_QR, UP_QR};
        ui_wifi_qr_draw(fb, qr);
        const int tx = qr.x + qr.width + TR_S(20), tw = bx + bw - pad - tx;
        const bool sta = s_up.mode == READ_PICO_TRANSFER_MODE_STA;
        if (sta) snprintf(line, sizeof(line), T("手机连上同一个 Wi-Fi（%s），扫码或在浏览器打开："), s_up.wifi_ssid);
        else snprintf(line, sizeof(line), T("扫码连上设备热点 %s（口令 %s），再在浏览器打开："), s_up.ssid,
                      READ_PICO_TRANSFER_PASSWORD);
        const int n = tr_wrap(fb, tx, y + TR_S(8), tw, TR_S(26), TR_S(38), line, 6);
        // 网址是内容：放不下就把字号缩到放得下。/ The address is content: shrink its size until it fits.
        const char* url = sta ? s_up.url : READ_PICO_TRANSFER_URL;
        const char* host = strstr(url, "://") ? strstr(url, "://") + 3 : url;
        int px = TR_S(32);
        while (px > 24 && ttf_text_width_px(px, host) > tw) px -= 2;
        const int uy = y + TR_S(8) + n * TR_S(38) + TR_S(8);
        tr_text(fb, tx, uy, px, host, EPD_DRAW_ALIGN_LEFT, true);
        y = uy + TR_S(56) > qr.y + qr.height + TR_S(16) ? uy + TR_S(56) : qr.y + qr.height + TR_S(16);
    }
    y += TR_S(12);
    if (s_up.state == READ_PICO_TRANSFER_UPLOADING && s_up.cur_name[0]) {
        snprintf(line, sizeof(line), T("正在接收：%s"), s_up.cur_name);
        tr_fit(line, TR_S(28), bw - 2 * pad);
    } else if (s_up.done_count) {
        snprintf(line, sizeof(line), T("已收到 %u 张"), s_up.done_count);
    } else {
        snprintf(line, sizeof(line), T("等待手机上传…"));
    }
    tr_text(fb, bx + pad, y, TR_S(28), line, EPD_DRAW_ALIGN_LEFT, s_up.done_count > 0);
    y += TR_S(52);
    tr_wrap(fb, bx + pad, y, bw - 2 * pad, TR_S(24), TR_S(36),
            T("网页会把图片缩成屏幕大小的灰度图再传，可选铺满（裁边）或完整（留白）。传完点“完成”，在列表里点一张设为壁纸。"
            "离开这一页就停止。"), 6);
    tr_pill(fb, up_done_btn(), T("完成"), true, TR_BUTTON_PX);
}

static void render(app_ctx_t* ctx, uint8_t* fb) {
    (void)ctx;
    ui_clear_page(fb);
    if (s_view == V_UPLOAD) draw_upload(fb);
    else if (s_view == V_PREVIEW && s_preview) draw_preview(fb);
    else draw_list(fb);
}

/* ---- 事件 / Events ---- */

static void leave(app_ctx_t* ctx) {
    ctx->request_app = &app_tr_settings;
}

static app_redraw_t back_to_list(void) {
    free_preview();
    s_confirm_del = false;
    s_view = V_LIST;
    return APP_REDRAW_FULL;
}

// 删掉预览中的这张；是当前壁纸就改回书卡样式。它的全屏缓存离页时一起清掉。/ Delete the previewed image; if it is
// the current wallpaper, go back to the book card. Its screen cache is pruned on exit.
static app_redraw_t delete_selected(void) {
    char path[NAME_LEN + 24];
    path_of(s_sel, path, sizeof(path));
    if (remove(path) != 0) {
        snprintf(s_msg, sizeof(s_msg), T("删不掉这张图，检查 TF 卡"));
        return back_to_list();
    }
    if (!strcmp(path, s_current)) {
        tr_lock_wallpaper_set(NULL);
        s_current[0] = 0;
        snprintf(s_msg, sizeof(s_msg), T("已删除，锁屏改回书卡样式"));
    } else {
        snprintf(s_msg, sizeof(s_msg), T("已删除"));
    }
    scan();
    if (s_page >= pages()) s_page = pages() - 1;
    return back_to_list();
}

static app_redraw_t turn_page(int turn) {
    if (pages() <= 1) return APP_REDRAW_NONE;
    s_page = (s_page + turn + pages()) % pages();
    book_cover_drop_pending();
    return APP_REDRAW_PAGE;
}

static app_redraw_t tap(app_ctx_t* ctx, int x, int y) {
    if (s_view == V_LOADING) return APP_REDRAW_NONE;
    if (s_view == V_UPLOAD) {
        if (tr_header_hit((uint16_t)x, (uint16_t)y) || ui_rect_hit(up_done_btn(), x, y)) return up_done();
        return APP_REDRAW_NONE;
    }
    if (s_view == V_PREVIEW) {
        if (y < BAND_Y + TR_S(20)) {
            // 点图片别处取消“确认删除”。/ Tapping the image cancels a pending delete.
            if (!s_confirm_del) return APP_REDRAW_NONE;
            s_confirm_del = false;
            return APP_REDRAW_PAGE;
        }
        // 底栏里按横向位置分三格（边距也算到最近的那格）。/ The band splits into three by x (margins count
        // toward the nearest button).
        int b = tr_buttons_hit(BAND_BTN_Y, 3, (uint16_t)x, (uint16_t)BAND_BTN_Y);
        if (b < 0) b = x < TR_W / 2 ? 0 : 2;
        if (b == 1) {
            if (s_confirm_del) return delete_selected();
            s_confirm_del = true;
            return APP_REDRAW_PAGE;
        }
        if (b == 0) {
            char path[NAME_LEN + 24];
            path_of(s_sel, path, sizeof(path));
            tr_lock_wallpaper_set(path);
            snprintf(s_current, sizeof(s_current), "%s", path);
            snprintf(s_msg, sizeof(s_msg), T("已设为锁屏壁纸"));
        }
        return back_to_list();
    }
    // “手机上传”在页头范围里，先看它。/ "Upload from phone" sits inside the header, so check it first.
    const EpdRect up = UPLOAD_RECT;
    const EpdRect up_hit = {up.x - TR_S(12), up.y - TR_S(12), up.width + TR_S(12), up.height + TR_S(20)};
    if (!s_no_card && ui_rect_hit(up_hit, x, y)) return up_start();
    if (tr_header_hit((uint16_t)x, (uint16_t)y)) { leave(ctx); return APP_REDRAW_NONE; }
    s_msg[0] = 0;
    if (s_current[0] && y >= CUR_Y - TR_S(10) && y < CUR_Y + TR_S(66) && x > TR_W - TR_MARGIN - TR_S(190)) {
        tr_lock_wallpaper_set(NULL);
        s_current[0] = 0;
        snprintf(s_msg, sizeof(s_msg), T("锁屏改回书卡样式"));
        return APP_REDRAW_PAGE;
    }
    int turn = tr_pager_hit(PAGER_Y, (uint16_t)x, (uint16_t)y);
    if (turn) return turn_page(turn);
    for (int k = 0; k < PER_PAGE; k++) {
        const int i = s_page * PER_PAGE + k;
        if (i >= s_count) break;
        if (!ui_rect_hit(cell_rect(k), x, y)) continue;
        s_sel = i;
        s_view = V_LOADING;
        snprintf(s_msg, sizeof(s_msg), T("正在处理图片，请稍候…"));
        return APP_REDRAW_PAGE;
    }
    return APP_REDRAW_NONE;
}

// 松手才算轻点；列表左滑 / 上滑下一页，右滑 / 下滑上一页。/ Taps on release; list swipes turn whole pages.
static app_redraw_t on_gesture(app_ctx_t* ctx, const ui_gesture_event_t* ev) {
    if (ev->type == UI_GESTURE_TAP) return tap(ctx, ev->x0, ev->y0);
    if (s_view != V_LIST) return APP_REDRAW_NONE;
    if (ev->type == UI_GESTURE_SWIPE_L || ev->type == UI_GESTURE_SWIPE_U) return turn_page(1);
    if (ev->type == UI_GESTURE_SWIPE_R || ev->type == UI_GESTURE_SWIPE_D) return turn_page(-1);
    return APP_REDRAW_NONE;
}

static app_redraw_t on_key(app_ctx_t* ctx, int key) {
    if (key != UI_KEY_1 || s_view == V_LOADING) return APP_REDRAW_NONE;
    if (s_view == V_UPLOAD) return up_done();
    if (s_view == V_PREVIEW) return back_to_list();
    leave(ctx);
    return APP_REDRAW_NONE;
}

static app_redraw_t on_tick(app_ctx_t* ctx) {
    tr_time_poll();
    if (s_view == V_UPLOAD) {
        // 网络好了就做二维码；收到新图、开始或结束接收时重画。/ Make the QR code once the network is up; redraw
        // when a picture arrives or a receive starts or ends.
        if (ctx->now_ms - s_up_poll_ms < UP_POLL_MS) return APP_REDRAW_NONE;
        s_up_poll_ms = ctx->now_ms;
        const read_pico_transfer_status_t old = s_up;
        read_pico_transfer_get_status(&s_up);
        if (s_up.network_ready && !old.network_ready) up_qr();
        const bool changed = s_up.network_ready != old.network_ready || s_up.state != old.state ||
                             s_up.done_count != old.done_count || strcmp(s_up.cur_name, old.cur_name) ||
                             strcmp(s_up.url, old.url);
        return changed ? APP_REDRAW_PAGE : APP_REDRAW_NONE;
    }
    if (s_view == V_LOADING) {
        // 第一次选这张图时做全屏缓存，之后锁屏直接读。/ Build the full-screen cache once; the lock reads it later.
        char path[NAME_LEN + 24];
        path_of(s_sel, path, sizeof(path));
        free_preview();
        if (book_screen_build(path)) s_preview = book_screen_load(path);
        if (s_preview) {
            s_msg[0] = 0;
            s_confirm_del = false;
            s_view = V_PREVIEW;
            return APP_REDRAW_FULL;
        }
        snprintf(s_msg, sizeof(s_msg), T("这张图打不开：太大（超过 2 MB）或格式不支持"));
        s_view = V_LIST;
        return APP_REDRAW_PAGE;
    }
    if (s_view == V_LIST && !(ctx->touch && ctx->touch->touched) && book_cover_tick()) return APP_REDRAW_PAGE;
    return APP_REDRAW_NONE;
}

static void on_enter(app_ctx_t* ctx) {
    (void)ctx;
    s_view = V_LIST;
    s_page = 0;
    s_sel = -1;
    s_msg[0] = 0;
    free_preview();
    book_cover_drop_pending();
    if (!tr_lock_wallpaper_get(s_current, sizeof(s_current))) s_current[0] = 0;
    scan();
}

static void page_on_exit(app_ctx_t* ctx) {
    (void)ctx;
    up_stop();
    // 预览过但没选的图，缓存（每张约 400 KB）离开时删掉。/ Drop caches (~400 KB each) of previewed but unchosen images.
    book_screen_prune(s_current[0] ? s_current : NULL);
    free_preview();
    book_cover_drop_pending();
    s_view = V_LIST;
}

const app_desc_t app_tr_wall = {
    .title = N_("锁屏壁纸"),
    .detail = N_("TF 卡 wallpapers 文件夹里的图片"),
    .enter_full = true,
    .tab_nav = true,   // 预览底部的按钮不让给菜单把手 / Keep the preview's bottom buttons away from the menu handle
    .render = render,
    .on_enter = on_enter,
    .on_exit = page_on_exit,
    .on_gesture = on_gesture,
    .on_key = on_key,
    .on_tick = on_tick,
};
