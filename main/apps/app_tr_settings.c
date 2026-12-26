/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 设置：首页按设计稿是大标题“设置.”下一行一项（图标、名字、箭头）：显示与阅读、语言、壁纸、传书、在线升级，
 * 后面是 Wi-Fi、代理、内容来源、存储管理、电源与设备。语言、壁纸、在线升级、Wi-Fi、存储管理直接打开各自页面
 * （Wi-Fi 打开传书页的选网界面，只管保存的网络，不开传书服务），其余点进二级页。
 * 二级页里：字体、睡眠、概览等跳到各自页面；代理地址和认证在本页用键盘编辑；
 * “关于 Treader”在本页显示。
 *
 * English: Settings. Per the design, the home is the large title "Settings." over one item per row (icon, name,
 * chevron): display & reading, language, wallpaper, transfer, online update, then Wi-Fi, proxy, content sources,
 * storage and power & device. Language, wallpaper, update, Wi-Fi and storage open their own pages (Wi-Fi opens the transfer
 * page's network picker, managing saved networks without the transfer service); the rest open second-level pages.
 * There: font, sleep and overview jump to their own pages; the proxy address and sign-in are edited
 * here with the keyboard; "About Treader" shows here.
 *
 * 冻结：底部标签固定是阅读、书库、漫画、设置，本页不提供隐藏或排序；内容来源只有 OPDS 书源和离线字典，没有服务器、WebDAV
 * 同步和验证器设置，也不开网页填写。原因：Treader 2.0 只做本地阅读，联网内容去掉了，由 TreaderOS 承担；OPDS 只是把书
 * 下载到本地书库，字典只读 TF 卡上的文件、不联网，所以放在这里。番茄版的番茄小说也在“网上书源”里，和 OPDS 并列：它同样只在
 * 用户点了以后把书下载到本地书库，服务器设置在那一行右边，不在本页。
 * Frozen: the tab bar is fixed to reading, the library, comics and settings, with no hiding or ordering here; content
 * sources are OPDS catalogs and offline dictionaries only, with no servers, WebDAV sync or authenticator settings, and
 * no web form. Reason: Treader 2.0 is local reading only; online content was removed and TreaderOS covers it; OPDS only
 * downloads books into the local library, and dictionaries are files on the TF card read without any network.
 * The Fanqie edition's Fanqie novels also sit under online sources beside OPDS: they too only download books into the
 * local library on a tap, and their server settings are on that row, not on this page.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "app.h"
#include "app_loop.h"
#include "board_pages.h"
#include "tr_pin.h"
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_vfs_fat.h"
#include "tr_board.h"
#include "read_pico_transfer.h"
#include "settings.h"
#include "tr_kbd.h"
#include "sleep.h"
#include "tr_lock.h"
#include "tr_nav.h"
#include "tr_time.h"
#include "tr_ui.h"
#include "tr_wifi.h"
#include "treader_net.h"
#include "ttf_font.h"
#include "ui_kit.h"
#include "ui_menu.h"
#include "ui_wifi_qr.h"
#include "tr_i18n.h"

// 长度都随显示大小放大（TR_S）；表里的 y 是正常档的值，用的时候再换算。/ Lengths scale with the display size
// (TR_S); y values in the tables are normal-size values, scaled where used.
// 二级页按 Metro：页头下面一项一行，名字下面是灰色的值，没有分隔线和箭头。/ Sub-pages follow Metro: one item per
// row under the header, the gray value below the name, no dividers or chevrons.
#define CAT_TOP TR_HEAD_BOTTOM
#define CAT_H TR_ITEM_H
#define ROWS_TOP TR_HEAD_BOTTOM
#define ROWS_BOTTOM (TR_TABS_Y - TR_S(16))
// 设置首页：大标题下一行一项，图标、名字、箭头。/ Settings home: one item per row under the
// large title (icon, name, chevron).
#define HOME_TOP TR_S(184)
#define HOME_ROW_H TR_S(92)
#define HOME_BOTTOM (TR_TABS_Y - TR_S(56))
// 点页头返回。/ A tap on the header goes back.
#define BACK_RECT (EpdRect){0, TR_S(70), TR_W, TR_HEAD_BOTTOM - TR_S(80)}
// 电源与设备底部的重启、关机。/ Restart and power off at the bottom of Power & device.
#define POWER_BTN_Y TR_BOTTOM_BUTTON_Y(true)

extern const app_desc_t app_font_pick;
extern const app_desc_t app_lang;
extern const app_desc_t app_guide;
extern const app_desc_t app_sleep;
extern const app_desc_t app_transfer;
void app_transfer_open_wifi(void);
extern const app_desc_t app_usb;
extern const app_desc_t app_tr_wall;
extern const app_desc_t app_tr_card;
extern const app_desc_t app_opds;
void app_opds_open_sources(void);
extern const app_desc_t app_dict;
extern const app_desc_t app_tr_update;

typedef enum {
    P_HOME, P_PROXY, P_DISPLAY, P_TRANSFER, P_POWER, P_ABOUT,
    P_TIME, P_TZ, P_TSET, P_TURN, P_LIGHT, P_SOURCE
} page_t;

// 首页各项：设计稿的五项在前，Wi-Fi、代理、内容来源、存储管理、电源与设备跟在后面。/ Home items: the design's five first,
// then Wi-Fi, proxy, content sources, storage and power & device.
typedef enum { C_DISPLAY, C_LANG, C_WALL, C_XFER, C_UPDATE, C_NET, C_PROXY, C_SOURCE, C_STORAGE, C_POWER, C_COUNT } cat_t;

// 二级页的行，从上往下等高排；section 非空时在上方画分组名。/ Sub-page rows, stacked at equal heights; section
// draws a group name above.
typedef struct {
    int id;
    const char* section;
    const char* label;
} row_t;

enum {
    R_LIGHT, R_SIZE, R_FONT, R_TAROT, R_TURN, R_FTURN, R_DEPTH,
    R_SLEEP, R_IDLE, R_PIN, R_TIME, R_GUIDE, R_ABOUT,
    R_TAUTO, R_TZONE, R_TSET,
    R_PX_ON, R_PX_TYPE, R_PX_ADDR, R_PX_USER, R_PX_PASS,
};

// 语言和壁纸在设置首页。/ Language and wallpaper are on the settings home.
// 第一行“前光”只在板子有前光时显示（照 TreaderOS 放在最前）。/ The first row, "Front light", shows only on boards
// with a frontlight (first, as in TreaderOS).
static const row_t DISPLAY_ROWS[] = {
    {R_LIGHT, NULL, N_("前光")},
    {R_SIZE, NULL, N_("显示大小")},
    {R_FONT, NULL, N_("字体")},
    {R_TAROT, NULL, N_("今日塔罗")},
    {R_TURN, NULL, N_("翻页区域")},
    {R_FTURN, NULL, N_("翻页刷新")},
    {R_DEPTH, NULL, N_("文字深浅")},
};
// 看书时的翻页区域：名称和一句说明，顺序同 app_turn_zone_t。/ Reader tap zones: name and one-line note, in
// app_turn_zone_t order.
static const char* const TURN_NAMES[APP_TURN_ZONES] = {N_("左右"), N_("中下翻页"), N_("点哪都翻")};
static const char* const TURN_NOTES[APP_TURN_ZONES] = {
    N_("点左边上一页，右边下一页，中间开工具条"),
    N_("点上面开工具条；下面左边一条上一页，其余下一页"),
    N_("点上面开工具条，其余都是下一页；上一页用右滑或左键"),
};

static const row_t PROXY_ROWS[] = {
    {R_PX_ON, NULL, N_("使用代理")},
    {R_PX_TYPE, NULL, N_("协议")},
    {R_PX_ADDR, NULL, N_("代理地址")},
    {R_PX_USER, NULL, N_("用户名")},
    {R_PX_PASS, NULL, N_("密码")},
};
static const row_t POWER_ROWS[] = {
    {R_SLEEP, NULL, N_("睡眠与锁屏")},
    {R_IDLE, NULL, N_("自动锁屏")},
    {R_PIN, NULL, N_("锁屏密码")},
    {R_TIME, NULL, N_("时间与时区")},
    {R_GUIDE, NULL, N_("使用指南")},
    {R_ABOUT, NULL, N_("关于 Treader")},
};
static const row_t TIME_ROWS[] = {
    {R_TAUTO, NULL, N_("自动校时")},
    {R_TZONE, NULL, N_("时区")},
    {R_TSET, NULL, N_("手动设置时间")},
};
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

static bool has_light(void) { return (tr_board_caps() & TR_BOARD_CAP_FRONTLIGHT) != 0; }
// 显示与阅读页实际显示的行。/ The rows the display page actually shows.
static const row_t* display_rows(void) { return has_light() ? DISPLAY_ROWS : DISPLAY_ROWS + 1; }
static int display_count(void) { return has_light() ? COUNT(DISPLAY_ROWS) : COUNT(DISPLAY_ROWS) - 1; }

static page_t s_page;
static bool s_open_source;    // 从书源、字典页返回到“内容来源” / Back to "Content sources" from its pages
static bool s_open_transfer;  // 书库的传书按钮要求打开“传书”/ The library's transfer button asked for "Transfer"

// 键盘编辑：代理地址、用户名→密码。/ Keyboard edits: the proxy address, and user name then password.
typedef enum {
    E_NONE = 0, E_PX_ADDR, E_PX_USER, E_PX_PASS
} edit_t;

static const struct { const char* title; const char* hint; const char* go; } EDIT[] = {
    [E_NONE] = {"", "", ""},
    [E_PX_ADDR] = {N_("代理地址"), N_("例如 192.168.1.5:7890，也可以写 socks5://… 或 http://…"), N_("保存")},
    [E_PX_USER] = {N_("代理用户名"), N_("代理不需要认证就留空"), N_("下一步")},
    [E_PX_PASS] = {N_("代理密码"), N_("留空表示不改"), N_("保存")},
};

static edit_t s_edit;
static char s_wifi[33];
static int s_wifi_count;
static char s_card[40];   // 存储管理一行右边的可用空间 / Free space shown on the storage row
static tr_net_proxy_t s_px;
// 代理的用户名要先于密码填完才一起保存，单独存一份。/ The proxy user name is typed before the password and saved
// together, so it has its own buffer.
static char s_px_user[40];
static bool s_px_user_set;
static char s_message[112];
// 电源与设备里点了重启或关机，正在问要不要。/ Restart or power off was tapped in Power & device and is being confirmed.
typedef enum { POWER_ASK_NONE, POWER_ASK_RESTART, POWER_ASK_OFF } power_ask_t;
static power_ask_t s_power_ask;
static void draw_power_buttons(uint8_t* fb);
static void draw_power_ask(uint8_t* fb);
EXT_RAM_BSS_ATTR static tr_kbd_t s_kbd;

/* ---- 数据 / Data ---- */

// 可用空间问文件系统（挂载时记下的不会更新）。/ Ask the filesystem for free space (the value noted at mount goes stale).
static void load_card(void) {
    tr_sd_info_t info = {0};
    uint64_t total = 0, free_bytes = 0;
    if (tr_board_sd_get_info(&info) != ESP_OK || !info.mounted)
        snprintf(s_card, sizeof(s_card), "%s", !info.present ? T("没有插卡") : T("需要处理"));
    else if (esp_vfs_fat_info("/sdcard", &total, &free_bytes) == ESP_OK)
        snprintf(s_card, sizeof(s_card), T("可用 %.1f GB"), free_bytes / 1073741824.0);
    else s_card[0] = 0;
}

static void load(void) {
    load_card();
    bool configured = false;
    if (read_pico_transfer_get_current_wifi(s_wifi, &configured, NULL) != ESP_OK || !configured) s_wifi[0] = 0;
    // 保存了几个网络（卡上的加上 NVS 里的）。/ How many networks are saved (the card's plus the NVS one).
    tr_wifi_item_t known[TR_WIFI_LIST_MAX];
    const int n = tr_wifi_list(known, TR_WIFI_LIST_MAX);
    s_wifi_count = 0;
    for (int i = 0; i < n; ++i) s_wifi_count += known[i].saved;
    tr_net_proxy_load(&s_px);
}

static void font_name(char* out, size_t cap) {
    snprintf(out, cap, "%s", ttf_font_is_builtin() ? T("内置字体") : ttf_font_display_name());
}

static void row_value(int id, char* out, size_t cap) {
    char tmp[120];
    switch (id) {
    case R_LIGHT: {
        bool on;
        int brightness, warmth;
        app_settings_frontlight(&on, &brightness, &warmth);
        if (on) snprintf(out, cap, "%d%% ›", brightness);
        else snprintf(out, cap, "%s ›", T("关"));
        break;
    }
    case R_SIZE: snprintf(out, cap, "%s ›", app_settings_display_label(app_settings_display_size())); break;
    case R_FONT: font_name(tmp, sizeof(tmp)); snprintf(out, cap, "%s ›", tmp); break;
    case R_TURN: snprintf(out, cap, "%s ›", T(TURN_NAMES[app_settings_turn_zone() % APP_TURN_ZONES])); break;
    case R_FTURN: snprintf(out, cap, "%s ›", app_settings_fast_turn() ? T("快速") : T("正常")); break;
    case R_DEPTH: {
        static const char* const NAMES[TR_TEXT_DEPTHS] = {N_("标准"), N_("深"), N_("更深")};
        snprintf(out, cap, "%s ›", T(NAMES[app_settings_text_depth() % TR_TEXT_DEPTHS]));
        break;
    }
    case R_PX_TYPE: snprintf(out, cap, "%s ›", s_px.type == TR_NET_PROXY_HTTP ? "HTTP" : "SOCKS5"); break;
    case R_PX_ADDR:
        if (s_px.host[0]) snprintf(out, cap, "%.100s:%u ›", s_px.host, (unsigned)s_px.port);
        else snprintf(out, cap, T("未设置 ›"));
        break;
    case R_PX_USER: snprintf(out, cap, "%.60s ›", s_px.user[0] ? s_px.user : T("未填写")); break;
    case R_PX_PASS: snprintf(out, cap, "%s ›", s_px.pass[0] ? T("已填写") : T("未填写")); break;
    case R_SLEEP: snprintf(out, cap, "›"); break;
    case R_IDLE: snprintf(out, cap, "%s ›", app_settings_lock_idle_label(app_settings_lock_idle())); break;
    case R_PIN: snprintf(out, cap, "%s ›", app_settings_pin_enabled() ? T("已开启") : T("已关闭")); break;
    case R_TIME: {
        char clock[24];
        snprintf(clock, sizeof(clock), "%s", T("未设置"));
        const time_t now = time(NULL);
        if (tr_time_valid()) {
            struct tm tm;
            localtime_r(&now, &tm);
            snprintf(clock, sizeof(clock), "%02d:%02d", tm.tm_hour % 100, tm.tm_min % 100);
        }
        snprintf(out, cap, "%s · %s ›", clock, app_settings_tz_offset(app_settings_tz()));
        break;
    }
    case R_TZONE:
        snprintf(out, cap, "%s %s ›", app_settings_tz_name(app_settings_tz()), app_settings_tz_offset(app_settings_tz()));
        break;
    case R_TSET: {
        if (app_settings_time_auto()) { snprintf(out, cap, T("关掉自动校时后可调")); break; }
        if (!tr_time_valid()) { snprintf(out, cap, T("未设置 ›")); break; }
        const time_t now = time(NULL);
        struct tm tm;
        localtime_r(&now, &tm);
        snprintf(out, cap, "%04d-%02d-%02d %02d:%02d ›", (tm.tm_year + 1900) % 10000, (tm.tm_mon + 1) % 100,
                 tm.tm_mday % 100, tm.tm_hour % 100, tm.tm_min % 100);
        break;
    }
    case R_GUIDE: snprintf(out, cap, T("按键、翻页、传书 ›")); break;
    case R_ABOUT: snprintf(out, cap, T("版本、开源致谢 ›")); break;
    default: out[0] = 0; break;
    }
}

// 前台优先：能用就返回真；否则在 s_message 写原因。/ Foreground first: true when the worker is free; otherwise
// s_message says why.
static bool make_room(void) {
    if (!tr_net_busy()) return true;
    snprintf(s_message, sizeof(s_message), T("后台正在联网，完成后再试"));
    return false;
}

/* ---- 绘制 / Drawing ---- */

// 二级页的上一层，写在页头的小字里。/ The level above a sub-page, named in the header's small line.
static const char* page_crumb(void) {
    switch (s_page) {
    case P_ABOUT: case P_TIME: return T("电源与设备");
    case P_TZ: case P_TSET: return T("时间与时区");
    case P_TURN: return T("显示与阅读");
    default: return T("设置");
    }
}

// Metro 页头：上一层的小字，下面是大号细体标题。/ Metro header: the level above in small type, the large light title
// below.
static void draw_back_title(uint8_t* fb, const char* title) { tr_header(fb, page_crumb(), title); }

// 提示放在页头小字那一行的右边，长了折两行。/ The message sits right on the header's small line, wrapping to two.
static void draw_message(uint8_t* fb) {
    if (s_message[0])
        tr_message(fb, TR_W - TR_MARGIN, TR_HEAD_CRUMB_Y - TR_S(2), TR_HEAD_CRUMB_Y - TR_S(16), TR_W / 2, TR_S(26),
                   s_message, EPD_DRAW_ALIGN_RIGHT, false);
}

static void draw_cat(uint8_t* fb, int y, int h, tr_icon_t icon, const char* name, const char* summary, bool last);

// 首页行高：放不下时压低。/ Home row height, shortened when the rows do not fit.
static int home_row_h(void) {
    if (HOME_TOP + C_COUNT * HOME_ROW_H <= HOME_BOTTOM) return HOME_ROW_H;
    return (HOME_BOTTOM - HOME_TOP) / C_COUNT;
}

// 首页右边的淡色小字：Wi-Fi、代理和存储管理有。/ The faint value on the right of a home row: Wi-Fi, proxy and storage.
static void home_value(cat_t c, char* out, size_t cap) {
    out[0] = 0;
    if (c == C_NET) snprintf(out, cap, "%s", s_wifi);
    else if (c == C_PROXY && s_px.on && s_px.host[0]) snprintf(out, cap, "%s", T("已开启"));
    else if (c == C_STORAGE) snprintf(out, cap, "%s", s_card);
}

// 右边的细箭头（K 版线条箭头）。/ The fine chevron on the right (the K line arrow).
static void draw_chevron(uint8_t* fb, int y, int h) {
    tr_chevron_small(fb, TR_W - TR_MARGIN - TR_S(6), y + h / 2, TR_S(8), TR_GRAY_SECONDARY);
}

static void draw_home(uint8_t* fb) {
    // 语言一行三种文字并列，不翻译（同语言页）。/ The language row shows all three scripts, untranslated (as the
    // language page does).
    static const char* const NAMES[C_COUNT] = {N_("显示与阅读"), "语言 / Language / 언어", N_("壁纸"), N_("传书"),
                                                     N_("在线升级"), "Wi-Fi", N_("代理"), N_("内容来源"),
                                                     N_("存储管理"), N_("电源与设备")};
    static const tr_icon_t ICONS[C_COUNT] = {TR_ICON_FONT, TR_ICON_GLOBE, TR_ICON_IMAGE, TR_ICON_SYNC, TR_ICON_CLOUD,
                                                   TR_ICON_WIFI, TR_ICON_PROXY, TR_ICON_SOURCE, TR_ICON_CARD,
                                                   TR_ICON_POWER};
    tr_title(fb, T("设置."));
    draw_message(fb);
    const int h = home_row_h(), tx = TR_MARGIN + TR_S(76), px = TR_S(34);
    for (int i = 0; i < C_COUNT; i++) {
        const int y = HOME_TOP + i * h;
        tr_icon(fb, ICONS[i], TR_MARGIN + TR_S(20), y + h / 2, false);
        const char* name = i == C_LANG ? NAMES[i] : T(NAMES[i]);
        tr_text(fb, tx, y + (h - px) / 2 - TR_S(2), px, name, EPD_DRAW_ALIGN_LEFT, false);
        tr_chevron(fb, TR_W - TR_MARGIN - TR_S(6), y + h / 2, TR_S(7), 1);
        char value[64];
        home_value((cat_t)i, value, sizeof(value));
        if (!value[0]) continue;
        const int right = TR_W - TR_MARGIN - TR_S(36), left = tx + ttf_text_width_px(px, name) + TR_S(24);
        tr_fit(value, TR_S(26), right - left);
        tr_text_dim(fb, right, y + (h - TR_S(26)) / 2, TR_S(26), value, EPD_DRAW_ALIGN_RIGHT);
    }
    // 组间细线：壁纸之后、在线升级之后（显示 / 传书升级 / 联网设备三组）。/ Hairlines between groups: after wallpaper
    // and after online update (display, transfer and update, network and device).
    for (int i = 0; i < C_COUNT - 1; i++)
        if (i == C_WALL || i == C_UPDATE) tr_hline(fb, HOME_TOP + (i + 1) * h, tx, TR_W - TR_MARGIN - tx, true);
}

// 一行大分类（首页和传书页共用）。h 比标准行矮时内容整体上移居中。/ One large category row (home and the
// transfer page share it). When h is below the standard height the content moves up to stay centred.
static void draw_cat(uint8_t* fb, int y, int h, tr_icon_t icon, const char* name, const char* summary, bool last) {
    // Metro 列表项：大字名字，下面一行灰色摘要；不画图标；上下各一条细灰线，相邻两行共用。/ Metro list
    // item: the name in large type with a gray summary below, no icon; a thin rule above and below, shared by neighbors.
    (void)icon;
    (void)last;
    tr_item_rules(fb, y, h, 1);
    tr_item(fb, y, h, name, summary, TR_W - TR_MARGIN - TR_S(30), false, false);
    draw_chevron(fb, y, h);
}

static void draw_transfer(uint8_t* fb) {
    draw_back_title(fb, T("传书"));
    draw_message(fb);
    char wifi[80];
    snprintf(wifi, sizeof(wifi), T("手机或电脑浏览器上传%s%s"), s_wifi[0] ? " · " : "", s_wifi);
    // 板子没有 USB 传书就只留 Wi-Fi 一行。/ Only the Wi-Fi row when the board has no USB transfer.
    const bool usb = tr_board_caps() & TR_BOARD_CAP_USB_MSC;
    draw_cat(fb, CAT_TOP, CAT_H, TR_ICON_WIFI, T("Wi-Fi 传书"), wifi, !usb);
    if (usb)
        draw_cat(fb, CAT_TOP + CAT_H, CAT_H, TR_ICON_USB, T("USB 传书"),
                 tr_net_busy() ? T("后台正在联网，完成后再用") : T("连电脑当 U 盘，拷大文件更方便"), true);
    tr_wrap(fb, TR_MARGIN, CAT_TOP + 2 * CAT_H + TR_S(28), TR_W - 2 * TR_MARGIN, TR_S(26), TR_S(38),
            T("Wi-Fi 传书一边传一边能用设备，只收书、字体和漫画；USB 传书整张卡都能管理，但传输期间设备暂停，结束后重启恢复。"), 4);
}

static void draw_source(uint8_t* fb) {
    draw_back_title(fb, T("内容来源"));
    draw_cat(fb, CAT_TOP, CAT_H, TR_ICON_SOURCE, T("网上书源"),
#ifdef TREADER_FANQIE
             T("OPDS 目录和番茄小说，下载到书库"), false);
#else
             T("OPDS 目录，下载到书库"), false);
#endif
    draw_cat(fb, CAT_TOP + CAT_H, CAT_H, TR_ICON_BOOK, T("字典"),
             app_settings_dict_on() ? T("长按查词，已开启") : T("长按查词，已关闭"), true);
}

// 列表下面的说明：只画到标签栏上方放得下的行数。/ The note under a list: only as many lines as fit above the tab bar.
static void draw_note(uint8_t* fb, int y, const char* text) {
    int lines = (ROWS_BOTTOM - y) / TR_S(38);
    if (lines > 5) lines = 5;
    if (lines > 0) tr_wrap(fb, TR_MARGIN, y, TR_W - 2 * TR_MARGIN, TR_S(26), TR_S(38), text, lines);
}

// 各二级页列表的行高：放不下时压低。电源与设备底下要留出重启、关机按钮。/ Row height of each sub-page list,
// shortened when it does not fit; Power & device leaves room for the restart and power-off buttons.
static int rows_h(int n) {
    const int bottom = s_page == P_POWER ? POWER_BTN_Y - TR_S(12) : ROWS_BOTTOM;
    return tr_items_h(ROWS_TOP, bottom, n);
}

// 值后面的“ ›”去掉，箭头另画；返回有没有箭头（点进去还有一层）。/ Drop the trailing " ›" from a value; the chevron is
// drawn on its own. Returns whether there was one (the row opens another level).
static bool strip_chevron(char* v) {
    size_t n = strlen(v);
    const bool had = n >= 3 && !strcmp(v + n - 3, "›");
    if (had) n -= 3;
    while (n && v[n - 1] == ' ') n--;
    v[n] = 0;
    return had;
}

// 从 top 起每行高 h：名字下面一行灰色的值；开关项的值写开或关，方形开关在右边。
// Rows from top, h each: the gray value under the name; a switch row says on or off, with the square switch on the
// right.
static void draw_rows(uint8_t* fb, const row_t* rows, int n, int top, int h) {
    tr_item_rules(fb, top, h, n);
    for (int i = 0; i < n; i++) {
        const row_t* r = &rows[i];
        const int y = top + i * h;
        int sw = -1;
        if (r->id == R_TAUTO) sw = app_settings_time_auto();
        else if (r->id == R_TAROT) sw = app_settings_tarot();
        else if (r->id == R_PX_ON) sw = s_px.on;
        char value[160];
        if (sw >= 0) {
            // 行矮到值要挪到右边时，开关自己就说明了开关，不再写“开 / 关”。/ When the row is too short for a second
            // line, the switch speaks for itself and "on / off" is left out.
            const bool two = h >= TR_ITEM_PX + TR_ITEM_SUB_PX + TR_S(30);
            snprintf(value, sizeof(value), "%s", !two ? "" : sw ? T("开") : T("关"));
            tr_item(fb, y, h, T(r->label), value, TR_W - TR_MARGIN - tr_switch_width() - TR_S(24), false, false);
            tr_switch(fb, TR_W - TR_MARGIN, y + h / 2, sw);
        } else {
            row_value(r->id, value, sizeof(value));
            const bool more = strip_chevron(value);
            tr_item(fb, y, h, T(r->label), value, TR_W - TR_MARGIN - (more ? TR_S(30) : 0), false, false);
            if (more) draw_chevron(fb, y, h);
        }
    }
}

static void draw_edit(uint8_t* fb) {
    tr_header(fb, T("代理"), T(EDIT[s_edit].title));
    // 键盘随显示大小往上长；两行提示放不下时，输入框变矮、提示行距收紧，整体贴着键盘往上排。
    // The keyboard grows upward with the display size; when two hint lines no longer fit, the field gets shorter and
    // the hint tighter, stacked up from the keyboard.
    // 还放不下（键盘不再跟着放大，标题却变大）就只留一行提示。/ When that still does not fit (the keyboard stops
    // growing while the title keeps growing), the hint keeps one line.
    int fy = TR_HEAD_BOTTOM, fh = TR_S(84), hy = TR_HEAD_BOTTOM + TR_S(110), lh = TR_S(36), hint_lines = 2;
    const int room = TR_KBD_TOP - TR_S(6);
    if (hy + 2 * lh > room) {
        lh = TR_S(26) + TR_S(6);
        hy = room - 2 * lh;
        fh = TR_S(76);
        fy = hy - TR_S(16) - fh;
        if (fy < TR_HEAD_BOTTOM) {
            hint_lines = 1;
            hy = room - lh;
            fy = hy - TR_S(16) - fh;
        }
    }
    const int inset = (TR_S(84) - fh) / 2;   // 矮框里的字和光标往上提 / Text and caret move up in a shorter field
    // 输入框保持白底（打字时按 DU 局部刷新），框线用深灰。/ The field stays white (typing refreshes by DU); its
    // frame is dark gray.
    EpdRect f = {TR_MARGIN, fy, TR_W - 2 * TR_MARGIN, fh};
    // K 版输入框：圆角细框。/ K-style text field: a rounded hairline frame.
    tr_field(fb, f);
    const bool secret = s_edit == E_PX_PASS;
    char shown[TR_KBD_TEXT_MAX];
    if (secret) {
        // 密码只露最后一个字符。/ Passwords show only the last character.
        size_t n = strlen(s_kbd.text), k = 0;
        for (size_t i = 0; i + 1 < n && k < sizeof(shown) - 2; i++) shown[k++] = '*';
        if (n && k < sizeof(shown) - 1) shown[k++] = s_kbd.text[n - 1];
        shown[k] = 0;
    } else {
        snprintf(shown, sizeof(shown), "%s", s_kbd.text);
    }
    const int px = TR_S(32);
    const char* tail = tr_tail_fit(shown, px, f.width - TR_S(48));
    tr_text(fb, f.x + TR_S(20), f.y + TR_S(22) - inset, px, tail, EPD_DRAW_ALIGN_LEFT, false);
    epd_fill_rect((EpdRect){f.x + TR_S(22) + ttf_text_width_px(px, tail), f.y + TR_S(18) - inset, TR_S(3), TR_S(46)},
                  UI_GRAY_BLACK, fb);
    const char* hint = EDIT[s_edit].hint ? T(EDIT[s_edit].hint) : NULL;
    if (s_message[0]) hint = s_message;   // 输入不对时的提示 / Why the input was refused
    tr_wrap(fb, TR_MARGIN, hy, TR_W - 2 * TR_MARGIN, TR_S(26), lh, hint, hint_lines);
    tr_kbd_draw(fb, &s_kbd);
}

/* ---- 关于 / About ---- */

// 三页，底部翻页：简介、版本和设备入口；项目网站和二维码；开源致谢。
// Three pages with a pager at the bottom: the introduction, version and device entries; the project site with a QR
// code; open-source credits.
#define ABOUT_PAGES 3
static int s_about_page;
#define ABOUT_PAGER_Y (TR_H - TR_S(110))
#define ABOUT_INTRO_Y (TR_HEAD_BOTTOM + TR_S(20))
#define ABOUT_INTRO_LH TR_S(38)
#define ABOUT_INTRO_LINES 6
#define ABOUT_ROW_H about_row_h()
static const char* about_intro(void) {
    return T("小纸 Pico 的开源本地阅读固件。书库读 TXT、EPUB、MOBI、AZW3，也能看 CBZ 漫画；用 Wi-Fi 或 USB 传书，"
             "可从 OPDS 书源下载；锁屏壁纸和今日塔罗；界面有中文、English、한국어。");
}
#define ABOUT_INTRO about_intro()
// 各行紧跟简介；绘制和点按都用同一个算法量简介的行数。/ The rows follow the introduction; drawing and touch measure
// its lines the same way.
static int about_version_y(void) {
    const int n = tr_wrap(NULL, TR_MARGIN, ABOUT_INTRO_Y, TR_W - 2 * TR_MARGIN, TR_S(28), ABOUT_INTRO_LH, ABOUT_INTRO,
                          ABOUT_INTRO_LINES);
    return ABOUT_INTRO_Y + n * ABOUT_INTRO_LH + TR_S(20);
}
#define ABOUT_VERSION_Y about_version_y()
// 四行按 70 的行高排；放大后到翻页按钮前放不下就压低行高，最低 54。/ The four rows use a 70 row height; when a
// larger size does not fit above the pager, the rows get shorter, down to 54.
static int about_row_h(void) {
    const int fit = (ABOUT_PAGER_Y - TR_S(16) - ABOUT_VERSION_Y) / 4;
    return fit >= TR_S(70) ? TR_S(70) : fit > TR_S(54) ? fit : TR_S(54);
}
#define ABOUT_BUILD_Y (ABOUT_VERSION_Y + ABOUT_ROW_H)
#define ABOUT_DEVICE_Y (ABOUT_BUILD_Y + ABOUT_ROW_H)
#define ABOUT_TEST_Y (ABOUT_DEVICE_Y + ABOUT_ROW_H)
#define ABOUT_QR_SIDE TR_S(260)

// 项目网站按界面语言给对应的页面。/ The project site page in the UI language.
static const char* about_site(void) {
    switch (tr_lang()) {
    case TR_LANG_EN: return "https://bidabrain.github.io/treader-eink/en/";
    case TR_LANG_KO: return "https://bidabrain.github.io/treader-eink/ko/";
    default: return "https://bidabrain.github.io/treader-eink/";
    }
}

static const char* const CREDITS[] = {
    N_("MindReset Read Pico 示例固件 · Apache-2.0"),
    N_("epdiy 墨水屏驱动 · LGPL-3.0"),
    N_("XH View OS 拼音引擎 · Apache-2.0"),
    N_("jieba、pypinyin 词库数据 · MIT"),
    N_("寒蝉端黑体 · SIL OFL 1.1"),
    N_("源样圆体 · SIL OFL 1.1"),
    N_("stb_truetype、stb_image、TJpgDec、cJSON"),
};

static void about_row(uint8_t* fb, int y, const char* label, const char* value) {
    // Metro：左边名字，右边灰色的值，不画分隔线（这几行比列表项矮，排在简介下面）。/ Metro: the name left and the
    // gray value right, no divider (these rows are shorter than list items and sit under the introduction).
    const int off = (ABOUT_ROW_H - TR_S(38)) / 2;   // 100% 时是 16 / 16 at 100%
    tr_text(fb, TR_MARGIN, y + off - TR_S(2), TR_S(32), label, EPD_DRAW_ALIGN_LEFT, false);
    // 右边的值用名字剩下的宽度；放不下先缩小字号（最小 22），再截断。/ The value takes the width the label leaves;
    // when it does not fit, shrink the size first (down to 22), then cut.
    const int room = TR_W - 2 * TR_MARGIN - ttf_text_width_px(TR_S(32), label) - TR_S(24);
    int px = TR_S(26);
    while (px > TR_S(22) && ttf_text_width_px(px, value) > room) px -= TR_S(2);
    char v[96];
    snprintf(v, sizeof(v), "%s", value);
    tr_fit(v, px, room);
    tr_text_dim(fb, TR_W - TR_MARGIN, y + off + TR_S(2) + (TR_S(28) - px) / 2, px, v, EPD_DRAW_ALIGN_RIGHT);
}

static void draw_about_intro(uint8_t* fb) {
    const esp_app_desc_t* app = esp_app_get_description();
    char line[64];
    // 横版 logo 代替标题；位图自带一圈透明边，往左挪一点让书形和正文左边对齐。/ The horizontal logo replaces the
    // title; the bitmap has a transparent margin, so it moves left a little to line the book up with the text.
    int lw, lh;
    tr_logo_size(true, &lw, &lh);
    tr_logo(fb, true, TR_MARGIN - 12, ABOUT_INTRO_Y - TR_S(20) - lh);
    tr_wrap(fb, TR_MARGIN, ABOUT_INTRO_Y, TR_W - 2 * TR_MARGIN, TR_S(28), ABOUT_INTRO_LH, ABOUT_INTRO,
            ABOUT_INTRO_LINES);
    snprintf(line, sizeof(line), T("%.20s · TF 卡升级 ›"), app->version);
    about_row(fb, ABOUT_VERSION_Y, T("版本"), line);
    snprintf(line, sizeof(line), "%s %s UTC", app->date, app->time);
    about_row(fb, ABOUT_BUILD_Y, T("构建时间"), line);
    // 设备信息和自检是板子自带的页，没有就不显示这两行。/ Device information and the self-test are the board's own
    // pages; without them these rows are not shown.
    if (board_pages_device()) about_row(fb, ABOUT_DEVICE_Y, T("设备信息"), T("电量、存储、芯片 ›"));
    if (board_pages_selftest()) about_row(fb, ABOUT_TEST_Y, T("设备自检"), T("屏幕、触摸、电源 ›"));
}

static void draw_about_site(uint8_t* fb) {
    const char* site = about_site() + 8;   // 不写 https:// / Without https://
    tr_wrap(fb, TR_MARGIN, TR_HEAD_BOTTOM, TR_W - 2 * TR_MARGIN, TR_S(28), TR_S(38), site, 2);
    const int qy = TR_HEAD_BOTTOM + TR_S(86);
    const char* scan = T("手机扫码打开：功能介绍、截图、在浏览器里刷机和升级说明。");
    const char* repo = "github.com/bidabrain/treader-eink";
    const int scan_lines = tr_wrap(NULL, TR_MARGIN, 0, TR_W - 2 * TR_MARGIN, TR_S(28), TR_S(40), scan, 2);
    // 源码地址和“源码”放一行放不下时，地址另起一行；二维码在放不下时缩小，下面的内容不碰翻页按钮。
    // When the repository address does not fit beside "Source code" it takes its own line; the QR shrinks when
    // needed so nothing below it reaches the pager.
    const bool stacked = ttf_text_width_px(TR_S(28), repo) > TR_W - 2 * TR_MARGIN - TR_S(140);
    const int below = TR_S(24) + scan_lines * TR_S(40) + TR_S(24) + (stacked ? TR_S(110) : TR_S(70));
    int side = ABOUT_QR_SIDE;
    if (qy + side + below > ABOUT_PAGER_Y - TR_S(8)) side = ABOUT_PAGER_Y - TR_S(8) - below - qy;
    ui_wifi_qr_draw(fb, (EpdRect){(TR_W - side) / 2, qy, side, side});
    int y = qy + side + TR_S(24);
    y += tr_wrap(fb, TR_MARGIN, y, TR_W - 2 * TR_MARGIN, TR_S(28), TR_S(40), scan, 2) * TR_S(40);
    y += TR_S(24);
    tr_text(fb, TR_MARGIN, y + TR_S(20), TR_S(30), T("源码"), EPD_DRAW_ALIGN_LEFT, false);
    char v[64];
    snprintf(v, sizeof(v), "%s", repo);
    if (stacked) {
        tr_fit(v, TR_S(26), TR_W - 2 * TR_MARGIN);
        tr_text_dim(fb, TR_MARGIN, y + TR_S(64), TR_S(26), v, EPD_DRAW_ALIGN_LEFT);
    } else {
        tr_text_dim(fb, TR_W - TR_MARGIN, y + TR_S(22), TR_S(28), v, EPD_DRAW_ALIGN_RIGHT);
    }
}

static int credits_list(uint8_t* fb, int y, int step) {
    for (size_t i = 0; i < sizeof(CREDITS) / sizeof(CREDITS[0]); i++) {
        const int n = tr_wrap(fb, TR_MARGIN, y, TR_W - 2 * TR_MARGIN, TR_S(28), TR_S(36), T(CREDITS[i]), 2);
        y += step + (n - 1) * TR_S(36);
    }
    return y;
}

static void draw_credits(uint8_t* fb, int y) {
    const char* note = T("非官方固件，与 MindReset 没有隶属关系。各组件按各自许可使用，详见项目仓库。");
    // 放大后一条放不下就折成两行，不截断；整页碰到翻页按钮时条目间距收到和行距一样。
    // At larger sizes a credit that does not fit wraps instead of being cut; when the page reaches the pager, the
    // gap between credits shrinks to the line spacing.
    const int note_h = tr_wrap(NULL, TR_MARGIN, 0, TR_W - 2 * TR_MARGIN, TR_S(26), TR_S(38), note, 3) * TR_S(38);
    int step = TR_S(46);
    if (credits_list(NULL, y, step) + TR_S(12) + note_h > ABOUT_PAGER_Y - TR_S(8)) step = TR_S(36);
    y = credits_list(fb, y, step);
    y += TR_S(12);
    tr_wrap(fb, TR_MARGIN, y, TR_W - 2 * TR_MARGIN, TR_S(26), TR_S(38), note, 3);
}

static void draw_about(uint8_t* fb) {
    // 第一页用横版 logo 当标题；后两页的标题是这一页的内容名，小字写“关于 Treader”。/ The first page uses the
    // horizontal logo as its title; the other two are titled by their content, with "About Treader" in the small line.
    tr_pager(fb, ABOUT_PAGER_Y, s_about_page, ABOUT_PAGES);
    if (s_about_page == 1) {
        tr_header(fb, T("关于 Treader"), T("项目网站"));
        draw_about_site(fb);
    } else if (s_about_page == 2) {
        tr_header(fb, T("关于 Treader"), T("开源致谢"));
        draw_credits(fb, TR_HEAD_BOTTOM);
    } else {
        tr_header(fb, page_crumb(), NULL);
        draw_about_intro(fb);
    }
}

// 翻到网站页前编好二维码（render 里不编码）。/ Encode the QR before showing the site page (render never encodes).
static void about_turn(int page) {
    s_about_page = (page + ABOUT_PAGES) % ABOUT_PAGES;
    if (s_about_page == 1) ui_wifi_qr_prepare_link(about_site());
}

/* ---- 时间与时区 / Time and zone ---- */

// 手动设置时间：年、月、日、时、分五栏，每栏上下各一个按钮。放大后栏宽不超过一行能放下的宽度，栏距最少 8。
// Manual time: five columns (year, month, day, hour, minute), each with a button above and below. At larger sizes a
// column is never wider than one row allows, with gaps of at least 8.
#define TSET_COLS 5
#define TSET_COL_W tset_col_w()
#define TSET_GAP ((TR_W - 2 * TR_MARGIN - TSET_COLS * TSET_COL_W) / (TSET_COLS - 1))
#define TSET_LABEL_Y TR_HEAD_BOTTOM
#define TSET_UP_Y tset_geo().up
#define TSET_BTN_H tset_geo().btn
#define TSET_VALUE_Y tset_geo().value
#define TSET_DOWN_Y tset_geo().down
#define TSET_SAVE (EpdRect){TR_MARGIN, tset_geo().save, TR_W - 2 * TR_MARGIN, TR_S(88)}
#define TSET_HINT_LH TR_S(36)
// 时区列表：行高随显示大小放大，放不下时分页。/ Zone list: row height scales; pages when it does not fit.
#define TZ_TOP TR_HEAD_BOTTOM
#define TZ_ROW_H TR_S(64)
#define TZ_PAGER_Y (TR_TABS_Y - TR_S(84))

static int s_tset[TSET_COLS];   // 年、月、日、时、分 / Year, month, day, hour, minute
static int s_tz_page;

static int tset_col_w(void) {
    const int fit = (TR_W - 2 * TR_MARGIN - (TSET_COLS - 1) * TR_S(8)) / TSET_COLS;
    return TR_S(108) < fit ? TR_S(108) : fit;
}

// 一页几个时区：全放得下就一页，否则留出翻页的位置。/ Zones per page: all on one page when they fit, otherwise
// leave room for the pager.
static int tz_per_page(void) {
    const int n = app_settings_tz_count();
    if (TZ_TOP + n * TZ_ROW_H <= TR_TABS_Y - TR_S(16)) return n;
    return (TZ_PAGER_Y - TR_S(20) - TZ_TOP) / TZ_ROW_H;
}

static int tz_pages(void) { return (app_settings_tz_count() + tz_per_page() - 1) / tz_per_page(); }

static int days_in_month(int year, int month) {
    static const int DAYS[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return month == 2 && leap ? 29 : DAYS[(month - 1) % 12];
}

static void tset_hint(char* out, size_t cap) {
    snprintf(out, cap, T("按%s %s的本地时间填写，保存后立刻生效。"), app_settings_tz_name(app_settings_tz()),
             app_settings_tz_offset(app_settings_tz()));
}

// 手动设时间的竖向位置：100% 时按原来的间距；放大后放不下就按比例压缩各段间距，提示不进标签栏。+、− 按钮不比栏宽高，
// 保持圆形。
// Vertical layout of the manual time page: the original gaps at 100%; when a larger size does not fit, every gap
// shrinks in proportion so the hint stays above the tab bar. The + and − buttons are no taller than the column is
// wide, so they stay round.
typedef struct {
    int btn, up, value, down, save, hint;
} tset_geo_t;

static tset_geo_t tset_geo(void) {
    tset_geo_t g;
    g.btn = TR_S(88) < TSET_COL_W ? TR_S(88) : TSET_COL_W;
    char hint[96];
    tset_hint(hint, sizeof(hint));
    const int lines = tr_wrap(NULL, TR_MARGIN, 0, TR_W - 2 * TR_MARGIN, TR_S(24), TSET_HINT_LH, hint, 2);
    int gap[5] = {TR_S(22), TR_S(24), TR_S(36), TR_S(68), TR_S(32)};
    const int fixed = TR_S(26) + g.btn + TR_S(48) + g.btn + TR_S(88) + lines * TSET_HINT_LH;
    const int room = TR_TABS_Y - TR_S(16) - TSET_LABEL_Y - fixed;
    int natural = 0;
    for (int i = 0; i < 5; i++) natural += gap[i];
    if (room < natural)
        for (int i = 0; i < 5; i++) gap[i] = gap[i] * (room > 0 ? room : 0) / natural;
    g.up = TSET_LABEL_Y + TR_S(26) + gap[0];
    g.value = g.up + g.btn + gap[1];
    g.down = g.value + TR_S(48) + gap[2];
    g.save = g.down + g.btn + gap[3];
    g.hint = g.save + TR_S(88) + gap[4];
    return g;
}

static EpdRect tset_col(int k, int y, int h) {
    return (EpdRect){TR_MARGIN + k * (TSET_COL_W + TSET_GAP), y, TSET_COL_W, h};
}

static void draw_time_page(uint8_t* fb) {
    draw_back_title(fb, T("时间与时区"));
    draw_message(fb);
    const int h = rows_h(COUNT(TIME_ROWS));
    draw_rows(fb, TIME_ROWS, COUNT(TIME_ROWS), ROWS_TOP, h);
    draw_note(fb, ROWS_TOP + COUNT(TIME_ROWS) * h + TR_S(24),
              T("自动校时开着时，设备每次联网（传书、在线升级等）都会顺便对一次时，按上面的时区显示。关掉后只用手动设置的时间。"
              "时间存在电源芯片的时钟里，断电也继续走。"));
}

// 翻页区域：每个选项左边一块小屏示意，浅灰上一页、深灰下一页、白色开工具条。
// Turn zones: each option has a small screen sketch on the left; light gray is back, dark gray forward, white the
// toolbar.
#define TURN_TOP TR_HEAD_BOTTOM
// 三个选项按 206 的行高排；放大后放不下就平分标签栏以上的高度，示意图跟着缩。/ Three options at a 206 row height;
// when a larger size does not fit, they share the height above the tab bar and the sketch shrinks with them.
#define TURN_OPT_H turn_opt_h()
#define TURN_SKETCH_H (TR_S(170) < TURN_OPT_H - TR_S(20) ? TR_S(170) : TURN_OPT_H - TR_S(20))
#define TURN_SKETCH_W (TURN_SKETCH_H * 684 / 1216)
#define TURN_BACK_INK 0xD0
#define TURN_FWD_INK 0x60

static int turn_opt_h(void) {
    const int fit = (TR_TABS_Y - TR_S(8) - TURN_TOP) / APP_TURN_ZONES;
    return TR_S(206) < fit ? TR_S(206) : fit;
}

static void turn_zone_fill(uint8_t* fb, EpdRect r, int dir) {
    if (r.width <= 0 || r.height <= 0) return;
    if (dir) epd_fill_rect(r, dir < 0 ? TURN_BACK_INK : TURN_FWD_INK, fb);
    const int cx = r.x + r.width / 2, cy = r.y + r.height / 2;
    if (dir < 0) tr_text(fb, cx, cy - TR_S(14), TR_S(28), "‹", EPD_DRAW_ALIGN_CENTER, true);
    else if (dir > 0) tr_text_inv(fb, cx, cy - TR_S(14), TR_S(28), "›", EPD_DRAW_ALIGN_CENTER, true);
    else for (int k = -1; k <= 1; k++)   // 菜单三道横线 / Three menu bars
        epd_fill_rect((EpdRect){cx - TR_S(10), cy + k * TR_S(7) - 1, TR_S(20), 3}, UI_GRAY_BLACK, fb);
}

static void draw_turn_sketch(uint8_t* fb, int x, int y, int mode) {
    const int w = TURN_SKETCH_W, h = TURN_SKETCH_H, side = w * 3 / 10;
    if (mode == APP_TURN_SIDES) {
        turn_zone_fill(fb, (EpdRect){x, y, side, h}, -1);
        turn_zone_fill(fb, (EpdRect){x + side, y, w - 2 * side, h}, 0);
        turn_zone_fill(fb, (EpdRect){x + w - side, y, side, h}, 1);
    } else {
        const int top = h / 4;
        turn_zone_fill(fb, (EpdRect){x, y, w, top}, 0);
        const int left = mode == APP_TURN_LOWER ? side : 0;
        turn_zone_fill(fb, (EpdRect){x, y + top, left, h - top}, -1);
        turn_zone_fill(fb, (EpdRect){x + left, y + top, w - left, h - top}, 1);
        tr_hline(fb, y + top, x, w, true);
    }
    epd_draw_rect((EpdRect){x, y, w, h}, UI_GRAY_BLACK, fb);
    epd_draw_rect((EpdRect){x + 1, y + 1, w - 2, h - 2}, UI_GRAY_BLACK, fb);
}

static void draw_turn_page(uint8_t* fb) {
    draw_back_title(fb, T("翻页区域"));
    const int cur = app_settings_turn_zone();
    const int tx = TR_MARGIN + TURN_SKETCH_W + TR_S(28), tw = TR_W - TR_MARGIN - tx;
    for (int i = 0; i < APP_TURN_ZONES; i++) {
        const int y = TURN_TOP + i * TURN_OPT_H, sy = y + (TURN_OPT_H - TURN_SKETCH_H) / 2;
        draw_turn_sketch(fb, TR_MARGIN, sy, i);
        // Metro 单选：选中的粗黑加“当前”，其余灰色。/ Metro choice: the selected one bold black with "current",
        // the rest gray.
        tr_text_on(fb, tx, sy + TR_S(4), TR_S(36), T(TURN_NAMES[i]), EPD_DRAW_ALIGN_LEFT, i == cur,
                   i == cur ? UI_GRAY_BLACK : TR_GRAY_UNSELECTED, UI_GRAY_WHITE);
        if (i == cur) tr_text(fb, TR_W - TR_MARGIN, sy + TR_S(12), TR_S(26), T("当前"), EPD_DRAW_ALIGN_RIGHT, true);
        tr_wrap(fb, tx, sy + TR_S(60), tw, TR_S(24), TR_S(34), T(TURN_NOTES[i]), 3);
    }
}

/* ---- 前光 / Frontlight ---- */

// 照 TreaderOS 的前光页：开关一行，亮度和冷暖各一行加一排五档；没有 0%，关灯用开关。/ After TreaderOS's frontlight
// page: a switch row, then brightness and warmth each with a value row and five choices; no 0%, the switch turns the
// light off.
static const int LIGHT_LEVELS[5] = {10, 25, 50, 75, 100};
static const int LIGHT_WARMTH[5] = {0, 25, 50, 75, 100};
static const char* const WARMTH_NAMES[5] = {N_("冷"), N_("偏冷"), N_("均衡"), N_("偏暖"), N_("暖")};
// 前光页最后画的状态，前光键在别处改了就重画。/ The state the page last drew; redraw when the frontlight key changed it.
static int s_light_drawn = -1;

typedef struct {
    int sw_y, row_h, bri_y, warm_y, note_y;
    EpdRect bri, warm;
} light_geo_t;

static light_geo_t light_geo(void) {
    light_geo_t g;
    g.row_h = TR_ITEM_PX + TR_ITEM_SUB_PX + TR_S(40);
    const int seg_h = TR_S(84);
    g.sw_y = ROWS_TOP;
    g.bri_y = g.sw_y + g.row_h;
    g.bri = (EpdRect){TR_MARGIN, g.bri_y + g.row_h, TR_W - 2 * TR_MARGIN, seg_h};
    g.warm_y = g.bri.y + seg_h + TR_S(12);
    g.warm = (EpdRect){TR_MARGIN, g.warm_y + g.row_h, TR_W - 2 * TR_MARGIN, seg_h};
    g.note_y = g.warm.y + seg_h + TR_S(24);
    return g;
}

static int nearest(const int* values, int n, int current) {
    int best = 0;
    for (int i = 1; i < n; i++)
        if (abs(values[i] - current) < abs(values[best] - current)) best = i;
    return best;
}

static int light_key(void) {
    bool on;
    int brightness, warmth;
    app_settings_frontlight(&on, &brightness, &warmth);
    return (on ? 1 : 0) | brightness << 1 | warmth << 8;
}

static void draw_light_page(uint8_t* fb) {
    draw_back_title(fb, T("前光"));
    bool on;
    int brightness, warmth;
    app_settings_frontlight(&on, &brightness, &warmth);
    s_light_drawn = light_key();
    const light_geo_t g = light_geo();
    // 细线分开开关、亮度和冷暖三组。/ Thin rules set apart the switch, brightness and warmth.
    tr_item_rules(fb, g.sw_y, g.row_h, 1);
    tr_item_rules(fb, g.warm_y, g.row_h, 0);
    tr_item_rules(fb, g.warm.y + g.warm.height + TR_S(8), g.row_h, 0);
    tr_item(fb, g.sw_y, g.row_h, T("开启前光"), on ? T("开") : T("关"), TR_W - TR_MARGIN - tr_switch_width() - TR_S(24),
            false, false);
    tr_switch(fb, TR_W - TR_MARGIN, g.sw_y + g.row_h / 2, on);
    char value[40];
    snprintf(value, sizeof(value), "%d%%", brightness);
    tr_item(fb, g.bri_y, g.row_h, T("亮度"), value, TR_W - TR_MARGIN, false, false);
    char level_text[5][8];
    const char* levels[5];
    for (int i = 0; i < 5; i++) {
        snprintf(level_text[i], sizeof(level_text[i]), "%d%%", LIGHT_LEVELS[i]);
        levels[i] = level_text[i];
    }
    tr_segment(fb, g.bri, levels, 5, nearest(LIGHT_LEVELS, 5, brightness));
    if (warmth == 0) snprintf(value, sizeof(value), "%s", T("冷光"));
    else if (warmth == 100) snprintf(value, sizeof(value), "%s", T("暖光"));
    else snprintf(value, sizeof(value), T("%d%% 暖光"), warmth);
    tr_item(fb, g.warm_y, g.row_h, T("冷暖"), value, TR_W - TR_MARGIN, false, false);
    const char* names[5];
    for (int i = 0; i < 5; i++) names[i] = T(WARMTH_NAMES[i]);
    tr_segment(fb, g.warm, names, 5, nearest(LIGHT_WARMTH, 5, warmth));
    draw_message(fb);
    if (!s_message[0]) draw_note(fb, g.note_y, T("锁屏时自动熄灭，唤醒后恢复。"));
}

static app_redraw_t light_change(bool on, int brightness, int warmth) {
    s_message[0] = 0;
    if (!app_frontlight_set(on, brightness, warmth)) snprintf(s_message, sizeof(s_message), "%s", T("前光设置失败"));
    return APP_REDRAW_PAGE;
}

static app_redraw_t touch_light(uint16_t x, uint16_t y) {
    bool on;
    int brightness, warmth;
    app_settings_frontlight(&on, &brightness, &warmth);
    const light_geo_t g = light_geo();
    if (y >= g.sw_y && y < g.sw_y + g.row_h) return light_change(!on, brightness, warmth);
    int i = tr_segment_hit(g.bri, 5, x, y);
    // 选亮度顺带开灯。/ Choosing a brightness also turns the light on.
    if (i >= 0) return light_change(true, LIGHT_LEVELS[i], warmth);
    i = tr_segment_hit(g.warm, 5, x, y);
    if (i >= 0) return light_change(on, brightness, LIGHT_WARMTH[i]);
    return APP_REDRAW_NONE;
}

static void draw_tz_page(uint8_t* fb) {
    draw_back_title(fb, T("时区"));
    const int cur = app_settings_tz(), per = tz_per_page(), n = app_settings_tz_count();
    const int h = TZ_ROW_H;
    for (int k = 0; k < per; k++) {
        const int i = s_tz_page * per + k;
        if (i >= n) break;
        const int y = TZ_TOP + k * h;
        // Metro 单选：选中的粗黑，其余常规。/ Metro choice: the selected one bold black, the rest regular.
        tr_text(fb, TR_MARGIN, y + (h - TR_S(32)) / 2 - TR_S(4), TR_S(32), app_settings_tz_name((uint8_t)i),
                EPD_DRAW_ALIGN_LEFT, i == cur);
        char right[32];
        snprintf(right, sizeof(right), "%s%s", app_settings_tz_offset((uint8_t)i), i == cur ? T(" · 当前") : "");
        if (i == cur) tr_text(fb, TR_W - TR_MARGIN, y + (h - TR_S(26)) / 2, TR_S(26), right, EPD_DRAW_ALIGN_RIGHT, true);
        else tr_text_dim(fb, TR_W - TR_MARGIN, y + (h - TR_S(26)) / 2, TR_S(26), right, EPD_DRAW_ALIGN_RIGHT);
    }
    tr_pager(fb, TZ_PAGER_Y, s_tz_page, tz_pages());
}

static void draw_tset_page(uint8_t* fb) {
    draw_back_title(fb, T("手动设置时间"));
    static const char* const LABELS[TSET_COLS] = {N_("年"), N_("月"), N_("日"), N_("时"), N_("分")};
    for (int k = 0; k < TSET_COLS; k++) {
        const EpdRect c = tset_col(k, 0, 0);
        tr_text_dim(fb, c.x + TSET_COL_W / 2, TSET_LABEL_Y, TR_S(26), T(LABELS[k]), EPD_DRAW_ALIGN_CENTER);
        tr_pill(fb, tset_col(k, TSET_UP_Y, TSET_BTN_H), "+", false, TR_S(40));
        char v[8];
        snprintf(v, sizeof(v), k == 0 ? "%04d" : "%02d", s_tset[k] % 10000);
        // 年份四位：栏变窄时字号收到放得下。/ The four-digit year shrinks to fit a narrower column.
        int px = TR_S(k == 0 ? 40 : 48);
        while (px > 32 && ttf_text_width_px(px, v) > TSET_COL_W - TR_S(4)) px -= 2;
        tr_text(fb, c.x + TSET_COL_W / 2, TSET_VALUE_Y + (TR_S(k == 0 ? 40 : 48) - px) / 2, px, v,
                EPD_DRAW_ALIGN_CENTER, true);
        tr_pill(fb, tset_col(k, TSET_DOWN_Y, TSET_BTN_H), "−", false, TR_S(40));
    }
    tr_pill(fb, TSET_SAVE, T("保存"), true, TR_S(32));
    char hint[96];
    tset_hint(hint, sizeof(hint));
    tr_wrap(fb, TR_MARGIN, tset_geo().hint, TR_W - 2 * TR_MARGIN, TR_S(24), TSET_HINT_LH, hint, 2);
}

static void tset_begin(void) {
    struct tm tm = {.tm_year = 2026 - 1900, .tm_mon = 0, .tm_mday = 1};
    if (tr_time_valid()) {
        const time_t now = time(NULL);
        localtime_r(&now, &tm);
    }
    s_tset[0] = tm.tm_year + 1900;
    s_tset[1] = tm.tm_mon + 1;
    s_tset[2] = tm.tm_mday;
    s_tset[3] = tm.tm_hour;
    s_tset[4] = tm.tm_min;
}

static app_redraw_t touch_tset(uint16_t x, uint16_t y) {
    if (ui_rect_hit(TSET_SAVE, x, y)) {
        const esp_err_t err = tr_time_set_local(s_tset[0], s_tset[1], s_tset[2], s_tset[3], s_tset[4]);
        s_page = P_TIME;
        snprintf(s_message, sizeof(s_message), "%s", err == ESP_OK ? T("时间已设置") : T("这个时间不对，没有保存"));
        return APP_REDRAW_PAGE;
    }
    for (int k = 0; k < TSET_COLS; k++) {
        const int dir = ui_rect_hit(tset_col(k, TSET_UP_Y, TSET_BTN_H), x, y) ? 1 :
                        ui_rect_hit(tset_col(k, TSET_DOWN_Y, TSET_BTN_H), x, y) ? -1 : 0;
        if (!dir) continue;
        int* v = &s_tset[k];
        switch (k) {
        case 0: *v += dir; if (*v < 2025) *v = 2099; if (*v > 2099) *v = 2025; break;
        case 1: *v = (*v - 1 + dir + 12) % 12 + 1; break;
        case 2: { const int n = days_in_month(s_tset[0], s_tset[1]); *v = (*v - 1 + dir + n) % n + 1; break; }
        case 3: *v = (*v + dir + 24) % 24; break;
        default: *v = (*v + dir + 60) % 60; break;
        }
        // 换了年或月，日不能超过这个月的天数。/ After a year or month change, keep the day inside the month.
        const int n = days_in_month(s_tset[0], s_tset[1]);
        if (s_tset[2] > n) s_tset[2] = n;
        return APP_REDRAW_PAGE;
    }
    return APP_REDRAW_NONE;
}

static void render(app_ctx_t* ctx, uint8_t* fb) {
    (void)ctx;
    ui_clear_page(fb);
    tr_status_bar(fb);
    if (s_edit != E_NONE) { draw_edit(fb); return; }
    switch (s_page) {
    case P_HOME: draw_home(fb); break;
    case P_PROXY:
        draw_back_title(fb, T("代理"));
        draw_message(fb);
        draw_rows(fb, PROXY_ROWS, COUNT(PROXY_ROWS), ROWS_TOP, rows_h(COUNT(PROXY_ROWS)));
        draw_note(fb, ROWS_TOP + COUNT(PROXY_ROWS) * rows_h(COUNT(PROXY_ROWS)) + TR_S(24),
                  T("打开后，固件升级的联网经这台局域网代理；"
                  "局域网里的地址直连，校时不走代理。"));
        break;
    case P_DISPLAY:
        draw_back_title(fb, T("显示与阅读"));
        draw_rows(fb, display_rows(), display_count(), ROWS_TOP, rows_h(display_count()));
        break;
    case P_TRANSFER: draw_transfer(fb); break;
    case P_SOURCE: draw_source(fb); break;
    case P_POWER:
        draw_back_title(fb, T("电源与设备"));
        draw_message(fb);
        draw_rows(fb, POWER_ROWS, COUNT(POWER_ROWS), ROWS_TOP, rows_h(COUNT(POWER_ROWS)));
        draw_power_buttons(fb);
        break;
    case P_ABOUT: draw_about(fb); return;
    case P_TIME: draw_time_page(fb); break;
    case P_TZ: draw_tz_page(fb); break;
    case P_TSET: draw_tset_page(fb); break;
    case P_TURN: draw_turn_page(fb); break;
    case P_LIGHT: draw_light_page(fb); break;
    }
    tr_tab_bar(fb, TR_TAB_SETTINGS);
    if (s_power_ask) draw_power_ask(fb);
}

/* ---- 编辑 / Editing ---- */

static void begin_edit(edit_t step, const char* initial) {
    s_edit = step;
    tr_kbd_open(&s_kbd, initial, false, T(EDIT[step].go));
}

static app_redraw_t finish_edit(void) {
    esp_err_t err;
    if (s_edit == E_PX_ADDR) {
        tr_net_proxy_t next = s_px;
        if (!tr_net_proxy_parse(s_kbd.text, &next)) {
            memset(&next, 0, sizeof(next));
            snprintf(s_message, sizeof(s_message), T("格式是 地址:端口，例如 192.168.1.5:7890"));
            return APP_REDRAW_PAGE;   // 留在键盘里改 / Stay in the keyboard to fix it
        }
        err = tr_net_proxy_save(&next);
        memset(&next, 0, sizeof(next));
    } else {
        // E_PX_USER 走到这里只有一种情况：用户名留空，清掉认证。/ E_PX_USER reaches here only for a blank user name,
        // which clears the authentication.
        tr_net_proxy_t next = s_px;
        if (s_px_user_set) snprintf(next.user, sizeof(next.user), "%.39s", s_px_user);
        if (!next.user[0]) next.pass[0] = 0;
        else if (s_kbd.text[0]) snprintf(next.pass, sizeof(next.pass), "%.63s", s_kbd.text);
        err = tr_net_proxy_save(&next);
        memset(&next, 0, sizeof(next));
        memset(s_px_user, 0, sizeof(s_px_user));
        s_px_user_set = false;
    }
    memset(&s_kbd, 0, sizeof(s_kbd));
    snprintf(s_message, sizeof(s_message), err == ESP_OK ? T("已保存") : T("保存失败"));
    load();
    s_edit = E_NONE;
    return APP_REDRAW_PAGE;
}

static app_redraw_t touch_edit(app_ctx_t* ctx, uint16_t x, uint16_t y) {
    if (y < TR_S(160) && x < TR_S(120)) { s_edit = E_NONE; memset(&s_kbd, 0, sizeof(s_kbd)); return APP_REDRAW_PAGE; }
    tr_kbd_result_t res = tr_kbd_touch(&s_kbd, x, y);
    if (res == TR_KBD_CHANGED) {
        render(ctx, ctx->fb);
        return APP_REDRAW_AREA;
    }
    if (res != TR_KBD_SUBMIT) return APP_REDRAW_NONE;
    switch (s_edit) {
    case E_PX_USER:
        // 用户名和密码接着填；用户名留空就是不认证，不再问密码。/ The password follows the user name; a blank user name
        // means no authentication and skips it.
        snprintf(s_px_user, sizeof(s_px_user), "%.39s", s_kbd.text);
        s_px_user_set = true;
        if (!s_px_user[0]) {
            s_edit = E_PX_PASS;
            s_kbd.text[0] = 0;
            return finish_edit();
        }
        begin_edit(E_PX_PASS, "");
        return APP_REDRAW_PAGE;
    default:
        return finish_edit();
    }
}

/* ---- 重启与关机 / Restart and power off ---- */

// 电源与设备底部两个按钮；板子关不了机就只有重启。返回按钮个数。/ The two buttons at the bottom of Power & device;
// a board that cannot power off shows restart only. Returns the button count.
static int power_buttons(const char** labels, bool* filled) {
    int n = 0;
    if (labels) labels[n] = T("重启");
    if (filled) filled[n] = false;
    n++;
    if (tr_board_caps() & TR_BOARD_CAP_POWER_OFF) {
        if (labels) labels[n] = T("关机");
        if (filled) filled[n] = false;
        n++;
    }
    return n;
}

static void draw_power_buttons(uint8_t* fb) {
    const char* labels[2];
    bool filled[2];
    const int n = power_buttons(labels, filled);
    tr_buttons(fb, POWER_BTN_Y, labels, filled, n);
}

// 确认条：从顶上落下，问一句，下面“重启 / 关机”和“取消”。/ The confirmation band drops from the top with one
// question and "restart / power off" plus "cancel".
#define POWER_ASK_H TR_S(460)
#define POWER_ASK_BTN_Y (POWER_ASK_H - TR_S(40) - TR_BUTTON_H)

static void draw_power_ask(uint8_t* fb) {
    const bool off = s_power_ask == POWER_ASK_OFF;
    // 下面的页面压暗，只是提示它点不到。/ Dim the page underneath to show it is out of reach.
    for (int y = POWER_ASK_H; y < TR_H; y += 2)
        for (int x = (y / 2) % 2; x < TR_W; x += 2) epd_draw_pixel(x, y, 0x80, fb);
    int y = tr_band(fb, POWER_ASK_H);
    tr_text(fb, TR_MARGIN, y, TR_S(44), off ? T("关机？") : T("重启？"), EPD_DRAW_ALIGN_LEFT, true);
    tr_wrap(fb, TR_MARGIN, y + TR_S(80), TR_W - 2 * TR_MARGIN, TR_S(28), TR_S(42),
            off ? T("阅读进度都已保存。长按电源键开机。") : T("阅读进度都已保存，重启大约需要十秒。"), 3);
    const char* labels[2] = {off ? T("关机") : T("重启"), T("取消")};
    const bool filled[2] = {true, false};
    tr_buttons(fb, POWER_ASK_BTN_Y, labels, filled, 2);
}

static app_redraw_t touch_power_ask(app_ctx_t* ctx, uint16_t x, uint16_t y) {
    const int b = tr_buttons_hit(POWER_ASK_BTN_Y, 2, x, y);
    const power_ask_t what = s_power_ask;
    s_power_ask = POWER_ASK_NONE;
    if (b != 0) return APP_REDRAW_PAGE;
    if (what == POWER_ASK_RESTART) app_restart_now();
    app_power_off_now(ctx->hl, NULL);
    // 板子关不了机时走的是浅睡，醒来回到这一页。/ A board that cannot power off took a light sleep; back on this page.
    return APP_REDRAW_FULL;
}

/* ---- 触摸 / Touch ---- */

static app_redraw_t open_page(page_t p) {
    s_page = p;
    s_message[0] = 0;
    return APP_REDRAW_PAGE;
}

static app_redraw_t go_back(void) {
    s_message[0] = 0;
    s_page = s_page == P_ABOUT || s_page == P_TIME ? P_POWER : s_page == P_TZ || s_page == P_TSET ? P_TIME :
             s_page == P_TURN || s_page == P_LIGHT ? P_DISPLAY : P_HOME;
    return APP_REDRAW_PAGE;
}

static app_redraw_t touch_home(app_ctx_t* ctx, uint16_t y) {
    const int h = home_row_h();
    if (y < HOME_TOP || y >= HOME_TOP + C_COUNT * h) return APP_REDRAW_NONE;
    switch ((cat_t)((y - HOME_TOP) / h)) {
    case C_LANG: ctx->request_app = &app_lang; return APP_REDRAW_NONE;
    case C_WALL: ctx->request_app = &app_tr_wall; return APP_REDRAW_NONE;
    case C_UPDATE: ctx->request_app = &app_tr_update; return APP_REDRAW_NONE;
    case C_PROXY: return open_page(P_PROXY);
    case C_DISPLAY: return open_page(P_DISPLAY);
    case C_NET:
        // 后台要是在联网就先请它让出 Wi-Fi。/ Ask a background job to give up Wi-Fi first.
        if (!make_room()) return APP_REDRAW_PAGE;
        app_transfer_open_wifi();
        ctx->request_app = &app_transfer;
        return APP_REDRAW_NONE;
    case C_XFER: return open_page(P_TRANSFER);
    case C_SOURCE: return open_page(P_SOURCE);
    case C_STORAGE: ctx->request_app = &app_tr_card; return APP_REDRAW_NONE;
    case C_POWER: return open_page(P_POWER);
    default: return APP_REDRAW_NONE;
    }
}

static int row_hit(const row_t* rows, int n, uint16_t y, int top, int h) {
    if (y < top || y >= top + n * h) return -1;
    return rows[(y - top) / h].id;
}

static app_redraw_t touch_source(app_ctx_t* ctx, uint16_t y) {
    if (y < CAT_TOP || y >= CAT_TOP + 2 * CAT_H) return APP_REDRAW_NONE;
    if (y < CAT_TOP + CAT_H) { app_opds_open_sources(); ctx->request_app = &app_opds; }
    else ctx->request_app = &app_dict;
    return APP_REDRAW_NONE;
}

static app_redraw_t touch_transfer(app_ctx_t* ctx, uint16_t y) {
    if (y < CAT_TOP || y >= CAT_TOP + 2 * CAT_H) return APP_REDRAW_NONE;
    // USB 传书页自己在“开始”时才让后台让路；只是进去看看不取消任何东西。/ The USB page makes room only on
    // "Start"; merely opening it cancels nothing.
    if (y >= CAT_TOP + CAT_H) {
        if (tr_board_caps() & TR_BOARD_CAP_USB_MSC) ctx->request_app = &app_usb;
        return APP_REDRAW_NONE;
    }
    if (!make_room()) return APP_REDRAW_PAGE;
    ctx->request_app = &app_transfer;
    return APP_REDRAW_NONE;
}

// 锁屏密码：关着就输两遍设新密码；开着就先输当前密码再关掉。键盘自己占满屏幕，回来整屏重画。
// Lock PIN: when off, enter a new PIN twice; when on, enter the current PIN to turn it off. The keypad takes the whole
// screen, so the page redraws fully afterwards.
static app_redraw_t touch_pin(app_ctx_t* ctx) {
    char a[5], b[5];
    if (app_settings_pin_enabled()) {
        if (tr_pin_pad(ctx->hl, T("关闭锁屏密码"), T("输入当前密码"), true, 60000, 0, a) != TR_PIN_ENTERED) {
            return APP_REDRAW_FULL;
        }
        const bool ok = app_settings_pin_check(a);
        memset(a, 0, sizeof(a));
        if (!ok) snprintf(s_message, sizeof(s_message), T("密码不对，没有关闭"));
        else if (app_settings_pin_set(NULL) == ESP_OK) snprintf(s_message, sizeof(s_message), T("已关闭锁屏密码"));
        else snprintf(s_message, sizeof(s_message), T("关闭失败，再试一次"));
        return APP_REDRAW_FULL;
    }
    if (tr_pin_pad(ctx->hl, T("设置锁屏密码"), T("输入 4 位数字"), true, 60000, 0, a) != TR_PIN_ENTERED) {
        return APP_REDRAW_FULL;
    }
    const tr_pin_result_t r = tr_pin_pad(ctx->hl, T("设置锁屏密码"), T("再输一次确认"), true, 60000, 0, b);
    if (r == TR_PIN_ENTERED && !strcmp(a, b)) {
        snprintf(s_message, sizeof(s_message), "%s", app_settings_pin_set(a) == ESP_OK ?
                 T("已开启：开机和解锁都要输密码") : T("保存失败，再试一次"));
    } else if (r == TR_PIN_ENTERED) {
        snprintf(s_message, sizeof(s_message), T("两次不一样，没有设置"));
    }
    memset(a, 0, sizeof(a));
    memset(b, 0, sizeof(b));
    return APP_REDRAW_FULL;
}

static app_redraw_t touch_row(app_ctx_t* ctx, int id) {
    s_message[0] = 0;
    switch (id) {
    case R_FONT: ctx->request_app = &app_font_pick; return APP_REDRAW_NONE;
    case R_TURN: return open_page(P_TURN);
    case R_LIGHT: return open_page(P_LIGHT);
    case R_FTURN: app_settings_set_fast_turn(!app_settings_fast_turn()); return APP_REDRAW_PAGE;
    case R_DEPTH:
        // 标准 → 深 → 更深 → 标准，马上整屏重画。/ Standard → dark → darker → standard, redrawn full-screen at once.
        app_settings_set_text_depth((uint8_t)((app_settings_text_depth() + 1) % TR_TEXT_DEPTHS));
        tr_text_depth_apply(app_settings_text_depth());
        return APP_REDRAW_FULL;
    case R_SLEEP: ctx->request_app = &app_sleep; return APP_REDRAW_NONE;
    case R_SIZE:
        // 换档后整页排版都变了，整屏重画。/ The whole layout changes with the size; redraw the full screen.
        app_settings_set_display_size((uint8_t)((app_settings_display_size() + 1) % APP_DISPLAY_SIZES));
        ui_set_scale(app_settings_display_pct());
        return APP_REDRAW_FULL;
    case R_IDLE:
        app_settings_set_lock_idle((uint8_t)((app_settings_lock_idle() + 1) % APP_LOCK_IDLE_LEVELS));
        return APP_REDRAW_PAGE;
    case R_PIN: return touch_pin(ctx);
    case R_TIME: return open_page(P_TIME);
    case R_TAUTO:
        app_settings_set_time_auto(!app_settings_time_auto());
        tr_time_apply_settings();
        snprintf(s_message, sizeof(s_message), "%s", app_settings_time_auto() ? T("下次联网时自动对时") : T("已关闭自动校时"));
        return APP_REDRAW_PAGE;
    case R_TZONE:
        // 从当前时区所在的那一页开始。/ Start on the page holding the current zone.
        s_tz_page = app_settings_tz() / tz_per_page();
        return open_page(P_TZ);
    case R_TSET:
        if (app_settings_time_auto()) {
            snprintf(s_message, sizeof(s_message), T("先关掉自动校时"));
            return APP_REDRAW_PAGE;
        }
        tset_begin();
        return open_page(P_TSET);
    case R_GUIDE: ctx->request_app = &app_guide; return APP_REDRAW_NONE;
    case R_ABOUT: about_turn(0); return open_page(P_ABOUT);
    case R_TAROT:
        app_settings_set_tarot(!app_settings_tarot());
        snprintf(s_message, sizeof(s_message), app_settings_tarot() ? T("锁屏壁纸上显示今日塔罗") : T("已关闭今日塔罗"));
        return APP_REDRAW_PAGE;
    case R_PX_ON:
        if (!s_px.on && (!s_px.host[0] || !s_px.port)) {
            snprintf(s_message, sizeof(s_message), T("先填代理地址"));
            return APP_REDRAW_PAGE;
        }
        s_px.on = !s_px.on;
        snprintf(s_message, sizeof(s_message), tr_net_proxy_save(&s_px) == ESP_OK ? (s_px.on ? T("已开启，新建的连接走代理") : T("已关闭"))
                                                                                  : T("保存失败"));
        load();
        return APP_REDRAW_PAGE;
    case R_PX_TYPE:
        s_px.type = s_px.type == TR_NET_PROXY_HTTP ? TR_NET_PROXY_SOCKS5 : TR_NET_PROXY_HTTP;
        snprintf(s_message, sizeof(s_message), tr_net_proxy_save(&s_px) == ESP_OK ? T("已保存") : T("保存失败"));
        load();
        return APP_REDRAW_PAGE;
    case R_PX_ADDR: {
        char cur[110] = "";
        if (s_px.host[0]) snprintf(cur, sizeof(cur), "%s:%u", s_px.host, (unsigned)s_px.port);
        begin_edit(E_PX_ADDR, cur);
        return APP_REDRAW_PAGE;
    }
    case R_PX_USER: s_px_user_set = false; begin_edit(E_PX_USER, s_px.user); return APP_REDRAW_PAGE;
    case R_PX_PASS: s_px_user_set = false; begin_edit(E_PX_PASS, ""); return APP_REDRAW_PAGE;
    default: return APP_REDRAW_NONE;
    }
}

static app_redraw_t on_touch(app_ctx_t* ctx, const tr_touch_t* touch) {
    const uint16_t x = touch->x, y = touch->y;
    if (s_power_ask) return touch_power_ask(ctx, x, y);
    if (s_edit != E_NONE) return touch_edit(ctx, x, y);
    if (s_page == P_ABOUT) {
        if (ui_rect_hit(BACK_RECT, x, y)) return go_back();
        const int turn = tr_pager_hit(ABOUT_PAGER_Y, x, y);
        if (turn) { about_turn(s_about_page + turn); return APP_REDRAW_PAGE; }
        if (s_about_page) return APP_REDRAW_NONE;
        const int vy = ABOUT_VERSION_Y, dy = vy + 2 * ABOUT_ROW_H, ty = dy + ABOUT_ROW_H;
        if (y >= vy && y < vy + ABOUT_ROW_H) ctx->request_app = &app_tr_update;
        else if (y >= dy && y < ty) ctx->request_app = board_pages_device();
        else if (y >= ty && y < ty + ABOUT_ROW_H) ctx->request_app = board_pages_selftest();
        return APP_REDRAW_NONE;
    }
    if (tr_nav_touch(ctx, x, y, TR_TAB_SETTINGS)) return APP_REDRAW_NONE;
    if (s_page == P_HOME) return touch_home(ctx, y);
    if (ui_rect_hit(BACK_RECT, x, y)) return go_back();
    int id = -1;
    switch (s_page) {
    case P_TRANSFER: return touch_transfer(ctx, y);
    case P_SOURCE: return touch_source(ctx, y);
    case P_PROXY: id = row_hit(PROXY_ROWS, COUNT(PROXY_ROWS), y, ROWS_TOP, rows_h(COUNT(PROXY_ROWS))); break;
    case P_DISPLAY: id = row_hit(display_rows(), display_count(), y, ROWS_TOP, rows_h(display_count())); break;
    case P_LIGHT: return touch_light(x, y);
    case P_POWER: {
        const int b = tr_buttons_hit(POWER_BTN_Y, power_buttons(NULL, NULL), x, y);
        if (b >= 0) {
            s_power_ask = b == 0 ? POWER_ASK_RESTART : POWER_ASK_OFF;
            return APP_REDRAW_PAGE;
        }
        id = row_hit(POWER_ROWS, COUNT(POWER_ROWS), y, ROWS_TOP, rows_h(COUNT(POWER_ROWS)));
        break;
    }
    case P_TIME: id = row_hit(TIME_ROWS, COUNT(TIME_ROWS), y, ROWS_TOP, rows_h(COUNT(TIME_ROWS))); break;
    case P_TSET: return touch_tset(x, y);
    case P_TURN: {
        if (y < TURN_TOP || y >= TURN_TOP + APP_TURN_ZONES * TURN_OPT_H) return APP_REDRAW_NONE;
        const uint8_t i = (uint8_t)((y - TURN_TOP) / TURN_OPT_H);
        if (i == app_settings_turn_zone()) return APP_REDRAW_NONE;
        app_settings_set_turn_zone(i);
        return APP_REDRAW_PAGE;
    }
    case P_TZ: {
        const int turn = tr_pager_hit(TZ_PAGER_Y, x, y);
        if (turn && tz_pages() > 1) {
            s_tz_page = (s_tz_page + turn + tz_pages()) % tz_pages();
            return APP_REDRAW_PAGE;
        }
        if (y < TZ_TOP) return APP_REDRAW_NONE;
        const int k = (y - TZ_TOP) / TZ_ROW_H;
        if (k >= tz_per_page()) return APP_REDRAW_NONE;
        const int i = s_tz_page * tz_per_page() + k;
        if (i >= app_settings_tz_count()) return APP_REDRAW_NONE;
        app_settings_set_tz((uint8_t)i);
        tr_time_apply_settings();
        s_page = P_TIME;
        snprintf(s_message, sizeof(s_message), T("时区已改为%s"), app_settings_tz_name((uint8_t)i));
        return APP_REDRAW_PAGE;
    }
    default: break;
    }
    return id >= 0 ? touch_row(ctx, id) : APP_REDRAW_NONE;
}

static app_redraw_t on_key(app_ctx_t* ctx, int key) {
    (void)ctx;
    if (key != UI_KEY_1) return APP_REDRAW_NONE;
    if (s_power_ask) { s_power_ask = POWER_ASK_NONE; return APP_REDRAW_PAGE; }
    if (s_edit != E_NONE) { s_edit = E_NONE; memset(&s_kbd, 0, sizeof(s_kbd)); return APP_REDRAW_PAGE; }
    return s_page == P_HOME ? APP_REDRAW_NONE : go_back();
}

/* ---- 生命周期 / Lifecycle ---- */

void app_tr_settings_request_transfer(void) { s_open_transfer = true; }
void app_tr_settings_open_source(void) { s_open_source = true; }

static void on_enter(app_ctx_t* ctx) {
    (void)ctx;
    s_edit = E_NONE;
    s_power_ask = POWER_ASK_NONE;
    s_page = s_open_transfer ? P_TRANSFER : s_open_source ? P_SOURCE : P_HOME;
    s_open_transfer = s_open_source = false;
    s_message[0] = 0;
    load();
}

static void page_on_exit(app_ctx_t* ctx) {
    (void)ctx;
    memset(&s_kbd, 0, sizeof(s_kbd));
    s_edit = E_NONE;
}

static EpdRect area_hint(app_ctx_t* ctx) {
    (void)ctx;
    return (EpdRect){0, TR_S(160), TR_W, TR_H - TR_S(160)};
}

static app_redraw_t on_tick(app_ctx_t* ctx) {
    (void)ctx;
    tr_time_poll();
    // 前光键在这一页开着时改了开关：重画。/ The frontlight key changed the switch while this page is open: redraw.
    if (s_page == P_LIGHT && s_edit == E_NONE && !s_power_ask && light_key() != s_light_drawn) return APP_REDRAW_PAGE;
    return APP_REDRAW_NONE;
}

const app_desc_t app_tr_settings = {
    .title = N_("设置"),
    .detail = N_("显示、Wi-Fi、传书与设备"),
    .enter_full = true,
    .tab_nav = true,
    .render = render,
    .on_enter = on_enter,
    .on_exit = page_on_exit,
    .on_touch = on_touch,
    .on_key = on_key,
    .on_tick = on_tick,
    .area_hint = area_hint,
};
