/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * USB 传书页：开始前说明；开始后换内置字体、停后台、卸 TF 卡并交给电脑当 U 盘，设备只显示这一页（接管三键、
 * 占着 PMU 所以电源键不锁屏、不自动睡眠、没有标签栏和菜单）；点“结束传输”或拔线 3 秒后重启恢复。
 *
 * English: USB transfer page. An intro first; once started it switches to the built-in font, stops background work,
 * unmounts the TF card and hands it to the computer as a USB drive. The device then shows only this page (it owns the
 * three keys and the PMU, so the power key does not lock, idle sleep is off, and there is no tab bar or menu).
 * "End transfer", or 3 s after the cable is pulled, restarts the device to recover.
 *
 * Metro 样式：说明页页头写“传书”（点页头返回），步骤和“开始后”的注意事项是不带底色的文字，按钮在屏幕底部；
 * 没弹出就结束时，确认是从顶上落下的白条，下面的传输页压暗。
 * Metro style: the intro header names "transfer" (a tap on it goes back), the steps and the "once started" notes are
 * plain text with no fill, and the button sits at the screen bottom; ending before an eject asks in a band dropping
 * from the top over the dimmed transfer view.
 *
 * 冻结：结束一律重启，不做原地恢复；电脑没弹出时结束要先确认；后台在联网时不允许开始。
 * Frozen: ending always restarts, never an in-place recovery; ending before the computer ejects asks first; no start
 * while the background network job runs.
 */

#include <stdio.h>
#include <string.h>

#include "app.h"
#include "book_cover.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "pinyin_ime.h"
#include "tr_board.h"
#include "treader_net.h"
#include "tr_ui.h"
#include "ttf_font.h"
#include "ui_kit.h"
#include "ui_menu.h"
#include "tr_i18n.h"

#define TAG "app_usb"
#define CW (TR_W - 2 * TR_MARGIN)
// 长度随显示大小放大；放大后间距收紧、读数行变矮，每一屏仍放得下。/ Lengths scale with the display size; larger
// sizes tighten gaps and shorten the meter rows so every view still fits.
#define BIG (ui_scale_pct > 100)
#define BUTTON_RECT button_rect()
#define METER_TOP run_geo().meter_top
#define METER_H run_geo().meter_h
#define RUN_TIP_LH TR_S(40)
#define DIALOG_TEXT T("现在结束，电脑上还没写完的文件可能会坏掉。建议先在电脑上弹出。")
#define RESTART_SUB T("重启后检查 TF 卡、重新扫描书库和漫画")
#define GONE_END_MS 3000
#define POLL_MS 1000

typedef enum { V_INTRO, V_RUN, V_CONFIRM, V_RESTART } view_t;

static view_t s_view;
static char s_msg[96];
static bool s_failed;                 // 交卡或启动 USB 失败：只能重启 / Handover or USB start failed: restart only
static tr_usb_status_t s_st;
static int64_t s_poll_ms, s_restart_at;
static bool s_power;                  // 有外部供电（USB 线还插着）/ External power present (cable still in)
static bool s_was_busy;               // 上次画的“正在读写” / Whether "reading/writing" was last drawn
static int64_t s_intro_ms;            // 开始前页面最近一次被碰 / Last touch on the intro

/* ---- 小工具 / Helpers ---- */

// 底部一个整宽按钮（这一页没有标签栏）。/ One full-width button at the bottom (this page has no tab bar).
static EpdRect button_rect(void) {
    return (EpdRect){TR_MARGIN, TR_BOTTOM_BUTTON_Y(false), CW, TR_BUTTON_H};
}

// 按 tr_wrap 的断行规则数行数（不限行）。/ Count lines with tr_wrap's breaking rule (no line limit).
static int count_lines(const char* text, int px, int w) {
    int n = 0;
    for (const char* p = text; *p; n++) {
        p += tr_line_bytes(p, px, w);
        if (*p == '\n') p++;
    }
    return n;
}

// 一行文字放进 width 的字号，最小 20。/ The font size that fits one line into width, down to 20.
static int fit_px(const char* text, int px, int width) {
    while (px > 20 && ttf_text_width_px(px, text) > width) px -= 2;
    return px;
}

// 同上，按粗体量（加粗的字更宽，尤其是补上的韩文）。/ As above, measured in bold (bold text is wider, the
// fallback Hangul above all).
static int fit_bold_px(const char* text, int px, int width) {
    const int old = ttf_get_weight();
    ttf_set_weight(800);   // tr_text 最粗一档的粗体 / tr_text's heaviest bold
    px = fit_px(text, px, width);
    ttf_set_weight(old);
    return px;
}

// 确认条：说明的行数定出按钮的位置和整条的高度。/ The confirmation band: the text's line count sets the buttons'
// position and the band height.
static int confirm_lines(void) {
    int lines = count_lines(DIALOG_TEXT, TR_S(28), CW);
    if (lines < 1) lines = 1;
    return lines > 4 ? 4 : lines;
}
static int confirm_btn_y(void) { return TR_S(96) + TR_S(80) + confirm_lines() * TR_S(42) + TR_S(30); }
static int confirm_h(void) { return confirm_btn_y() + TR_BUTTON_H + TR_S(40); }

// 在底色上逐行排字，项目符号的续行缩到符号后面；fb 为空只数行。
// Wrap text on a filled background; bullet continuation lines indent past the bullet. A NULL fb only counts lines.
static int wrap_on(uint8_t* fb, int x, int y, int w, int px, int line_h, const char* text, bool bold, uint8_t bg) {
    const int indent = strncmp(text, "· ", strlen("· ")) == 0 ? ttf_text_width_px(px, "· ") : 0;
    int n = 0;
    for (const char* p = text; *p; n++) {
        const int lx = n ? x + indent : x;
        const size_t take = tr_line_bytes(p, px, w - (lx - x));
        char line[160];
        const size_t k = take < sizeof(line) - 1 ? take : sizeof(line) - 1;
        memcpy(line, p, k);
        line[k] = 0;
        if (fb) tr_text_on(fb, lx, y + n * line_h, px, line, EPD_DRAW_ALIGN_LEFT, bold, UI_GRAY_BLACK, bg);
        p += take;
        while (*p == ' ' || *p == '\n') p++;
    }
    return n;
}

// 靠左的一句，放不下就折成两行；返回行数。/ A left-aligned line that folds into two when it does not fit; returns
// lines.
// 状态带开着时，折行宽度让出右边的电脑图标，字画在灰底上。/ With the status band on, the fold width leaves room for
// the computer icon on the right and the text sits on the gray fill.
static int s_fold_w = CW;
static uint8_t s_fold_bg = UI_GRAY_WHITE;
static int fold_text(uint8_t* fb, int y, int px, int line_h, const char* text, bool dim) {
    char line[160];
    const char* p = text;
    int n = 0;
    for (; *p && n < 2; n++) {
        const size_t take = ttf_text_width_px(px, p) <= s_fold_w ? strlen(p) : tr_line_bytes(p, px, s_fold_w);
        const size_t k = take < sizeof(line) - 1 ? take : sizeof(line) - 1;
        memcpy(line, p, k);
        line[k] = 0;
        tr_text_on(fb, TR_MARGIN, y + n * line_h, px, line, EPD_DRAW_ALIGN_LEFT, !dim,
                   dim ? TR_GRAY_SECONDARY : UI_GRAY_BLACK, s_fold_bg);
        p += take;
    }
    return n;
}

static void fmt_bytes(uint64_t n, char* out, size_t cap) {
    if (n < 1024 * 1024) snprintf(out, cap, "%llu KB", (unsigned long long)(n / 1024));
    else if (n < 10ull * 1024 * 1024 * 1024) snprintf(out, cap, "%.1f MB", n / 1048576.0);
    else snprintf(out, cap, "%.2f GB", n / 1073741824.0);
}

static bool card_ready(uint64_t* free_bytes) {
    tr_sd_info_t info = {0};
    const bool ok = tr_board_sd_get_info(&info) == ESP_OK && info.mounted;
    if (free_bytes) *free_bytes = info.free_bytes;
    return ok;
}

/* ---- 绘制 / Drawing ---- */

// 说明页的字号比例：一般跟显示大小；放大后一屏放不下时每次退 5%，最低 100%。只影响这一页的文字和间距。
// Text scale for the intro: normally the display size; when a larger size does not fit one screen it steps down 5% at
// a time, to 100% at least. Only this page's text and gaps use it.
static int s_ipct = 100;
static int is_(int v) { return s_ipct == 100 ? v : (v * s_ipct + 50) / 100; }
#define IS(v) is_(v)

// 画说明页正文（fb 为 NULL 时只量），返回最后一行文字的下沿。/ Draw the intro body (measure only when fb is NULL);
// returns the bottom of the last text line.
static int intro_body(uint8_t* fb, const char* tail) {
    static const char* const STEPS[4] = {N_("用数据线连上电脑"), N_("点“开始”，电脑上出现 U 盘"), N_("拷完在电脑上“弹出”这个 U 盘"),
                                         N_("回到设备点“结束传输”")};
    int y = TR_HEAD_BOTTOM;   // 起点跟页头走，不随页内比例缩 / The start follows the header, not the page scale
    for (int i = 0; i < 4; i++) {
        // Metro：步骤号是粗体数字，不画圆底。/ Metro: the step number is a bold figure with no circle behind it.
        if (fb) {
            char n[4];
            snprintf(n, sizeof(n), "%d", i + 1);
            tr_text(fb, TR_MARGIN, y + IS(2), IS(28), n, EPD_DRAW_ALIGN_LEFT, true);
        }
        const int lines = tr_wrap(fb, TR_MARGIN + IS(40), y + IS(2), CW - IS(40), IS(28), IS(36), T(STEPS[i]), 2);
        y += IS(46) + (lines - 1) * IS(36);
    }
    // 注意事项：灰色小标题下面是不带底色的几条；放大后一条可能折两行。/ The notes: plain lines under a small gray
    // caption; scaled up a note may take two lines.
    static const char* const NOTES[4] = {N_("开始后："), N_("· 设备其他功能全部暂停，只显示传输页"), N_("· 换成内置字体，结束后自动换回"),
                                         N_("· Wi-Fi 和后台联网都会停掉")};
    const int lh = IS(40);
    y += BIG ? IS(16) : IS(24);
    if (fb) tr_text_on(fb, TR_MARGIN, y, IS(24), T(NOTES[0]), EPD_DRAW_ALIGN_LEFT, true, TR_GRAY_SECONDARY, UI_GRAY_WHITE);
    y += IS(40);
    for (int i = 1; i < 4; i++) y += lh * wrap_on(fb, TR_MARGIN, y, CW, IS(28), lh, T(NOTES[i]), false, UI_GRAY_WHITE);
    const int ty = y + (BIG ? IS(16) : IS(24));
    return ty + tr_wrap(fb, TR_MARGIN, ty, CW, IS(24), IS(36), tail, BIG ? 4 : 3) * IS(36);
}

static void draw_intro(uint8_t* fb) {
    tr_status_bar(fb);
    tr_header(fb, T("传书"), T("USB 传书"));
    uint64_t free_bytes = 0;
    const bool card = card_ready(&free_bytes);
    char line[200], size[24];
    fmt_bytes(free_bytes, size, sizeof(size));
    if (card)
        snprintf(line, sizeof(line), T("TF 卡可用 %s。书放 books/，漫画放 comics/（一部一个文件夹），字体放 fonts/，壁纸放 wallpapers/。"), size);
    else
        snprintf(line, sizeof(line), T("没有可用的 TF 卡，插好卡再来。"));
    const char* tail = s_msg[0] ? s_msg : line;
    const EpdRect b = BUTTON_RECT;
    s_ipct = ui_scale_pct;
    while (s_ipct > 100 && intro_body(NULL, tail) > b.y - TR_S(12)) s_ipct -= 5;
    intro_body(fb, tail);
    s_ipct = 100;
    if (card) {
        tr_pill(fb, b, T("开始"), true, TR_BUTTON_PX);
    } else {
        // 点不了的按钮：浅灰直角框，灰字。/ A button that cannot be used: a light gray square frame with gray text.
        for (int t = 0; t < 2; t++) epd_draw_rect(ui_inset_rect(b, t), TR_GRAY_LINE, fb);
        const char* none = T("没有 TF 卡");
        const int px = fit_px(none, TR_BUTTON_PX, b.width - TR_S(48));
        tr_text_dim(fb, TR_W / 2, b.y + (b.height - px) / 2 - 2, px, none, EPD_DRAW_ALIGN_CENTER);
    }
}

static const char* run_tip(void) {
    return s_failed ? T("TF 卡已经从设备上卸下，点“结束传输”重启恢复。") :
           T("拷完先在电脑上“弹出”U 盘（Windows 右下角“安全删除硬件”，Mac 拖到废纸篓或点“推出”），再点下面的按钮。");
}

// 传输页的竖向排布：页头下面是状态大字和一句说明，再下面三行读数（Metro 列表项），底部说明紧跟读数；
// 放大后放不下时说明贴着按钮往上排，读数行变矮（值挪到名字右边）。
// Vertical layout of the transfer view: the large status and a line under the header, then three meter rows (Metro
// items), the bottom note right after them; scaled up, when that does not fit the note stacks up from the button and
// the meter rows get shorter (the value moves right of the name).
typedef struct {
    int big_y, meter_top, meter_h, tip_y;
} run_geo_t;

static run_geo_t run_geo(void) {
    run_geo_t g = {TR_HEAD_BOTTOM, TR_HEAD_BOTTOM + TR_S(140), TR_ITEM_H, 0};
    const int lines = tr_wrap(NULL, TR_MARGIN, 0, CW, TR_S(26), RUN_TIP_LH, run_tip(), BIG ? 4 : 3);
    g.tip_y = BUTTON_RECT.y - TR_S(16) - lines * RUN_TIP_LH;
    const int natural = g.meter_top + 3 * g.meter_h + TR_S(24);
    if (natural <= g.tip_y) {
        g.tip_y = natural;
        return g;
    }
    const int fit = (g.tip_y - TR_S(12) - g.meter_top) / 3;
    if (fit < g.meter_h) g.meter_h = fit;
    return g;
}

static void draw_meters(uint8_t* fb) {
    char a[24], b[24];
    fmt_bytes(s_st.write_bytes, a, sizeof(a));
    fmt_bytes(s_st.read_bytes, b, sizeof(b));
    const bool busy = esp_timer_get_time() / 1000 - s_st.io_ms < 2000 && s_st.io_ms;
    s_was_busy = busy;
    const char* state = s_st.ejected ? T("已弹出") : busy ? T("正在读写…") : T("空闲");
    const char* labels[3] = {T("电脑写入"), T("电脑读取"), T("状态")};
    const char* values[3] = {a, b, state};
    for (int i = 0; i < 3; i++) {
        const int y = METER_TOP + i * METER_H;
        epd_fill_rect((EpdRect){0, y, TR_W, METER_H}, UI_GRAY_WHITE, fb);
        // 组间细线：读数区是白底，局刷时线不变，不会闪。/ Hairlines between groups; the meters sit on white and the lines
        // do not change on area updates.
        tr_hline(fb, y, TR_MARGIN, CW, true);
        tr_item(fb, y, METER_H, labels[i], values[i], TR_W - TR_MARGIN, false, false);
    }
    tr_hline(fb, METER_TOP + 3 * METER_H - 2, TR_MARGIN, CW, true);
}

static void draw_run(uint8_t* fb) {
    tr_status_bar(fb);
    // 传输中回不去别处，页头不写上一层。/ Nothing to go back to during a transfer, so the header names no level above.
    tr_header(fb, NULL, T("USB 传书中"));
    const run_geo_t g = run_geo();
    const int big_y = g.big_y;
    const bool gone = s_st.state == TR_USB_GONE;
    const char* big = s_failed ? T("USB 没能启动") :
                      s_st.ejected ? T("电脑已弹出，可以结束") :
                      s_st.state == TR_USB_WAITING ? T("等待连接电脑…") :
                      s_st.state == TR_USB_CONNECTED ? T("已连接电脑") :
                      s_power ? T("电脑暂停了 U 盘") : T("数据线已拔下");
    // 连上电脑才铺浅灰状态带，右边一个线条电脑图标（放不下就不画）。/ Only once connected does the light gray status
    // band appear, with a line computer icon on the right (left out when there is no room).
    const bool band = !s_failed && !s_st.ejected && s_st.state == TR_USB_CONNECTED;
    s_fold_w = CW;
    s_fold_bg = UI_GRAY_WHITE;
    if (band) {
        tr_surface(fb, (EpdRect){TR_MARGIN - TR_S(16), big_y - TR_S(18), CW + 2 * TR_S(16), TR_S(122)});
        s_fold_bg = TR_GRAY_SURFACE;
        const int icon_w = TR_S(72);
        if (ttf_text_width_px(TR_S(28), T("在电脑上打开新出现的 U 盘")) <= CW - icon_w - TR_S(16)) {
            s_fold_w = CW - icon_w - TR_S(16);
            tr_icon_sized(fb, TR_ICON_MONITOR, TR_W - TR_MARGIN - icon_w / 2, big_y + TR_S(40), 56, UI_GRAY_BLACK,
                          TR_GRAY_SURFACE);
        }
    }
    // 大字一行放不下就缩小字号，不折行。/ The large line shrinks instead of wrapping.
    const int big_px = fit_bold_px(big, TR_S(40), s_fold_w);
    fold_text(fb, big_y + (TR_S(40) - big_px) / 2, big_px, TR_S(48), big, false);
    const char* sub = s_failed ? s_msg :
                      s_st.ejected ? T("点下面的按钮恢复设备") :
                      s_st.state == TR_USB_WAITING ? T("用数据线连上电脑，电脑上会出现 U 盘") :
                      s_st.state == TR_USB_CONNECTED ? T("在电脑上打开新出现的 U 盘") :
                      s_power ? T("电脑可能在睡眠或省电，等它恢复") : T("马上自动结束…");
    fold_text(fb, big_y + TR_S(60), TR_S(28), TR_S(36), sub, true);
    s_fold_w = CW;
    s_fold_bg = UI_GRAY_WHITE;
    (void)gone;
    if (!s_failed) draw_meters(fb);
    tr_wrap(fb, TR_MARGIN, g.tip_y, CW, TR_S(26), RUN_TIP_LH, run_tip(), BIG ? 4 : 3);
    tr_pill(fb, BUTTON_RECT, T("结束传输"), s_failed || s_st.ejected || s_st.state == TR_USB_WAITING, TR_BUTTON_PX);
}

// 确认条：从顶上落下，问一句、说明，下面“仍然结束”（黑底，在左）和“返回”；传输页压暗。
// The confirmation band drops from the top with the question and the note, then "end anyway" (filled, left) and
// "back"; the transfer view below is dimmed.
static void draw_confirm_band(uint8_t* fb) {
    const int h = confirm_h();
    for (int y = h; y < TR_H; y += 2)
        for (int x = (y / 2) % 2; x < TR_W; x += 2) epd_draw_pixel(x, y, 0x80, fb);
    const int y = tr_band(fb, h);
    // 问句放不下时缩小字号。/ The question shrinks when it does not fit.
    const char* title = T("电脑还没弹出 U 盘");
    const int title_px = fit_bold_px(title, TR_S(44), CW);
    tr_text(fb, TR_MARGIN, y + (TR_S(44) - title_px) / 2, title_px, title, EPD_DRAW_ALIGN_LEFT, true);
    tr_wrap(fb, TR_MARGIN, y + TR_S(80), CW, TR_S(28), TR_S(42), DIALOG_TEXT, confirm_lines());
    const char* labels[2] = {T("仍然结束"), T("返回")};
    const bool filled[2] = {true, false};
    tr_buttons(fb, confirm_btn_y(), labels, filled, 2);
}

static void draw_restart(uint8_t* fb) {
    // 没有上一层，页头只有标题。/ No level above; the header is the title alone.
    tr_header(fb, NULL, T("正在恢复…"));
    const int n = fold_text(fb, TR_HEAD_BOTTOM, TR_S(28), TR_S(36), RESTART_SUB, true);
    tr_text_dim(fb, TR_MARGIN, TR_HEAD_BOTTOM + TR_S(44) + (n - 1) * TR_S(36), TR_S(28), T("约 5 秒"),
                EPD_DRAW_ALIGN_LEFT);
}

static void render(app_ctx_t* ctx, uint8_t* fb) {
    (void)ctx;
    ui_clear_page(fb);
    switch (s_view) {
    case V_INTRO: draw_intro(fb); break;
    case V_RUN: draw_run(fb); break;
    case V_CONFIRM:
        draw_run(fb);
        draw_confirm_band(fb);
        break;
    case V_RESTART: draw_restart(fb); break;
    }
}

/* ---- 动作 / Actions ---- */

static app_redraw_t start(void) {
    s_msg[0] = 0;
    if (!card_ready(NULL)) return APP_REDRAW_PAGE;
    // 后台在联网（检查或下载升级）就不开始。/ Refuse while the background network job runs (upgrade check or download).
    if (tr_net_busy()) {
        snprintf(s_msg, sizeof(s_msg), T("后台正在联网，完成后再用 USB 传书。"));
        return APP_REDRAW_PAGE;
    }
    // 先放下所有卡上的东西：字体、封面、词库。/ Let go of everything on the card: font, covers, lexicon.
    if (ttf_font_ready() && !ttf_font_is_builtin()) ttf_font_open_builtin();
    book_cover_release();
    pinyin_ime_unload();
    esp_err_t err = tr_board_usb_take_card();
    if (err == ESP_ERR_NOT_FINISHED || err == ESP_ERR_NOT_FOUND) {
        snprintf(s_msg, sizeof(s_msg), err == ESP_ERR_NOT_FOUND ? T("没有 TF 卡。") : T("TF 卡正忙，稍后再试。"));
        return APP_REDRAW_PAGE;
    }
    if (err == ESP_OK) err = tr_board_usb_start();
    s_view = V_RUN;
    s_failed = err != ESP_OK;
    if (s_failed) snprintf(s_msg, sizeof(s_msg), T("（%s）"), esp_err_to_name(err));
    memset(&s_st, 0, sizeof(s_st));
    ESP_LOGI(TAG, "usb transfer start: %s", esp_err_to_name(err));
    return APP_REDRAW_FULL;
}

static app_redraw_t finish(app_ctx_t* ctx) {
    s_view = V_RESTART;
    s_restart_at = ctx->now_ms + 400;   // 先把“正在恢复”刷上屏 / Let "Restoring" reach the panel first
    return APP_REDRAW_FULL;
}

// 电脑还挂着 U 盘（没弹出，且连着或只是挂起）就先确认。/ Ask first while the computer may still hold the drive.
static bool host_may_hold(void) {
    return !s_failed && !s_st.ejected &&
           (s_st.state == TR_USB_CONNECTED || (s_st.state == TR_USB_GONE && s_power));
}

static app_redraw_t ask_finish(app_ctx_t* ctx) {
    if (host_may_hold()) { s_view = V_CONFIRM; return APP_REDRAW_PAGE; }
    return finish(ctx);
}

static app_redraw_t leave(app_ctx_t* ctx) {
    ctx->request_return = true;
    return APP_REDRAW_NONE;
}

static app_redraw_t on_touch(app_ctx_t* ctx, const tr_touch_t* touch) {
    const uint16_t x = touch->x, y = touch->y;
    switch (s_view) {
    case V_INTRO:
        s_intro_ms = ctx->now_ms;
        if (tr_header_hit(x, y)) return leave(ctx);
        if (ui_rect_hit(BUTTON_RECT, x, y)) return start();
        return APP_REDRAW_NONE;
    case V_RUN:
        return ui_rect_hit(BUTTON_RECT, x, y) ? ask_finish(ctx) : APP_REDRAW_NONE;
    case V_CONFIRM:
    {
        // 条下面（压暗的传输页）和“返回”回到传输页。/ The dimmed view below the band and "back" return to it.
        const int b = tr_buttons_hit(confirm_btn_y(), 2, x, y);
        if (b == 0) return finish(ctx);
        if (b == 1 || y >= confirm_h()) { s_view = V_RUN; return APP_REDRAW_PAGE; }
        return APP_REDRAW_NONE;
    }
    default:
        return APP_REDRAW_NONE;
    }
}

// 接管三键：开始前 KEY1 返回；传输中三键都不做事（中键长按的整屏刷新由主循环处理）。
// Owns the keys: KEY1 goes back before starting; during a transfer no key acts (the loop still does the KEY2 hold refresh).
static app_redraw_t on_key(app_ctx_t* ctx, int key) {
    if (s_view == V_INTRO && key == UI_KEY_1) return leave(ctx);
    if (s_view == V_CONFIRM && key == UI_KEY_1) { s_view = V_RUN; return APP_REDRAW_PAGE; }
    return APP_REDRAW_NONE;
}

static EpdRect area_hint(app_ctx_t* ctx) {
    (void)ctx;
    return (EpdRect){0, METER_TOP, TR_W, 3 * METER_H};
}

static app_redraw_t on_tick(app_ctx_t* ctx) {
    if (s_view == V_RESTART) {
        if (ctx->now_ms >= s_restart_at) {
            tr_board_usb_stop();
            esp_restart();
        }
        return APP_REDRAW_NONE;
    }
    // 开始前的页面接管了电源键和睡眠：放着不动就按平时的空闲时间退出。/ The intro holds the power key and sleep:
    // left alone for the usual idle time, it backs out.
    if (s_view == V_INTRO) return ctx->now_ms - s_intro_ms >= APP_AUTO_SLEEP_MS ? leave(ctx) : APP_REDRAW_NONE;
    if (s_failed || ctx->now_ms - s_poll_ms < POLL_MS) return APP_REDRAW_NONE;
    s_poll_ms = ctx->now_ms;
    const tr_usb_status_t before = s_st;
    const bool power_before = s_power;
    tr_board_usb_get_status(&s_st);
    // 外部供电：本页占着 PMU，主循环不轮询，自己刷一次。读不到就当有电（不自动结束）。
    // External power: this page holds the PMU so the loop does not poll it; refresh here. Unknown counts as powered.
    s_power = tr_board_external_power();
    // 拔线（没有外部供电）或电脑已弹出后断开，3 秒后自动结束；只是挂起（还有电）就等。
    // Unplugged (no external power), or detached after an eject: end after 3 s. A mere suspend (still powered) waits.
    if (s_st.state == TR_USB_GONE && (s_st.ejected || !s_power) && ctx->now_ms - s_st.gone_ms >= GONE_END_MS)
        return finish(ctx);
    const bool changed = s_st.state != before.state || s_st.ejected != before.ejected || s_power != power_before;
    if (changed) {
        if (s_view == V_CONFIRM && !host_may_hold()) return finish(ctx);
        return APP_REDRAW_PAGE;
    }
    const bool busy = s_st.io_ms && ctx->now_ms - s_st.io_ms < 2000;
    if (s_view == V_RUN && (s_st.read_bytes + s_st.write_bytes != before.read_bytes + before.write_bytes ||
                            busy != s_was_busy)) {
        draw_meters(ctx->fb);
        return APP_REDRAW_AREA;
    }
    return APP_REDRAW_NONE;
}

static void on_enter(app_ctx_t* ctx) {
    s_intro_ms = ctx->now_ms;
    s_view = V_INTRO;
    s_msg[0] = 0;
    s_failed = false;
}

const app_desc_t app_usb = {
    .title = N_("USB 传书"),
    .detail = N_("TF 卡当 U 盘连电脑"),
    .enter_full = true,
    .owns_keys = true,     // 中键不回书库、KEY3 不开菜单 / The middle key does not go home; KEY3 opens no menu
    .holds_pmu = true,     // 电源键不锁屏、不自动睡眠 / The power key does not lock; no idle sleep
    .tab_nav = true,       // 右下角菜单把手让出来（本页不画标签栏）/ Yield the corner menu handle (no tab bar here)
    .render = render,
    .on_enter = on_enter,
    .on_touch = on_touch,
    .on_key = on_key,
    .on_tick = on_tick,
    .area_hint = area_hint,
};
