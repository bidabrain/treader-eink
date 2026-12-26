/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 传书页负责两种接入模式生命周期、书源注入与状态展示；HTTP和文件接收属于独立组件。
 * Transfer page owns both network modes, storage injection and status; the component receives files.
 *
 * 冻结：按用户双模式要求提供热点与已有WiFi，离页停止网络。
 * 本页停留期间不计空闲自动休眠，避免等人传文件时热点和接收被掐断。
 * 决策变更：2 分钟空闲锁屏会把传书流程关掉，用户要求这段流程不能被打断。
 * 电源键锁屏仍走全局路径，深睡/断电会中断传输。
 * render只画快照；内置存储单文件上限由book_store提供，不格式化TF卡。
 * 上传并发扫描曾欠载，页内增加预填余量；离页停服后恢复，不改波形或像素时钟。
 * 用户要求设备端配网：停服后扫描选网，ASCII密码只在连上后保存，离开输入页即清空。
 * 用户验收要求停止后恢复进入传书前的页面或菜单位置；遗忘网络必须确认。
 * 用户要求联网后提供网址二维码；热点用单码切换连接/网页，网络变更清除旧码。
 * 卡失效时停止并汇合接收任务，清除旧容量与二维码；当前请求不得切换存储源。
 * 用户要求（2026-11-25）设置里像手机一样单独管理 Wi-Fi：从设置 › Wi-Fi 进来直接到选网页，不开传书服务。
 * 决策变更（2026-11-26，用户要求像安卓一样存多个网络）：原来先保存再试连、只能存一个；现在先连后存，密码页有
 * “保存这个网络”（默认勾），连上才写 NVS 和 TF 卡上的加密列表，不勾只在本次开机用；保存过的网络在列表里标出、
 * 点了直接连，“已保存的网络”页逐个忘记（要确认）。
 * Frozen: user-requested AP/STA modes stop networking on exit.
 * Idle auto-sleep does not run while this page is current, so a waiting hotspot and reception stay up.
 * Decision change: the 2-minute idle lock was closing the transfer flow; the user requires that flow to keep running.
 * The power key still uses the global lock path, and deep sleep or power loss still interrupts transfer.
 * Render only paints snapshots; book_store defines the flash file limit. Never format the TF card.
 * Concurrent uploads underrun scan queues; increase prefill until service exit without changing waveforms or pixel clocks.
 * User-requested device provisioning scans while stopped; save ASCII passwords only after joining and clear input on leaving the editor.
 * Acceptance requires returning to the page or menu position used to enter transfer; forgetting WiFi requires confirmation.
 * User-requested URL QR follows network readiness; AP switches one code between joining and browsing, discarding stale codes on changes.
 * Lost media stops and joins reception and clears capacity/QR; never switch storage beneath an active request.
 * User request (2026-11-25): manage Wi-Fi from Settings like a phone. Settings › Wi-Fi opens the network list directly
 * without the transfer service.
 * Decision change (2026-11-26, the user asked to keep several networks like Android): it used to save first, then try,
 * and kept one network; now it connects first, the password view has "save this network" (checked by default), NVS and
 * the encrypted TF list are written only after joining, unchecked means this boot only; saved networks are marked in
 * the list and join on a tap, and the saved-networks view forgets them one by one, with confirmation.
 */
// 整个传书页暂停 SD 字体并使用内置字库；HTTP 停止后才恢复读取。
// Use the built-in font and suspend SD font opens for this page; resume only after HTTP stops.
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "app.h"
#include "comic_store.h"
#include "book_store.h"
#include "book_progress.h"
#include "display.h"
#include "tr_board.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "read_pico_transfer.h"
#include "treader_net.h"
#include "tr_wifi.h"
#include "ttf_font.h"
#include "ui_gesture.h"
#include "tr_nav.h"
#include "tr_ui.h"
#include "ui_kit.h"
#include "ui_menu.h"
#include "ui_wifi_qr.h"
#include "tr_i18n.h"

static const char* TAG = "transfer_page";
static book_store_root_t s_root;
static read_pico_transfer_status_t s_status;
static bool s_start_pending, s_settle, s_any_changed;
static bool s_media_lost;
static esp_err_t s_font_error;
static int s_pressed = -1;
static read_pico_transfer_mode_t s_mode = READ_PICO_TRANSFER_MODE_AP;
static bool s_session_started;
static int64_t s_poll_ms;
static uint64_t s_free;
static size_t s_heap_before, s_internal_before;
static EpdRect s_area;
static bool s_qr_url, s_qr_ready;

static void clear_qr(void) {
    ui_wifi_qr_clear();
    s_qr_ready = false;
}

// 仅在网络快照变化或用户切换时编码，render与上传进度不触发编码。
// Encode only on network snapshot changes or user switching, never from render or upload progress.
static void prepare_qr(void) {
    clear_qr();
    if (!s_status.network_ready) return;
    s_qr_ready = s_qr_url || s_mode == READ_PICO_TRANSFER_MODE_STA
        ? ui_wifi_qr_prepare_url(s_status.url)
        : ui_wifi_qr_prepare(s_status.ssid, READ_PICO_TRANSFER_PASSWORD);
}

typedef enum { TRANSFER_HOME, TRANSFER_NETWORKS, TRANSFER_PASSWORD, TRANSFER_SAVED } transfer_view_t;
// Metro：状态栏和页头（点页头返回）；选网页和已保存的网络带底部标签栏，传书主页和密码页整屏不带。长度随显示大小
// 放大；放大后选网页一页少几行，二维码让出左栏宽度。
// Metro: the status bar and a header (tap it to go back); the network list and saved networks carry the tab bar, the
// transfer home and the password view take the whole screen. Lengths scale with the display size; scaled up, the
// network list shows fewer rows per page and the QR code yields width to the left column.
#define NETWORK_ROWS_MAX 6   // 网络行的控件编号 0..5 / Network rows use control ids 0..5
#define NETWORK_ROWS network_rows()
#define PASSWORD_MAX 64
static transfer_view_t s_view;
static read_pico_transfer_network_t s_networks[READ_PICO_TRANSFER_SCAN_MAX], s_selected;
static size_t s_network_count, s_network_page;
static bool s_scan_pending, s_saved_configured, s_password_visible, s_forget_confirm;
static char s_saved_ssid[33], s_password[PASSWORD_MAX + 1], s_network_message[96];
static int s_keyboard_mode;
// 从设置 › Wi-Fi 进来：只管保存的网络，不开传书服务；返回回设置。/ Opened from Settings › Wi-Fi: manage the saved
// network only, without the transfer service; going back returns to Settings.
static bool s_manage, s_test_pending, s_leave;
// 保存的网络（当前的在最前）和扫描结果里哪些是保存过的。/ Saved networks (current first) and which scan results
// are saved.
static tr_wifi_item_t s_known[TR_WIFI_LIST_MAX];
static int s_known_count, s_known_page;
static bool s_net_saved[READ_PICO_TRANSFER_SCAN_MAX], s_net_current[READ_PICO_TRANSFER_SCAN_MAX];
static bool s_save_checked = true;
static char s_forget_ssid[33];
// 设置里先连后存：下一轮试连这个网络。/ Settings connects before saving: try this network next tick.
static bool s_try_pending, s_try_save, s_try_from_saved;
static char s_try_ssid[33], s_try_pass[PASSWORD_MAX + 1];
// 传书里连新网络：连上后按 s_sta_save 决定写不写。/ Transfer joining a network: once joined, s_sta_save decides
// whether it is written.
static bool s_sta_pending, s_sta_save, s_sta_joined;
static char s_sta_ssid[33], s_sta_pass[PASSWORD_MAX + 1];

void app_transfer_open_wifi(void) { s_manage = true; }

static void wipe(void* p, size_t n) {
    volatile char* b = p;
    while (n--) *b++ = 0;
}

static void clear_try(void) {
    s_try_pending = false;
    wipe(s_try_pass, sizeof(s_try_pass));
}

static void clear_sta(void) {
    s_sta_pending = false;
    wipe(s_sta_pass, sizeof(s_sta_pass));
}

static int network_rows(void);

// 读当前网络和保存列表，标出扫描结果里保存过的，并把当前、保存过的排到前面（各自保持信号顺序）。
// Read the current network and the saved list, mark saved scan results, and move current then saved ones to the
// front (each keeping signal order).
static void refresh_known(void) {
    s_saved_ssid[0] = 0;
    s_saved_configured = false;
    read_pico_transfer_get_current_wifi(s_saved_ssid, &s_saved_configured, NULL);
    s_known_count = tr_wifi_list(s_known, TR_WIFI_LIST_MAX);
    if (s_known_page * NETWORK_ROWS >= s_known_count) s_known_page = 0;
    read_pico_transfer_network_t sorted[READ_PICO_TRANSFER_SCAN_MAX];
    size_t n = 0;
    for (int pass = 0; pass < 3; ++pass) {
        for (size_t i = 0; i < s_network_count; ++i) {
            const bool cur = s_saved_configured && !strcmp(s_networks[i].ssid, s_saved_ssid);
            bool saved = cur;
            for (int k = 0; k < s_known_count && !saved; ++k) saved = !strcmp(s_known[k].ssid, s_networks[i].ssid);
            if ((pass == 0 && cur) || (pass == 1 && saved && !cur) || (pass == 2 && !saved)) {
                s_net_current[n] = cur;
                s_net_saved[n] = saved;
                sorted[n++] = s_networks[i];
            }
        }
    }
    memcpy(s_networks, sorted, n * sizeof(sorted[0]));
}

static int scan_index(const char* ssid) {
    for (size_t i = 0; i < s_network_count; ++i)
        if (!strcmp(s_networks[i].ssid, ssid)) return (int)i;
    return -1;
}

// 下一轮试连保存的网络（先把“正在连接”画出来）。/ Try the saved network next tick (after "connecting" is drawn).
static void start_test(void) {
    s_test_pending = true;
    snprintf(s_network_message, sizeof(s_network_message), T("正在连接…"));
}

static void render(app_ctx_t* ctx, uint8_t* fb);
static void stop_session(void);

/* ---- 设备端配网 / Device provisioning ---- */
static void fit_label(char* text, int px, int width) {
    while (*text && ttf_text_width_px(px, text) > width) {
        size_t n = strlen(text) - 1;
        while (n && ((unsigned char)text[n] & 0xc0) == 0x80) --n;
        text[n] = 0;
    }
}

// 放大档：先缩小字号（最小 22），还放不下再截断；返回用的字号。/ Scaled up: shrink first (down to 22), then cut;
// returns the size used.
static int shrink_label(char* text, int px, int width) {
    while (px > UI_S(22) && ttf_text_width_px(px, text) > width) --px;
    fit_label(text, px, width);
    return px;
}

static void clear_password(void) {
    volatile char* p = s_password;
    for (size_t i = 0; i < sizeof(s_password); ++i) p[i] = 0;
    s_password_visible = false;
}

/* ---- Metro 排布 / Metro layout ---- */

// 选网页的标题：从设置进来就叫 Wi-Fi。/ The network list's title: "Wi-Fi" when opened from Settings.
static const char* networks_title(void) { return s_manage ? "Wi-Fi" : T("选择 WiFi"); }

// 点页头返回的热区。/ The header's back zone.
static EpdRect head_rect(void) { return (EpdRect){0, TR_S(70), TR_W, TR_HEAD_BOTTOM - TR_S(80)}; }

// 页头小字那一行右边的说明，长了折两行。/ A note right on the header's small line, wrapping to two lines.
static void head_note(uint8_t* fb, const char* crumb, const char* text) {
    const int w = TR_W - 2 * TR_MARGIN - ttf_text_width_px(TR_S(24), crumb) - TR_S(80);
    tr_message(fb, TR_W - TR_MARGIN, TR_HEAD_CRUMB_Y - TR_S(2), TR_HEAD_CRUMB_Y - TR_S(16), w, TR_S(24), text,
               EPD_DRAW_ALIGN_RIGHT, false);
}

// 一排等宽按钮里第 i 个的位置（和 tr_buttons 一样算）。/ Where button i of an equal-width row sits (laid out as
// tr_buttons does).
static EpdRect button_rect(int y, int n, int i) {
    const int w = (TR_W - 2 * TR_MARGIN - TR_S(20) * (n - 1)) / n;
    return (EpdRect){TR_MARGIN + i * (w + TR_S(20)), y, w, TR_BUTTON_H};
}

// 方框键，按下时变黑底（Metro 的按下态）。/ A square key that turns black while pressed (the Metro pressed state).
static void provisioning_button(uint8_t* fb, EpdRect rect, const char* text, int id) {
    int px = TR_S(30);
    if (px > rect.height * 6 / 10) px = rect.height * 6 / 10;
    while (px > 16 && ttf_text_width_px(px, text) > rect.width - TR_S(12)) --px;
    tr_pill(fb, rect, text, s_pressed == id, px);
}

// 按下的列表行：左边一道黑条。/ A pressed list row: a black bar on its left.
static void pressed_bar(uint8_t* fb, EpdRect row) {
    epd_fill_rect((EpdRect){TR_MARGIN - TR_S(24), row.y + TR_S(12), TR_S(8), row.height - TR_S(24)}, UI_GRAY_BLACK, fb);
}

// 一个列表项；行矮到值挪到名字右边时，名字先给值让出位置。/ One list item; when the row is short and the value moves
// right of the name, the name makes room for it first.
static void list_item(uint8_t* fb, int y, int h, const char* name, const char* value, int right, bool bold, bool dim) {
    char shown[48];
    snprintf(shown, sizeof(shown), "%s", name);
    if (value[0] && h < TR_ITEM_PX + TR_ITEM_SUB_PX + TR_S(30))
        tr_fit(shown, TR_ITEM_PX, right - TR_MARGIN - ttf_text_width_px(TR_ITEM_SUB_PX, value) - TR_S(48));
    tr_item(fb, y, h, shown, value, right, bold, dim);
}

// 选网页和已保存的网络页共用：页头下两行字（当前网络或说明；数量和页码），下面是列表，再下面翻页，最下面一排按钮在
// 标签栏上方。行放不下三行时压矮，值挪到名字右边。
// Shared by the network list and the saved networks: two lines under the header (the current network or a note; the
// count and page), then the list, the pager, and a row of buttons above the tab bar. Fewer than three rows squeeze
// shorter, with the value moving right of the name.
typedef struct {
    int cur_y, note_y, list_y, row_h, rows, pager_y;
} net_geo_t;
#define NET_BTN_Y TR_BOTTOM_BUTTON_Y(true)
#define NET_CUR_H TR_S(52)
#define NET_TEXT_PX TR_S(26)

static net_geo_t net_geo(void) {
    net_geo_t g;
    g.cur_y = TR_HEAD_BOTTOM;
    g.note_y = g.cur_y + NET_CUR_H + TR_S(10);
    g.list_y = g.note_y + TR_S(40);
    g.pager_y = NET_BTN_Y - TR_S(80);
    const int room = g.pager_y - TR_S(24) - g.list_y;
    g.row_h = TR_S(94);
    g.rows = room / g.row_h;
    if (g.rows < 3) {
        g.row_h = TR_S(64);
        g.rows = room / g.row_h;
    }
    if (g.rows > NETWORK_ROWS_MAX) g.rows = NETWORK_ROWS_MAX;
    if (g.rows < 1) g.rows = 1;
    return g;
}

static int network_rows(void) { return net_geo().rows; }

// 遗忘确认：从顶上落下的白条，下面页面压暗。/ The forget confirmation: a white band dropping from the top over the
// dimmed page.
#define FORGET_H TR_S(540)
#define FORGET_BTN_Y (FORGET_H - TR_S(40) - TR_BUTTON_H)

// 当前网络那一行右边的小按钮：连接已保存（传书）或测试连接（设置）。/ The small button right of the current network
// line: join the saved network (transfer) or test it (Settings).
static const char* current_label(void) { return s_manage ? T("测试连接") : T("连接已保存"); }

static EpdRect current_pill_rect(const net_geo_t* g) {
    const int w = ttf_text_width_px(NET_TEXT_PX, current_label()) + TR_S(48);
    return (EpdRect){TR_W - TR_MARGIN - w, g->cur_y, w, NET_CUR_H};
}

// 选网页的控件：行 0..5，当前网络的小按钮 6，翻页 7、9，重新扫描 8，页头返回 10，已保存的网络 11；遗忘确认时
// 11、12 是确认条里的两个按钮。
// Network list controls: rows 0..5, the current-network button 6, pager 7 and 9, rescan 8, header back 10, saved
// networks 11; while confirming a forget, 11 and 12 are the band's two buttons.
static EpdRect network_control_rect(int id) {
    const net_geo_t g = net_geo();
    if (id < NETWORK_ROWS_MAX) return (EpdRect){0, g.list_y + id * g.row_h, TR_W, g.row_h};
    if (id == 6) return current_pill_rect(&g);
    if (id == 7) return (EpdRect){0, g.pager_y - TR_S(20), TR_W / 2 - TR_S(40), TR_S(90)};
    if (id == 9) return (EpdRect){TR_W / 2 + TR_S(40), g.pager_y - TR_S(20), TR_W / 2 - TR_S(40), TR_S(90)};
    if (id == 10) return head_rect();
    if (s_forget_confirm && (id == 11 || id == 12)) return button_rect(FORGET_BTN_Y, 2, id - 11);
    const int n = s_known_count ? 2 : 1;   // [已保存的网络] 重新扫描 / [saved networks] rescan
    if (id == 11) return button_rect(NET_BTN_Y, n, 0);
    if (id == 8) return button_rect(NET_BTN_Y, n, n - 1);
    return (EpdRect){0, 0, 0, 0};
}

// 已保存的网络页：行 0..5，行里右边的“忘记”是 20..25，翻页 7、9，页头返回 10；底部没有按钮。/ Saved-networks view:
// rows 0..5, the "forget" button at each row's right is 20..25, pager 7 and 9, header back 10; no bottom buttons.
static EpdRect saved_control_rect(int id) {
    if (id >= 20) {
        const EpdRect row = network_control_rect(id - 20);
        const int w = ttf_text_width_px(NET_TEXT_PX, T("忘记")) + TR_S(48);
        const int h = TR_S(56) < row.height - TR_S(8) ? TR_S(56) : row.height - TR_S(8);
        return (EpdRect){TR_W - TR_MARGIN - w, row.y + (row.height - h) / 2, w, h};
    }
    if (!s_forget_confirm && (id == 8 || id == 11)) return (EpdRect){0, 0, 0, 0};
    return network_control_rect(id);
}

// 密码页整屏不带标签栏（和设置里代理的输入页一样）：网络名、说明和“保存这个网络”、输入框、四行字符键和一行模式键、
// 提示，最下面取消 / 显示 / 连接。键高按剩下的高度算。
// The password view takes the whole screen without the tab bar (like the proxy editor in Settings): the network name,
// the caption with "save this network", the field, four character rows and a mode row, the message, then cancel /
// show / connect at the bottom. Key height follows the room left.
typedef struct {
    int name, caption, keys, key_h, key_pitch, mode, mode_h, msg, bar;
    EpdRect field;
} pw_geo_t;

static pw_geo_t pw_geo(void) {
    pw_geo_t g;
    g.name = TR_HEAD_BOTTOM;
    g.caption = g.name + TR_S(52);
    g.field = (EpdRect){TR_MARGIN, g.caption + TR_S(44), ui_content_width(), TR_S(80)};
    g.keys = g.field.y + g.field.height + TR_S(20);
    g.bar = TR_BOTTOM_BUTTON_Y(false);
    // 四行字符键和一行模式键等高；放不下时一起变矮。/ The four character rows and the mode row share one height; they
    // all get shorter when room runs out.
    const int limit = g.bar - TR_S(32) - UI_PX_CAPTION;
    const int fit = (limit - g.keys - 4 * TR_S(10) - TR_S(20)) / 5;
    g.key_h = TR_S(84) < fit ? TR_S(84) : fit;
    g.key_pitch = g.key_h + TR_S(10);
    g.mode = g.keys + 4 * g.key_pitch + TR_S(4);
    g.mode_h = g.key_h;
    g.msg = g.mode + g.mode_h + TR_S(16);
    return g;
}

#define SAVE_BOX UI_S(28)   // “保存这个网络”的方框边长 / Side of the "save this network" box

// 密码页的控件：字符键 0..39，模式键 40..43，底部按钮 44..46，“保存这个网络” 47，页头返回 48。/ Password view
// controls: character keys 0..39, mode keys 40..43, bottom buttons 44..46, "save this network" 47, header back 48.
static EpdRect password_control_rect(int id) {
    const pw_geo_t g = pw_geo();
    if (id == 47) {
        const int w = SAVE_BOX + UI_S(10) + ttf_text_width_px(UI_PX_CAPTION, T("保存这个网络")) + UI_S(8);
        return (EpdRect){ui_content_right() - w, g.caption - UI_S(10), w, UI_S(48)};
    }
    if (id == 48) return head_rect();
    if (id < 40) {
        const int gap = 6;
        int width = (ui_content_width() - 9 * gap) / 10;
        return (EpdRect){UI_MARGIN + (id % 10) * (width + gap), g.keys + (id / 10) * g.key_pitch, width, g.key_h};
    }
    if (id < 44) return ui_row_rect(id - 40, 4, g.mode, g.mode_h);
    return button_rect(g.bar, 3, id - 44);
}

static const char* keyboard_chars(void) {
    static const char* const keys[] = {
        "1234567890" "qwertyuiop" "asdfghjkl-" "zxcvbnm,./",
        "1234567890" "QWERTYUIOP" "ASDFGHJKL-" "ZXCVBNM,./",
        "!\"#$%&'()*" "+,-./:;<=>" "?@[\\]^_`{|" "}~01234567",
    };
    return keys[s_keyboard_mode];
}

// 选网页：当前网络和小按钮、提示、网络列表（当前的粗黑，不支持的灰），翻页，底部“已保存的网络”和“重新扫描”。
// The network list: the current network with its small button, the note, the networks (current bold black,
// unsupported gray), the pager, and "saved networks" and "rescan" at the bottom.
static void draw_networks(uint8_t* fb) {
    const net_geo_t g = net_geo();
    const char* crumb = s_manage ? T("设置") : T("传书");
    tr_header(fb, crumb, networks_title());
    head_note(fb, crumb, s_manage ? T("只支持 2.4 GHz 网络，保存的网络加密存在 TF 卡") : T("选择 2.4 GHz 网络，连接后同网传书"));
    // 有当前网络或保存过网络时写当前网络名；当前网络右边是连接 / 测试的小按钮。/ With a current or saved network the
    // current name is shown, with the join / test button to its right.
    char saved[64];
    if (!(s_saved_configured || s_known_count)) snprintf(saved, sizeof(saved), "%s", T("尚未保存 WiFi，点下方网络配网"));
    else if (s_saved_configured) snprintf(saved, sizeof(saved), T("当前网络：%s"), s_saved_ssid);
    else snprintf(saved, sizeof(saved), T("当前网络：无"));
    int right = TR_W - TR_MARGIN;
    if (s_saved_configured) {
        const EpdRect pill = current_pill_rect(&g);
        tr_pill(fb, pill, current_label(), s_pressed == 6, NET_TEXT_PX);
        right = pill.x - TR_S(16);
    }
    // 先缩小（最小 20），还放不下再截断。/ Shrink first (down to 20), then cut.
    int name_px = NET_TEXT_PX;
    while (name_px > TR_S(20) && ttf_text_width_px(name_px, saved) > right - TR_MARGIN) --name_px;
    tr_fit(saved, name_px, right - TR_MARGIN);
    tr_text_dim(fb, TR_MARGIN, g.cur_y + (NET_CUR_H - name_px) / 2 - TR_S(2), name_px, saved, EPD_DRAW_ALIGN_LEFT);
    const unsigned pages = s_network_count ? (unsigned)((s_network_count + g.rows - 1) / g.rows) : 1;
    char count[64];
    snprintf(count, sizeof(count), T("%u 个网络 · 第 %u/%u 页"), (unsigned)s_network_count,
             (unsigned)s_network_page + 1, pages);
    // 提示可能带连不上的原因，按屏宽截断。/ The note may carry a failure reason; cut it to the screen width.
    char note[sizeof(s_network_message)];
    snprintf(note, sizeof(note), "%s", s_scan_pending ? T("正在扫描，请稍候…") : s_network_message[0] ? s_network_message : count);
    fit_label(note, NET_TEXT_PX, ui_content_width());
    tr_text_dim(fb, TR_MARGIN, g.note_y, NET_TEXT_PX, note, EPD_DRAW_ALIGN_LEFT);
    const int shown = (int)(s_network_count - s_network_page * g.rows);
    if (s_network_count) tr_item_rules(fb, g.list_y, g.row_h, shown < g.rows ? shown : g.rows);
    for (int row = 0; row < g.rows; ++row) {
        size_t index = s_network_page * g.rows + row;
        if (index >= s_network_count) break;
        const read_pico_transfer_network_t* network = &s_networks[index];
        const EpdRect rect = network_control_rect(row);
        if (s_pressed == row) pressed_bar(fb, rect);
        char detail[64];
        snprintf(detail, sizeof(detail), "%d dBm · %s", network->rssi,
                 s_net_current[index] ? T("当前") : s_net_saved[index] ? T("已保存") :
                 !network->supported ? T("暂不支持") : network->requires_password ? T("需要密码") : T("开放网络"));
        list_item(fb, rect.y, rect.height, network->ssid, detail, TR_W - TR_MARGIN, s_net_current[index],
                  !network->supported);
    }
    tr_pager(fb, g.pager_y, (int)s_network_page, (int)pages);
    const char* labels[2];
    bool filled[2];
    int n = 0;
    if (s_known_count) {
        labels[n] = T("已保存的网络");
        filled[n++] = s_pressed == 11;
    }
    labels[n] = T("重新扫描");
    filled[n++] = s_pressed == 8;
    tr_buttons(fb, NET_BTN_Y, labels, filled, n);
}

// 遗忘确认条：问一句、网络名、说明和结果，主要操作“确认遗忘”在左、黑底，“取消”在右。/ The forget band: the
// question, the network name, the note and the outcome; the main action "confirm" sits left in black, "cancel" right.
static void draw_forget(uint8_t* fb) {
    // 下面的页面压暗，只是提示它点不到。/ Dim the page underneath to show it is out of reach.
    for (int y = FORGET_H; y < TR_H; y += 2)
        for (int x = (y / 2) % 2; x < TR_W; x += 2) epd_draw_pixel(x, y, 0x80, fb);
    const int y = tr_band(fb, FORGET_H);
    tr_message(fb, TR_MARGIN, y, y, ui_content_width(), TR_S(44), T("遗忘已保存网络？"), EPD_DRAW_ALIGN_LEFT, true);
    char name[33];
    snprintf(name, sizeof(name), "%s", s_forget_ssid);
    fit_label(name, TR_S(34), ui_content_width());
    tr_text(fb, TR_MARGIN, y + TR_S(104), TR_S(34), name, EPD_DRAW_ALIGN_LEFT, false);
    tr_wrap(fb, TR_MARGIN, y + TR_S(160), ui_content_width(), TR_S(28), TR_S(40), T("仅清除 WiFi 连接信息，不影响图书"), 2);
    char msg[sizeof(s_network_message)];
    snprintf(msg, sizeof(msg), "%s", s_network_message);
    fit_label(msg, NET_TEXT_PX, ui_content_width());
    tr_text_dim(fb, TR_MARGIN, y + TR_S(250), NET_TEXT_PX, msg, EPD_DRAW_ALIGN_LEFT);
    const char* labels[2] = {T("确认遗忘"), T("取消")};
    const bool filled[2] = {true, s_pressed == 12};
    tr_buttons(fb, FORGET_BTN_Y, labels, filled, 2);
}

// 上次连上是什么时候；时间没对过就不写。/ When it last joined; nothing before the clock is set.
static void last_ok_label(uint32_t last_ok, char* out, size_t cap) {
    out[0] = 0;
    if (!last_ok || !tr_net_time_valid()) return;
    const time_t then = (time_t)last_ok, now = time(NULL);
    struct tm a, b;
    localtime_r(&then, &a);
    localtime_r(&now, &b);
    const long days = (long)((now - then) / 86400);
    if (a.tm_year == b.tm_year && a.tm_yday == b.tm_yday) snprintf(out, cap, T("今天"));
    else if (days < 30) snprintf(out, cap, T("%ld 天前"), days < 1 ? 1 : days);
    else snprintf(out, cap, "%04d-%02d-%02d", a.tm_year + 1900, a.tm_mon + 1, a.tm_mday);
}

// 已保存的网络：说明、数量和页码，每行网络名（当前的粗黑）和状态，右边一个“忘记”小按钮，下面翻页。
// Saved networks: the note, the count and page, then each network (current bold black) with its state and a small
// "forget" button on the right, the pager below.
static void draw_saved(uint8_t* fb) {
    const net_geo_t g = net_geo();
    tr_header(fb, networks_title(), T("已保存的网络"));
    char info[96];
    snprintf(info, sizeof(info), "%s", tr_wifi_card_ok() ? T("点网络名连接，点忘记删除") : T("插入 TF 卡可保存多个网络"));
    fit_label(info, NET_TEXT_PX, ui_content_width());
    tr_text_dim(fb, TR_MARGIN, g.cur_y + (NET_CUR_H - NET_TEXT_PX) / 2 - TR_S(2), NET_TEXT_PX, info, EPD_DRAW_ALIGN_LEFT);
    const int pages = s_known_count ? (s_known_count + g.rows - 1) / g.rows : 1;
    char note[sizeof(s_network_message)];
    if (s_network_message[0]) snprintf(note, sizeof(note), "%s", s_network_message);
    else snprintf(note, sizeof(note), T("%d 个网络 · 第 %d/%d 页"), s_known_count, s_known_page + 1, pages);
    fit_label(note, NET_TEXT_PX, ui_content_width());
    tr_text_dim(fb, TR_MARGIN, g.note_y, NET_TEXT_PX, note, EPD_DRAW_ALIGN_LEFT);
    const int shown = s_known_count - s_known_page * g.rows;
    if (s_known_count) tr_item_rules(fb, g.list_y, g.row_h, shown < g.rows ? shown : g.rows);
    for (int row = 0; row < g.rows; ++row) {
        const int index = s_known_page * g.rows + row;
        if (index >= s_known_count) break;
        const tr_wifi_item_t* item = &s_known[index];
        const EpdRect rect = saved_control_rect(row), forget = saved_control_rect(20 + row);
        if (s_pressed == row) pressed_bar(fb, rect);
        const int right = forget.x - TR_S(20);
        char when[48], detail[96];
        last_ok_label(item->last_ok, when, sizeof(when));
        const char* state = item->current ? (item->saved ? T("当前") : T("当前 · 未保存")) : when;
        const bool away = !s_scan_pending && scan_index(item->ssid) < 0;
        snprintf(detail, sizeof(detail), "%s%s%s", state, state[0] && away ? " · " : "", away ? T("不在范围内") : "");
        fit_label(detail, TR_ITEM_SUB_PX, right - TR_MARGIN);
        list_item(fb, rect.y, rect.height, item->ssid, detail, right, item->current, false);
        tr_pill(fb, forget, T("忘记"), s_pressed == 20 + row, NET_TEXT_PX);
    }
    tr_pager(fb, g.pager_y, s_known_page, pages);
}

// 密码页：整屏，不带标签栏。/ The password view: the whole screen, no tab bar.
static void draw_password(uint8_t* fb) {
    tr_header(fb, networks_title(), T("WiFi 密码"));
    head_note(fb, networks_title(), T("输入完成后点连接，连上后才保存"));
    char name[33];
    snprintf(name, sizeof(name), "%s", s_selected.ssid);
    fit_label(name, UI_PX_BODY, ui_content_width());
    const pw_geo_t g = pw_geo();
    ui_text(fb, UI_MARGIN, g.name, UI_PX_BODY, name, EPD_DRAW_ALIGN_LEFT, false);
    char caption[80];
    size_t len = strlen(s_password);
    snprintf(caption, sizeof(caption), "%s · %u/%u", s_selected.requires_password ? T("密码") : T("开放网络，无需密码"), (unsigned)len, PASSWORD_MAX);
    // 说明文字给右边的“保存这个网络”让出位置。/ The caption leaves room for "save this network" on the right.
    const EpdRect save = password_control_rect(47);
    fit_label(caption, UI_PX_CAPTION, save.x - UI_S(12) - UI_MARGIN);
    tr_text_dim(fb, UI_MARGIN, g.caption, UI_PX_CAPTION, caption, EPD_DRAW_ALIGN_LEFT);
    // “保存这个网络”：方框打勾时填黑。/ "Save this network": the box is filled black when checked.
    const EpdRect box = {save.x + UI_S(4), save.y + (save.height - SAVE_BOX) / 2, SAVE_BOX, SAVE_BOX};
    ui_draw_round_rect(fb, box, TR_S(5), UI_GRAY_BLACK);
    ui_draw_round_rect(fb, ui_inset_rect(box, 1), TR_S(5) - 1, UI_GRAY_BLACK);
    if (s_save_checked) ui_fill_round_rect(fb, ui_inset_rect(box, UI_S(6)), TR_S(3), UI_GRAY_BLACK);
    ui_text_vc(fb, box.x + SAVE_BOX + UI_S(10), save.y + save.height / 2, UI_PX_CAPTION, T("保存这个网络"),
               EPD_DRAW_ALIGN_LEFT, false);
    // K 版输入框：圆角细框。/ K-style text field: a rounded hairline frame.
    const EpdRect field = g.field;
    tr_field(fb, field);
    char shown[PASSWORD_MAX + 1];
    if (s_password_visible) memcpy(shown, s_password, len + 1);
    else { memset(shown, '*', len); shown[len] = 0; }
    const char* tail = shown;
    while (*tail && ttf_text_width_px(UI_PX_BODY, tail) > field.width - 2 * UI_PAD) ++tail;
    ui_text_vc(fb, field.x + UI_PAD, field.y + field.height / 2, UI_PX_BODY, tail, EPD_DRAW_ALIGN_LEFT, false);
    const char* keys = keyboard_chars();
    for (int i = 0; i < 40; ++i) {
        char label[2] = {keys[i], 0};
        provisioning_button(fb, password_control_rect(i), label, i);
    }
    provisioning_button(fb, password_control_rect(40), s_keyboard_mode == 1 ? "abc" : "ABC", 40);
    provisioning_button(fb, password_control_rect(41), s_keyboard_mode == 2 ? T("字母") : "#+=", 41);
    provisioning_button(fb, password_control_rect(42), T("空格"), 42);
    provisioning_button(fb, password_control_rect(43), T("退格"), 43);
    char msg[sizeof(s_network_message)];
    snprintf(msg, sizeof(msg), "%s", s_network_message[0] ? s_network_message : T("支持字母、数字、符号和空格"));
    fit_label(msg, UI_PX_CAPTION, ui_content_width());
    ui_text(fb, UI_MARGIN, g.msg, UI_PX_CAPTION, msg, EPD_DRAW_ALIGN_LEFT, false);
    // 主要操作“连接”黑底。/ The main action "connect" is black.
    const char* labels[3] = {T("取消"), s_password_visible ? T("隐藏") : T("显示"), T("连接")};
    const bool filled[3] = {s_pressed == 44, s_pressed == 45, true};
    tr_buttons(fb, g.bar, labels, filled, 3);
}

static void queue_network_start(read_pico_transfer_mode_t mode) {
    s_mode = mode;
    s_qr_url = mode == READ_PICO_TRANSFER_MODE_STA;
    clear_qr();
    s_view = TRANSFER_HOME;
    s_forget_confirm = false;
    s_scan_pending = false;
    s_pressed = -1;
    clear_password();
    memset(&s_status, 0, sizeof(s_status));
    s_status.mode = s_mode;
    read_pico_transfer_get_current_wifi(s_status.wifi_ssid, &s_status.wifi_configured, NULL);
    s_start_pending = true;
}

static bool enter_networks(void) {
    if (!read_pico_transfer_try_stop_if_idle()) return false;
    stop_session();
    s_start_pending = false;
    s_view = TRANSFER_NETWORKS;
    s_forget_confirm = false;
    s_network_count = s_network_page = 0;
    s_scan_pending = true;
    s_network_message[0] = 0;
    refresh_known();
    clear_password();
    return true;
}

// 连一个网络。设置里下一轮试连，连上再按 save 写；传书里先设成临时网络再开传书，连上后由 on_tick 按 save 写。
// 返回 false 表示凭据不合格。
// Join a network. In Settings it is tried next tick and written per save once joined; in transfer it becomes the
// temporary network, transfer starts, and on_tick writes it per save once joined. False means invalid credentials.
static bool connect_network(const char* ssid, const char* pass, bool save, bool from_saved) {
    if (s_manage) {
        snprintf(s_try_ssid, sizeof(s_try_ssid), "%s", ssid);
        snprintf(s_try_pass, sizeof(s_try_pass), "%s", pass);
        s_try_save = save;
        s_try_from_saved = from_saved;
        s_try_pending = true;
        snprintf(s_network_message, sizeof(s_network_message), T("正在连接 %s…"), ssid);
        return true;
    }
    clear_sta();
    // 点的就是当前网络：直接连。/ The current network was tapped: just join it.
    if (!(s_saved_configured && !strcmp(ssid, s_saved_ssid))) {
        if (tr_wifi_use_once(ssid, pass) != ESP_OK) return false;
        snprintf(s_sta_ssid, sizeof(s_sta_ssid), "%s", ssid);
        snprintf(s_sta_pass, sizeof(s_sta_pass), "%s", pass);
        s_sta_save = save;
        s_sta_pending = true;
    }
    queue_network_start(READ_PICO_TRANSFER_MODE_STA);
    return true;
}

// 点了一个保存过的网络：取出密码直接连；取不到就当新网络输密码。/ A saved network was tapped: fetch its password and
// join; without one, ask for the password like a new network.
static void connect_saved(const read_pico_transfer_network_t* net) {
    s_selected = *net;
    char pass[PASSWORD_MAX + 1];
    if (tr_wifi_take(net->ssid, pass)) {
        connect_network(net->ssid, pass, true, true);
    } else {
        clear_password();
        s_network_message[0] = 0;
        s_keyboard_mode = 0;
        s_save_checked = true;
        s_view = TRANSFER_PASSWORD;
    }
    wipe(pass, sizeof(pass));
}

// 设置里试连的结果。/ The outcome of a Settings connection attempt.
static void finish_try(void) {
    tr_net_fail_t why = TR_NET_FAIL_OTHER;
    const esp_err_t err = tr_net_try(s_try_ssid, s_try_pass, 20000, &why);
    if (err == ESP_OK) {
        const esp_err_t saved = s_try_save ? tr_wifi_commit(s_try_ssid, s_try_pass)
                                           : tr_wifi_use_once(s_try_ssid, s_try_pass);
        snprintf(s_network_message, sizeof(s_network_message), "%s", saved != ESP_OK ? T("已连上，但保存失败") :
                 s_try_save ? T("已连接并保存") : T("已连接（未保存，重启后失效）"));
        clear_password();
        if (s_view == TRANSFER_PASSWORD) s_view = TRANSFER_NETWORKS;
        refresh_known();
    } else if (err == ESP_ERR_INVALID_STATE) {
        snprintf(s_network_message, sizeof(s_network_message), T("后台正在联网，稍后再试"));
    } else if (why == TR_NET_FAIL_AUTH && s_try_from_saved) {
        // 保存的密码对不上：多半路由器改了密码，进密码页重输。/ The saved password failed, most likely changed on the
        // router: ask for it again.
        const int i = scan_index(s_try_ssid);
        if (i >= 0) s_selected = s_networks[i];
        else {
            memset(&s_selected, 0, sizeof(s_selected));
            snprintf(s_selected.ssid, sizeof(s_selected.ssid), "%s", s_try_ssid);
            s_selected.supported = s_selected.requires_password = true;
        }
        clear_password();
        s_keyboard_mode = 0;
        s_save_checked = true;
        s_view = TRANSFER_PASSWORD;
        snprintf(s_network_message, sizeof(s_network_message), T("密码可能已更改，请重新输入"));
    } else if (why == TR_NET_FAIL_AUTH) {
        snprintf(s_network_message, sizeof(s_network_message), T("密码不对，请重新输入"));
    } else {
        snprintf(s_network_message, sizeof(s_network_message), T("连接失败，请靠近路由器后重试"));
    }
    clear_try();
}

// 提示页先呈现，下一轮才同步扫描；输入页不轮询已停服的传书状态。
// Present the scan notice first, scan synchronously next tick, and do not poll stopped transfer state in the editor.
static app_redraw_t network_ui_tick(app_ctx_t* ctx) {
    if (s_test_pending && !ctx->consumed) {
        s_test_pending = false;
        // 网络名上一行已经写着，这里只写结果。/ The network name is on the line above; show only the outcome.
        tr_net_test(20000, s_network_message, sizeof(s_network_message));
        s_pressed = -1;
        return APP_REDRAW_PAGE;
    }
    if (s_try_pending && !ctx->consumed) {
        s_try_pending = false;
        finish_try();
        s_pressed = -1;
        return APP_REDRAW_PAGE;
    }
    if (s_view != TRANSFER_NETWORKS || s_forget_confirm || !s_scan_pending || ctx->consumed) return APP_REDRAW_NONE;
    s_scan_pending = false;
    s_network_count = s_network_page = 0;
    // 后台任务做完还留着的 Wi-Fi 先断开，才能扫描。/ Drop Wi-Fi lingering after a background job before scanning.
    tr_net_idle_off();
    esp_err_t err = read_pico_transfer_scan_wifi(s_networks, &s_network_count);
    if (err != ESP_OK) {
        s_network_count = 0;
        snprintf(s_network_message, sizeof(s_network_message), T("扫描失败，请点重新扫描"));
    }
    else if (!s_network_count) snprintf(s_network_message, sizeof(s_network_message), T("未发现网络，请靠近路由器后重扫"));
    else s_network_message[0] = 0;
    refresh_known();
    s_pressed = -1;
    return APP_REDRAW_PAGE;
}

static EpdRect view_rect(int id) {
    if (s_forget_confirm) return network_control_rect(id);
    if (s_view == TRANSFER_PASSWORD) return password_control_rect(id);
    return s_view == TRANSFER_SAVED ? saved_control_rect(id) : network_control_rect(id);
}

static int provisioning_hit(uint16_t x, uint16_t y) {
    if (s_forget_confirm) {
        for (int i = 11; i <= 12; ++i) if (ui_rect_hit(network_control_rect(i), x, y)) return i;
        return -1;
    }
    if (s_try_pending || s_test_pending) return -1;
    if (s_view == TRANSFER_PASSWORD) {
        for (int i = 0; i <= 48; ++i) if (ui_rect_hit(password_control_rect(i), x, y)) return i;
    } else if (s_view == TRANSFER_SAVED) {
        for (int row = 0; row < NETWORK_ROWS && s_known_page * NETWORK_ROWS + row < s_known_count; ++row) {
            // 行里的“忘记”先于整行。/ A row's forget button wins over the row.
            if (ui_rect_hit(saved_control_rect(20 + row), x, y)) return 20 + row;
            if (ui_rect_hit(saved_control_rect(row), x, y)) return row;
        }
        for (int i = 7; i <= 10; ++i) if (i != 8 && ui_rect_hit(saved_control_rect(i), x, y)) return i;
    } else {
        for (int i = 0; i < 12; ++i) {
            if (i < NETWORK_ROWS_MAX && (i >= NETWORK_ROWS || s_scan_pending ||
                                         s_network_page * NETWORK_ROWS + i >= s_network_count)) continue;
            if ((i == 6 && !s_saved_configured) || (i == 11 && !s_known_count)) continue;
            if (ui_rect_hit(network_control_rect(i), x, y)) return i;
        }
    }
    return -1;
}

static app_redraw_t saved_action(int id) {
    s_network_message[0] = 0;
    if (id >= 20) {
        snprintf(s_forget_ssid, sizeof(s_forget_ssid), "%s", s_known[s_known_page * NETWORK_ROWS + id - 20].ssid);
        s_forget_confirm = true;
    } else if (id < NETWORK_ROWS_MAX) {
        const tr_wifi_item_t* item = &s_known[s_known_page * NETWORK_ROWS + id];
        const int i = scan_index(item->ssid);
        if (i < 0) snprintf(s_network_message, sizeof(s_network_message), T("%s 不在范围内"), item->ssid);
        else connect_saved(&s_networks[i]);
    } else if (id == 7 && s_known_page) --s_known_page;
    else if (id == 9 && (s_known_page + 1) * NETWORK_ROWS < s_known_count) ++s_known_page;
    else if (id == 10) s_view = TRANSFER_NETWORKS;
    return APP_REDRAW_PAGE;
}

static app_redraw_t provisioning_action(int id) {
    if (s_forget_confirm) {
        if (id == 12) { s_forget_confirm = false; s_network_message[0] = 0; }
        else if (id == 11) {
            esp_err_t err = tr_wifi_forget(s_forget_ssid);
            if (err == ESP_OK) {
                s_forget_confirm = false;
                refresh_known();
                if (!s_known_count) s_view = TRANSFER_NETWORKS;
                snprintf(s_network_message, sizeof(s_network_message), T("已遗忘网络"));
            } else snprintf(s_network_message, sizeof(s_network_message), T("遗忘失败，请重试或取消"));
        }
        return APP_REDRAW_PAGE;
    }
    if (s_view == TRANSFER_SAVED) return saved_action(id);
    if (s_view == TRANSFER_NETWORKS) {
        if (id < NETWORK_ROWS_MAX) {
            const size_t index = s_network_page * NETWORK_ROWS + id;
            s_selected = s_networks[index];
            if (!s_selected.supported) {
                snprintf(s_network_message, sizeof(s_network_message), T("此网络认证暂不支持，请选择其他网络"));
                return APP_REDRAW_PAGE;
            }
            if (s_net_saved[index]) {
                connect_saved(&s_networks[index]);
                return APP_REDRAW_PAGE;
            }
            clear_password();
            s_network_message[0] = 0;
            s_keyboard_mode = 0;
            s_save_checked = true;
            s_view = TRANSFER_PASSWORD;
        } else if (id == 6) {
            if (s_manage) start_test();
            else queue_network_start(READ_PICO_TRANSFER_MODE_STA);
        }
        else if (id == 7 && s_network_page) --s_network_page;
        else if (id == 8) { s_scan_pending = true; s_network_message[0] = 0; }
        else if (id == 9 && (s_network_page + 1) * NETWORK_ROWS < s_network_count) ++s_network_page;
        else if (id == 10) {
            if (s_manage) { s_leave = true; return APP_REDRAW_NONE; }
            queue_network_start(s_mode);
        }
        else if (id == 11) { s_view = TRANSFER_SAVED; s_known_page = 0; s_network_message[0] = 0; }
        return APP_REDRAW_PAGE;
    }
    size_t len = strlen(s_password);
    if (id < 40 || id == 42) {
        if (len < PASSWORD_MAX) {
            s_password[len] = id == 42 ? ' ' : keyboard_chars()[id];
            s_password[len + 1] = 0;
            s_network_message[0] = 0;
        } else snprintf(s_network_message, sizeof(s_network_message), T("密码最多 64 个字符"));
    } else if (id == 40) s_keyboard_mode = s_keyboard_mode == 1 ? 0 : 1;
    else if (id == 41) s_keyboard_mode = s_keyboard_mode == 2 ? 0 : 2;
    else if (id == 43) { if (len) s_password[len - 1] = 0; s_network_message[0] = 0; }
    else if (id == 44 || id == 48) { clear_password(); s_network_message[0] = 0; s_view = TRANSFER_NETWORKS; return APP_REDRAW_PAGE; }
    else if (id == 45) s_password_visible = !s_password_visible;
    else if (id == 47) s_save_checked = !s_save_checked;
    else if (id == 46) {
        if (s_selected.requires_password && len < 8) {
            snprintf(s_network_message, sizeof(s_network_message), T("加密网络密码至少 8 个字符"));
        } else if (connect_network(s_selected.ssid, s_selected.requires_password ? s_password : "", s_save_checked,
                                   false)) {
            return APP_REDRAW_PAGE;
        } else {
            snprintf(s_network_message, sizeof(s_network_message), T("密码须 8～63 字符或 64 位十六进制"));
        }
    }
    return APP_REDRAW_AREA;
}

static app_redraw_t provisioning_gesture(app_ctx_t* ctx, const ui_gesture_event_t* ev) {
    int old = s_pressed;
    int origin = provisioning_hit(ev->x0, ev->y0);
    s_pressed = ev->type == UI_GESTURE_PRESS ? origin : -1;
    bool action = ev->type == UI_GESTURE_TAP && old >= 0 && old == origin && provisioning_hit(ev->x, ev->y) == origin;
    EpdRect old_rect = view_rect(old >= 0 ? old : origin >= 0 ? origin : 0);
    if (action) {
        app_redraw_t redraw = provisioning_action(origin);
        if (s_leave) {
            s_leave = false;
            ctx->request_return = true;
            return APP_REDRAW_NONE;
        }
        if (redraw == APP_REDRAW_PAGE) return redraw;
        render(ctx, ctx->fb);
        const pw_geo_t g = pw_geo();
        s_area = ui_rect_union(old_rect, (EpdRect){UI_MARGIN, g.caption, ui_content_width(),
                                                   g.msg + UI_PX_CAPTION + UI_S(16) - g.caption});
        s_settle = false;
        return APP_REDRAW_AREA;
    }
    if (old == s_pressed) return APP_REDRAW_NONE;
    render(ctx, ctx->fb);
    s_area = old_rect;
    s_settle = false;
    return APP_REDRAW_AREA;
}

// 主页排布：页头下是“设备热点 / 已有 WiFi”选项排；左栏网络名、口令、网址、提示和切换码按钮，右边二维码；左栏宽度
// 按最长的固定文字算，二维码缩小让位；下面容量一行和传输状态，最下面“停止并返回”。
// Home layout: under the header the "hotspot / existing Wi-Fi" option row; the left column holds the network name,
// password, URL, hint and the code switch, with the QR code on the right; the left column is as wide as its longest
// fixed text and the QR code shrinks to make room; below come the capacity line and the transfer status, with "stop
// and return" at the bottom.
typedef struct {
    int name, pass, url, hint, col, cap;
    EpdRect seg, toggle, qr, status, stop, area;
} home_geo_t;

static home_geo_t home_geo(void) {
    static const char* const CAPTIONS[] = {N_("口令：") READ_PICO_TRANSFER_PASSWORD, N_("设备已连接；手机需同网"),
                                           N_("正在连接已保存网络…"), N_("已保存，尚未连接"), N_("点已有 WiFi 扫描选网"), N_("等待网络地址…")};
    static const char* const HINTS[] = {N_("等待网络连接…"), N_("二维码失败，请手输网址"), N_("扫码打开网页"), N_("扫码连接 WiFi")};
    int col = 350;
    for (size_t i = 0; i < sizeof(CAPTIONS) / sizeof(CAPTIONS[0]); ++i) {
        const int w = ttf_text_width_px(UI_PX_CAPTION, T(CAPTIONS[i]));
        if (w > col) col = w;
    }
    for (size_t i = 0; i < sizeof(HINTS) / sizeof(HINTS[0]); ++i) {
        const int w = ttf_text_width_px(UI_S(24), T(HINTS[i]));
        if (w > col) col = w;
    }
    const int toggle_w = ttf_text_width_px(UI_PX_BTN, T("切换为 WiFi 码")) + 2 * UI_PAD;
    if (toggle_w > col) col = toggle_w;
    // 二维码至少留 160 见方，左栏的长文字缩小字号去适应。/ The QR keeps at least 160 square; long left-column
    // text shrinks to fit.
    const int col_max = ui_content_width() - UI_S(16) - UI_S(160);
    if (col > col_max) col = col_max;
    home_geo_t g;
    g.seg = (EpdRect){TR_MARGIN, TR_HEAD_BOTTOM, ui_content_width(), TR_S(56)};
    const int pitch = UI_PX_CAPTION + UI_S(10);
    g.name = g.seg.y + g.seg.height + TR_S(16);
    g.pass = g.name + pitch;
    g.url = g.pass + pitch;
    g.hint = g.url + pitch;
    int side = ui_content_width() - UI_S(16) - col;
    if (side > 240) side = 240;
    g.qr = (EpdRect){ui_content_right() - side, g.name, side, side};
    g.col = g.qr.x - UI_S(16) - UI_MARGIN;
    g.toggle = (EpdRect){UI_MARGIN, g.hint + UI_S(24), g.col, UI_S(56)};
    int bottom = g.toggle.y + g.toggle.height;
    if (g.qr.y + g.qr.height > bottom) bottom = g.qr.y + g.qr.height;
    // 连接信息铺在浅灰区里，容量行在灰区下面（容量局刷时擦掉的白条碰不到灰区）。/ The connection details sit on a
    // light gray area with the capacity line below it (the white strip a capacity update clears never reaches the area).
    g.area = (EpdRect){TR_MARGIN - TR_S(16), g.name - TR_S(16), ui_content_width() + 2 * TR_S(16),
                       bottom + TR_S(16) - (g.name - TR_S(16))};
    g.cap = bottom + UI_S(34);
    const int top = g.cap + UI_PX_CAPTION + UI_S(16);
    g.stop = button_rect(TR_BOTTOM_BUTTON_Y(false), 1, 0);
    g.status = (EpdRect){UI_MARGIN, top, ui_content_width(), g.stop.y - UI_S(12) - top};
    return g;
}

static EpdRect status_rect(void) { return home_geo().status; }
// 上传按“剩余减预留”算，网页显示和接收检查用的是同一个数。/ Uploads see free space minus the reserve; the page and the
// receive check use the same number.
static uint64_t free_bytes(void* arg) { return book_store_upload_free_bytes(arg); }
static uint64_t s_reserve;
// 剩余和预留一起查好，绘制时不碰 FAT。/ Query free space and the reserve together so drawing never touches FAT.
static void refresh_capacity(void) {
    s_free = book_store_upload_free_bytes(&s_root);
    s_reserve = book_store_upload_reserve(&s_root);
}
static uint64_t reserve_bytes(void* arg) { return book_store_upload_reserve(arg); }

static void draw_capacity(uint8_t* fb) {
    char capacity[96];
    const int y = home_geo().cap;
    ui_clear_rect_fast(fb, (EpdRect){UI_MARGIN, y - UI_S(10), ui_content_width(), UI_S(42)});
    if (s_media_lost) snprintf(capacity, sizeof(capacity), T("TF 卡已移除，原存储已停用"));
    else if (s_root.is_flash) snprintf(capacity, sizeof(capacity), T("内置 · 剩余 %.1f MB · 单文件 ≤ 1 MB"), s_free / 1048576.0);
    else snprintf(capacity, sizeof(capacity), T("TF 卡 · 可上传 %.1f MB（预留 %.0f MB）"), s_free / 1048576.0,
                  s_reserve / 1048576.0);
    const int px = shrink_label(capacity, UI_PX_CAPTION, ui_content_width());
    ui_text(fb, UI_MARGIN, y + (UI_PX_CAPTION - px) / 2, px, capacity, EPD_DRAW_ALIGN_LEFT, false);
}

static void draw_status(uint8_t* fb) {
    EpdRect area = status_rect();
    ui_clear_rect_fast(fb, area);
    const char* state = T("网络已停止");
    if (s_start_pending || s_status.state == READ_PICO_TRANSFER_STARTING) state = T("正在准备传书…");
    else if (s_status.state == READ_PICO_TRANSFER_READY) state = T("等待上传");
    else if (s_status.state == READ_PICO_TRANSFER_UPLOADING) state = T("正在接收");
    else if (s_status.state == READ_PICO_TRANSFER_ERROR) state = s_status.network_ready ? T("上传失败，请重试") : T("连接失败，可重试或切回热点");
    if (s_media_lost) state = T("存储已移除，传书已停止");
    ui_text(fb, area.x, area.y, UI_PX_BODY, state, EPD_DRAW_ALIGN_LEFT, false);
    char line[160];
    if (s_media_lost) snprintf(line, sizeof(line), T("插入 TF 卡后重新进入传书"));
    else if (s_mode == READ_PICO_TRANSFER_MODE_AP)
        snprintf(line, sizeof(line), T("已连接 %u 台 · 已完成 %u 个文件"), s_status.sta_count, s_status.done_count);
    else snprintf(line, sizeof(line), T("同网浏览器上传 · 已完成 %u 个文件"), s_status.done_count);
    // 文件名和字节数并成一行（文件名在左、可截断）。/ The file name and byte count share one line (name on the left,
    // truncatable).
    int y_line = UI_S(46), y_name = UI_S(84), y_track = UI_S(130);
    int y_err = UI_S(150), y_tip1 = UI_S(188), y_tip2 = UI_S(226);
    // 区域矮到放不下错误行时，各行间距按比例收紧（提示行之后再按需省掉）。/ When the area is too short for the
    // error line, every row offset shrinks in proportion (tip lines are dropped afterwards as needed).
    const int need = y_err + UI_PX_CAPTION + UI_S(4);
    if (need > area.height) {
        const int room = area.height - UI_PX_CAPTION - UI_S(4);
        y_line = y_line * room / y_err;
        y_name = y_name * room / y_err;
        y_track = y_track * room / y_err;
        y_tip1 = y_tip1 * room / y_err;
        y_tip2 = y_tip2 * room / y_err;
        y_err = room;
    }
    const int line_px = shrink_label(line, UI_PX_CAPTION, area.width);
    ui_text(fb, area.x, area.y + y_line + (UI_PX_CAPTION - line_px) / 2, line_px, line, EPD_DRAW_ALIGN_LEFT, false);
    char bytes[48];
    snprintf(bytes, sizeof(bytes), "%.1f / %.1f MB", s_status.cur_bytes / 1048576.0, s_status.cur_total / 1048576.0);
    const int name_w = area.width - ttf_text_width_px(UI_PX_BODY, bytes) - UI_S(16);
    snprintf(line, sizeof(line), "%s", s_status.cur_name);
    while (*line && ttf_text_width_px(UI_PX_CAPTION, line) > name_w) {
        size_t n = strlen(line) - 1;
        while (n && ((unsigned char)line[n] & 0xc0) == 0x80) --n;
        line[n] = 0;
    }
    ui_text(fb, area.x, area.y + y_name + UI_S(6), UI_PX_CAPTION, line, EPD_DRAW_ALIGN_LEFT, false);
    ui_text(fb, area.x + area.width, area.y + y_name, UI_PX_BODY, bytes, EPD_DRAW_ALIGN_RIGHT, false);
    EpdRect track = {area.x, area.y + y_track, area.width, UI_S(12)};
    epd_fill_rect(track, UI_GRAY_LIGHT, fb);
    if (s_status.cur_total) {
        uint64_t width = (uint64_t)s_status.cur_bytes * track.width / s_status.cur_total;
        track.width = width > (uint64_t)track.width ? track.width : (int)width;
        epd_fill_rect(track, UI_GRAY_BLACK, fb);
    }
    // 区域放不下的提示行从最后一行起省掉，不压到底部按钮；错误行在前，优先保留；没有错误时提示上移补位。
    // Tip lines that no longer fit are dropped from the last one so nothing reaches the bottom button; the error line
    // comes first and is kept first; without an error the tips move up into its place.
    const int shift = s_status.last_error != ESP_OK ? 0 : y_tip1 - y_err;
    char tip[160];
    if (s_status.last_error != ESP_OK) {
        snprintf(tip, sizeof(tip), "%s", s_status.network_ready ? T("上传未完成，请在浏览器查看原因") : T("检查WiFi配置后重新选择接入方式"));
        fit_label(tip, UI_PX_CAPTION, area.width);
        ui_text(fb, area.x, area.y + y_err, UI_PX_CAPTION, tip, EPD_DRAW_ALIGN_LEFT, false);
    }
    const char* tips[2] = {s_status.state == READ_PICO_TRANSFER_UPLOADING ? T("上传完成后可切换接入方式") : T("离开本页会断开网络"),
                           T("同名文件上传后将覆盖")};
    const int tip_y[2] = {y_tip1 - shift, y_tip2 - shift};
    for (int i = 0; i < 2; i++) {
        if (tip_y[i] + UI_PX_CAPTION + UI_S(4) > area.height) break;
        snprintf(tip, sizeof(tip), "%s", tips[i]);
        fit_label(tip, UI_PX_CAPTION, area.width);
        ui_text(fb, area.x, area.y + tip_y[i], UI_PX_CAPTION, tip, EPD_DRAW_ALIGN_LEFT, false);
    }
}

// 主页控件：选项排两格 0、1，停止并返回 2，切换码 3，页头返回 4。/ Home controls: the option row's cells 0 and 1,
// stop and return 2, the code switch 3, header back 4.
static EpdRect control_rect(int id) {
    const home_geo_t g = home_geo();
    if (id == 3) return g.toggle;
    if (id == 2) return g.stop;
    if (id == 4) return head_rect();
    const int half = g.seg.width / 2;
    return (EpdRect){g.seg.x + id * half, g.seg.y, id ? g.seg.width - half : half, g.seg.height};
}

static void draw_home(uint8_t* fb) {
    tr_header(fb, T("设置"), T("传书"));
    head_note(fb, T("设置"), T("浏览器上传图书或 TTF 字体"));
    const home_geo_t g = home_geo();
    const char* modes[2] = {T("设备热点"), T("已有 WiFi")};
    tr_segment(fb, g.seg, modes, 2, (int)s_mode);
    tr_surface(fb, g.area);
    char name[64];
    snprintf(name, sizeof(name), "%s", s_mode == READ_PICO_TRANSFER_MODE_AP ? s_status.ssid : s_status.wifi_ssid);
    int name_px = UI_PX_CAPTION;
    int name_width = g.col;
    while (name_px > 12 && ttf_text_width_px(name_px, name) > name_width) --name_px;
    tr_text_on(fb, UI_MARGIN, g.name, name_px, name, EPD_DRAW_ALIGN_LEFT, false, UI_GRAY_BLACK, TR_GRAY_SURFACE);
    char pass_line[64];
    snprintf(pass_line, sizeof(pass_line), "%s" READ_PICO_TRANSFER_PASSWORD, T("口令："));
    const char* pass = s_mode == READ_PICO_TRANSFER_MODE_AP ? pass_line :
                       s_status.network_ready ? T("设备已连接；手机需同网") :
                       s_start_pending || s_status.state == READ_PICO_TRANSFER_STARTING ? T("正在连接已保存网络…") :
                       s_status.wifi_configured ? T("已保存，尚未连接") : T("点已有 WiFi 扫描选网");
    int pass_px = UI_PX_CAPTION;
    while (pass_px > 18 && ttf_text_width_px(pass_px, pass) > g.col) --pass_px;
    tr_text_on(fb, UI_MARGIN, g.pass + (UI_PX_CAPTION - pass_px) / 2, pass_px, pass, EPD_DRAW_ALIGN_LEFT, false,
               UI_GRAY_BLACK, TR_GRAY_SURFACE);
    int url_px = UI_PX_CAPTION;
    while (url_px > 12 && ttf_text_width_px(url_px, s_status.url) > g.col) --url_px;
    tr_text_on(fb, UI_MARGIN, g.url, url_px, s_status.network_ready ? s_status.url : T("等待网络地址…"),
               EPD_DRAW_ALIGN_LEFT, false, UI_GRAY_BLACK, TR_GRAY_SURFACE);
    const char* hint = !s_status.network_ready ? T("等待网络连接…") : !s_qr_ready ? T("二维码失败，请手输网址") :
                       s_qr_url || s_mode == READ_PICO_TRANSFER_MODE_STA ? T("扫码打开网页") : T("扫码连接 WiFi");
    int hint_px = UI_S(24);
    while (hint_px > 18 && ttf_text_width_px(hint_px, hint) > g.col) --hint_px;
    tr_text_on(fb, UI_MARGIN, g.hint, hint_px, hint, EPD_DRAW_ALIGN_LEFT, false, TR_GRAY_SECONDARY, TR_GRAY_SURFACE);
    if (s_mode == READ_PICO_TRANSFER_MODE_AP && s_status.network_ready) {
        const char* label = s_qr_url ? T("切换为 WiFi 码") : T("切换为网页码");
        int px = UI_S(28);
        while (px > 16 && ttf_text_width_px(px, label) > g.toggle.width - TR_S(16)) --px;
        tr_pill(fb, g.toggle, label, s_pressed == 3, px);
    }
    if (s_status.network_ready && s_qr_ready) {
        // 二维码底下垫一块纯白，静区不进灰底。/ A pure white pad under the QR code keeps the quiet zone off the gray.
        epd_fill_rect(ui_inset_rect(g.qr, -TR_S(6)), UI_GRAY_WHITE, fb);
        ui_wifi_qr_draw(fb, g.qr);
    }
    draw_capacity(fb);
    draw_status(fb);
    const char* stop[1] = {T("停止并返回")};
    const bool filled[1] = {s_pressed == 2};
    tr_buttons(fb, g.stop.y, stop, filled, 1);
}

static void render(app_ctx_t* ctx, uint8_t* fb) {
    (void)ctx;
    ui_clear_page(fb);
    tr_status_bar(fb);
    // 传书主页和密码页整屏；选网页和已保存的网络带标签栏。遗忘确认时只画确认条和压暗的空白，底下的列表不画，免得
    // 被确认条截掉一半。
    // The home and password views take the whole screen; the network list and saved networks carry the tab bar. While
    // confirming a forget only the band and the dimmed blank are drawn, not the list underneath, so nothing shows
    // half cut by the band.
    if (s_forget_confirm) {
        tr_tab_bar(fb, TR_TAB_SETTINGS);
        draw_forget(fb);
        return;
    }
    if (s_view == TRANSFER_PASSWORD) { draw_password(fb); return; }
    if (s_view == TRANSFER_SAVED) draw_saved(fb);
    else if (s_view == TRANSFER_NETWORKS) draw_networks(fb);
    else { draw_home(fb); return; }
    tr_tab_bar(fb, TR_TAB_SETTINGS);
}

static void on_enter(app_ctx_t* ctx) {
    (void)ctx;
    // 先关闭卡上字库，再开放替换；主循环的字体重试也会被暂停。
    // Close the card font before allowing replacement; event-loop font retries are suspended too.
    s_font_error = ttf_font_suspend_sd(true);
    display_set_bulk_io(true);
    s_media_lost = false;
    memset(&s_status, 0, sizeof(s_status));
    s_qr_url = s_mode == READ_PICO_TRANSFER_MODE_STA;
    clear_qr();
    memset(&s_root, 0, sizeof(s_root));
    s_heap_before = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    s_internal_before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    s_start_pending = true;
    s_view = TRANSFER_HOME;
    s_forget_confirm = false;
    s_scan_pending = false;
    clear_password();
    s_session_started = false;
    s_pressed = -1;
    s_settle = s_any_changed = false;
    s_status.mode = s_mode;
    read_pico_transfer_get_current_wifi(s_status.wifi_ssid, &s_status.wifi_configured, NULL);
    s_poll_ms = 0;
    s_free = 0;
    if (s_manage) {
        // 直接进选网页并扫描，不开传书服务。/ Go straight to the network list and scan; no transfer service.
        s_start_pending = false;
        s_view = TRANSFER_NETWORKS;
        s_test_pending = s_leave = false;
        s_network_count = s_network_page = 0;
        s_scan_pending = true;
        s_network_message[0] = 0;
        refresh_known();
    }
}

static void stop_session(void) {
    clear_qr();
    // 停服后读最终计数，保留本页跨模式文件变更的记录。
    // Join reception before reading counts and retain file changes across mode switches.
    read_pico_transfer_stop();
    read_pico_transfer_get_status(&s_status);
    if (s_session_started && s_status.changed_count) s_any_changed = true;
    s_session_started = false;
}

// 必须先等待 HTTP 退出，再清除旧根；不会让在途请求写到另一存储。
// Join HTTP before clearing the old root; in-flight requests never move to another storage.
static void transfer_on_media_lost(app_ctx_t* ctx) {
    (void)ctx;
    if (s_root.is_flash || s_manage) return;
    stop_session();
    s_start_pending = s_scan_pending = false;
    s_view = TRANSFER_HOME;
    clear_password();
    s_pressed = -1;
    s_free = 0;
    memset(&s_root, 0, sizeof(s_root));
    s_media_lost = true;
    s_settle = false;
}

static void transfer_on_exit(app_ctx_t* ctx) {
    s_manage = s_test_pending = s_leave = false;
    clear_password();
    clear_try();
    clear_sta();
    s_save_checked = true;
    s_scan_pending = false;
    stop_session();
    // 热点网页可能改了网络，状态栏的名字跟着更新。/ The hotspot web page may have changed the network; update the
    // status-bar name.
    tr_wifi_refresh_name();
    ttf_font_suspend_sd(false);
    display_set_bulk_io(false);
    guard_draw_result(ctx->hl, update_display_white(ctx->hl));
    if (s_any_changed) book_store_notify_changed();
    ESP_LOGI(TAG, "heap before=%u after=%u internal_before=%u internal_after=%u",
             (unsigned)s_heap_before, (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
             (unsigned)s_internal_before, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
}

static app_redraw_t on_tick(app_ctx_t* ctx) {
    if (s_view != TRANSFER_HOME) return network_ui_tick(ctx);
    if (s_start_pending) {
        s_start_pending = false;
        s_sta_joined = false;
        if (s_font_error != ESP_OK) s_font_error = ttf_font_suspend_sd(true);
        esp_err_t err = s_font_error == ESP_OK ? book_store_upload_root(&s_root) : s_font_error;
        if (err == ESP_OK) {
            s_media_lost = false;
            refresh_capacity();
            read_pico_transfer_cfg_t cfg = {.mode = s_mode, .root_dir = s_root.path, .is_flash = s_root.is_flash,
                .font_dir = s_root.is_flash ? NULL : "/sdcard/fonts", .comic_dir = s_root.is_flash ? NULL : COMIC_ROOT,
                .reserve_bytes_cb = reserve_bytes,
                .file_limit = book_store_file_limit(&s_root), .free_bytes_cb = free_bytes, .free_bytes_ctx = &s_root, .file_changed_cb = book_progress_forget};
            // 后台任务做完还留着的 Wi-Fi 先断开，传书才开得起来。/ Drop Wi-Fi lingering after a background job so the
            // transfer service can start.
            tr_net_idle_off();
            err = read_pico_transfer_start(&cfg);
            s_session_started = err == ESP_OK;
            read_pico_transfer_get_status(&s_status);
            if (err == ESP_OK) refresh_capacity();
        }
        s_status.mode = s_mode;
        if (err != ESP_OK) { s_status.state = READ_PICO_TRANSFER_ERROR; s_status.last_error = err; }
        // Treader：书只传到 TF 卡，没卡就提示插卡。/ Treader: uploads go to the TF card only; ask for a card.
        if (err == ESP_ERR_NOT_FOUND || err == ESP_ERR_INVALID_STATE) s_media_lost = true;
        if (err == ESP_OK) prepare_qr();
        else clear_qr();
        ESP_LOGI(TAG, "start root=%s result=%s", s_root.path, esp_err_to_name(err));
        return APP_REDRAW_PAGE;
    }
    if (ctx->consumed || ctx->now_ms - s_poll_ms < 2000) return APP_REDRAW_NONE;
    s_poll_ms = ctx->now_ms;
    read_pico_transfer_service_poll();
    read_pico_transfer_status_t next = {0};
    read_pico_transfer_get_status(&next);
    if (s_status.state == READ_PICO_TRANSFER_ERROR && next.state == READ_PICO_TRANSFER_STOPPED) return APP_REDRAW_NONE;
    bool network_changed = next.network_ready != s_status.network_ready ||
        next.mode != s_status.mode || strcmp(next.ssid, s_status.ssid) ||
        next.wifi_configured != s_status.wifi_configured || strcmp(next.url, s_status.url) ||
        strcmp(next.wifi_ssid, s_status.wifi_ssid);
    if (!network_changed && next.state == s_status.state && next.sta_count == s_status.sta_count &&
        next.cur_bytes == s_status.cur_bytes && next.cur_total == s_status.cur_total &&
        next.done_count == s_status.done_count && next.changed_count == s_status.changed_count && next.last_error == s_status.last_error &&
        !strcmp(next.cur_name, s_status.cur_name)) return APP_REDRAW_NONE;
    s_settle = next.changed_count != s_status.changed_count || next.done_count != s_status.done_count ||
        (s_status.state == READ_PICO_TRANSFER_UPLOADING && next.state != READ_PICO_TRANSFER_UPLOADING);
    s_status = next;
    if (s_mode == READ_PICO_TRANSFER_MODE_STA && next.network_ready && !s_sta_joined) {
        // 连上了：新网络按“保存”写进 NVS 和卡，当前网络补进卡。/ Joined: a new network is written to NVS and the
        // card per "save", the current one is added to the card.
        s_sta_joined = true;
        if (s_sta_pending && s_sta_save) tr_wifi_commit(s_sta_ssid, s_sta_pass);
        else if (!s_sta_pending) tr_wifi_joined_current();
        clear_sta();
    } else if (s_mode == READ_PICO_TRANSFER_MODE_STA && s_sta_pending && next.state == READ_PICO_TRANSFER_ERROR &&
               !next.network_ready) {
        // 新网络没连上：不保留，回到原来的网络。/ The new network failed: drop it and fall back to the previous one.
        clear_sta();
        tr_wifi_use_once(NULL, NULL);
    }
    if (network_changed) prepare_qr();
    if (s_settle) { refresh_capacity(); return APP_REDRAW_FULL; }
    if (network_changed) { refresh_capacity(); return APP_REDRAW_PAGE; }
    draw_status(ctx->fb);
    s_area = status_rect();
    return APP_REDRAW_AREA;
}

static int hit_control(uint16_t x, uint16_t y) {
    if (s_mode == READ_PICO_TRANSFER_MODE_AP && s_status.network_ready && ui_rect_hit(control_rect(3), x, y)) return 3;
    for (int i = 0; i < 5; ++i) if (i != 3 && ui_rect_hit(control_rect(i), x, y)) return i;
    return -1;
}

static app_redraw_t on_gesture(app_ctx_t* ctx, const ui_gesture_event_t* ev) {
    // 标签栏（选网页和已保存的网络才有）：离页照常停网。/ The tab bar (network list and saved networks only); leaving
    // stops networking as usual.
    if ((s_view == TRANSFER_NETWORKS || s_view == TRANSFER_SAVED) && !s_forget_confirm) {
        const int tab = tr_tab_hit(ev->x0, ev->y0);
        if (tab >= 0) {
            if (ev->type == UI_GESTURE_TAP && tr_tab_hit(ev->x, ev->y) == tab) ctx->request_app = tr_nav_tab_app(tab);
            return APP_REDRAW_NONE;
        }
    }
    if (s_view != TRANSFER_HOME) return provisioning_gesture(ctx, ev);
    int old = s_pressed;
    int origin = hit_control(ev->x0, ev->y0);
    s_pressed = ev->type == UI_GESTURE_PRESS ? origin : -1;
    if (ev->type == UI_GESTURE_TAP && old >= 0 && old == origin &&
        hit_control(ev->x, ev->y) == origin) {
        if (origin == 3) {
            s_qr_url = !s_qr_url;
            prepare_qr();
            return APP_REDRAW_PAGE;
        } else if (origin == 2 || origin == 4) {
            // 即使没有切页历史也先停服，取消尚未执行的启动请求。
            // Stop even without navigation history and cancel a queued start.
            s_start_pending = false;
            stop_session();
            ctx->request_return = true;
        } else if (origin == 1) {
            if (enter_networks()) return APP_REDRAW_PAGE;
        } else {
            read_pico_transfer_status_t latest;
            read_pico_transfer_get_status(&latest);
            if (((int)s_mode != origin || !latest.network_ready) &&
                read_pico_transfer_try_stop_if_idle()) {
                stop_session();
                s_mode = origin == 0 ? READ_PICO_TRANSFER_MODE_AP : READ_PICO_TRANSFER_MODE_STA;
                s_qr_url = s_mode == READ_PICO_TRANSFER_MODE_STA;
                clear_qr();
                memset(&s_status, 0, sizeof(s_status));
                s_status.mode = s_mode;
                read_pico_transfer_get_current_wifi(s_status.wifi_ssid, &s_status.wifi_configured, NULL);
                s_start_pending = true;
                return APP_REDRAW_PAGE;
            }
        }
    }
    if (s_pressed == old) return APP_REDRAW_NONE;
    render(ctx, ctx->fb);
    s_settle = false;
    s_area = control_rect(old >= 0 ? old : s_pressed);
    return APP_REDRAW_AREA;
}

// 左键和点页头一样：各个视图走自己的返回（首页先停服再回去，选网页回传书或设置，密码页取消）。确认条开着时左键只收起
// 确认条。/ The left key acts like a header tap: each view goes back its own way (home stops the service first, the
// network list returns to transfer or settings, the password view cancels). With the confirmation band up it only
// closes the band.
static app_redraw_t on_key(app_ctx_t* ctx, int key) {
    if (key != UI_KEY_1) return APP_REDRAW_NONE;
    if (s_forget_confirm) {
        s_forget_confirm = false;
        return APP_REDRAW_PAGE;
    }
    const EpdRect h = head_rect();
    ui_gesture_event_t ev = {.type = UI_GESTURE_PRESS, .x0 = TR_MARGIN + 10, .y0 = (uint16_t)(h.y + h.height / 2)};
    ev.x = ev.x0;
    ev.y = ev.y0;
    on_gesture(ctx, &ev);
    ev.type = UI_GESTURE_TAP;
    const app_redraw_t r = on_gesture(ctx, &ev);
    return r == APP_REDRAW_AREA ? APP_REDRAW_PAGE : r;
}

static bool present(app_ctx_t* ctx, app_redraw_t redraw) {
    if (redraw == APP_REDRAW_FULL && s_settle) {
        render(ctx, ctx->fb);
        guard_draw_result(ctx->hl, update_display_full(ctx->hl));
        s_settle = false;
        return true;
    }
    if (redraw != APP_REDRAW_AREA) return false;
    guard_draw_result(ctx->hl, update_display_area_with(ctx->hl, s_settle ? tr_board_waveform() : tr_board_follow_waveform(),
                      s_settle ? MODE_GL16 : MODE_DU, s_area));
    s_settle = false;
    return true;
}

const app_desc_t app_transfer = {
    .on_media_lost = transfer_on_media_lost,
    .title = N_("传书"), .detail = N_("热点或已有 WiFi，浏览器上传"), .enter_full = true,
    .blocks_idle_sleep = true, .tab_nav = true,
    .on_enter = on_enter, .on_exit = transfer_on_exit, .render = render, .present = present,
    .on_tick = on_tick, .on_gesture = on_gesture, .on_key = on_key,
};
