/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 * 中文：直接验证触屏配网状态机及输入边界：二维码、选网、保存的网络和遗忘、密码键盘、连上才保存、停服与卡失效。
 * English: Exercise the device provisioning state machine and input bounds: the QR code, network list, saved
 * networks and forgetting, the password keyboard, saving only after joining, stopping and media loss.
 * 冻结：仅供宿主测试，不访问网络。/ Frozen: Host tests only; no network access.
 */
#include "transfer_ui_test_env.h"
#include "../main/apps/app_transfer.c"
#include <assert.h>

static void tap(app_ctx_t* ctx, EpdRect rect) {
    ui_gesture_event_t ev = {.type = UI_GESTURE_PRESS, .x0 = rect.x + 2, .y0 = rect.y + 2, .x = rect.x + 2, .y = rect.y + 2};
    on_gesture(ctx, &ev);
    ev.type = UI_GESTURE_TAP;
    on_gesture(ctx, &ev);
}

static bool on_screen(EpdRect r) {
    return r.x >= 0 && r.y >= 0 && r.width > 0 && r.height > 0 && r.x + r.width <= TR_W && r.y + r.height <= TR_H;
}

// 各档显示大小下，各视图的控件都在屏内；密码页的键互不重叠。/ At every display size each view's controls stay on
// screen, and the password keys do not overlap.
static void layout_bounds(void) {
    static const int scales[] = {100, 115, 130, 145};
    for (size_t s = 0; s < sizeof(scales) / sizeof(scales[0]); ++s) {
        ui_set_scale(scales[s]);
        for (int i = 0; i <= 48; ++i) assert(on_screen(password_control_rect(i)));
        for (int i = 0; i < 46; ++i)
            for (int j = i + 1; j <= 46; ++j) {
                const EpdRect a = password_control_rect(i), b = password_control_rect(j);
                assert(a.x + a.width <= b.x || b.x + b.width <= a.x || a.y + a.height <= b.y || b.y + b.height <= a.y);
            }
        for (int i = 0; i < network_rows(); ++i) assert(on_screen(network_control_rect(i)));
        for (int i = 6; i <= 11; ++i) assert(on_screen(network_control_rect(i)));
        for (int i = 0; i <= 4; ++i) assert(on_screen(control_rect(i)));
        // 切换码按钮在左栏，不压二维码。/ The code switch sits in the left column, clear of the QR code.
        assert(control_rect(3).x + control_rect(3).width <= home_geo().qr.x);
        // 选网页底部按钮在标签栏上方。/ The network list's bottom buttons sit above the tab bar.
        assert(network_control_rect(8).y + network_control_rect(8).height <= TR_TABS_Y);
    }
    ui_set_scale(100);
}

static void qr_regression(app_ctx_t* ctx) {
    test_status = (read_pico_transfer_status_t){.mode=READ_PICO_TRANSFER_MODE_AP,.state=READ_PICO_TRANSFER_READY,.network_ready=true};
    strcpy(test_status.ssid,"ReadPico-test");
    strcpy(test_status.url,"http://192.168.4.1");
    s_mode = READ_PICO_TRANSFER_MODE_AP;
    on_enter(ctx);
    on_tick(ctx);
    assert(s_qr_ready && !s_qr_url && !strcmp(test_qr_payload,"ReadPico-test"));
    int encodes = test_qr_encodes;
    render(ctx,ctx->fb);
    assert(test_qr_encodes == encodes);
    test_status.cur_bytes++;
    ctx->now_ms += 3000;
    on_tick(ctx);
    assert(test_qr_encodes == encodes);
    EpdRect toggle = control_rect(3);
    ui_gesture_event_t ev={.type=UI_GESTURE_PRESS,.x0=toggle.x+2,.y0=toggle.y+2,.x=toggle.x+2,.y=toggle.y+2};
    on_gesture(ctx,&ev);
    ev.type=UI_GESTURE_TAP; ev.x=650;
    on_gesture(ctx,&ev);
    assert(!s_qr_url && test_qr_encodes==encodes);
    tap(ctx,toggle);
    assert(s_qr_url && s_qr_ready && !strcmp(test_qr_payload,test_status.url));
    strcpy(test_status.url,"http://192.168.4.2");
    ctx->now_ms += 3000;
    on_tick(ctx);
    assert(!strcmp(test_qr_payload,test_status.url));
    test_status.network_ready=false;
    ctx->now_ms += 3000;
    on_tick(ctx);
    assert(!s_qr_ready && !test_qr_payload[0]);
    encodes=test_qr_encodes;
    tap(ctx,toggle);
    assert(test_qr_encodes==encodes);
    test_status.network_ready=true;
    test_qr_failure=true;
    ctx->now_ms += 3000;
    on_tick(ctx);
    assert(!s_qr_ready);
    test_qr_failure=false;
    queue_network_start(READ_PICO_TRANSFER_MODE_STA);
    assert(!s_qr_ready && !test_qr_payload[0]);
    test_status.mode=READ_PICO_TRANSFER_MODE_STA;
    strcpy(test_status.url,"http://10.20.30.40");
    on_tick(ctx);
    assert(s_qr_url && s_qr_ready && !strcmp(test_qr_payload,test_status.url));
    encodes=test_qr_encodes;
    tap(ctx,toggle);
    render(ctx,ctx->fb);
    assert(test_qr_encodes==encodes);
    stop_session();
    assert(!s_qr_ready && !test_qr_payload[0]);
    test_status=(read_pico_transfer_status_t){0};
    s_mode=READ_PICO_TRANSFER_MODE_AP;
    test_qr_encodes=0;
    ctx->now_ms=0;
}

// 保存的网络：点它用卡上的密码直接连，连上才写进保存列表；忘记要在确认条里确认，失败时确认条留着。
// Saved networks: tapping one joins with the stored password and it is written only once joined; forgetting needs the
// confirmation band, which stays up on failure.
static void saved_networks(app_ctx_t* ctx) {
    test_known[0] = (tr_wifi_item_t){.ssid = "network3", .on_card = true, .saved = true};
    test_known_count = 1;
    on_enter(ctx);
    tap(ctx, control_rect(1));
    assert(s_view == TRANSFER_NETWORKS && s_scan_pending);
    network_ui_tick(ctx);
    // 保存过的排在前面并标出来。/ Saved networks move to the front and are marked.
    assert(s_network_count == 8 && s_known_count == 1);
    assert(!strcmp(s_networks[0].ssid, "network3") && s_net_saved[0] && !s_net_current[0]);
    tap(ctx, network_control_rect(11));
    assert(s_view == TRANSFER_SAVED);
    tap(ctx, saved_control_rect(0));
    assert(s_view == TRANSFER_HOME && s_mode == READ_PICO_TRANSFER_MODE_STA && s_start_pending);
    assert(test_take_count == 1 && !strcmp(test_used_ssid, "network3") && !strcmp(test_used_pass, "known-pass"));
    assert(s_sta_pending && s_sta_save && test_commit_count == 0);
    on_tick(ctx);
    test_status = (read_pico_transfer_status_t){.mode = READ_PICO_TRANSFER_MODE_STA, .state = READ_PICO_TRANSFER_READY,
                                                .network_ready = true};
    ctx->now_ms += 3000;
    on_tick(ctx);
    assert(test_commit_count == 1 && !strcmp(test_committed_ssid, "network3") && !s_sta_pending);
    test_status = (read_pico_transfer_status_t){0};

    tap(ctx, control_rect(1));
    network_ui_tick(ctx);
    tap(ctx, network_control_rect(11));
    assert(s_view == TRANSFER_SAVED);
    tap(ctx, saved_control_rect(20));
    assert(s_forget_confirm && !strcmp(s_forget_ssid, "network3") && test_forget_count == 0);
    test_forget_error = ESP_FAIL;
    tap(ctx, network_control_rect(11));
    assert(test_forget_count == 1 && s_forget_confirm && s_network_message[0] && test_known_count == 1);
    tap(ctx, network_control_rect(12));
    assert(!s_forget_confirm && s_view == TRANSFER_SAVED && test_forget_count == 1);
    test_forget_error = ESP_OK;
    tap(ctx, saved_control_rect(20));
    tap(ctx, network_control_rect(11));
    assert(test_forget_count == 2 && !s_forget_confirm && !s_known_count && s_view == TRANSFER_NETWORKS);
    // 左键在确认条上只收起确认条。/ The left key only closes the band while it is up.
    test_known[0] = (tr_wifi_item_t){.ssid = "network3", .on_card = true, .saved = true};
    test_known_count = 1;
    refresh_known();
    tap(ctx, network_control_rect(11));
    tap(ctx, saved_control_rect(20));
    assert(s_forget_confirm);
    on_key(ctx, UI_KEY_1);
    assert(!s_forget_confirm && s_view == TRANSFER_SAVED && test_forget_count == 2);
    test_known_count = 0;
    stop_session();
    s_mode = READ_PICO_TRANSFER_MODE_AP;
    ctx->now_ms = 0;
}

int main(void) {
    uint8_t fb = 0;
    app_ctx_t ctx = {.fb = &fb};
    on_enter(&ctx);
    on_tick(&ctx);
    assert(test_qr_encodes == 0);
    qr_regression(&ctx);
    layout_bounds();
    saved_networks(&ctx);
    on_enter(&ctx);
    test_busy = true;
    tap(&ctx, control_rect(1));
    assert(s_view == TRANSFER_HOME);
    test_busy = false;
    tap(&ctx, control_rect(1));
    assert(s_view == TRANSFER_NETWORKS && s_scan_pending);
    network_ui_tick(&ctx);
    assert(s_network_count == 8 && !s_scan_pending && !s_known_count);
    assert(network_rows() < 8);
    tap(&ctx, network_control_rect(9));
    assert(s_network_page == 1);
    tap(&ctx, network_control_rect(7));
    assert(s_network_page == 0);
    tap(&ctx, network_control_rect(0));
    assert(s_view == TRANSFER_PASSWORD && !s_password[0] && s_save_checked);
    int joins = test_use_once_count;
    tap(&ctx, password_control_rect(46));
    assert(test_use_once_count == joins && s_view == TRANSFER_PASSWORD && s_network_message[0]);
    // 按在键上、滑出去松手不输入。/ Pressing a key and releasing outside types nothing.
    const EpdRect key0 = password_control_rect(0);
    ui_gesture_event_t cancel = {.type = UI_GESTURE_PRESS,.x0 = key0.x + 2,.y0 = key0.y + 2,.x = key0.x + 2,.y = key0.y + 2};
    on_gesture(&ctx, &cancel);
    cancel.type = UI_GESTURE_TAP;
    cancel.x = 650;
    on_gesture(&ctx, &cancel);
    assert(!s_password[0]);
    bool reachable[128] = {0};
    for (int mode = 0; mode < 3; ++mode) {
        s_keyboard_mode = mode;
        for (int i = 0; i < 40; ++i) reachable[(unsigned char)keyboard_chars()[i]] = true;
    }
    reachable[' '] = true;
    for (int c = 32; c < 127; ++c) assert(reachable[c]);
    s_keyboard_mode = 0;
    for (int i = 0; i < 70; ++i) tap(&ctx, password_control_rect(0));
    assert(strlen(s_password) == 64);
    tap(&ctx, password_control_rect(43));
    assert(strlen(s_password) == 63);
    tap(&ctx, password_control_rect(45));
    assert(s_password_visible);
    tap(&ctx, password_control_rect(47));
    assert(!s_save_checked);
    tap(&ctx, password_control_rect(47));
    assert(s_save_checked);
    test_use_once_error = ESP_FAIL;
    tap(&ctx, password_control_rect(46));
    assert(s_view == TRANSFER_PASSWORD && strlen(s_password) == 63 && s_network_message[0]);
    test_use_once_error = ESP_OK;
    tap(&ctx, password_control_rect(46));
    assert(s_view == TRANSFER_HOME && s_mode == READ_PICO_TRANSFER_MODE_STA && s_start_pending);
    assert(!s_password[0]);
    assert(!strcmp(test_used_ssid, "中文家庭网络") && s_sta_pending && s_sta_save);
    // 新网络没连上：不保存，退回原来的网络。/ The new network fails to join: nothing is saved and the previous
    // network comes back.
    on_tick(&ctx);
    test_status = (read_pico_transfer_status_t){.mode = READ_PICO_TRANSFER_MODE_STA, .state = READ_PICO_TRANSFER_ERROR,
                                                .last_error = ESP_FAIL};
    ctx.now_ms += 3000;
    on_tick(&ctx);
    assert(!s_sta_pending && !test_used_ssid[0] && test_commit_count == 1);
    test_status = (read_pico_transfer_status_t){0};
    tap(&ctx, control_rect(1));
    network_ui_tick(&ctx);
    tap(&ctx, network_control_rect(0));
    tap(&ctx, password_control_rect(0));
    tap(&ctx, password_control_rect(44));
    assert(s_view == TRANSFER_NETWORKS && !s_password[0]);
    // 左键在密码页等于取消。/ The left key cancels the password view.
    tap(&ctx, network_control_rect(0));
    tap(&ctx, password_control_rect(0));
    assert(s_view == TRANSFER_PASSWORD && s_password[0]);
    on_key(&ctx, UI_KEY_1);
    assert(s_view == TRANSFER_NETWORKS && !s_password[0]);
    test_scan_count = 0;
    tap(&ctx, network_control_rect(8));
    network_ui_tick(&ctx);
    assert(!s_network_count && s_network_message[0]);
    test_scan_error = ESP_FAIL;
    tap(&ctx, network_control_rect(8));
    network_ui_tick(&ctx);
    assert(!s_network_count && s_network_message[0]);
    tap(&ctx, network_control_rect(6));
    assert(s_view == TRANSFER_HOME && s_start_pending && s_mode == READ_PICO_TRANSFER_MODE_STA);
    int stops_before = test_stop_count;
    tap(&ctx, control_rect(2));
    assert(test_stop_count == stops_before + 1 && !s_start_pending);
    assert(ctx.request_return && ctx.request_app == NULL);
    on_enter(&ctx);
    on_tick(&ctx);
    test_status.changed_count = 1;
    ctx.now_ms = 3000;
    assert(on_tick(&ctx) == APP_REDRAW_FULL);
    assert(s_status.changed_count == 1);
    transfer_on_exit(&ctx);
    assert(!test_font_suspended);
    assert(test_store_changes == 1);
    on_enter(&ctx);
    on_tick(&ctx);
    s_root.is_flash = false;
    s_free = 123456;
    stops_before = test_stop_count;
    app_transfer.on_media_lost(&ctx);
    assert(test_font_suspended);
    assert(test_stop_count == stops_before + 1);
    assert(s_media_lost && !s_free && !s_qr_ready && !s_root.path[0]);
    assert(!s_start_pending && !s_session_started && s_view == TRANSFER_HOME);
    s_root.is_flash = true;
    app_transfer.on_media_lost(&ctx);
    assert(test_stop_count == stops_before + 1);
    puts("transfer_ui_host_test: PASS");
}
