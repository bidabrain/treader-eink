/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 事件循环。只做和页面无关的事：读触摸并去抖、三个实体键与菜单把手的路由、切页
 * 时调 on_exit/on_enter、按回调返回值决定怎么刷屏、电源键锁屏、无操作 2 分钟走
 * 同一锁屏、SD 卡上的字体延迟加载。页面自己的状态和刷新节奏都在 main/apps/ 各自的文件里。
 *
 * Event loop for page-agnostic work: touch debounce, the three keys and
 * the menu handle, on_exit/on_enter, present, lock, the same lock after
 * 2 minutes idle, delayed SD font load.
 * Page state and refresh cadence stay in main/apps/; gesture recognition is shared.
 *
 * 冻结：主循环只产出手势、不解释含义；只有 owns_keys 页可接管三键，
 * 且必须提供强刷和 request_menu 入口；把手仍按下即触发。
 * 接管页可选长按键回调，保留按下行为；同键单指500ms仅触发一次，中断取消。
 * 冻结（Treader，2026-11-17 改）：中键印着 home 图标，改为短按回首页、长按 0.5 秒整屏刷新；松手或按满才判定。
 * 原先短按即整屏刷新，和按键图标不符。首页（2026-11-17 起是书库）、holds_pmu 页（升级、自检）短按仍是刷新，不会被中途带走。
 * owns_keys 页在松手时以 KEY2 收到短按（书库阅读时用来开关工具条），长按刷新由主循环统一处理。
 * Frozen (Treader, changed 2026-11-17): the middle key carries a home icon, so a short press goes home and a
 * 500 ms hold does the full refresh, decided on release or at 500 ms. Formerly a press refreshed, which did not
 * match the icon. On Home and holds_pmu pages (upgrade, self-test) a short press still refreshes. owns_keys
 * pages get KEY2 on release as the short press; the loop handles the long-press refresh for every page.
 * Frozen: Produce gestures without interpreting page actions. KEY3 menu is global unless owns_keys provides
 * its own menu exit.
 * Owners may opt into a single 500ms same-key hold callback after the press action; interruptions cancel it.
 * The menu handle still fires on press.
 * 冻结：返回消费最近切页来源，恢复原页及菜单位置，不跳固定首页。
 * Frozen: Return consumes the latest page origin, restoring its page and menu position.
 * Treader 修订（2026-11-21，用户要求）：底部标签栏改成“常用 + 全部”，原来单独画的 KEY3 列表菜单换成“全部”页（一个普通
 * 页面）。上面说的“菜单”现在都指“全部”页：KEY3、把手和 request_menu 打开它，弹出的时机不变；没有返回来源时 request_return
 * 也打开它。原因：两处列同一份功能，留一份才好维护，也才好适配显示大小。
 * Treader revision (2026-11-21, user request): the bar became "pinned + All", and the separately drawn KEY3 list menu
 * became the All page (an ordinary page). "Menu" above now means the All page: KEY3, the handle and request_menu open
 * it at the same moments as before, and request_return with no origin opens it too. Reason: both listed the same
 * features; one copy is easier to keep and to fit to the display size.
 * Treader 2.0 修订（2026-12-19，用户要求专注本地阅读）：功能只剩书库、漫画、设置，“全部”页去掉；KEY3、把手和
 * request_menu 改成切到下一个功能（设置之后回书库），没有返回来源的 request_return 回书库。下载类后台任务没有了，锁屏
 * 不再为下载留着不睡。原因：联网内容交给 TreaderOS，三个功能放得下底栏，不需要“全部”页。
 * Treader 2.0 revision (2026-12-19, user request to focus on local reading): only the library, comics and settings
 * remain and the All page is gone; KEY3, the handle and request_menu go to the next feature (back to the library after
 * settings), and request_return with no origin goes to the library. No download jobs remain, so a lock no longer stays
 * awake for one. Reason: TreaderOS covers online content, and three features fit the bar without an All page.
 * Treader 2.0 修订（2026-12-20，用户要求）：底栏加了第一格“阅读”首页（时钟、继续阅读、阅读统计），成了四个功能；
 * KEY3 按 阅读 → 书库 → 漫画 → 设置 → 阅读 轮换，没有返回来源的返回和中键都回阅读首页。原因：首页要放阅读统计，书库专心
 * 做书架。
 * Treader 2.0 revision (2026-12-20, user request): the bar gained a first "Reading" home (clock, continue reading,
 * reading statistics), making four features; KEY3 cycles reading → library → comics → settings → reading, and a
 * return with no origin and the home key both go to the reading home. Reason: the home shows the statistics and the
 * library stays a shelf.
 * Treader 2.0 修订（2026-12-20，用户要求）：三键统一。左键只管返回，中键短按回阅读首页、长按刷新，右键在四个标签页的第一层
 * 循环切换（书库和漫画书架也是，不再拿来翻屏），阅读时翻下一页。书库、漫画仍是 owns_keys 页，按这个约定自己处理。原因：同一个键各页
 * 意思不同，书库的右键切不到漫画。
 * Treader 2.0 revision (2026-12-20, user request): uniform keys. Left only goes back, the middle key goes to the
 * reading home on a short press and refreshes on a hold, and right cycles the four tabs on their first level (the
 * library and comic shelves too, no longer paging them) and turns to the next page while reading. The library and
 * comics stay owns_keys pages and follow this themselves. Reason: one key meant different things on different
 * pages, and right in the library could not reach comics.
 * Treader 修订（2026-11-28，用户要求）：触摸改从 app_touch 读。刷屏期间点的那一下由采样任务排着，下一轮按顺序回放，手势和按键
 * 按住多久按那一帧读到的时间算；切页、整页重画、锁屏之后排着的丢掉。原因：刷屏时抬手又点的第二下以前整个丢掉。
 * Treader revision (2026-11-28, user request): touch now comes from app_touch. A tap made during a present is queued by
 * the sampling task and replayed in order on the next ticks, with gesture and key hold times taken from when each
 * frame was read; whatever is queued is dropped after a page switch, a whole redraw or a lock. Reason: a second tap
 * made while the screen was still refreshing used to be lost whole.
 */

#include "../perf_diag.h"
#include "app_loop.h"
#include "app_touch.h"

#include <stdio.h>
#include <string.h>

#include "app_registry.h"
#include "tr_dict.h"
#include "tr_nav.h"
#include "display.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "settings.h"
#include "sleep.h"
#include "ttf_font.h"
#include "ui_kit.h"
#include "ui_menu.h"
#include "auto_turn.h"
#include "ui_gesture.h"
#include "pinyin_ime.h"
#include "book_cover.h"
#include "treader_net.h"
#include "tr_board.h"
#include "tr_ui.h"
#include "tr_pin.h"
#include "tr_time.h"
#include "tr_update.h"

#define TAG "app_loop"

// 触摸芯片报点率远高于屏幕，主循环空转一轮只等这么久。
// Touch reports far faster than the panel; idle this long per loop.
#define LOOP_TICK_MS 5
// SD 卡插上或者刚挂好时，隔一会儿再试一次存在设置里的字体。
// Retry the saved SD font shortly after a card appears or mounts.
#define FONT_RETRY_INTERVAL_MS 3000
#define MEDIA_POLL_INTERVAL_MS 500
// 每隔这么久问一次挂着的卡还应不应答，发现检测脚漏掉的换卡。/ How often the mounted card is asked to answer, to catch
// swaps the detect pin missed.
#define CARD_CHECK_INTERVAL_MS 5000

// 页面要求的“保持唤醒”。/ Keep-awake requested by a page.
static bool s_hold_awake;

void app_loop_hold_awake(bool on) { s_hold_awake = on; }

static int64_t s_lock_ignore_until_ms;

bool app_frontlight_set(bool on, int brightness, int warmth) {
    if (!(tr_board_caps() & TR_BOARD_CAP_FRONTLIGHT)) return false;
    const tr_frontlight_t state = {on, brightness, warmth};
    if (tr_board_frontlight_set(&state) != ESP_OK) return false;
    app_settings_set_frontlight(on, brightness, warmth);
    return true;
}

void app_lock_ignore_for(int64_t ms) {
    s_lock_ignore_until_ms = esp_timer_get_time() / 1000 + ms;
}

void app_present(app_ctx_t* ctx, const app_desc_t* app, app_redraw_t redraw) {
    enum EpdDrawError result = EPD_DRAW_SUCCESS;
    if (redraw == APP_REDRAW_PAGE || redraw == APP_REDRAW_FULL) tr_status_forget();
    if (app->present != NULL && app->present(ctx, redraw)) return;
    switch (redraw) {
        case APP_REDRAW_NONE:
        case APP_REDRAW_DONE:
            return;
        case APP_REDRAW_AREA: {
            // 回调已经画好了 fb，这里只负责把它那一块推上屏。
            // The callback already painted fb; push that rectangle only.
            EpdRect area = app->area_hint != NULL
                ? app->area_hint(ctx)
                : ui_content_refresh_area();
            result = update_display_area_with(
                ctx->hl, tr_board_waveform(), APP_DYNAMIC_REFRESH_MODE, area
            );
            break;
        }
        case APP_REDRAW_FULL:
            if (app->render != NULL) app->render(ctx, ctx->fb);
            result = APP_PAGE_FORCE_FULL
                ? update_display_full(ctx->hl)
                : update_display_mode(ctx->hl, APP_PAGE_REFRESH_MODE);
            break;
        case APP_REDRAW_PAGE:
        default:
            if (app->render != NULL) app->render(ctx, ctx->fb);
            result = update_display_mode(ctx->hl, APP_PAGE_REFRESH_MODE);
            break;
    }
    guard_draw_result(ctx->hl, result);
}

// 中断边界先清页面装饰再清识别器。/ Clear decoration before resetting recognition.
static void cancel_gesture(app_ctx_t* ctx, const app_desc_t* app, ui_gesture_t* gesture) {
    if (gesture->active && app->on_gesture) {
        ui_gesture_event_t event = { .type = UI_GESTURE_CANCEL,
            .x0 = gesture->x0, .y0 = gesture->y0, .x = gesture->x, .y = gesture->y };
        const app_desc_t* requested = ctx->request_app;
        bool menu_requested = ctx->request_menu;
        bool return_requested = ctx->request_return;
        app_redraw_t redraw = app->on_gesture(ctx, &event);
        ctx->request_app = requested;
        ctx->request_menu = menu_requested;
        ctx->request_return = return_requested;
        ui_gesture_reset(gesture);
        app_present(ctx, app, redraw);
    }
    ui_gesture_reset(gesture);
}

static void present_page(app_ctx_t* ctx, const app_desc_t* app,
                         ui_gesture_t* gesture, app_redraw_t redraw) {
    if (redraw == APP_REDRAW_PAGE || redraw == APP_REDRAW_FULL)
        cancel_gesture(ctx, app, gesture);
    app_present(ctx, app, redraw);
}

// 当前页按哪一档显示大小画、算点击区。/ The display size the current page draws and hit-tests at.
static void apply_scale(const app_desc_t* page) {
    ui_set_scale(page->fixed_scale ? 100 : app_settings_display_pct());
}

// 切页：先让上一页收尾，再给新页一次 on_enter，最后整页画出来。
// Leave the old page, enter the new one, then present a full page.
static void switch_to(
    app_ctx_t* ctx, const app_desc_t** current, const app_desc_t* next
) {
    if (next == NULL || next == *current) return;
    if ((*current)->on_exit != NULL) (*current)->on_exit(ctx);
    *current = next;
    apply_scale(next);
    if (next->on_enter != NULL) next->on_enter(ctx);
    app_present(ctx, next, next->enter_full ? APP_REDRAW_FULL : APP_REDRAW_PAGE);
    // 切页期间点的是旧页，不带到新页。/ Taps made during the switch were aimed at the old page; drop them.
    app_touch_flush();
    ESP_LOGI(TAG, "page -> %s", next->title);
}

// 空槽常带着抬起事件或残留坐标，不能进页面看到的快照；抬手后保留最后一次位置。
// Empty slots often carry lift events or stale coords; keep last position on lift.
static void debounce_touch(
    tr_touch_t* latest, const tr_touch_t* raw, bool released
) {
    if (raw->touched) {
        *latest = *raw;
        for (int i = 0; i < TR_TOUCH_MAX_POINTS; i++) {
            if (!latest->points[i].active) {
                memset(&latest->points[i], 0, sizeof(latest->points[i]));
            }
        }
    } else if (released) {
        latest->touched = false;
        latest->count = 0;
        for (int i = 0; i < TR_TOUCH_MAX_POINTS; i++) {
            latest->points[i].active = false;
        }
    }
}

// 每挂上一张卡加一；TF 卡字体在这一次挂载上加载失败过就不再反复重试（每次重试都会卸掉当前字体），换卡或重新挂载后
// 再试一次。/ Bumped per mounted card; a TF font that failed on this mount is not retried over and over (each retry
// unloads the current font), but gets one more try after a swap or remount.
static uint32_t s_media_gen;
static uint32_t s_font_fail_gen = UINT32_MAX;
static char s_font_fail_path[160];

static bool try_load_saved_sd_font(bool allow_probe) {
    const char* path = app_settings_font_path();
    if (ttf_font_path_is_builtin(path)) return false;
    // 传书期间暂停读卡上字体：这时打不开不算失败，否则停服后不会再重试，一直停在内置字库。
    // SD fonts are suspended during transfer: a refusal then is not a failure, or the font would never be retried
    // after the server stops and the built-in font would stay.
    if (ttf_font_sd_suspended()) return false;
    if (s_font_fail_gen == s_media_gen && strcmp(s_font_fail_path, path) == 0) return false;
    if (ttf_font_ready() && !ttf_font_is_builtin()
        && strcmp(ttf_font_path(), path) == 0) {
        return false;
    }

    tr_sd_info_t info;
    esp_err_t err = tr_board_sd_get_info(&info);
    if (err == ESP_ERR_NOT_FINISHED) return false;
    if (!info.mounted) {
        if (allow_probe && err == ESP_ERR_INVALID_STATE) tr_board_sd_start_probe();
        return false;
    }
    if (ttf_font_open(path) == ESP_OK && !ttf_font_is_builtin()) return true;
    ESP_LOGW(TAG, "TF font not loaded on this card; retry after a card change");
    s_font_fail_gen = s_media_gen;
    snprintf(s_font_fail_path, sizeof(s_font_fail_path), "%s", path);
    return false;
}

// 先停文件使用者，再换字体；此处只观察挂载，不卸载也不重新挂载。
// Stop file consumers before font fallback; observe mounting without unmounting or remounting.
// Treader：卡重新插上（或开机后才插）就自动重挂；只在我们发起重挂后才算“重新得到卡”。
// Treader: remount automatically when a card is reinserted (or inserted after boot); only a remount we started
// counts as regaining the card.
static bool s_last_present;
static bool s_remount_pending;

static bool poll_media(app_ctx_t* ctx, const app_desc_t* current,
                       bool* mounted, bool* invalidated) {
    tr_sd_info_t info = {0};
    esp_err_t err = tr_board_sd_get_info(&info);
    if (err == ESP_ERR_NOT_FINISHED) return false;
    bool ready = err == ESP_OK && info.mounted;
    // 每次开机第一次见到卡挂好，清理在线升级下载过的升级包。/ First mounted card per boot: clean up the online
    // upgrade's downloaded package.
    static bool s_boot_cleanup;
    if (ready && !s_boot_cleanup) {
        s_boot_cleanup = true;
        tr_update_boot_cleanup();
        tr_dict_make_folder();
    }
    const bool inserted = info.present && !s_last_present;
    s_last_present = info.present;
    if (s_remount_pending && ready) {
        // 新卡挂好了：清掉旧卡的缓存，让当前页重新进入，字体由下面的定期重试恢复。
        // The new card is mounted: drop old-card caches and re-enter the page; the periodic retry restores the font.
        s_remount_pending = false;
        s_media_gen++;
        *mounted = true;
        *invalidated = false;
        tr_dict_make_folder();
        pinyin_ime_unload();
        book_cover_release();
        if (current->on_exit) current->on_exit(ctx);
        if (current->on_enter) current->on_enter(ctx);
        ESP_LOGI(TAG, "card remounted");
        return true;
    }
    if (!ready && info.present && (inserted || err == ESP_ERR_INVALID_STATE) && !tr_net_busy()) {
        // 失效的卡要先确认没有使用者再重挂：页面已在丢卡时收尾，字体已切回内置。
        // Remount only with no users left: the page wound down at loss and the font is already built in.
        if (ttf_font_ready() && !ttf_font_is_builtin()) ttf_font_open_builtin();
        if (tr_board_sd_remount() == ESP_ERR_NOT_FINISHED) s_remount_pending = true;
        else s_remount_pending = false;
    }
    if (!info.present) s_remount_pending = false;
    bool lost = *mounted && !ready;
    *mounted = ready;
    if (ready) *invalidated = false;
    if (!lost) return false;
    *invalidated = true;
    // 后台同步还在写卡就让它停下。/ Stop a background sync that is still writing to the card.
    tr_net_cancel();
    if (current->on_media_lost) current->on_media_lost(ctx);
    if (ttf_font_ready() && !ttf_font_is_builtin()) ttf_font_open_builtin();
    return true;
}

// 电源键和空闲超时共用：收掉手势，走锁屏路径，浅睡回来后重画。
// Shared by the power key and the idle timeout: cancel input, lock, redraw after light sleep.
static void lock_and_resume(
    app_ctx_t* ctx, const app_desc_t* current, ui_gesture_t* gesture,
    int* held_key, bool* media_mounted, bool* media_invalidated, int64_t* last_media_poll_ms
) {
    *held_key = -1;
    cancel_gesture(ctx, current, gesture);
    // 锁屏画面和密码键盘期间不替主循环排触摸。/ No touch is queued for the loop during the lock face and the PIN pad.
    app_touch_pause();
    // 每次锁屏都先让页面存好进度（浅睡也是）：锁屏书卡读到的是最新进度，锁着时没电也不丢。
    // Let the page save progress before every lock (light sleep too): the lock card shows the latest progress and
    // nothing is lost if the battery dies while locked.
    if (current->on_lock != NULL) current->on_lock(ctx);
    // 要断主机电时先让页面收尾（停网络、关传感器、存进度）；只有下电失败才会回到这里重新进页。
    // Before the host loses power let the page wind down (network, sensors, progress); re-enter only if power-down failed.
    const bool powers_down = app_lock_powers_down();
    const bool winds_down = powers_down || current->blocks_idle_sleep;
    // Treader：每次锁屏都先停掉后台联网（浅睡也是）：断电会写到一半，浅睡时 Wi-Fi 还开着会睡死，按电源键醒不过来。
    // 传书页的服务也开着 Wi-Fi，浅睡前同样让它收掉，醒来再进页。2.0 起没有下载要留着跑，锁屏一律先停。
    // Treader: stop the background network job before every lock, light sleep included: power-down would cut a write,
    // and light sleep with Wi-Fi still up can hang so the power key no longer wakes it. The transfer page's service also
    // holds Wi-Fi, so it winds down before light sleep too and re-enters on wake. From 2.0 no download needs to keep
    // running, so every lock stops it first.
    if (tr_net_busy()) ESP_LOGI(TAG, "lock: stopping background sync");
    if (!tr_net_stop(8000)) ESP_LOGW(TAG, "sync still running at lock");
    if (winds_down && current->on_exit != NULL) current->on_exit(ctx);
    enter_lock_and_sleep(ctx->hl, &s_lock_ignore_until_ms);
    // 开了锁屏密码：过关之前不回任何页面。/ With a lock PIN set, no page returns before the gate is passed.
    tr_pin_gate(ctx->hl, &s_lock_ignore_until_ms);
    // 锁屏期间可能换过卡（浅睡时检测脚的变化不会被看到）：先问一次卡，换过就按拔卡处理再重新挂载。
    // The card may have been swapped while locked (light sleep never sees the detect pin change): ask the card first;
    // a swap is handled like a removal and remounted.
    tr_board_sd_check();
    if (winds_down && current->on_enter != NULL) current->on_enter(ctx);
    ctx->now_ms = esp_timer_get_time() / 1000;
    poll_media(ctx, current, media_mounted, media_invalidated);
    *last_media_poll_ms = ctx->now_ms;
    ctx->consumed = true;
    ctx->pressed = false;
    ctx->released = false;
    // 屏上是锁屏画面，要整屏 GC16 才换得干净（见 sleep.c 的 lock_face_leave）。/ The panel shows the lock face, and only a
    // full GC16 replaces it cleanly (see lock_face_leave in sleep.c).
    app_present(ctx, current, APP_REDRAW_FULL);
    app_touch_resume();
}

// 整屏 GC16 重画当前页（中键长按）。/ Full GC16 redraw of the page (middle-key hold).
static void full_refresh(app_ctx_t* ctx, const app_desc_t* current) {
    tr_status_forget();
    if (current->present != NULL && current->present(ctx, APP_REDRAW_FULL)) {
    } else if (current->render != NULL) {
        current->render(ctx, ctx->fb);
        guard_draw_result(ctx->hl, update_display_full(ctx->hl));
    }
}

// 插拔充电线后换状态栏的电池图标：每 3 秒看一次，连着两次都和屏上不一样才重画，两次重画至少隔 30 秒，充电芯片在快满时
// 来回跳也不会一直闪。屏上没有状态栏就不用管。
// Update the status bar's battery icon after the cable goes in or out: look every 3 s, repaint once two looks in a row
// differ from the screen, and at most every 30 s so a charger flapping near full never keeps flashing. Nothing to do
// without a status bar on screen.
static bool charge_changed(int64_t now_ms) {
    static int64_t s_look_ms, s_paint_ms = -30000;
    static int s_differs;
    if (now_ms - s_look_ms < 3000) return false;
    s_look_ms = now_ms;
    const int shown = tr_status_charging();
    int pct = -1;
    bool charging = false;
    if (shown < 0 || !tr_board_battery(&pct, &charging) || pct < 0 || charging == (shown == 1)) {
        s_differs = 0;
        return false;
    }
    if (++s_differs < 2 || now_ms - s_paint_ms < 30000) return false;
    s_differs = 0;
    s_paint_ms = now_ms;
    return true;
}

void app_loop_run(const app_loop_config_t* config) {
    const app_desc_t* current = config->first_app != NULL
        ? config->first_app
        : app_home_page();

    tr_touch_t latest = { 0 };

    app_ctx_t ctx = {
        .hl = config->hl,
        .fb = config->fb,
        .sensor_ready = config->sensor_ready,
        // 连续 DU 只给已删掉的触摸演示页用，开机不再申请它的 812 KB 状态表。/ Continuous DU only served the
        // removed touch demo page, so its 812 KB state table is no longer allocated at boot.
        .continuous_ready = false,
        .touch = &latest,
    };

    bool was_touched = false;
    ui_gesture_t gesture = {0};
    const app_desc_t* return_app = NULL;
    int return_leaf = 0;
    int held_key = -1;
    int64_t held_since_ms = 0;
    bool key2_pending = false;   // 中键按下，等松手或按满 0.5 秒 / Middle key down, awaiting release or 500 ms
    int64_t key2_since_ms = 0;
    int64_t last_lock_poll_ms = 0;
    int64_t last_input_ms = esp_timer_get_time() / 1000;
    // 开机照设置点亮前光（有的话）。/ Light the frontlight as saved (when there is one).
    if (tr_board_caps() & TR_BOARD_CAP_FRONTLIGHT) {
        bool on;
        int brightness, warmth;
        app_settings_frontlight(&on, &brightness, &warmth);
        if (!app_frontlight_set(on, brightness, warmth)) ESP_LOGW(TAG, "frontlight restore failed");
    }
    int64_t last_font_retry_ms = 0;
    int64_t last_media_poll_ms = 0;
    int64_t last_card_check_ms = 0;
    bool media_mounted = ttf_font_ready() && !ttf_font_is_builtin();
    bool media_invalidated = false;
    app_lock_ignore_for(APP_LOCK_IGNORE_BOOT_MS);
    // 时区和自动校时按设置生效；系统时间还没设过就从 PMU 的 RTC 读回来（深睡、关机醒来都是重新开机）。
    // Apply the zone and auto-time switch; restore the clock from the PMU RTC when unset (waking from deep sleep or
    // power-off is a fresh boot).
    tr_time_restore();
    // 开机也要过锁屏密码（深睡、关机醒来都是重新开机）；过关之前不进任何页面。
    // Boot passes the lock PIN too (waking from deep sleep or power-off is a fresh boot); no page opens before it.
    apply_scale(current);
    tr_pin_gate(ctx.hl, &s_lock_ignore_until_ms);

    if (current->on_enter != NULL) current->on_enter(&ctx);
    poll_media(&ctx, current, &media_mounted, &media_invalidated);
    // 首帧必须整屏 GC16：fb 里还是 app_main 画的开机图，DU 盖不掉。
    // First frame must be full GC16: fb still holds the splash; DU cannot cover it.
    app_present(&ctx, current, APP_REDRAW_FULL);
    app_touch_start();
    ESP_LOGI(TAG, "UI ready on %s", current->title);

    int64_t alive_ms = 0;
    while (true) {
        // 临时诊断：每 30 秒报一次还活着、在哪页、内存剩多少。设备卡住时日志停在哪里就知道卡在哪。
        // Temporary diagnostics: every 30 s report alive, the page and free memory. When the device hangs, where the log
        // stops shows where it got stuck.
        const int64_t alive_now = esp_timer_get_time() / 1000;
        if (alive_now - alive_ms >= 30000) {
            alive_ms = alive_now;
            ESP_LOGI(TAG, "alive %s int=%u psram=%u sync=%d", current->title,
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM), (int)tr_net_busy());
        }
        // 设置页改了显示大小也在下一轮生效。/ A display-size change in settings applies from the next tick too.
        apply_scale(current);
        perf_loop_tick();
        tr_touch_t touch = { 0 };
        // 主循环忙着的时候点的几下由采样任务排着，这里按顺序拿；in_ms 是那一帧读到的时间，手势和按键时长都按它算。
        // Taps made while the loop was busy were queued by the sampling task and come here in order; in_ms is when the
        // frame was read, and gestures and key hold times are measured with it.
        int64_t in_ms = 0;
        esp_err_t err = app_touch_read(&touch, &in_ms);
        ctx.input_ms = in_ms;
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "CST836U read failed: %s", esp_err_to_name(err));
            memset(&touch, 0, sizeof(touch));
        }

        const bool pressed = touch.touched && !was_touched;
        const bool released = !touch.touched && was_touched;
        debounce_touch(&latest, &touch, released);
        ctx.now_ms = esp_timer_get_time() / 1000;
        const int64_t tick_start_ms = ctx.now_ms;
        // 触摸、独占 PMU、以及声明不自动休眠的页都算活动。页面自己的轮询刷新不重置。
        // Touch, PMU-owning pages, and pages that block idle sleep count as activity. A page's own poll does not reset it.
        if (current->holds_pmu || current->blocks_idle_sleep
            || (err == ESP_OK && (touch.touched || released))) {
            last_input_ms = ctx.now_ms;
        }
        ctx.pressed = pressed;
        ctx.released = released;
        ctx.consumed = false;
        ctx.request_app = NULL;
        ctx.request_menu = false;
        ctx.request_return = false;

        if (ctx.now_ms - last_media_poll_ms >= MEDIA_POLL_INTERVAL_MS) {
            last_media_poll_ms = ctx.now_ms;
            if (ctx.now_ms - last_card_check_ms >= CARD_CHECK_INTERVAL_MS) {
                last_card_check_ms = ctx.now_ms;
                tr_board_sd_check();
            }
            if (poll_media(&ctx, current, &media_mounted, &media_invalidated)) {
                held_key = -1;
                key2_pending = false;
                cancel_gesture(&ctx, current, &gesture);
                ctx.consumed = true;
                ctx.pressed = ctx.released = false;
                was_touched = touch.touched;
                app_present(&ctx, current, APP_REDRAW_FULL);
                app_touch_flush();
                // 本轮旧输入不再触发动作，下一轮恢复正常事件处理。
                // Discard this tick's stale input, then resume normal dispatch next tick.
                vTaskDelay(pdMS_TO_TICKS(LOOP_TICK_MS));
                continue;
            }
        }

        if (err != ESP_OK) {
            held_key = -1;
            key2_pending = false;
            cancel_gesture(&ctx, current, &gesture);
            ctx.consumed = true;
        }
        if (pressed && err == ESP_OK) {
            held_key = -1;
            const int key = ui_key_hit_test(touch.x, touch.y);
            const bool handle_hit = ui_menu_handle_hit_test(touch.x, touch.y) && !current->tab_nav;
            ctx.consumed = true;
            if (key >= 0 || handle_hit) cancel_gesture(&ctx, current, &gesture);
            // 抬手才动作的点击：手指按着的时候先给屏幕上电，抬手就能刷。按下就动作的键马上会自己上电。/ For presses that act
            // on lift, power the panel while the finger is down so the refresh can start at once. Keys that act on press
            // power it themselves right away.
            if ((key < 0 && !handle_hit) || key == UI_KEY_2) {
                if (!current->holds_pmu) rails_touch_down();
            }
            if (key == UI_KEY_2) {
                // 中键先不动作，松手或按满 0.5 秒再定是回首页还是刷新。/ Defer the middle key until release or 500 ms.
                key2_pending = touch.count == 1;
                key2_since_ms = in_ms;
            } else if (key >= 0 && current->owns_keys) {
                app_redraw_t redraw = current->on_key ? current->on_key(&ctx, key) : APP_REDRAW_NONE;
                present_page(&ctx, current, &gesture, redraw);
                if (current->on_key_long && touch.count == 1) {
                    held_key = key;
                    held_since_ms = in_ms;
                }
            } else if (key == UI_KEY_3 || handle_hit) {
                // KEY3 和把手切到下一个功能（设置之后回阅读首页）。/ KEY3 and the handle go to the next feature (back to
                // the reading home after settings).
                ctx.request_menu = true;
            } else if (key >= 0) {
                app_redraw_t redraw = current->on_key ? current->on_key(&ctx, key) : APP_REDRAW_NONE;
                if (redraw == APP_REDRAW_NONE)
                    ESP_LOGI(TAG, "KEY%d pressed, no action bound", key + 1);
                present_page(&ctx, current, &gesture, redraw);
            } else if (current->on_gesture) {
                ctx.consumed = false;
            } else {
                // 旧页按下先收到 consumed=true，仅 NONE 为同轮 tick 放行。
                // Legacy press sees consumed=true; only NONE clears it for this tick.
                app_redraw_t redraw = current->on_touch
                    ? current->on_touch(&ctx, &latest) : APP_REDRAW_NONE;
                app_present(&ctx, current, redraw);
                if (redraw == APP_REDRAW_NONE) ctx.consumed = false;
            }
        }
        if (err == ESP_OK) was_touched = touch.touched;
        if (current->on_gesture && err == ESP_OK) {
            ui_gesture_event_t event;
            app_ctx_t at = ctx;
            at.now_ms = in_ms;
            if (ui_gesture_feed(&gesture, &at, &event)) {
                app_redraw_t redraw = current->on_gesture(&ctx, &event);
                present_page(&ctx, current, &gesture, redraw);
                if (redraw != APP_REDRAW_NONE) ctx.consumed = true;
            }
        }

        ctx.now_ms = esp_timer_get_time() / 1000;
        // 页面在这一轮里阻塞了 5 秒以上（比如设置锁屏密码时自己读触摸的键盘）：那段时间是用户在操作，不算空闲。
        // A page blocked for long in this tick (over 5 s, e.g. the PIN pad reading touch itself while setting a PIN): the user
        // was active then, so it does not count as idle.
        if (ctx.now_ms - tick_start_ms > 5000) last_input_ms = ctx.now_ms;
        rails_idle_check(ctx.now_ms);

        // 实体翻页键交给有 on_page 的页（看书、看漫画），别的页不理。/ Physical page keys go to pages with on_page
        // (books, comics); other pages ignore them.
        const int page_key = tr_board_take_page_key();
        if (page_key != 0) {
            last_input_ms = ctx.now_ms;
            if (current->on_page) present_page(&ctx, current, &gesture, current->on_page(&ctx, page_key));
        }
        // 前光键短按只开关前光，亮度和冷暖用设置里的值，开关存进设置（同 TreaderOS）。/ A short press of the
        // frontlight key only switches it on or off, with brightness and warmth from the settings, and saves the
        // switch (as in TreaderOS).
        if (tr_board_take_light_key()) {
            last_input_ms = ctx.now_ms;
            bool on;
            int brightness, warmth;
            app_settings_frontlight(&on, &brightness, &warmth);
            if (!app_frontlight_set(!on, brightness, warmth)) ESP_LOGW(TAG, "frontlight toggle failed");
            else ESP_LOGI(TAG, "frontlight %s by key", on ? "off" : "on");
        }

        // 电源键短按或空闲超时 = 锁屏。自检页要连着占用 PMU，这时不抢它的事件队列。
        // Short power-key press or idle timeout locks. A page that holds the PMU keeps its event queue.
        if ((tr_board_caps() & TR_BOARD_CAP_POWER_KEY) && !current->holds_pmu
            && ctx.now_ms - last_lock_poll_ms >= APP_LOCK_POLL_MS) {
            last_lock_poll_ms = ctx.now_ms;
            if (tr_board_take_power_key()) {
                if (ctx.now_ms < s_lock_ignore_until_ms) {
                    ESP_LOGI(TAG, "ignore boot KEY_SHORT");
                } else {
                    lock_and_resume(
                        &ctx, current, &gesture, &held_key, &media_mounted, &media_invalidated,
                        &last_media_poll_ms
                    );
                    key2_pending = false;
                    last_input_ms = ctx.now_ms;
                }
            } else if (tr_net_busy() || auto_turn_active() || s_hold_awake) {
                // Treader：后台同步在跑、正在定时自动翻页、或页面要求保持唤醒时不自动锁屏。/ Treader: no idle lock while
                // background sync runs, pages turn automatically, or a page holds the device awake.
                last_input_ms = ctx.now_ms;
            } else if (ctx.now_ms >= s_lock_ignore_until_ms && app_settings_lock_idle_ms() > 0
                       && ctx.now_ms - last_input_ms >= app_settings_lock_idle_ms()) {
                ESP_LOGI(TAG, "idle lock");
                lock_and_resume(
                    &ctx, current, &gesture, &held_key, &media_mounted, &media_invalidated,
                    &last_media_poll_ms
                );
                key2_pending = false;
                last_input_ms = ctx.now_ms;
            }
        }

        // 设置里存的字体在 SD 卡上，开机时卡可能还没挂好，这里定期重试。
        // The saved font lives on the card; retry until the mount is ready.
        // The saved font lives on the card; retry until the mount is ready.
        if (ctx.now_ms - last_font_retry_ms >= FONT_RETRY_INTERVAL_MS) {
            last_font_retry_ms = ctx.now_ms;
            if (try_load_saved_sd_font(!media_invalidated)) {
                held_key = -1;
                key2_pending = false;
                cancel_gesture(&ctx, current, &gesture);
                ctx.consumed = true;
                app_present(&ctx, current, APP_REDRAW_FULL);
                app_touch_flush();
                ESP_LOGI(TAG, "TTF font ready");
            }
        }

        if (held_key >= 0) {
            if (ctx.request_app || ctx.request_menu || ctx.request_return || !touch.touched ||
                touch.count != 1 || ui_key_hit_test(touch.x, touch.y) != held_key ||
                in_ms < held_since_ms) {
                held_key = -1;
            } else if (!pressed && in_ms - held_since_ms >= UI_LONG_PRESS_MS) {
                int key = held_key;
                held_key = -1;
                ctx.consumed = true;
                present_page(&ctx, current, &gesture, current->on_key_long(&ctx, key));
            }
        }
        if (key2_pending) {
            const bool on_key2 = touch.touched && touch.count == 1 && ui_key_hit_test(touch.x, touch.y) == UI_KEY_2;
            if (ctx.request_app || ctx.request_menu || ctx.request_return || (touch.touched && !on_key2)) {
                key2_pending = false;   // 滑走、多指或已经要切页 / Slid away, multi-touch, or already switching
            } else if (on_key2 && in_ms - key2_since_ms >= UI_LONG_PRESS_MS) {
                key2_pending = false;
                ctx.consumed = true;
                full_refresh(&ctx, current);
            } else if (!touch.touched) {
                key2_pending = false;
                ctx.consumed = true;
                const app_desc_t* home = app_home_page();
                if (current->owns_keys && current->on_key) {
                    present_page(&ctx, current, &gesture, current->on_key(&ctx, UI_KEY_2));
                } else if (current == home || current->holds_pmu) {
                    full_refresh(&ctx, current);
                } else {
                    ctx.request_app = home;
                }
            }
        }
        if (!ctx.request_app && !ctx.request_menu && !ctx.request_return && current->on_tick != NULL) {
            app_redraw_t redraw = current->on_tick(&ctx);
            if (redraw == APP_REDRAW_PAGE || redraw == APP_REDRAW_FULL) held_key = -1;
            present_page(&ctx, current, &gesture, redraw);
        }
        if (!ctx.request_app && !ctx.request_menu && !ctx.request_return && !touch.touched && !current->holds_pmu
            && charge_changed(ctx.now_ms))
            present_page(&ctx, current, &gesture, APP_REDRAW_PAGE);
        // 返回来源优先；普通请求仍按切页优先处理。
        // Return requests win; ordinary requests still prioritize page switches.
        if (ctx.request_return || ctx.request_app || ctx.request_menu) {
            held_key = -1;
            const app_desc_t* next = ctx.request_app;
            const bool go_back = ctx.request_return;
            // 下面会清掉请求标志，先记下有没有菜单请求。/ The flags are cleared below; remember the menu request first.
            const bool want_menu = ctx.request_menu;
            cancel_gesture(&ctx, current, &gesture);
            ctx.request_app = NULL;
            ctx.request_menu = false;
            ctx.request_return = false;
            ctx.consumed = true;
            // 菜单请求（KEY3、把手）切到下一个功能；没有返回来源的回阅读首页。/ A menu request (KEY3, the handle) goes
            // to the next feature; a return with no origin goes to the reading home.
            if (!next && want_menu) next = tr_nav_next_app(current);
            else if (!next && go_back && !return_app) next = tr_nav_tab_app(TR_TAB_HOME);
            if (go_back && return_app) {
                if (current->on_exit) current->on_exit(&ctx);
                current = return_app;
                return_app = NULL;
                apply_scale(current);
                if (current->on_enter) current->on_enter(&ctx);
                // 初始化后恢复通用页码，避免 on_enter 的默认页码覆盖来源。
                // Restore the shared leaf after initialization overrides its default.
                ctx.leaf = return_leaf;
                app_present(&ctx, current, APP_REDRAW_PAGE);
                app_touch_flush();
            } else if (next && next != current) {
                return_app = current;
                return_leaf = ctx.leaf;
                switch_to(&ctx, &current, next);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(LOOP_TICK_MS));
    }
}
