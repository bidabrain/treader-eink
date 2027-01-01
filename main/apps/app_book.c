/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 图书书架、阅读、目录与页内进度；文件解析和排版由book模块负责。
 * Book shelf, reader, TOC and progress; book modules own parsing and pagination.
 *
 * 冻结：Phase4b统一手势入口并接管三键；工具条保留强刷。
 * 冻结（Treader 2.0，2026-12-20 用户要求改）：三键统一为左键只管返回、中键回阅读首页、右键阅读时下一页、目录里下一屏、书架上切到下一个
 * 功能。原来是上页/工具条/下页，书架上右键翻屏，导致书库切不到漫画、同一个键各页意思不同。工具条改由点屏幕中间打开。屏幕翻页在抬起提交，不画按下态。
 * 晃动实验默认关，只翻下一页；离页关闭AOI2并休眠。render只绘图。
 * 预渲染回调返回前收齐，避免菜单/锁屏绕过页内TTF锁。
 * 普通翻页正文与页脚分区刷新；页脚只驱动变化像素，整屏强刷仍清全屏。
 * 中键短按回阅读首页，长按 500ms 由主循环整屏刷新。
 * 用户授权基础管理：长按书架先看完整详情，清进度与删文件分别确认；失败保留待重试记录，不自动回收其他书进度。
 * 用户修订：单本管理为书架弹窗；管理页用于批量操作。分页和排序保留勾选，筛选/应用搜索及重扫清除勾选。
 * 失败进度仅按变更路径失效；删除后的清理重试保留到本次开机结束，不随切页释放。
 * 卡失效时先保存进度并关闭阅读资源，再由主循环回退字体；禁止自动续读失效挂载。
 * Treader 修订：阅读工具条的“清残影”换成“排版”（中键长按就是整屏刷新），排版面板调行距、段距、页边距、首行缩进和行下虚线，
 * 改了立即按当前位置重排并存进设置。/ Treader revision: the reading toolbar's full-refresh tool becomes Layout (a
 * middle-key hold already refreshes); its panel sets line and paragraph spacing, margins, first-line indent and rules
 * under lines, re-paginating at the current position at once and saving to settings.
 * Treader 修订（2026-11-17）：首页并入书库，书库是开机页。原来的续读弹窗换成书架顶部常驻的“继续阅读”卡片，点了才打开，
 * 大书照样不会在进书架时阻塞。中键（home）在书架上回第一页，已在第一页则整屏刷新。
 * 用户修订：图片点击后才加载，预览返回不改变正文分页；只缓存当前章节最近查看的一幅图，已读重复位置不冒充全书首次位置。
 * Treader 2.0 修订：番茄、微信读书和书城从书库里去掉（2.0 只做本地阅读，联网内容交给 TreaderOS），书库右上角不再有“书城”，
 * 筛选条没有更新胶囊，来源胶囊只剩“全部 / 本地”，详情里没有“检查这本更新”。
 * Frozen: Phase4b uses the shared gesture entry and owns the three keys; the toolbar keeps full refresh.
 * Frozen (Treader 2.0, changed 2026-12-20 at the user's request): the keys are uniform: left only goes back, the middle
 * key goes to the reading home, right is the next page while reading, the next screen in the TOC and the next feature
 * on the shelf. They were previous/toolbar/next with right paging the shelf, so the library could not reach comics and
 * one key meant different things on different pages. The toolbar now opens by tapping the middle of the screen. Screen turns commit on release without pressed decoration.
 * Shake is experimental, off by default, forward only; exit disables AOI2 and sleeps it. Render only paints.
 * Join preparation before returning callbacks so menus/lock cannot race the page-local TTF lock.
 * Ordinary turns refresh body and footer separately; the footer drives changed pixels only, while full refresh still clears the whole screen.
 * A short middle-key press goes to the reading home; the loop does the full refresh on a 500 ms hold.
 * User-authorized management shows full details before separate clear/delete confirmations; retain failed saves for retry without pruning other books.
 * User revision: single-book actions use a shelf dialog; full management is for batches. Paging/sorting preserve selection; filtering/applied search and rescanning clear it.
 * Invalidate failed progress only for changed paths; retain deletion cleanup retries across page exits for this boot.
 * Lost media saves progress and closes reader resources before global font fallback; never auto-resume an invalid mount.
 * Treader revision (2026-11-17): Home merged into the library, which is now the boot page. The resume dialog is replaced
 * by a persistent "continue reading" card at the top of the shelf that opens only on a tap, so a large book still never
 * blocks shelf entry. On the shelf the home key returns to page one, or does a full refresh when already there.
 * Treader 2.0 revision: Tomato, WeRead and the store leave the library (2.0 reads local books only; online content
 * moved to TreaderOS). The shelf loses "书城" at the top right and the update pill on the chip row, the source pill
 * keeps only All / Local, and the detail dialog loses "检查这本更新".
 * Treader 2.0 修订（2026-12-20，用户要求）：主页改成底栏第一格“阅读”首页，书库不再是开机页；书架上中键回阅读首页，
 * 不再回第一页或整屏刷新（长按仍整屏刷新）。看书时有动作就给阅读统计计时（reading_stats），离开、锁屏停。
 * Treader 2.0 revision (2026-12-20, user request): home is now the "Reading" tab, so the library is no longer the boot
 * page; on the shelf the home key goes to the reading home instead of page one or a full refresh (a hold still
 * refreshes). Actions in the reader feed reading statistics (reading_stats); leaving or locking stops the timing.
 * User revision: load images only after a tap and return without repagination; cache one viewed image in the current chapter and distinguish visited-chapter origins from the first occurrence in the whole book.
 * Treader 修订：书架和阅读工具条改成 RickyOS 风格，书架带底部标签栏；工具条的晃动开关换成“菜单”入口，
 * 去掉阅读页常驻菜单把手。功能和交互逻辑不变。
 * Treader revision: shelf and reading toolbar restyled after RickyOS with a tab bar on the shelf;
 * the toolbar shake toggle becomes a Menu entry and the reader drops its persistent menu handle. Behavior and
 * interaction logic are unchanged.
 * Treader 修订（2026-11-20，用户要求按 Material 3 灰阶重做界面）：书架、继续阅读卡片、详情和确认弹窗、工具条与目录换成 Material 3
 * 灰阶样式；按钮位置、点击区域和刷新方式都不变。会被 DU 局部刷新的地方（按下态、搜索框、筛选胶囊、排版选项）只用黑白，
 * 灰色只做整页刷新的底色，按下的描边画在灰块外面。
 * Treader revision (2026-11-20, the user asked for a Material 3 gray redesign): the shelf, continue card, detail and
 * confirm dialogs, toolbar and TOC take the Material 3 gray style; control positions, hit areas and refresh modes are
 * unchanged. Anything DU updates (pressed states, the search field, filter pills, layout choices) stays black and white;
 * grays are only backgrounds for page refreshes, and pressed outlines are drawn outside gray blocks.
 * Treader 修订（1.0.2，用户要求）：正文点按的翻页区域可在设置里选：左右（默认，原行为）、中下翻页、点哪都翻；插图、滑动、
 * 长按和三键不变。
 * Treader revision (1.0.2, user request): the reader's tap zones are a setting: sides (default, the old behavior),
 * lower or anywhere; images, swipes, long press and the keys are unchanged.
 * Treader 修订（1.2.2，用户要求）：目录右上角一个跳转按钮，不在最后一页时写“最后一章”、点了翻到目录末页，在末页时写
 * “第一章”、点了回第一页；目录始终正序，只有一页时没有这个按钮。替换 1.2.1 的“正序 / 倒序”。
 * Treader revision (1.2.2, user request): one jump button at the TOC's top right reads "最后一章" before the last page
 * and turns to it, and "第一章" on the last page and returns to page one; the TOC stays in order and a one-page TOC has
 * no button. Replaces 1.2.1's "正序 / 倒序".
 * Treader 2.0 修订（2026-12-20，用户选定 Metro 风格统一全部页面）：书架的筛选胶囊改成文字选项，继续阅读卡片去掉灰底；
 * 目录和搜索用 Metro 页头；图书详情、批量确认和续读确认改成从顶上落下的确认条（主要操作黑底在左，关闭 / 取消在右）；
 * 工具条的工具改成细线圆圈，字号和自动翻页用圆圈加减键，面板上沿是一条粗黑线。功能、热区和刷新方式不变。
 * Treader 2.0 revision (2026-12-20, the user chose the Metro style for every page): the shelf filter pills become
 * text options and the continue card loses its gray fill; the TOC and search use the Metro header; book details,
 * the batch confirmation and the resume question become bands dropping from the top (the main action black on the
 * left, close / cancel on the right); toolbar tools become thin circles, size and auto turn use circle steppers, and
 * the panel's top edge is a thick black line. Functions, hit areas and refresh modes are unchanged.
 * Treader 2.0 修订（2026-12-26，纸页版界面）：继续阅读卡片铺直角浅灰底加左侧黑竖线，工具条的圆圈键改成浅灰方块，阅读页脚是细线加
 * 圆点。松开这些灰底控件时改用 GL16 局部刷新（DU 还原不了浅灰），按下仍是 DU；热区不变。
 * Treader 2.0 revision (2026-12-26, the paper look): the continue card is a square light gray area with a black bar on
 * its left, the toolbar circles become light gray squares and the reader footer is a thin line with a dot. Releasing
 * these gray controls uses a GL16 area update (DU cannot restore light gray); presses stay DU and hit areas are unchanged.
 */
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

#include "../mem_pool.h"
#include "../perf_diag.h"
#include "app.h"
#include "app_registry.h"
#include "book_layout.h"
#include "book_policy.h"
#include "book_cover.h"
#include "recent_reads.h"
#include "book_progress.h"
#include "page_cache.h"
#include "book_epub.h"
#include "txt_index.h"
#include "reading_stats.h"
#include "book_source.h"
#include "book_format.h"
#include "book_store.h"
#include "display.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "ff.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "tr_board.h"
#include "read_pico_search.h"
#include "settings.h"
#include "tr_dict.h"
#include "tr_kbd.h"
#include "tr_nav.h"
#include "auto_turn.h"
#include "tr_ui.h"
#include "ttf_font.h"
#include "ui_kit.h"
#include "ui_gesture.h"
#include "ui_menu.h"
#include "tr_i18n.h"
#ifdef TREADER_FANQIE
#include "fanqie.h"
#include "tr_time.h"
extern const app_desc_t app_fanqie;
void app_fanqie_open_shelf(void);
#endif

// 界面长度随显示大小放大（阅读正文另有字号，不跟着变）；书架和目录一页几行按剩下的高度算。
// UI lengths scale with the display size (the reading body keeps its own font size); shelf and TOC rows per page
// follow the height that is left.
#define BOOK_ROWS shelf_rows()
// 目录：Metro 页头下面一行一章，底部一排方框按钮（上一页、返回阅读、下一页）。/ TOC: one chapter per row under the
// Metro header, a row of square buttons at the bottom (previous page, back to reading, next page).
#define TOC_NAV_Y TR_BOTTOM_BUTTON_Y(false)
#define TOC_TOP TR_HEAD_BOTTOM
#define TOC_ROW_H TR_S(84)
#define BOOK_TOC_ROWS ((TOC_NAV_Y - TR_S(20) - TOC_TOP) / TOC_ROW_H)
#define BOOK_PX_MIN 36
#define BOOK_PX_MAX 72
#define BOOK_PX_STEP 4
#define BOOK_SHAKE_THS_MG 192
#define BOOK_SHAKE_DUR 2
#define BOOK_SIZE_SETTLE_MS 400
#define BOOK_TOOL_COUNT 11
#define SHELF_ROW_TOP TR_S(290)
#define SHELF_ROW_H TR_S(140)
#define SHELF_PAGER_Y (TR_TABS_Y - TR_S(84))
#define CARD_TOP TR_S(284)
#define CARD_H TR_S(136)
#define CARD_ROWS_TOP TR_S(436)   // 有卡片时书目从这里开始 / Rows start here when the card shows
#define CONTROL_CARD 130
#define CONTROL_TOC_JUMP 131
#define CONTROL_TOC_BACK 132
#define TOOL_PANEL_Y (UI_BAR_TOP - TR_S(416))   // 下面多了一行自动翻页 / One more row below for auto turn
#define AUTO_ROW_Y (TOOL_PANEL_Y + TR_S(326))
#define BOOK_TOOL_ROWS 2

typedef enum { SHELF, READING, TOC, MANAGE, BULK, SEARCH } book_view_t;
typedef struct {
    char name[256];
    char path[BOOK_STORE_PATH_MAX];
    uint32_t size;
    bool is_flash;
    bool has_progress;
    uint8_t pct;
    uint32_t recent;
    bool selected, removed, search_match;
} shelf_entry_t;

static const char* TAG = "book";
extern const app_desc_t app_transfer;
extern const app_desc_t app_opds;
static book_view_t s_view;
static shelf_entry_t* s_shelf;
static size_t s_shelf_capacity;
static int s_count, s_visible_count, s_filter;
static bool s_recent_sort;
static shelf_entry_t s_managed;
static bool s_delete_confirm, s_file_removed;
static char s_shelf_warning[128], s_manage_message[128];
static char s_query[65], s_search_draft[65], s_batch_message[128];
static book_view_t s_search_parent;
EXT_RAM_BSS_ATTR static tr_kbd_t s_search_kbd;
static bool s_batch_confirm, s_batch_delete;
typedef struct pending_progress {
    char path[BOOK_STORE_PATH_MAX];
    book_progress_t value;
    bool dirty, progress_saved;
    book_progress_watch_t* watch;
    struct pending_progress* next;
} pending_progress_t;
static pending_progress_t* s_pending;
typedef struct delete_retry {
    shelf_entry_t entry;
    struct delete_retry* next;
} delete_retry_t;
static delete_retry_t* s_delete_retries;
static char s_latest_path[BOOK_STORE_PATH_MAX];
static bool s_save_failed;
static bool s_pending_invalidated;
// 阅读排版：设置里存的样式，和排版面板是否打开。/ Reading layout: the stored style and whether the panel is open.
static app_book_style_t s_style = {.line = 1, .para = 1, .margin = 1};
static bool s_typeset;
static bool s_typeset_more;   // 面板停在“细节”这一页 / The panel shows its "Details" page
static const int LINE_PCT[4] = {130, 150, 180, 110};
static const int MARGIN_PX[3] = {24, 40, 64};
#define TYPESET_Y (UI_BAR_TOP - TR_S(552))
// 一行一个选项，编号不随位置变；TYPESET_PAGES 定哪一行在哪一页的第几行。
// One option per row with ids independent of position; TYPESET_PAGES says which page and place each row has.
enum { TS_LINE, TS_PARA, TS_MARGIN, TS_INDENT, TS_UNDERLINE, TS_BLANK, TS_HYPHEN, TS_PRESET, TS_TITLE, TS_DROP, TS_FONT, TYPESET_ALL };
#define TYPESET_ROWS 6
static const int8_t TYPESET_PAGES[2][TYPESET_ROWS] = {
    {TS_PRESET, TS_FONT, TS_LINE, TS_PARA, TS_MARGIN, TS_INDENT},
    {TS_TITLE, TS_DROP, TS_UNDERLINE, TS_BLANK, TS_HYPHEN, -1},
};
#define TYPESET_ROW0 (TYPESET_Y + TR_S(84))
#define TYPESET_ROW_H TR_S(76)
static void apply_style(void) {
    book_layout_set_style(LINE_PCT[s_style.line], s_style.para, s_style.indent, s_style.underline, !s_style.keep_blank);
    book_layout_set_hyphenate(!s_style.no_hyphen);
    book_layout_set_decor((book_title_t)s_style.title, s_style.drop_cap);
}
static int64_t s_save_retry_ms;
static unsigned s_store_revision;
static bool s_scan_pending, s_resume_pending, s_toolbar, s_clear_confirm;
// 自动翻页：档位、上次计时起点、到书尾停下。/ Auto turn: level, countdown start, stopped at the end.
static int s_auto_level;
static int64_t s_auto_ms;
static bool s_auto_done;
static bool s_auto_was_on;
static int64_t s_auto_tick;
static char s_resume_path[BOOK_STORE_PATH_MAX], s_resume_name[256];
// 最近读的那本，扫描书架时从进度记录取。/ Most recently read book, taken from progress records at each scan.
static char s_continue[BOOK_STORE_PATH_MAX];
// 别的页面要求直接打开的书。/ Book another page asked to open directly.
static char s_open_request[BOOK_STORE_PATH_MAX];
// 来源筛选两档：全部、本地。/ Source filter steps: all and local.
#define FILTER_STEPS 2

void app_book_request_open(const char* path) {
    snprintf(s_open_request, sizeof(s_open_request), "%s", path ? path : "");
}
// 正在阅读的书的路径，可跨任务查询；用自旋锁保护跨任务读写。
// Path of the book being read, queryable from any task; a spinlock guards cross-task access.
static portMUX_TYPE s_open_lock = portMUX_INITIALIZER_UNLOCKED;
static char s_open_shared[BOOK_STORE_PATH_MAX];
static void publish_open_path(const char* path) {
    portENTER_CRITICAL(&s_open_lock);
    snprintf(s_open_shared, sizeof(s_open_shared), "%s", path);
    portEXIT_CRITICAL(&s_open_lock);
}
bool app_book_path_is_open(const char* path) {
    portENTER_CRITICAL(&s_open_lock);
    bool open = s_open_shared[0] && !strcmp(s_open_shared, path);
    portEXIT_CRITICAL(&s_open_lock);
    return open;
}
static char s_message[128], s_storage[128], s_path[BOOK_STORE_PATH_MAX], s_title[128];
static char s_font_path[192];
static char* s_text;
static blk_t* s_blocks;
static size_t s_block_count;
static size_t s_text_len, s_chapter, s_page;
static bool s_image_open;
static uint8_t* s_image_pixels;
static uint16_t s_image_width, s_image_height;
static size_t s_image_block = SIZE_MAX;
static const char* s_image_error;
static char s_image_origin[224];
// 看大图时放大两倍，(s_zoom_cx, s_zoom_cy) 是看着的原图中心；s_image_area 是图画在哪。
// The image view zooms 2x around (s_zoom_cx, s_zoom_cy) in source pixels; s_image_area is where the image is drawn.
static bool s_zoom;
static int s_zoom_cx, s_zoom_cy;
static EpdRect s_image_area;
// 脚注弹窗：文字、目标章节（SIZE_MAX 是没有），和“转到”“关闭”的位置。/ Footnote popup: its text, target chapter
// (SIZE_MAX for none), and where "go" and "close" sit.
static bool s_note_open;
static char s_note[1024];
static size_t s_note_chapter = SIZE_MAX;
static EpdRect s_note_go, s_note_close;
// 脚注或查词弹框开着：不预渲染、不自动翻页、不晃动翻页。/ A footnote or lookup popup is up: no page preparation, auto turn or
// shake turn.
static bool popup_open(void) { return s_note_open || tr_dict_is_open(); }
extern const app_desc_t app_dict;
static uint32_t s_file_size;
static int s_px, s_turns, s_unsaved;
static int64_t s_poll_ms, s_last_turn_ms, s_size_settle_ms, s_sensor_ms;
static bool s_shake_enabled, s_sensor_on;
static book_shake_gate_t s_shake;
static EpdRect s_area;
static enum EpdDrawMode s_mode = MODE_GL16;
// 本次局刷用的波形表；快速翻页换成 8 灰阶表，刷完复原。/ Waveform for this area push; fast turns use the 8-gray
// table and it resets after the push. NULL = the board's everyday table.
static const EpdWaveform* s_wave;
static bool s_full;
static bool s_reader_split;
static int s_pressed_control = -1;
static int64_t s_du_ms;
static unsigned s_du_count;
static EpdRect s_du_area;
static SemaphoreHandle_t s_draw_lock, s_prep_done;
static TaskHandle_t s_prep_task;
static uint8_t* s_next_fb;
static int s_next_page = -1, s_prep_page = -1;
static int s_turn_dir = 1;   // 上次翻页的方向 / Direction of the last turn
// 从别的页直接打开了书，书架还没扫；回到书架时再扫。/ A book was opened straight from another page with the shelf not
// scanned yet; scan when the shelf shows.
static bool s_unscanned;
static void scan_late(app_ctx_t* ctx);

static void render(app_ctx_t* ctx, uint8_t* fb);
static void scan_shelf(app_ctx_t* ctx);
static void free_book(void);
static bool load_chapter(app_ctx_t* ctx, size_t chapter, size_t offset, bool last_page);
static void save_progress(void);
static void invalidate_prep(void);
static void sort_shelf(app_ctx_t* ctx);
static int shelf_rows(void);
/* ---- Metro 小件 / Metro pieces ---- */
// 面板上沿、页头底边的线宽（K 版 2 像素）。/ Line width of panel tops and header bottoms (2 px in the K style).
static int metro_t(void) { return 2; }
// K 版圆角细框（按下态、已选，名字沿用），只用黑白，DU 也刷得对。/ The K rounded hairline frame (pressed, selected; the
// name stays); black and white only, so DU draws it right.
static void square_outline(uint8_t* fb, EpdRect r, uint8_t c) {
    ui_draw_round_rect(fb, r, TR_RADIUS, c);
    ui_draw_round_rect(fb, ui_inset_rect(r, 1), TR_RADIUS - 1, c);
}
// 确认条下面的页面压暗（隔点画 0x80），只是提示点不到。/ Dim the page under a band (every other dot at 0x80) to show
// it is out of reach.
static void dim_below(uint8_t* fb, int top) {
    for (int y = top; y < UI_LOCK_HEIGHT; y += 2)
        for (int x = (y / 2) % 2; x < UI_LOCK_WIDTH; x += 2) epd_draw_pixel(x, y, 0x80, fb);
}
// 面板上沿的粗黑线。/ The thick black line on a panel's top edge.
static void sheet_edge(uint8_t* fb, int y) { epd_fill_rect((EpdRect){0, y, UI_LOCK_WIDTH, metro_t()}, UI_GRAY_BLACK, fb); }
// 文字选项（Metro）：在格子左边写字，active 的粗黑加下划线，其余常规黑字；字放不下就缩小。
// A Metro text option: the label at the cell's left; active is bold black and underlined, the rest regular black;
// a label that does not fit shrinks.
// K 版前面可以带一个跟字齐高的小图标（漏斗、排序、方框勾）；放不下先去图标，再缩字。/ In the K style a small icon as
// tall as the text may lead (funnel, sort, check box); when it does not fit the icon goes first, then the text shrinks.
static void text_option_icon(uint8_t* fb, EpdRect r, const char* label, bool active, int icon) {
    int px = TR_S(30);
    const int iw = TR_S(28), gap = TR_S(8);
    const bool show_icon = icon >= 0 && iw + gap + ttf_text_width_px(px, label) <= r.width - TR_S(12);
    const int x = r.x + (show_icon ? iw + gap : 0);
    while (px > 18 && ttf_text_width_px(px, label) > r.x + r.width - TR_S(12) - x) px -= 2;
    const int y = r.y + (r.height - px) / 2 - TR_S(6);
    if (show_icon) tr_icon_sized(fb, (tr_icon_t)icon, r.x + iw / 2, y + px / 2 + TR_S(3), 28, UI_GRAY_BLACK, UI_GRAY_WHITE);
    tr_text(fb, x, y, px, label, EPD_DRAW_ALIGN_LEFT, active);
    if (active) epd_fill_rect((EpdRect){x, y + px + TR_S(8), ttf_text_width_px(px, label), TR_S(3)}, UI_GRAY_BLACK, fb);
}
static void text_option(uint8_t* fb, EpdRect r, const char* label, bool active) { text_option_icon(fb, r, label, active, -1); }
// 方框按钮，字放不下就缩小。/ A square button whose label shrinks to fit.
static void pill_fit(uint8_t* fb, EpdRect r, const char* label, bool filled, int px) {
    while (px > 18 && ttf_text_width_px(px, label) > r.width - TR_S(16)) px--;
    tr_pill(fb, r, label, filled, px);
}
// 自动翻页一行（Metro）：“自动翻页”在左，− / + 是浅灰方块键，落在 auto_turn_row_hit 的两个热区正中，档位写在中间。
// The Metro auto-turn row: "自动翻页" on the left, − / + as light gray square keys centered on auto_turn_row_hit's two hit
// areas, the level between them.
#define AUTO_MINUS_X 300   // auto_turn.c 的 − 键左边 / Left of auto_turn.c's minus key
#define AUTO_PLUS_X (UI_LOCK_WIDTH - UI_MARGIN - AUTO_TURN_BTN_W)
static void draw_auto_row(uint8_t* fb, int y, int level) {
    const int cy = y + AUTO_TURN_ROW_H / 2, r = AUTO_TURN_ROW_H / 2, w = AUTO_TURN_BTN_W;
    const int minus_x = AUTO_MINUS_X, plus_x = AUTO_PLUS_X;
    tr_text(fb, UI_MARGIN, cy - TR_S(14) - TR_S(2), TR_S(28), T("自动翻页"), EPD_DRAW_ALIGN_LEFT, false);
    tr_key(fb, minus_x + w / 2, cy, r, "−", false);
    tr_key(fb, plus_x + w / 2, cy, r, "+", false);
    char label[16];
    if (level > 0) snprintf(label, sizeof(label), T("%d 秒"), level * AUTO_TURN_STEP_S);
    else snprintf(label, sizeof(label), T("关"));
    tr_text(fb, (minus_x + w + plus_x) / 2, cy - TR_S(17) - TR_S(2), TR_S(34), label, EPD_DRAW_ALIGN_CENTER, level > 0);
}
// 确认条：高度、按钮行和第 i 个按钮的位置。按钮从左到右是“主要操作…取消”，逻辑号 0 一向是取消 / 关闭，所以倒过来排。
// The confirmation band: height, button row and the i-th button. Buttons run "main action … cancel" left to right;
// logical index 0 has always been cancel / close, so the order is reversed.
#define ASK_H TR_S(460)
#define ASK_BTN_Y (ASK_H - TR_S(40) - TR_BUTTON_H)
static EpdRect band_button(int y, int logical, int n) {
    const int gap = TR_S(20), w = (UI_LOCK_WIDTH - 2 * UI_MARGIN - gap * (n - 1)) / n, i = n - 1 - logical;
    return (EpdRect){UI_MARGIN + i * (w + gap), y, w, TR_BUTTON_H};
}
// 一排确认按钮：labels 按逻辑号给，第 n-1 个是主要操作（黑底）。/ A row of band buttons; labels come by logical index
// and the n-1-th is the main action (black).
static void band_buttons(uint8_t* fb, int y, const char* const* labels, int n) {
    for (int k = 0; k < n; ++k) {
        pill_fit(fb, band_button(y, k, n), labels[k], k == n - 1, TR_BUTTON_PX);
    }
}
static void draw_control(uint8_t* fb, EpdRect rect, const char* label, int id) {
    pill_fit(fb, rect, label, s_pressed_control == id, TR_S(26));
}
static void lock_draw(void) { if (s_draw_lock) xSemaphoreTake(s_draw_lock, portMAX_DELAY); }
static void unlock_draw(void) { if (s_draw_lock) xSemaphoreGive(s_draw_lock); }
static size_t fb_bytes(void) { return (size_t)epd_width() * epd_height() / 2; }
// 旋转后差分列向32像素对齐，分界必须落在对齐边上才不会驱动进度条。
// Rotated diff columns expand to 32 pixels; align the boundary so body updates cannot drive the track.
// 页脚（工具条收起时）：上面一条胶囊进度条，下面一行小字（章名、页码和百分比）。正文和翻页局刷区到页脚上沿为止。
// / Footer (toolbar closed): a capsule track above one small line (chapter, page and percent). The body and the
// page-turn refresh area stop at its top edge.
#define FOOTER_H TR_S(52)
// 正文上面留给时间和电量的一条。/ The strip above the body for the time and battery.
#define TOP_Y TR_S(18)
#define TOP_H TR_S(56)
static int footer_top(void) { return UI_LOCK_HEIGHT - FOOTER_H; }
static EpdRect reader_area(void) { return (EpdRect){0, 0, UI_LOCK_WIDTH, (footer_top() / 32) * 32}; }
static EpdRect body_rect(void) {
    int top = ttf_font_is_builtin() ? TR_S(140) : TOP_H;
    const int m = MARGIN_PX[s_style.margin];
    // 底边不超过翻页局刷区（按 32 对齐）：放大后页脚变高，否则最后一行落在局刷区外、翻页留残影。
    // Keep the bottom inside the 32-aligned page-turn refresh area: with a taller scaled footer the last line would
    // otherwise fall outside it and keep the previous page's ink.
    const int bottom = footer_top() - 8 < reader_area().height ? footer_top() - 8 : reader_area().height;
    return (EpdRect){m, top, UI_LOCK_WIDTH - 2 * m, bottom - top};
}
// 排版面板两页：“排版”是预设、字体和间距，“细节”是标题、首字下沉、下划线、空行和断词。字号在工具条上，不重复放；字体
// 那行打开字体页，和设置里的是同一页、同一个设置。
// The layout panel has two pages: "Layout" with presets, the font and spacing, and "Details" with titles, drop caps,
// underlines, blank lines and hyphenation. The size stays on the toolbar only; the font row opens the same font page and
// setting as the settings do.
static int typeset_choices(int row) {
    return row == TS_LINE || row == TS_TITLE ? 4 : row == TS_PARA || row == TS_MARGIN || row == TS_PRESET ? 3 : row == TS_FONT ? 1 : 2;
}
static int typeset_at(int i) { return TYPESET_PAGES[s_typeset_more][i]; }
static int typeset_place(int row) {
    for (int p = 0; p < 2; ++p) for (int i = 0; i < TYPESET_ROWS; ++i) if (TYPESET_PAGES[p][i] == row) return i;
    return 0;
}
// 每行的选项是一排 Metro 选项（tr_segment），格子首尾相接，热区和画出来的格子一致。/ Each row is a Metro option row
// (tr_segment); cells touch end to end so the hit areas match the drawn cells.
static EpdRect typeset_row_rect(int row) {
    const int x0 = 224;
    return (EpdRect){x0, TYPESET_ROW0 + typeset_place(row) * TYPESET_ROW_H, UI_LOCK_WIDTH - UI_MARGIN - x0, TR_S(56)};
}
static EpdRect typeset_rect(int row, int opt) {
    const EpdRect r = typeset_row_rect(row);
    const int n = typeset_choices(row), w = r.width / n;
    return (EpdRect){r.x + opt * w, r.y, opt == n - 1 ? r.width - opt * w : w, r.height};
}
static EpdRect typeset_done_rect(void) {
    return (EpdRect){UI_LOCK_WIDTH - UI_MARGIN - TR_S(140), TYPESET_Y + TR_S(14), TR_S(140), TR_S(56)};
}
// 标题处的两个页签：“排版”“细节”。/ The two tabs in the heading: "Layout" and "Details".
static EpdRect typeset_tab_rect(int tab) {
    const int w = TR_S(150);
    return (EpdRect){UI_MARGIN + tab * w, TYPESET_Y + TR_S(10), w, TR_S(64)};
}
// 预设一次设好行距、段距、页边距、缩进、标题、首字下沉和空行（留着空行会把段距撑开，和预设冲突）；下划线和断词不动。
// 预设不另存，面板按当前各项的值认出是哪一套。
// A preset sets line and paragraph spacing, margins, indent, titles, the drop cap and blank lines at once (kept blank lines
// would undo its paragraph spacing); underlines and hyphenation stay. Presets are not stored: the panel recognizes one from
// the current values.
static app_book_style_t with_preset(app_book_style_t s, int preset) {
    static const struct { uint8_t leading, para, margin, title; bool drop; } P[3] = {
        {150, 0, 0, BOOK_TITLE_PLAIN, false},   // 密排 / Dense
        {165, 0, 1, BOOK_TITLE_CENTER, true},   // 纸书：出版物常见的行距 / Book: a common printed leading
        {220, 2, 2, BOOK_TITLE_BAR, false},     // 疏朗 / Airy
    };
    // leading 是行高占字宽的百分之几。同样的行距档在不同字体上疏密差很多，所以按当前字体挑最接近的一档。
    // leading is the line height as a percent of the character width. The same spacing step looks very different between
    // fonts, so the nearest step for the current one is picked.
    const int em = ttf_text_width_px(200, "中");
    int best = INT_MAX;
    for (int i = 0; i < 4; ++i) {
        const int off = abs(LINE_PCT[i] * 200 / (em > 0 ? em : 200) - P[preset].leading);
        if (off < best) { best = off; s.line = (uint8_t)i; }
    }
    s.para = P[preset].para;
    s.margin = P[preset].margin;
    s.title = P[preset].title;
    s.drop_cap = P[preset].drop;
    s.indent = true;
    s.keep_blank = false;
    return s;
}
static bool same_style(const app_book_style_t* a, const app_book_style_t* b) {
    return a->line == b->line && a->para == b->para && a->margin == b->margin && a->indent == b->indent &&
           a->underline == b->underline && a->keep_blank == b->keep_blank && a->no_hyphen == b->no_hyphen &&
           a->title == b->title && a->drop_cap == b->drop_cap;
}
// 行距的第一格是后加的“更紧”，存的值是 3，其余往后挪一格。/ The first line spacing cell is the later "tightest", stored as 3;
// the others sit one cell further on.
static int typeset_value(int row) {
    if (row == TS_PRESET) {
        for (int i = 0; i < 3; ++i) {
            const app_book_style_t p = with_preset(s_style, i);
            if (same_style(&p, &s_style)) return i;
        }
        return -1;   // 自己调过，不是任何一套 / Adjusted by hand, none of them
    }
    if (row == TS_TITLE) return s_style.title;
    if (row == TS_DROP) return s_style.drop_cap;
    return row == 0 ? (s_style.line + 1) & 3 : row == 1 ? s_style.para : row == 2 ? s_style.margin : row == 3 ? s_style.indent :
           row == 4 ? s_style.underline : row == 5 ? s_style.keep_blank : !s_style.no_hyphen;
}
// 排版前三行的线条预览：行距是三条间隔 2 / 4 / 7 / 10 的横线，段距是两组短线、组间 3 / 7 / 12，页边距是三条居中的等长
// 横线、宽度 32 / 24 / 16（页边越宽正文越窄）。颜色跟着选中与否。/ Line previews for the first three layout rows: line
// spacing is three lines 2 / 4 / 7 / 10 apart, paragraph spacing two pairs of short lines 3 / 7 / 12 apart, margins three
// centered lines 32 / 24 / 16 wide (wider margins, narrower text). The color follows the selection.
#define TYPESET_PREVIEW_W 32
static void typeset_preview(uint8_t* fb, int x, int cy, int row, int opt, uint8_t c) {
    const int w = TR_S(TYPESET_PREVIEW_W);
    if (row == 0) {
        static const int GAP[4] = {2, 4, 7, 10};
        const int g = TR_S(GAP[opt]) + 2;
        for (int k = -1; k <= 1; ++k) epd_fill_rect((EpdRect){x, cy + k * g - 1, w * 4 / 5, 2}, c, fb);
    } else if (row == 1) {
        static const int GAP[3] = {3, 7, 12};
        const int g = TR_S(GAP[opt]), top = cy - (g + TR_S(8)) / 2;
        epd_fill_rect((EpdRect){x, top, w * 3 / 4, 2}, c, fb);
        epd_fill_rect((EpdRect){x, top + TR_S(4), w * 3 / 4, 2}, c, fb);
        epd_fill_rect((EpdRect){x, top + TR_S(4) + g, w * 3 / 4, 2}, c, fb);
        epd_fill_rect((EpdRect){x, top + TR_S(8) + g, w * 3 / 4, 2}, c, fb);
    } else {
        static const int LEN[3] = {32, 24, 16};
        const int len = TR_S(LEN[opt]) * 4 / 5, lx = x + (w * 4 / 5 - len) / 2;
        for (int k = -1; k <= 1; ++k) epd_fill_rect((EpdRect){lx, cy + k * TR_S(6) - 1, len, 2}, c, fb);
    }
}
// 前三行的一个选项：线条预览加文字，一起在格子里居中；选中的粗黑、下面一道短下划线，没选的灰。格子宽度不随显示大小
// 变，放不下先去预览，再缩字。/ One option in the first three rows: the line preview and label centered together in the
// cell; the active one bold black over a short underline, the others gray. Cells keep their width at every display
// size; when it does not fit the preview goes first, then the text shrinks.
// 一行里只要有一格放不下预览，整行都不画，免得同一行有的有图有的没有。/ If any cell in the row cannot fit its
// preview, the whole row goes without, so a row never mixes cells with and without one.
static bool typeset_previews_fit(int row, const char* const* labels) {
    const int pw = TR_S(TYPESET_PREVIEW_W) * 4 / 5, gap = TR_S(8);
    for (int opt = 0; opt < typeset_choices(row); ++opt)
        if (pw + gap + ttf_text_width_px(TR_S(30), labels[opt]) > typeset_rect(row, opt).width - TR_S(12)) return false;
    return true;
}
static void typeset_option(uint8_t* fb, EpdRect r, int row, int opt, const char* label, bool active, bool preview) {
    int px = TR_S(30);
    const int pw = TR_S(TYPESET_PREVIEW_W) * 4 / 5, gap = TR_S(8), room = r.width - TR_S(12);
    while (px > 18 && ttf_text_width_px(px, label) + (preview ? pw + gap : 0) > room) px--;
    const int tw = ttf_text_width_px(px, label), w = tw + (preview ? pw + gap : 0);
    const int left = r.x + (r.width - w) / 2, ty = r.y + (r.height - px) / 2 - TR_S(6);
    const uint8_t c = active ? UI_GRAY_BLACK : TR_GRAY_UNSELECTED;
    if (preview) typeset_preview(fb, left, ty + px / 2 + TR_S(4), row, opt, c);
    tr_text_on(fb, left + (preview ? pw + gap : 0), ty, px, label, EPD_DRAW_ALIGN_LEFT, active, c, UI_GRAY_WHITE);
    if (active) {
        int uw = w + TR_S(12);
        if (uw > r.width - 2 * TR_S(6)) uw = r.width - 2 * TR_S(6);
        epd_fill_rect((EpdRect){r.x + (r.width - uw) / 2, ty + px + TR_S(10), uw, TR_S(4)}, UI_GRAY_BLACK, fb);
    }
}
static void copy_text(char* dst, size_t cap, const char* src);
static void fit_text(char* text, int px, int width);
static void draw_typeset(uint8_t* fb) {
    static const char* const NAMES[TYPESET_ALL] = {N_("行距"), N_("段距"), N_("页边距"), N_("首行缩进"), N_("下划线"), N_("空行"),
                                                     N_("英文断词"), N_("预设"), N_("章节标题"), N_("首字下沉"), N_("字体")};
    static const char* const CHOICES[TYPESET_ALL][4] = {
        {N_("更紧"), N_("紧凑"), N_("标准"), N_("宽松")}, {N_("无"), N_("小"), N_("大")}, {N_("窄"), N_("中"), N_("宽")}, {N_("按原文"), N_("缩进两字"), ""}, {N_("无"), N_("有"), ""},
        {N_("忽略"), N_("保留"), ""}, {N_("关"), N_("开"), ""},
        {N_("密排"), N_("纸书"), N_("疏朗")}, {N_("原样"), N_("居中"), N_("竖线"), N_("横线")}, {N_("关"), N_("开"), ""}, {""},
    };
    epd_fill_rect((EpdRect){0, TYPESET_Y, UI_LOCK_WIDTH, UI_BAR_TOP - TYPESET_Y}, UI_GRAY_WHITE, fb);
    sheet_edge(fb, TYPESET_Y);
    const char* const tabs[2] = {T("排版"), T("细节")};
    for (int i = 0; i < 2; ++i) {
        const EpdRect t = typeset_tab_rect(i);
        const bool on = s_typeset_more == (i == 1);
        int px = TR_S(32);
        while (px > 18 && ttf_text_width_px(px, tabs[i]) > t.width - TR_S(16)) px--;
        tr_text_on(fb, t.x, TYPESET_Y + TR_S(24) + (TR_S(32) - px) / 2, px, tabs[i], EPD_DRAW_ALIGN_LEFT, on,
                   on ? UI_GRAY_BLACK : TR_GRAY_UNSELECTED, UI_GRAY_WHITE);
    }
    tr_pill(fb, typeset_done_rect(), T("完成"), false, TR_S(28));
    for (int i = 0; i < TYPESET_ROWS; ++i) {
        const int row = typeset_at(i);
        if (row < 0) continue;
        // 名字放不下选项排左边的空就缩小。/ A name that does not fit left of the options shrinks.
        int px = TR_S(28);
        while (px > 18 && ttf_text_width_px(px, T(NAMES[row])) > typeset_row_rect(row).x - UI_MARGIN - TR_S(12)) px -= 2;
        tr_text(fb, UI_MARGIN, typeset_row_rect(row).y + TR_S(14) + (TR_S(28) - px) / 2, px, T(NAMES[row]),
                EPD_DRAW_ALIGN_LEFT, false);
        if (row == TS_FONT) {
            // 现在的字体名，靠右，点了去字体页。/ The font in use, right-aligned; a tap opens the font page.
            const EpdRect r = typeset_row_rect(row);
            const int arrow = ttf_text_width_px(TR_S(28), " ›");
            char name[96];
            copy_text(name, sizeof(name), ttf_font_is_builtin() ? T("内置字体") : ttf_font_display_name());
            fit_text(name, TR_S(28), r.width - arrow);
            tr_text(fb, r.x + r.width - arrow, r.y + TR_S(14), TR_S(28), name, EPD_DRAW_ALIGN_RIGHT, false);
            tr_text(fb, r.x + r.width, r.y + TR_S(14), TR_S(28), " ›", EPD_DRAW_ALIGN_RIGHT, false);
            continue;
        }
        const char* labels[4];
        for (int opt = 0; opt < typeset_choices(row); ++opt) labels[opt] = T(CHOICES[row][opt]);
        if (row < 3) {
            const bool preview = typeset_previews_fit(row, labels);
            for (int opt = 0; opt < typeset_choices(row); ++opt)
                typeset_option(fb, typeset_rect(row, opt), row, opt, labels[opt], opt == typeset_value(row), preview);
        } else if (row == TS_PRESET || row == TS_TITLE) {
            for (int opt = 0; opt < typeset_choices(row); ++opt)
                typeset_option(fb, typeset_rect(row, opt), row, opt, labels[opt], opt == typeset_value(row), false);
        } else {
            tr_segment_check(fb, typeset_row_rect(row), labels, typeset_choices(row), typeset_value(row));
        }
    }
}
static EpdRect progress_rect(void) {
    EpdRect b = ui_bar_rect(0, 1);
    return (EpdRect){b.x, UI_BAR_TOP, b.width, UI_BAR_H};
}
// 工具条开着时页脚两边放“上一章”“下一章”（宽度不放大，只放大高度），进度条夹在中间；收起时进度条占满整行。
// With the toolbar open the footer gets "previous" and "next chapter" at the sides (widths stay, heights scale) and
// the track sits between them; closed, the track spans the whole row.
#define CHAPTER_BTN_W 150
#define CHAPTER_BTN_GAP 16
// 工具条开着时页脚占满左右页边距之间（收起时右边留给老的菜单把手位置，不动）。/ With the toolbar open the footer spans
// the full width between the side margins (closed, it keeps the old handle's space on the right untouched).
static EpdRect chapter_btn_rect(int dir) {
    const int x = dir < 0 ? UI_MARGIN : UI_LOCK_WIDTH - UI_MARGIN - CHAPTER_BTN_W;
    return (EpdRect){x, UI_BAR_TOP + TR_S(8), CHAPTER_BTN_W, TR_S(48)};
}
static EpdRect track_rect(void) {
    EpdRect t = progress_rect();
    if (!s_toolbar) return t;
    t.x = UI_MARGIN + CHAPTER_BTN_W + CHAPTER_BTN_GAP;
    t.width = UI_LOCK_WIDTH - 2 * t.x;
    return t;
}
// 这一方向还有没有章可跳。/ Whether there is a chapter to jump to in this direction.
static size_t jump_target(int dir);
static bool chapter_jump_ok(int dir) { return jump_target(dir) != SIZE_MAX; }
// “继续阅读”卡片对应的书在 s_shelf 里的下标，没有返回 -1。/ Shelf index of the continue-card book, or -1.
static int continue_index(void) {
    if (!s_continue[0]) return -1;
    for (int i = 0; i < s_count; ++i)
        if (!s_shelf[i].removed && !strcmp(s_shelf[i].path, s_continue)) return i;
    return -1;
}
// 有“继续阅读”的书、又没在搜索：书架按有卡片的布局排。/ A continue book and no search: the shelf uses the card layout.
static bool card_layout(void) { return !s_query[0] && continue_index() >= 0; }
// 卡片只在普通书架、没在搜索时显示。/ The card shows on the plain shelf only, not while searching.
static bool card_shown(void) {
    return s_view == SHELF && card_layout();
}
// 书架一页几本：列表是翻页条上面放得下几行（最多 4 行），网格是行数乘列数；书架、管理、详情弹窗用同一个数，页码不乱。
// Books per shelf page: rows above the pager in the list (at most 4), rows times columns in the grid; shelf, manage
// mode and the detail dialog share the number so page numbers stay put.
// 网格（只在书架和管理里）：三列封面，下面书名和进度；100% 和 115% 两行（放不下就缩封面），130% 一行。
// / Grid (shelf and manage only): three columns of covers with the title and progress below; two rows at 100% and
// 115% (covers shrink to fit) and one at 130%.
#define GRID_COLS 3
#define GRID_GAP TR_S(20)
#define GRID_TEXT_H TR_S(70)
static bool shelf_grid(void) { return (s_view == SHELF || s_view == BULK) && app_settings_shelf_grid(); }
typedef struct { int rows, cell_w, cell_h, cover_w, cover_h; } grid_t;
static grid_t grid_layout(void) {
    grid_t g;
    const int top = card_layout() ? CARD_ROWS_TOP : SHELF_ROW_TOP, avail = SHELF_PAGER_Y - TR_S(24) - top;
    g.cell_w = (ui_content_width() - GRID_GAP * (GRID_COLS - 1)) / GRID_COLS;
    const int full = g.cell_w * 4 / 3;
    g.rows = ui_scale_pct > 115 ? 1 : 2;
    g.cell_h = (avail - GRID_GAP * (g.rows - 1)) / g.rows;
    g.cover_h = g.cell_h - GRID_TEXT_H;
    if (g.cover_h > full) g.cover_h = full;
    g.cover_w = g.cover_h * 3 / 4;
    return g;
}
static int shelf_rows(void) {
    if (shelf_grid()) return grid_layout().rows * GRID_COLS;
    const int top = card_layout() ? CARD_ROWS_TOP : SHELF_ROW_TOP;
    const int n = (SHELF_PAGER_Y - TR_S(20) - top + TR_S(8)) / SHELF_ROW_H;
    return n < 1 ? 1 : n > 4 ? 4 : n;
}
static EpdRect card_rect(void) { return (EpdRect){UI_MARGIN, CARD_TOP, ui_content_width(), CARD_H}; }
static EpdRect row_rect(int row, bool toc) {
    if (toc) return (EpdRect){UI_MARGIN, TOC_TOP + row * TOC_ROW_H, ui_content_width(), TOC_ROW_H};
    const int top = card_shown() ? CARD_ROWS_TOP : SHELF_ROW_TOP;
    if (shelf_grid()) {
        // 网格：第 row 本所在的格子（封面加两行字）。封面封顶后格子比内容高，高度只算到字下面，选中框才贴着书。
        // Grid: the cell of the row-th book (cover plus two lines). Once the cover is capped the cell is taller than
        // its content, so the height stops below the text and the selection outline hugs the book.
        const grid_t g = grid_layout();
        const int col = row % GRID_COLS, line = row / GRID_COLS;
        const int h = g.cover_h + GRID_TEXT_H < g.cell_h ? g.cover_h + GRID_TEXT_H : g.cell_h;
        return (EpdRect){UI_MARGIN + col * (g.cell_w + GRID_GAP), top + line * (g.cell_h + GRID_GAP), g.cell_w, h};
    }
    return (EpdRect){UI_MARGIN, top + row * SHELF_ROW_H, ui_content_width(), SHELF_ROW_H - TR_S(12)};
}
// 工具条：0 目录、1 字号−、2 字号+、3 菜单、4 排版、5 书架、6 顶部返回、7 自动翻页−、8 自动翻页+、9 上一章、10 下一章。
// Toolbar: 0 TOC, 1 size-, 2 size+, 3 menu, 4 layout, 5 shelf, 6 top back, 7 auto turn -, 8 auto turn +,
// 9 previous chapter, 10 next chapter.
// 宽度占满内容区不放大，只放大高度；自动翻页那行的热区跟着 auto_turn 放大后的按钮。字号的 A− / A+ 方块和自动翻页的
// − / + 排在同两列，热区也一样。
// Widths fill the content area and stay; heights scale. The auto-turn row's press areas follow auto_turn's scaled
// buttons. The size circles A− / A+ sit in the same two columns as auto turn's − / +, with the same press areas.
static EpdRect tool_rect(int i) {
    static const int slot[BOOK_TOOL_COUNT] = {0, -1, -2, 1, 2, 3, -3, -4, -5, -6, -7};
    int s = slot[i];
    if (s == -6 || s == -7) return chapter_btn_rect(s == -6 ? -1 : 1);
    if (s >= 0) return (EpdRect){UI_MARGIN + s * 151, TOOL_PANEL_Y + TR_S(80), 151, TR_S(120)};
    if (s == -1) return (EpdRect){AUTO_MINUS_X - 10, TOOL_PANEL_Y + TR_S(226), AUTO_TURN_BTN_W + 20, TR_S(84)};
    if (s == -2) return (EpdRect){AUTO_PLUS_X - 10, TOOL_PANEL_Y + TR_S(226), AUTO_TURN_BTN_W + 20, TR_S(84)};
    if (s == -4) return (EpdRect){AUTO_MINUS_X - 10, AUTO_ROW_Y - TR_S(8), AUTO_TURN_BTN_W + 20, AUTO_TURN_ROW_H + TR_S(16)};
    if (s == -5) return (EpdRect){AUTO_PLUS_X - 10, AUTO_ROW_Y - TR_S(8), AUTO_TURN_BTN_W + 20, AUTO_TURN_ROW_H + TR_S(16)};
    return (EpdRect){0, 0, 320, TR_S(110)};
}
// 书架筛选条（Metro 文字选项，每格左对齐写字）：0 来源、1 排序、2 管理/完成、3 清除搜索（番茄版没在搜索和管理时是“番茄”）。/ Shelf chips (Metro text options,
// each label at its cell's left): 0 source, 1 sort, 2 manage/done, 3 clear search ("Fanqie" in the Fanqie edition when
// neither searching nor managing).
static EpdRect chip_rect(int i) {
    static const int xs[4] = {40, 202, 364, 496}, ws[4] = {150, 150, 120, 148};
    return (EpdRect){xs[i], TR_S(212), ws[i], TR_S(54)};
}
// 第四格是不是番茄入口：只在番茄版，没在搜索和管理时。/ Whether the fourth cell is the Fanqie entry: Fanqie edition only,
// neither searching nor managing.
static bool fanqie_chip_shown(void) {
#ifdef TREADER_FANQIE
    return s_view == SHELF && !s_query[0];
#else
    return false;
#endif
}
// 两个图标靠右排，格子随显示大小放大。/ The two icons sit at the right; their cells scale with the display size.
static EpdRect import_icon_rect(void) {
    return (EpdRect){UI_LOCK_WIDTH - UI_MARGIN + 4 - TR_S(72), TR_S(80), TR_S(72), TR_S(72)};
}
static EpdRect search_icon_rect(void) {
    const EpdRect r = import_icon_rect();
    return (EpdRect){r.x - r.width, r.y, r.width, r.height};
}
// 列表 / 网格切换，在搜索左边；画的是点了会换成的样子。/ List / grid switch left of search; it shows the view a tap
// switches to.
static EpdRect view_icon_rect(void) {
    const EpdRect r = search_icon_rect();
    return (EpdRect){r.x - r.width, r.y, r.width, r.height};
}
// 网上书源（OPDS），在列表 / 网格切换左边。/ Online sources (OPDS), left of the list / grid switch.
static EpdRect opds_icon_rect(void) {
    const EpdRect r = view_icon_rect();
    return (EpdRect){r.x - r.width, r.y, r.width, r.height};
}
static EpdRect save_retry_rect(void) { return (EpdRect){UI_MARGIN, TR_S(150), ui_content_width(), TR_S(44)}; }
// 翻页：目录沿用官方底栏，书架用“‹ 1 / 5 ›”左右两半。/ Paging: TOC keeps the official bar; the shelf uses the pager halves.
static EpdRect nav_rect(int i) {
    if (s_view == TOC) {
        const int gap = TR_S(20), w = (UI_LOCK_WIDTH - 2 * UI_MARGIN - 2 * gap) / 3;
        return (EpdRect){UI_MARGIN + i * (w + gap), TOC_NAV_Y, w, TR_BUTTON_H};
    }
    if (i == 1) return (EpdRect){0, 0, 0, 0};
    return (EpdRect){i == 0 ? UI_MARGIN : UI_LOCK_WIDTH / 2, SHELF_PAGER_Y - TR_S(16), UI_LOCK_WIDTH / 2 - UI_MARGIN,
                     TR_S(72)};
}
static int nav_hit(uint16_t x, uint16_t y) {
    for (int i = 0; i < 3; ++i) {
        EpdRect r = nav_rect(i);
        if (r.width && ui_rect_hit(r, x, y)) return i;
    }
    return -1;
}
static int leaves(void) {
    int count = s_view == TOC ? (int)book_toc_count() : s_visible_count;
    int rows = s_view == TOC ? BOOK_TOC_ROWS : BOOK_ROWS;
    return count ? 1 + (count - 1) / rows : 1;
}
// 当前章节所在的目录页。/ TOC page holding the current chapter.
// 截断必须停在UTF8字符边界。/ Truncation must stop at a UTF8 character boundary.
static void copy_text(char* dst, size_t cap, const char* src) {
    if (!cap) return;
    size_t n = strlen(src);
    if (n >= cap) {
        n = cap - 1;
        while (n && ((unsigned char)src[n] & 0xc0) == 0x80) --n;
    }
    memcpy(dst, src, n);
    dst[n] = 0;
}
// 第 page 页末尾的文字位置。/ The text position where a page ends.
static size_t page_end(size_t page) {
    return page + 1 >= book_layout_page_count() && book_layout_complete() ? s_text_len + 1 : book_layout_page_start_offset(page + 1);
}
// 第 page 页在目录的哪一条里；页上有新的一章开始就算新的。/ The contents entry a page belongs to; a chapter starting on
// the page counts.
static size_t toc_here(size_t page) { return book_toc_separate() ? book_toc_at(s_chapter, page_end(page)) : s_chapter; }
// 上一章 / 下一章是目录的哪一条，没有返回 SIZE_MAX。同一页上有好几条时跳过已经在眼前的，免得原地不动。
// The contents entry of the previous or next chapter, SIZE_MAX for none. With several on this page, those already in
// view are skipped so the jump always moves.
static size_t jump_target(int dir) {
    const size_t n = book_toc_count(), step = dir < 0 ? SIZE_MAX : 1;
    for (size_t i = toc_here(s_page) + step; i < n; i += step) {
        if (book_toc_separate() && book_toc_chapter(i) == s_chapter) {
            const size_t at = book_toc_offset(i);
            if (dir < 0 ? at >= book_layout_page_start_offset(s_page) : at < page_end(s_page)) continue;
        }
        return i;
    }
    return SIZE_MAX;
}
// 标题行写的章名。/ The chapter name shown in the title line.
static void reading_title(size_t page, char* out, size_t cap) {
    if (!book_toc_separate() || book_toc_title(toc_here(page), out, cap) != ESP_OK) copy_text(out, cap, s_title);
}
static int toc_leaf(void) { return (int)(toc_here(s_page) / BOOK_TOC_ROWS); }
// 目录右上角的跳转按钮：不在最后一页写“最后一章”，在最后一页写“第一章”；目录只有一页时没有。
// The TOC jump button at the top right: "最后一章" before the last page, "第一章" on it; absent for a one-page TOC.
static bool toc_jump_shown(void) { return leaves() > 1; }
static const char* toc_jump_label(int leaf) { return leaf + 1 < leaves() ? T("最后一章") : T("第一章"); }
// 跳转按钮在页头大标题那一行的右边。/ The jump button sits right of the large header title.
static EpdRect toc_jump_rect(void) {
    const int w = ttf_text_width_px(TR_S(30), T("最后一章")) + TR_S(24);
    return (EpdRect){UI_LOCK_WIDTH - UI_MARGIN + 4 - w, TR_HEAD_TITLE_Y, w, TR_HEAD_TITLE_PX};
}
// 页头（“‹ 书名 · 页码”和“目录”）：点了返回阅读，和“返回阅读”一样。/ The header ("‹ title · page" and "目录"):
// a tap returns to reading, like "返回阅读".
static EpdRect toc_back_rect(void) { return (EpdRect){0, TR_S(70), UI_LOCK_WIDTH, TR_HEAD_BOTTOM - TR_S(80)}; }

static void fit_text(char* text, int px, int width) {
    while (*text && ttf_text_width_px(px, text) > width) {
        size_t n = strlen(text) - 1;
        while (n && ((unsigned char)text[n] & 0xc0) == 0x80) --n;
        text[n] = 0;
    }
}
static uint32_t chapter_end(void) {
    return s_chapter + 1 < book_chapter_count()
        ? book_chapter_byte_offset(s_chapter + 1) : book_total_bytes();
}
static unsigned percent(size_t page) {
    uint32_t total = book_total_bytes();
    if (!total) return 0;
    if (book_layout_complete() && s_chapter + 1 == book_chapter_count() && page + 1 == book_layout_page_count()) return 100;
    uint32_t off = book_position_bytes(book_chapter_byte_offset(s_chapter), chapter_end(),
                                       book_layout_page_start_offset(page), s_text_len);
    return (unsigned)((uint64_t)off * 100 / total);
}
static pending_progress_t* pending_find(const char* path) {
    for (pending_progress_t* p = s_pending; p; p = p->next) if (!strcmp(p->path, path)) return p;
    return NULL;
}
static int layout_name(uint8_t* fb, const char* name, int y, bool draw);
// 图书详情是从顶上落下的确认条：问句、书名（折行）、三行信息、两行提示，底下一排按钮。返回按钮行的上沿。
// Book details are a band dropping from the top: the question, the wrapped name, three info lines, two message lines
// and a row of buttons. Returns the top of the button row.
#define MANAGE_NAME_Y (TR_S(96) + TR_S(76))
static int manage_btn_y(void) {
    return layout_name(NULL, s_managed.name, MANAGE_NAME_Y, false) + TR_S(12) + TR_S(132) + TR_S(112);
}
static int manage_band_h(void) { return manage_btn_y() + TR_BUTTON_H + TR_S(40); }
static EpdRect manage_rect(int index, int count) { return band_button(manage_btn_y(), index, count); }
// 管理模式不显示标签栏，批量按钮放在底部。/ Manage mode hides the tab bar; batch buttons sit at the bottom.
static EpdRect batch_rect(int id) {
    if (id < 3) return ui_row_rect(id, 3, TR_H - TR_S(116), TR_S(48));
    return ui_row_rect(id - 3, 2, TR_H - TR_S(58), TR_S(48));
}
static size_t selected_count(void) {
    size_t selected = 0;
    for (int i = 0; i < s_count; ++i) if (s_shelf[i].selected) ++selected;
    return selected;
}
static void clear_selection(void) {
    for (int i = 0; i < s_count; ++i) s_shelf[i].selected = false;
}
static void toggle_selection(int index) {
    if (index >= 0 && index < s_visible_count) s_shelf[index].selected = !s_shelf[index].selected;
}
static void select_page(int page) {
    for (int i = page * BOOK_ROWS; i < s_visible_count && i < (page + 1) * BOOK_ROWS; ++i) s_shelf[i].selected = true;
}
static void search_begin(void) {
    s_search_parent = s_view;
    memcpy(s_search_draft, s_query, sizeof(s_query));
    // 文件名搜索多用首字母，默认英文；切到拼音时才加载词库。
    // File-name search mostly uses initials: start in English and load the lexicon only when pinyin is chosen.
    // 韩文界面直接用韩文搜书名；中文界面先用英文（拼音首字母搜）。/ The Korean UI searches titles in Korean
    // directly; the Chinese UI starts in English (pinyin initials).
    tr_kbd_open(&s_search_kbd, s_query, tr_lang() == TR_LANG_KO, T("搜索"));
    s_view = SEARCH;
}
static void refresh_search_matches(void) {
    for (int i = 0; i < s_count; ++i)
        s_shelf[i].search_match = read_pico_search_match(s_shelf[i].name, s_query);
}
static void search_finish(app_ctx_t* ctx, bool apply) {
    s_view = s_search_parent;
    if (apply) copy_text(s_search_draft, sizeof(s_search_draft), s_search_kbd.text);
    tr_kbd_close(&s_search_kbd);
    if (apply) {
        memcpy(s_query, s_search_draft, sizeof(s_query));
        refresh_search_matches();
        clear_selection();
        sort_shelf(ctx);
        s_batch_message[0] = 0;
    }
    memset(s_search_draft, 0, sizeof(s_search_draft));
}
static bool pending_reserve(const char* path) {
    if (pending_find(path)) return true;
    pending_progress_t* p = heap_caps_malloc(sizeof(*p), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) p = malloc(sizeof(*p));
    if (!p) return false;
    memset(p, 0, sizeof(*p));
    copy_text(p->path, sizeof(p->path), path);
    // 阅读页内注册；传书 HTTP 尚未启动，退出后也不注销失败项。
    // Register in reading before transfer HTTP starts; failed records survive page exit.
    p->watch = book_progress_watch_create(path);
    if (!p->watch) { free(p); return false; }
    pending_progress_t** tail = &s_pending;
    while (*tail) tail = &(*tail)->next;
    *tail = p;
    return true;
}
static bool pending_restore(const char* path, uint32_t size, book_progress_t* out) {
    pending_progress_t* pending = pending_find(path);
    if (!pending || !pending->dirty || pending->value.file_size != size) return false;
    *out = pending->value;
    return true;
}
static void pending_discard(const char* path) {
    pending_progress_t** p = &s_pending;
    while (*p) {
        if (!strcmp((*p)->path, path)) {
            pending_progress_t* old = *p;
            *p = old->next;
            book_progress_watch_destroy(old->watch);
            free(old);
            break;
        }
        p = &(*p)->next;
    }
    s_save_failed = false;
    for (pending_progress_t* item = s_pending; item; item = item->next) if (item->dirty) s_save_failed = true;
}
static void pending_mark_latest(const char* path) {
    pending_progress_t** item = &s_pending;
    while (*item && strcmp((*item)->path, path)) item = &(*item)->next;
    if (*item) {
        pending_progress_t* current = *item;
        *item = current->next;
        current->next = NULL;
        pending_progress_t** tail = &s_pending;
        while (*tail) tail = &(*tail)->next;
        *tail = current;
    }
    copy_text(s_latest_path, sizeof(s_latest_path), path);
}
static void pending_drop_invalidated(void) {
    pending_progress_t* p = s_pending;
    while (p) {
        pending_progress_t* next = p->next;
        if (book_progress_watch_invalidated(p->watch)) {
            if (p->dirty) s_pending_invalidated = true;
            pending_discard(p->path);
        }
        p = next;
    }
}
static delete_retry_t* delete_retry_find(const char* path) {
    for (delete_retry_t* p = s_delete_retries; p; p = p->next)
        if (!strcmp(p->entry.path, path)) return p;
    return NULL;
}
static bool pending_flush(pending_progress_t* p) {
    if (!p->dirty) return true;
    if (!p->progress_saved) {
        if (book_progress_save(p->path, &p->value) != ESP_OK) return false;
        p->progress_saved = true;
    }
    if (!strcmp(p->path, s_latest_path) && book_progress_set_last_path(p->path) != ESP_OK) return false;
    p->dirty = false;
    return true;
}
static void retry_progress(void) {
    s_save_failed = false;
    bool had_dirty = false;
    pending_progress_t* p = s_pending;
    while (p) {
        pending_progress_t* next = p->next;
        bool dirty = p->dirty;
        had_dirty |= dirty;
        if (s_text && !strcmp(p->path, s_path)) { p = next; continue; }
        if (!pending_flush(p)) s_save_failed = true;
        else if (strcmp(p->path, s_path)) pending_discard(p->path);
        else if (dirty) s_unsaved = 0;
        p = next;
    }
    if (s_text && (s_unsaved || had_dirty)) save_progress();
    s_save_failed = false;
    for (pending_progress_t* item = s_pending; item; item = item->next) if (item->dirty) s_save_failed = true;
}

/* ---- 管理详情 / Management details ---- */
static int layout_name(uint8_t* fb, const char* name, int y, bool draw) {
    const char* at = name;
    while (*at) {
        char line[256];
        size_t used = 0;
        while (at[used]) {
            unsigned char first = (unsigned char)at[used];
            size_t n = first < 0x80 ? 1 : first < 0xe0 ? 2 : first < 0xf0 ? 3 : 4;
            size_t remain = strlen(at + used);
            if (n > remain) n = 1;
            if (used + n >= sizeof(line)) break;
            memcpy(line + used, at + used, n);
            line[used + n] = 0;
            if (ttf_text_width_px(UI_PX_CAPTION, line) > ui_content_width() && used) break;
            used += n;
        }
        if (!used) break;
        line[used] = 0;
        if (draw) ui_text(fb, UI_MARGIN, y, UI_PX_CAPTION, line, EPD_DRAW_ALIGN_LEFT, false);
        y += TR_S(36);
        at += used;
    }
    return y;
}
static int draw_wrapped_name(uint8_t* fb, const char* name, int y) {
    return layout_name(fb, name, y, true);
}
// 从顶上落下的确认条，下面的页面压暗；返回内容开始的 y。/ A band dropping from the top over the dimmed page; returns
// where content starts.
static int draw_band(uint8_t* fb, int h) {
    dim_below(fb, h);
    return tr_band(fb, h);
}
// 确认条的问句：粗体 44，放不下先缩小（到 30），再截短。/ The band question: bold 44, shrinking (to 30) before it is cut.
static void band_title(uint8_t* fb, int y, const char* text) {
    char line[160];
    copy_text(line, sizeof(line), text);
    // 量宽按常规字重，粗体要宽一些，留出一成余量。/ Widths are measured at the regular weight; bold runs wider, so
    // keep a tenth spare.
    const int avail = ui_content_width() * 9 / 10;
    int px = TR_S(44);
    while (px > TR_S(30) && ttf_text_width_px(px, line) > avail) px -= 2;
    tr_fit(line, px, avail);
    tr_text(fb, UI_MARGIN, y + (TR_S(44) - px) / 2, px, line, EPD_DRAW_ALIGN_LEFT, true);
}
static void draw_manage(uint8_t* fb) {
    const int top = draw_band(fb, manage_band_h());
    band_title(fb, top, s_clear_confirm ? (s_delete_confirm ? T("确认删除文件？") : T("确认清除进度？")) : T("图书详情"));
    int y = draw_wrapped_name(fb, s_managed.name, MANAGE_NAME_Y) + TR_S(12);
    char info[96];
    snprintf(info, sizeof(info), "%s · %s · %.2f MB", s_managed.is_flash ? T("内置存储") : T("TF 卡"),
             strrchr(s_managed.name, '.') ? strrchr(s_managed.name, '.') + 1 : "", s_managed.size / 1048576.0);
    tr_text_dim(fb, UI_MARGIN, y, UI_PX_CAPTION, info, EPD_DRAW_ALIGN_LEFT);
    snprintf(info, sizeof(info), s_managed.has_progress ? T("阅读进度 %u%%") : T("尚无阅读进度"), s_managed.pct);
    tr_text_dim(fb, UI_MARGIN, y + TR_S(44), UI_PX_CAPTION, info, EPD_DRAW_ALIGN_LEFT);
    tr_text_dim(fb, UI_MARGIN, y + TR_S(88), UI_PX_CAPTION, s_managed.is_flash ? "/flash/books" : "/sdcard/books", EPD_DRAW_ALIGN_LEFT);
    if (s_manage_message[0]) {
        // 长提示截到条的宽度。/ A long message is cut to the band width.
        char msg[sizeof(s_manage_message)];
        snprintf(msg, sizeof(msg), "%s", s_manage_message);
        tr_fit(msg, UI_PX_CAPTION, ui_content_width());
        ui_text(fb, UI_MARGIN, y + TR_S(140), UI_PX_CAPTION, msg, EPD_DRAW_ALIGN_LEFT, false);
    }
    // 按钮从左到右：主要操作（黑底）在左，关闭 / 取消在右。/ Buttons left to right: the main action (black) on the left,
    // close / cancel on the right.
    const int by = manage_btn_y();
    if (s_clear_confirm) {
        ui_text(fb, UI_MARGIN, y + TR_S(184), UI_PX_CAPTION, s_delete_confirm ? T("删除后文件无法恢复") : T("仅清阅读进度，保留图书文件"), EPD_DRAW_ALIGN_LEFT, false);
        const char* labels[2] = {T("取消"), s_delete_confirm ? T("确认删除") : T("确认清除")};
        band_buttons(fb, by, labels, 2);
    } else if (s_file_removed) {
        const char* labels[2] = {T("关闭"), T("重试清理")};
        band_buttons(fb, by, labels, 2);
    } else {
        const char* labels[3] = {T("关闭"), T("清进度"), T("删除文件")};
        band_buttons(fb, by, labels, 3);
    }
}
// 书库搜索：Metro 页头只留“‹ 书库”一行（下面要放输入框、提示和键盘），输入框是 3 像素直角黑框；默认英文（匹配拼音首字母、
// 全拼和英文），可切全拼输入汉字。
// Library search: the Metro header keeps only the "‹ 书库" line (the field, hints and keyboard need the room) and the
// field is a 3 px square black frame; English by default (initials, full pinyin, English); pinyin can enter Chinese.
#define SEARCH_FIELD (EpdRect){UI_MARGIN, TR_S(116), ui_content_width(), TR_S(80)}
static void draw_search(uint8_t* fb) {
    ui_clear_page(fb);
    tr_status_bar(fb);
    tr_header(fb, T("书库"), NULL);
    const EpdRect f = SEARCH_FIELD;
    tr_pill(fb, f, "", false, TR_S(30));
    tr_icon(fb, TR_ICON_SEARCH, f.x + TR_S(44), f.y + TR_S(40), false);
    const char* tail = tr_tail_fit(s_search_kbd.text, TR_S(34), f.width - TR_S(120));
    tr_text(fb, f.x + TR_S(78), f.y + TR_S(20), TR_S(34), tail, EPD_DRAW_ALIGN_LEFT, false);
    epd_fill_rect((EpdRect){f.x + TR_S(80) + ttf_text_width_px(TR_S(34), tail), f.y + TR_S(18), 3, TR_S(44)},
                  UI_GRAY_BLACK, fb);
    tr_text_dim(fb, UI_MARGIN, TR_S(212), TR_S(28), T("拼音首字母、全拼或英文都能搜"), EPD_DRAW_ALIGN_LEFT);
    tr_text_dim(fb, UI_MARGIN, TR_S(252), TR_S(26), T("要输入汉字就把键盘切到“全拼”"), EPD_DRAW_ALIGN_LEFT);
    tr_kbd_draw(fb, &s_search_kbd);
}
// 批量确认条：问句、说明，“确认”（黑底）在左、“取消”在右。/ The batch confirmation band: question, note, "确认"
// (black) on the left and "取消" on the right.
static void draw_batch_confirmation(uint8_t* fb) {
    if (!s_batch_confirm) return;
    const int top = draw_band(fb, ASK_H);
    char title[96];
    snprintf(title, sizeof(title), T("%s %u 本图书？"), s_batch_delete ? T("删除") : T("清除进度："), (unsigned)selected_count());
    band_title(fb, top, title);
    tr_wrap(fb, UI_MARGIN, top + TR_S(80), ui_content_width(), TR_S(28), TR_S(42),
            s_batch_delete ? T("删除文件不可撤销，失败项可重试") : T("仅清阅读进度，所有文件保留"), 2);
    const char* labels[2] = {T("取消"), T("确认")};
    band_buttons(fb, ASK_BTN_Y, labels, 2);
}
// 续读确认条：“继续阅读”（黑底）在左、“留在书库”在右。/ The resume band: "继续阅读" (black) on the left,
// "留在书库" on the right.
static void draw_resume(uint8_t* fb) {
    const int top = draw_band(fb, ASK_H);
    band_title(fb, top, T("继续上次阅读？"));
    char name[256];
    copy_text(name, sizeof(name), s_resume_name);
    fit_text(name, UI_PX_CAPTION, ui_content_width());
    ui_text(fb, UI_MARGIN, top + TR_S(80), UI_PX_CAPTION, name, EPD_DRAW_ALIGN_LEFT, false);
    tr_text_dim(fb, UI_MARGIN, top + TR_S(128), UI_PX_CAPTION, T("确认后才加载图书"), EPD_DRAW_ALIGN_LEFT);
    const char* labels[2] = {T("留在书库"), T("继续阅读")};
    band_buttons(fb, ASK_BTN_Y, labels, 2);
}
static void save_progress(void) {
    if (!s_text || !s_path[0] || !book_layout_page_count()) return;
#ifdef TREADER_FANQIE
    // 和番茄同步要知道什么时候读的；没登录番茄时什么都不做。/ Syncing with Fanqie needs the reading time; does nothing
    // without a Fanqie login.
    fq_time_mark(s_path, tr_time_valid() ? (uint32_t)time(NULL) : 0);
#endif
    bool was_failed = s_save_failed;
    pending_progress_t* pending = pending_find(s_path);
    if (!pending) { s_save_failed = true; return; }
    book_progress_t p = {
        .file_size = s_file_size, .chapter = (uint16_t)s_chapter,
        .byte_off = (uint32_t)book_layout_page_start_offset(s_page),
        .px = (uint8_t)s_px, .pct = (uint8_t)percent(s_page),
        .last_open_s = 0,
    };
    if (p.pct >= 100) reading_stats_book_done(s_path, reading_stats_wall());
    if (!pending->dirty || pending->value.file_size != p.file_size || pending->value.chapter != p.chapter ||
        pending->value.byte_off != p.byte_off || pending->value.px != p.px || pending->value.pct != p.pct) {
        pending->value = p;
        pending->progress_saved = false;
    }
    pending->dirty = true;
    if (pending_flush(pending)) {
        s_unsaved = 0;
        s_save_failed = false;
        for (pending_progress_t* item = s_pending; item; item = item->next) if (item->dirty) s_save_failed = true;
    }
    else { if (!s_unsaved) s_unsaved = 1; s_save_failed = true; }
    if (was_failed != s_save_failed) invalidate_prep();
}
static void invalidate_prep(void) { s_next_page = s_prep_page = -1; }

// 阅读统计：看书页开着时每次动作计一次，不在看书页就停。/ Reading statistics: every action counts while the reader
// is open; anywhere else the timing stops.
static void stats_note(const app_ctx_t* ctx) {
    if (s_view == READING && s_text && s_path[0])
        reading_stats_activity(READING_BOOK, s_path, ctx->now_ms, reading_stats_wall());
    else
        reading_stats_pause(ctx->now_ms, reading_stats_wall());
}

// 正文上点一下：-1 上一页、1 下一页、0 开关工具条，按设置里的翻页区域分。工具条开着时，中下翻页和点哪都翻
// 只用点正文收起工具条，不翻页。
// A tap on the page: -1 back, 1 forward, 0 toggles the toolbar, split by the turn-zone setting. With the toolbar
// open, the lower and anywhere layouts only close it on a body tap instead of turning.
static int tap_zone(int x, int y) {
    const uint8_t mode = app_settings_turn_zone();
    if (mode == APP_TURN_SIDES) {
        if (x < UI_LOCK_WIDTH * 3 / 10) return -1;
        return x >= UI_LOCK_WIDTH * 7 / 10 ? 1 : 0;
    }
    if (s_toolbar || y < UI_LOCK_HEIGHT / 4) return 0;
    if (mode == APP_TURN_LOWER && x < UI_LOCK_WIDTH * 3 / 10) return -1;
    return 1;
}
static void free_image(void) {
    free(s_image_pixels); s_image_pixels = NULL;
    s_image_width = s_image_height = 0;
    s_image_block = SIZE_MAX; s_image_open = false;
    s_image_error = NULL; s_image_origin[0] = 0;
    s_zoom = false;
}
static app_redraw_t close_image(void) {
    s_image_open = false;
    s_zoom = false;
    invalidate_prep();
    return APP_REDRAW_PAGE;
}
static app_redraw_t close_note(void) {
    s_note_open = false;
    invalidate_prep();
    return APP_REDRAW_PAGE;
}
static app_redraw_t open_toc(app_ctx_t* ctx) {
    save_progress();
    s_view = TOC;
    ctx->leaf = toc_leaf();
    return APP_REDRAW_PAGE;
}
static app_redraw_t close_lookup(void) {
    tr_dict_close();
    invalidate_prep();
    return APP_REDRAW_PAGE;
}

/* ---- 绘制与预渲染 / Drawing and preparation ---- */
// 胶囊进度条：圆头浅灰底，已读部分圆头黑色。/ Capsule track: a round-ended light gray track and a round-ended black fill.
// K 版：未读是一条 2 像素细线，已读是圆头黑条；进度为零时不留黑点。/ K style: the unread part is a 2 px line and the
// read part a round-ended black bar; zero progress leaves no dot.
static void capsule(uint8_t* fb, int x, int y, int w, int h, unsigned pct) {
    const int fw = w * (int)pct / 100;
    if (fw < w) epd_fill_rect((EpdRect){x + fw, y + h / 2 - 1, w - fw, 2}, TR_GRAY_OUTLINE, fb);
    if (fw >= h) ui_fill_round_rect(fb, (EpdRect){x, y, fw, h}, h / 2, UI_GRAY_BLACK);
    else if (fw > 0) epd_fill_rect((EpdRect){x, y, fw, h}, UI_GRAY_BLACK, fb);
}
// 页脚刷新区：从 32 对齐的翻页局刷区下沿到屏幕底，翻页时单独差分刷。/ Footer refresh area: from the bottom of the
// 32-aligned page-turn area to the screen bottom, refreshed on its own when turning pages.
static EpdRect footer_rect(void) {
    const int top = reader_area().height;
    return (EpdRect){0, top, UI_LOCK_WIDTH, UI_LOCK_HEIGHT - top};
}
// 页面顶上的时间（左）和电量（右），和别的页的状态栏一个样子，小一号。只在主循环里取（读电量要走 I2C，预画任务不能碰），翻页和重画
// 时更新；停在一页上不为它单独刷屏。
// The time (left) and battery (right) at the page top, like the other pages' status bar one size down. Read on the main loop
// only (the battery is on I2C, off limits to the drawing task) and updated on page turns and redraws; a page being read is
// never refreshed just for them.
static struct { char clock[8]; int pct; bool charging; } s_top = {.pct = -1};
static void top_sample(void) {
    s_top.clock[0] = 0;
    const time_t now = time(NULL);
    if (now > 1735689600) {
        struct tm tm;
        localtime_r(&now, &tm);
        snprintf(s_top.clock, sizeof(s_top.clock), "%02d:%02d", tm.tm_hour, tm.tm_min);
    }
    if (!tr_board_battery(&s_top.pct, &s_top.charging)) s_top.pct = -1;
}
// 内建字体时这里是换字体的提示，不画。/ With the built-in font this space holds the font notice, so nothing is drawn.
static void draw_top(uint8_t* fb) {
    if (ttf_font_is_builtin()) return;
    const int px = TR_S(22), y = TOP_Y;
    if (s_top.clock[0]) tr_text(fb, UI_MARGIN, y, px, s_top.clock, EPD_DRAW_ALIGN_LEFT, false);
    if (s_top.pct < 0) return;
    char level[16];
    snprintf(level, sizeof(level), "%d%%", s_top.pct);
    const int bx = UI_LOCK_WIDTH - UI_MARGIN - TR_BATTERY_SMALL_W;
    tr_battery_small(fb, bx, y + TR_S(4), s_top.pct, s_top.charging);
    tr_text(fb, bx - TR_S(8), y, px, level, EPD_DRAW_ALIGN_RIGHT, false);
}
static void draw_footer(uint8_t* fb, size_t page) {
    const int top = footer_top(), x0 = UI_MARGIN, x1 = UI_LOCK_WIDTH - UI_MARGIN, px = TR_S(22), h = TR_S(8);
    char pages[48], name[96];
    if (book_layout_complete())
        snprintf(pages, sizeof(pages), "%u/%u · %u%%", (unsigned)page + 1, (unsigned)book_layout_page_count(),
                 percent(page));
    else snprintf(pages, sizeof(pages), "%u/… · %u%%", (unsigned)page + 1, percent(page));
    if (s_save_failed) copy_text(name, sizeof(name), T("进度未保存，稍后重试"));
    else reading_title(page, name, sizeof(name));
    // 2 像素的黑轨道，已读部分粗一点，末端一个圆点。/ A 2 px black track, slightly thicker where read, ending in a dot.
    const int cy = top + TR_S(2) + h / 2, dot = TR_S(5), bar = TR_S(4), w = x1 - x0;
    int at = x0 + w * (int)percent(page) / 100;
    if (at < x0 + dot) at = x0 + dot;
    if (at > x1 - dot) at = x1 - dot;
    epd_fill_rect((EpdRect){x0, cy - 1, w, 2}, UI_GRAY_BLACK, fb);
    epd_fill_rect((EpdRect){x0, cy - bar / 2, at - x0, bar}, UI_GRAY_BLACK, fb);
    epd_fill_circle(at, cy, dot, UI_GRAY_BLACK, fb);
    fit_text(name, px, x1 - x0 - ttf_text_width_px(px, pages) - TR_S(24));
    tr_text(fb, x0, top + TR_S(18), px, name, EPD_DRAW_ALIGN_LEFT, false);
    tr_text(fb, x1, top + TR_S(18), px, pages, EPD_DRAW_ALIGN_RIGHT, false);
}
static void draw_toolbar(uint8_t* fb, size_t page);
static void draw_reader(uint8_t* fb, size_t page) {
    ui_clear_page(fb);
    book_layout_draw_page(fb, page, body_rect(), s_px);
    if (ttf_font_is_builtin()) {
        ui_text(fb, UI_MARGIN, TR_S(16), UI_PX_CAPTION, T("内建字体缺字，请选择 TF 卡字体"), EPD_DRAW_ALIGN_LEFT, false);
        ui_draw_button(fb, (EpdRect){UI_MARGIN, TR_S(52), ui_content_width(), TR_S(72)},
                       T("打开字体页 / 无卡正文可能缺字"), false);
    }
    if (!s_toolbar) {
        draw_top(fb);
        draw_footer(fb, page);
    }
    else draw_toolbar(fb, page);
}
// 工具条（盖在正文上的一层）：顶部返回和书名、底部面板、带章节按钮的页脚。/ The toolbar, a layer over the body: back
// and title on top, the bottom panel and the footer with chapter buttons.
static void draw_toolbar(uint8_t* fb, size_t page) {
    // 工具条开着时页脚更高，先把压在下面的正文擦掉。/ With the toolbar open the footer is taller; clear the body
    // text under it first.
    epd_fill_rect((EpdRect){0, UI_BAR_TOP, UI_LOCK_WIDTH, UI_LOCK_HEIGHT - UI_BAR_TOP}, UI_GRAY_WHITE, fb);
    EpdRect track = track_rect();
    // 胶囊进度条，章节分界是条上的白色细缝；进度条短，缝太密（间距小于 12）就不画。
    // / A capsule track with chapter boundaries as thin white gaps; the track is short, so skip the gaps when they
    // would be closer than 12 px.
    const int cap_h = TR_S(10), cap_y = track.y + TR_S(17);
    capsule(fb, track.x, cap_y, track.width, cap_h, percent(page));
    size_t chapters = book_chapter_count();
    if (chapters <= 40 && book_total_bytes() && track.width >= (int)chapters * TR_S(12)) {
        for (size_t i = 1; i < chapters; ++i) {
            int x = track.x + (uint64_t)book_chapter_byte_offset(i) * track.width / book_total_bytes();
            epd_fill_rect((EpdRect){x, cap_y, 2, cap_h}, UI_GRAY_WHITE, fb);
        }
    }
    char name[96], suffix[64], line[176];
    if (book_layout_complete())
        snprintf(suffix, sizeof(suffix), T(" · 本章 %u/%u · 全书 %u%%"), (unsigned)page + 1,
                 (unsigned)book_layout_page_count(), percent(page));
    else snprintf(suffix, sizeof(suffix), T(" · 本章 %u/… · 全书 %u%%"), (unsigned)page + 1, percent(page));
    if (s_toolbar) {
        // 章名已在面板顶行，这里只留页码和百分比，居中在两个按钮之间，放不下就缩字号。
        // The chapter name is already on the panel's top line; keep only the page and percent, centered between the
        // buttons, shrinking the size if needed.
        snprintf(line, sizeof(line), "%s%s", s_save_failed ? T("进度未保存") : "", s_save_failed ? suffix : suffix + 4);
        int px = UI_PX_CAPTION;
        while (px > TR_S(22) && ttf_text_width_px(px, line) > track.width) px -= 2;
        // 还放不下：去掉“本章”“全书”，只留数字；没保存时只说没保存。/ Still too wide: drop the words and keep the
        // numbers; when unsaved, say only that.
        if (ttf_text_width_px(px, line) > track.width) {
            if (s_save_failed) copy_text(line, sizeof(line), T("进度未保存"));
            else if (book_layout_complete())
                snprintf(line, sizeof(line), "%u/%u · %u%%", (unsigned)page + 1, (unsigned)book_layout_page_count(),
                         percent(page));
            else snprintf(line, sizeof(line), "%u/… · %u%%", (unsigned)page + 1, percent(page));
        }
        fit_text(line, px, track.width);
        ui_text(fb, track.x + track.width / 2, track.y + TR_S(36), px, line, EPD_DRAW_ALIGN_CENTER, false);
        for (int dir = -1; dir <= 1; dir += 2) {
            const EpdRect r = chapter_btn_rect(dir);
            const char* label = dir < 0 ? T("‹ 上一章") : T("下一章 ›");
            // K 版章节键去框：只写粗体字和方向，热区不变；按下时短暂反白，没有可跳的章时灰字。/ K-style chapter keys
            // lose the frame: bold text with its direction, same hit area; pressed briefly inverts, and with nothing to
            // jump to the text is gray.
            const int ly = r.y + (r.height - TR_S(28)) / 2 - 2;
            if (!chapter_jump_ok(dir)) {
                tr_text_on(fb, r.x + r.width / 2, ly, TR_S(28), label, EPD_DRAW_ALIGN_CENTER, true, TR_GRAY_UNSELECTED,
                           UI_GRAY_WHITE);
            } else if (s_pressed_control == (dir < 0 ? 209 : 210)) {
                tr_pill(fb, r, label, true, TR_S(28));
            } else {
                tr_text(fb, r.x + r.width / 2, ly, TR_S(28), label, EPD_DRAW_ALIGN_CENTER, true);
            }
        }
    } else {
        if (s_save_failed) copy_text(name, sizeof(name), T("进度未保存，稍后重试"));
        else reading_title(page, name, sizeof(name));
        fit_text(name, UI_PX_CAPTION, track.width - ttf_text_width_px(UI_PX_CAPTION, suffix));
        snprintf(line, sizeof(line), "%s%s", name, suffix);
        ui_text(fb, track.x, track.y + TR_S(36), UI_PX_CAPTION, line, EPD_DRAW_ALIGN_LEFT, false);
    }
    if (s_toolbar) {
        // 顶部（Metro 页头的样子）：小号粗体灰字“‹ 书库”，下面细体书名，底边一条粗黑线。/ Top, shaped like the Metro
        // header: a small bold gray "‹ 书库", the title in light type below, and a thick black bottom edge.
        epd_fill_rect((EpdRect){0, 0, UI_LOCK_WIDTH, TR_S(110)}, UI_GRAY_WHITE, fb);
        epd_fill_rect((EpdRect){0, TR_S(110) - metro_t(), UI_LOCK_WIDTH, metro_t()}, UI_GRAY_BLACK, fb);
        tr_text(fb, UI_MARGIN, TR_S(18), TR_S(24), T("‹ 书库"), EPD_DRAW_ALIGN_LEFT, true);
        char head[128];
        reading_title(page, head, sizeof(head));
        fit_text(head, TR_S(40), ui_content_width());
        tr_text(fb, UI_MARGIN - TR_S(2), TR_S(52), TR_S(36), head, EPD_DRAW_ALIGN_LEFT, false);
        // 底部面板：白底，上沿一条粗黑线，压在页脚进度条上方。/ Bottom panel: white with a thick black top edge, above
        // the footer track.
        epd_fill_rect((EpdRect){0, TOOL_PANEL_Y, UI_LOCK_WIDTH, UI_BAR_TOP - TOOL_PANEL_Y}, UI_GRAY_WHITE, fb);
        sheet_edge(fb, TOOL_PANEL_Y);
        char chapter[128];
        if (book_toc_title(toc_here(page), chapter, sizeof(chapter)) != ESP_OK)
            snprintf(chapter, sizeof(chapter), T("第 %u 节"), (unsigned)s_chapter + 1);
        fit_text(chapter, TR_S(28), ui_content_width());
        tr_text_dim(fb, UI_MARGIN, TOOL_PANEL_Y + TR_S(24), TR_S(28), chapter, EPD_DRAW_ALIGN_LEFT);
        static const int tools[4] = {0, 3, 4, 5};
        static const tr_icon_t icons[4] = {TR_ICON_TOC, TR_ICON_MENU, TR_ICON_REFRESH, TR_ICON_BOOKS};
        static const char* const labels[4] = {N_("目录"), N_("菜单"), N_("排版"), N_("书库")};
        for (int k = 0; k < 4; ++k) {
            // 浅灰方块里画图标，名字在下面；按下时方块填黑、图标变白。/ The icon in a light gray square with the name
            // below; pressed, the square fills black and the icon turns white.
            const EpdRect r = tool_rect(tools[k]);
            const int cx = r.x + r.width / 2, cy = r.y + TR_S(40);
            const bool pressed = s_pressed_control == 200 + tools[k];
            tr_key(fb, cx, cy, TR_S(34), NULL, pressed);
            // 排版用“Aa”当图标。/ Layout uses "Aa" as its icon.
            if (tools[k] == 4) {
                tr_text_on(fb, cx, cy - TR_S(17), TR_S(28), "Aa", EPD_DRAW_ALIGN_CENTER, true,
                           pressed ? UI_GRAY_WHITE : UI_GRAY_BLACK, pressed ? UI_GRAY_BLACK : TR_GRAY_SURFACE);
            } else tr_icon_on(fb, icons[k], cx, cy, pressed ? UI_GRAY_WHITE : UI_GRAY_BLACK,
                              pressed ? UI_GRAY_BLACK : TR_GRAY_SURFACE);
            tr_text(fb, cx, r.y + TR_S(82), TR_S(26), T(labels[k]), EPD_DRAW_ALIGN_CENTER, false);
        }
        // 字号一行：和自动翻页同样排法，名字在左，A− / A+ 方块键，字号写在两键中间。/ The size row is laid out like
        // auto turn: the name on the left, A− / A+ square keys and the size between them.
        const EpdRect minus = tool_rect(1), plus = tool_rect(2);
        const int row_cy = minus.y + minus.height / 2, key_r = AUTO_TURN_ROW_H / 2;
        tr_text(fb, UI_MARGIN, row_cy - TR_S(14) - TR_S(2), TR_S(28), T("字号"), EPD_DRAW_ALIGN_LEFT, false);
        tr_key(fb, minus.x + minus.width / 2, row_cy, key_r, "A−", s_pressed_control == 201);
        tr_key(fb, plus.x + plus.width / 2, row_cy, key_r, "A+", s_pressed_control == 202);
        char size_hint[24];
        snprintf(size_hint, sizeof(size_hint), "%d", s_px);
        tr_text(fb, (minus.x + minus.width + plus.x) / 2, row_cy - TR_S(17) - TR_S(2), TR_S(34), size_hint,
                EPD_DRAW_ALIGN_CENTER, true);
        draw_auto_row(fb, AUTO_ROW_Y, s_auto_level);
        if (s_typeset) draw_typeset(fb);
    }
}
static void prep_task(void* arg) {
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        lock_draw();
        // 主循环可能正在换字体（换卡后重载 TF 卡字体）：拿字体锁，画字期间不让它卸载。
        // The main loop may be switching fonts (reloading the TF-card font after a swap): hold the font lock so it
        // cannot unload mid-draw.
        ttf_font_lock();
        if (s_prep_page >= 0 && s_text && s_next_fb) {
            draw_reader(s_next_fb, (size_t)s_prep_page);
            s_next_page = s_prep_page;
        }
        ttf_font_unlock();
        unlock_draw();
        xSemaphoreGive(s_prep_done);
    }
}
static void ensure_prep(void) {
    if (!s_draw_lock) s_draw_lock = xSemaphoreCreateMutex();
    if (!s_prep_done) s_prep_done = xSemaphoreCreateBinary();
    if (!s_next_fb) s_next_fb = mem_frame_alloc(fb_bytes());
    if (!s_prep_task && s_draw_lock && s_prep_done && s_next_fb) {
        if (xTaskCreatePinnedToCore(prep_task, "book_prep", 12 * 1024, NULL, 3, &s_prep_task, 1) != pdPASS)
            s_prep_task = NULL;
    }
}
// 预画哪一页：顺着上次翻页的方向，往回翻到章首就还是下一页；没有可画的返回 -1。/ Which page to draw ahead: the one in
// the direction of the last turn, or the next page at a chapter's start; -1 for none.
static int prep_target(void) {
    if (s_turn_dir < 0 && s_page) return (int)s_page - 1;
    return s_page + 1 < book_layout_page_count() ? (int)s_page + 1 : -1;
}
static bool kick_prep(void) {
    if (!s_prep_task || !s_next_fb || !s_text || s_view != READING || s_image_open || popup_open() || s_toolbar ||
        s_clear_confirm) return false;
    const int target = prep_target();
    if (target < 0 || s_next_page == target) return false;
    s_prep_page = target;
    xSemaphoreTake(s_prep_done, 0);
    xTaskNotifyGive(s_prep_task);
    return true;
}
// 脚注弹窗：压在正文下半部、页脚上面的圆角白框，最多 12 行，右下角“关闭”和（有目标章节时）“转到”。
// Footnote popup: a rounded white panel over the lower page above the footer, at most 12 lines, with "close" and
// (when there is a target chapter) "go" at the bottom right.
static void draw_note(uint8_t* fb) {
    const EpdRect body = body_rect();
    const int px = TR_S(28), line_h = TR_S(44), pad = TR_S(24), btn_h = TR_S(60), btn_w = TR_S(150);
    const int w = body.width - 2 * pad;
    int lines = 0;
    for (const char* p = s_note; *p && lines < 12; ++lines) {
        p += tr_line_bytes(p, px, w);
        if (*p == '\n') p++;
    }
    if (!lines) lines = 1;
    const int h = pad + TR_S(36) + lines * line_h + TR_S(8) + btn_h + pad;
    EpdRect panel = {body.x, UI_BAR_TOP - h - TR_S(12), body.width, h};
    if (panel.y < TR_S(20)) panel.y = TR_S(20);
    // Metro：白底直角黑框。/ Metro: white with a square black frame.
    epd_fill_rect(panel, UI_GRAY_WHITE, fb);
    square_outline(fb, panel, UI_GRAY_BLACK);
    tr_text_dim(fb, panel.x + pad, panel.y + pad, TR_S(24), T("注释"), EPD_DRAW_ALIGN_LEFT);
    tr_wrap(fb, panel.x + pad, panel.y + pad + TR_S(36), w, px, line_h, s_note, 12);
    const int by = panel.y + panel.height - pad - btn_h;
    s_note_close = (EpdRect){panel.x + panel.width - pad - btn_w, by, btn_w, btn_h};
    tr_pill(fb, s_note_close, T("关闭"), false, TR_S(26));
    if (s_note_chapter != SIZE_MAX) {
        s_note_go = (EpdRect){s_note_close.x - TR_S(16) - btn_w, by, btn_w, btn_h};
        tr_pill(fb, s_note_go, T("转到原处"), false, TR_S(26));
    } else s_note_go = (EpdRect){0};
}
// 查词：正在查的词下面画粗线，再画弹框；词在下半页就把弹框放到上面。/ Lookup: a thick line under the word, then the popup,
// which goes to the top when the word is in the lower half.
static void draw_lookup(uint8_t* fb) {
    size_t from, to;
    EpdRect marks[6];
    tr_dict_range(&from, &to);
    const int n = book_layout_range_rects(s_page, body_rect(), from, to, marks, 6);
    for (int i = 0; i < n; ++i) epd_fill_rect((EpdRect){marks[i].x, marks[i].y + marks[i].height + 3, marks[i].width, 5}, UI_GRAY_BLACK, fb);
    tr_dict_draw(fb);
}
static void draw_image(uint8_t* fb) {
    ui_clear_page(fb);
    bool title_image = s_image_block < s_block_count && s_blocks[s_image_block].image_title;
    ui_draw_header(fb, s_image_error ? T("图片未加载") : title_image ? T("标题图预览") : T("图片预览"),
                   T("点图片放大或缩回，滑动看别处"));
    int top = UI_CONTENT_TOP;
    if (s_image_origin[0]) {
        char line[sizeof(s_image_origin)]; copy_text(line, sizeof(line), s_image_origin);
        fit_text(line, UI_PX_CAPTION, ui_content_width());
        ui_text(fb, UI_MARGIN, top, UI_PX_CAPTION, line, EPD_DRAW_ALIGN_LEFT, false);
        top += UI_PX_CAPTION + UI_GAP;
    }
    EpdRect area = {UI_MARGIN, top, ui_content_width(), UI_CONTENT_BOTTOM - top};
    if (s_image_pixels && s_image_width && s_image_height) {
        int width = s_image_width, height = s_image_height;
        if (width > area.width) { height = height * area.width / width; width = area.width; }
        if (height > area.height) { width = width * area.height / height; height = area.height; }
        if (width < 1) width = 1;
        if (height < 1) height = 1;
        if (s_zoom) {
            // 放大两倍：以看着的中心取一个屏幕大小的窗口，靠边时贴边。/ Zoomed 2x: a screen-sized window around the
            // viewed center, kept inside the image.
            width *= 2;
            height *= 2;
        }
        const int view_w = width < area.width ? width : area.width, view_h = height < area.height ? height : area.height;
        int ox = (int)((int64_t)s_zoom_cx * width / s_image_width) - view_w / 2;
        int oy = (int)((int64_t)s_zoom_cy * height / s_image_height) - view_h / 2;
        if (!s_zoom || ox < 0) ox = 0;
        if (!s_zoom || oy < 0) oy = 0;
        if (ox > width - view_w) ox = width - view_w;
        if (oy > height - view_h) oy = height - view_h;
        const int left = area.x + (area.width - view_w) / 2, y0 = area.y + (area.height - view_h) / 2;
        s_image_area = (EpdRect){left, y0, view_w, view_h};
        for (int y = 0; y < view_h; ++y) for (int x = 0; x < view_w; ++x) {
            size_t src = (size_t)((int64_t)(oy + y) * s_image_height / height) * s_image_width +
                         (size_t)((int64_t)(ox + x) * s_image_width / width);
            epd_draw_pixel(left + x, y0 + y, s_image_pixels[src], fb);
        }
    } else ui_text(fb, area.x, area.y + area.height / 2, UI_PX_CAPTION,
                   s_image_error ? s_image_error : T("图片不可用"), EPD_DRAW_ALIGN_LEFT, false);
    ui_draw_button(fb, ui_bar_rect(0, 1), T("返回正文"), false);
}
/* ---- Treader 书架 / Treader shelf ---- */
static void shelf_display_title(const shelf_entry_t* e, char* out, size_t cap) {
    copy_text(out, cap, e->name);
    char* dot = strrchr(out, '.');
    if (dot && dot != out) *dot = 0;
}
// 网格的一格：封面（管理时的“已选”和“已删”小胶囊压在右上角），下面书名，再下面进度条加百分比或“未读 / 读完”；管理时选中的
// 描粗框。/ One grid cell: the cover (the manage-mode "已选" and "已删" badges on its top right), the title below, then a
// progress bar and percent or 未读 / 读完; in manage mode a selected book gets a thick outline.
static void draw_grid_cell(uint8_t* fb, const shelf_entry_t* e, EpdRect r, int row) {
    const grid_t g = grid_layout();
    if (s_pressed_control == row || (s_view == BULK && e->selected))
        square_outline(fb, ui_inset_rect(r, -TR_S(6)), UI_GRAY_BLACK);
    char title[128], mark[32] = "", meta[16];
    shelf_display_title(e, title, sizeof(title));
    const bool done = e->has_progress && e->pct >= 100;
    const EpdRect cover = {r.x + (r.width - g.cover_w) / 2, r.y, g.cover_w, g.cover_h};
    tr_book_cover(fb, cover, e->path, title, "", book_format_label(e->name), done);
    if (s_view == BULK) copy_text(mark, sizeof(mark), e->selected ? T("已选") : "");
    if (e->removed) copy_text(mark, sizeof(mark), T("已删"));
    if (mark[0]) tr_badge(fb, cover.x + cover.width - TR_S(6), cover.y + TR_S(6), mark, true, TR_S(22));
    const int ty = r.y + g.cover_h + TR_S(8);
    tr_fit(title, TR_S(24), r.width);
    tr_text(fb, r.x, ty, TR_S(24), title, EPD_DRAW_ALIGN_LEFT, true);
    if (e->has_progress && !done) {
        snprintf(meta, sizeof(meta), "%u%%", e->pct);
        const int pw = ttf_text_width_px(TR_S(22), meta) + TR_S(10);
        tr_progress(fb, r.x, ty + TR_S(46), r.width - pw, e->pct);
        tr_text_dim(fb, r.x + r.width, ty + TR_S(34), TR_S(22), meta, EPD_DRAW_ALIGN_RIGHT);
    } else {
        tr_text_dim(fb, r.x, ty + TR_S(34), TR_S(22), done ? T("读完") : T("未读"), EPD_DRAW_ALIGN_LEFT);
    }
}
static void draw_shelf(app_ctx_t* ctx, uint8_t* fb) {
    ui_clear_page(fb);
    tr_status_bar(fb);
    EpdRect si = search_icon_rect(), ii = import_icon_rect(), vi = view_icon_rect(), oi = opds_icon_rect();
    tr_title_fit(fb, s_view == BULK ? T("管理书库") : T("书库"), oi.x - TR_S(8));
    tr_icon(fb, TR_ICON_SOURCE, oi.x + oi.width / 2, oi.y + oi.height / 2, false);
    tr_icon(fb, app_settings_shelf_grid() ? TR_ICON_TOC : TR_ICON_MENU, vi.x + vi.width / 2, vi.y + vi.height / 2,
            false);
    tr_icon(fb, TR_ICON_SEARCH, si.x + si.width / 2, si.y + si.height / 2, false);
    tr_icon(fb, TR_ICON_IMPORT, ii.x + ii.width / 2, ii.y + ii.height / 2, false);

    char line[192];
    const char* note = s_view == BULK && s_batch_message[0] ? s_batch_message : s_message[0] ? s_message : s_shelf_warning;
    if (s_save_failed && s_view == SHELF) copy_text(line, sizeof(line), T("进度未保存：点此重试"));
    else if (note[0]) copy_text(line, sizeof(line), note);
    else if (s_view == BULK) snprintf(line, sizeof(line), T("已选 %u 本 · 筛选或重扫会清除勾选"), (unsigned)selected_count());
    else snprintf(line, sizeof(line), T("%d 本 · %s"), s_visible_count, s_recent_sort ? T("按最近阅读") : T("按书名"));
    tr_fit(line, TR_S(28), ui_content_width());
    // 出错和待重试的提示用黑字，平常的数量行用深灰。/ Errors and retries stay black; the plain count line is dark gray.
    if (s_save_failed || note[0]) tr_text(fb, UI_MARGIN, TR_S(156), TR_S(28), line, EPD_DRAW_ALIGN_LEFT, false);
    else tr_text_dim(fb, UI_MARGIN, TR_S(156), TR_S(28), line, EPD_DRAW_ALIGN_LEFT);

    // 书都在 TF 卡上，筛选改成按来源。Metro 文字选项：不是默认状态的（只看本地、管理中、搜索词）粗黑加下划线。
    // All books are on the card, so filter by source instead. Metro text options: the ones away from their default
    // (local only, managing, a search term) are bold black and underlined.
    const char* const chips[3] = {s_filter == 0 ? T("全部") : T("本地"),
                                  s_recent_sort ? T("按最近") : T("按书名"), s_view == BULK ? T("完成") : T("管理")};
    text_option_icon(fb, chip_rect(0), chips[0], s_filter != 0, TR_ICON_FILTER);
    text_option_icon(fb, chip_rect(1), chips[1], false, TR_ICON_SORT);
    text_option_icon(fb, chip_rect(2), chips[2], s_view == BULK, TR_ICON_CHECKBOX);
    if (s_query[0]) {
        char chip[96];
        snprintf(chip, sizeof(chip), "%s ×", s_query);
        tr_fit(chip, TR_S(28), chip_rect(3).width - TR_S(12));
        text_option(fb, chip_rect(3), chip, true);
    }
#ifdef TREADER_FANQIE
    else if (fanqie_chip_shown()) {
        char go[32];
        snprintf(go, sizeof(go), "%s ›", T("番茄"));
        text_option(fb, chip_rect(3), go, false);
    }
#endif

    if (card_shown()) {
        // 继续阅读（Metro）：没有底色的一段，上面一行小号粗体灰字“继续阅读”，下面小封面、书名和进度；按下时描直角框。
        // Continue reading (Metro): a section with no fill, a small bold gray "继续阅读" caption above the small cover,
        // title and progress; pressed, a square outline.
        // K 版：书和进度铺在一块浅灰底上，左边一条黑竖线。/ K style: the book and its progress sit on a light
        // gray area with a black bar down its left edge.
        const shelf_entry_t* e = &s_shelf[continue_index()];
        const EpdRect c = card_rect();
        char title[128], pct[16];
        shelf_display_title(e, title, sizeof(title));
        const bool done = e->has_progress && e->pct >= 100;
        const int right = c.x + c.width;
        tr_text(fb, c.x, c.y, TR_S(24), T("继续阅读"), EPD_DRAW_ALIGN_LEFT, true);
        tr_text(fb, right, c.y, TR_S(24), T("接着读 →"), EPD_DRAW_ALIGN_RIGHT, true);
        const int top = c.y + TR_S(38), tx = c.x + TR_S(92), tw = right - tx - TR_S(10);
        const EpdRect area = {c.x - TR_S(10), top - TR_S(6), c.width + TR_S(20), TR_S(108)};
        tr_surface(fb, area);
        if (s_pressed_control == CONTROL_CARD) square_outline(fb, area, UI_GRAY_BLACK);
        tr_fit(title, TR_S(32), tw);
        tr_book_mini_cover(fb, (EpdRect){c.x, top, TR_S(70), TR_S(96)}, e->path, title, done);
        tr_text_on(fb, tx, top + TR_S(4), TR_S(32), title, EPD_DRAW_ALIGN_LEFT, true, UI_GRAY_BLACK, TR_GRAY_SURFACE);
        snprintf(pct, sizeof(pct), "%u%%", e->has_progress ? e->pct : 0);
        tr_progress(fb, tx, top + TR_S(76), tw - TR_S(80), e->has_progress ? e->pct : 0);
        tr_text_on(fb, tx + tw, top + TR_S(62), TR_S(26), pct, EPD_DRAW_ALIGN_RIGHT, true, UI_GRAY_BLACK,
                   TR_GRAY_SURFACE);
    }
    if (s_count && !s_visible_count)
        tr_text_dim(fb, UI_MARGIN, row_rect(0, false).y + TR_S(20), TR_S(30), T("当前筛选没有图书"), EPD_DRAW_ALIGN_LEFT);
    for (int row = 0; row < BOOK_ROWS; ++row) {
        int i = ctx->leaf * BOOK_ROWS + row;
        if (i >= s_visible_count) break;
        const shelf_entry_t* e = &s_shelf[i];
        EpdRect r = row_rect(row, false);
        if (shelf_grid()) { draw_grid_cell(fb, e, r, row); continue; }
        // 按下的描边在行内（DU 只刷这一行）；管理时选中的描边放在行外一圈，不压右边的字。/ The pressed outline stays
        // inside the row (DU refreshes only the row); a selected book in manage mode gets it one ring outside, clear of
        // the right-aligned text.
        if (s_view == BULK && e->selected) square_outline(fb, ui_inset_rect(r, -TR_S(6)), UI_GRAY_BLACK);
        else if (s_pressed_control == row) square_outline(fb, r, UI_GRAY_BLACK);
        char title[128], mark[32] = "", meta[160];
        shelf_display_title(e, title, sizeof(title));
        bool done = e->has_progress && e->pct >= 100;
        tr_book_mini_cover(fb, (EpdRect){r.x + (s_view == BULK ? TR_S(8) : 0), r.y + TR_S(8), TR_S(70), TR_S(96)},
                           e->path, title, done);
        if (s_view == BULK) copy_text(mark, sizeof(mark), e->selected ? T("已选") : T("未选"));
        if (e->removed) copy_text(mark, sizeof(mark), T("已删·待清理"));
        int mark_w = !mark[0] ? 0 : ttf_text_width_px(TR_S(28), mark) + TR_S(16);
        const int tx = r.x + TR_S(96), tw = r.x + r.width - tx;
        tr_fit(title, TR_S(34), tw - mark_w);
        tr_text(fb, tx, r.y + TR_S(4), TR_S(34), title, EPD_DRAW_ALIGN_LEFT, true);
        if (mark[0]) tr_text_dim(fb, r.x + r.width, r.y + TR_S(8), TR_S(28), mark, EPD_DRAW_ALIGN_RIGHT);
        snprintf(meta, sizeof(meta), "%s%s", book_format_label(e->name), e->is_flash ? T(" · 内置") : "");
        tr_fit(meta, TR_S(26), tw);
        tr_text_dim(fb, tx, r.y + TR_S(52), TR_S(26), meta, EPD_DRAW_ALIGN_LEFT);
        if (e->has_progress && !done) {
            tr_progress(fb, tx, r.y + TR_S(98), tw - TR_S(90), e->pct);
            snprintf(meta, sizeof(meta), "%u%%", e->pct);
            tr_text_dim(fb, r.x + r.width, r.y + TR_S(86), TR_S(26), meta, EPD_DRAW_ALIGN_RIGHT);
        } else {
            tr_text_dim(fb, tx, r.y + TR_S(88), TR_S(26), done ? T("读完") : T("未读"), EPD_DRAW_ALIGN_LEFT);
        }
    }
    tr_pager(fb, SHELF_PAGER_Y, ctx->leaf, leaves());
    if (s_view == BULK) {
        const char* labels[] = {T("本页全选"), T("清除勾选"), T("重新扫描"), T("删除所选"), T("清进度")};
        for (int i = 0; i < 5; ++i) draw_control(fb, batch_rect(i), labels[i], 610 + i);
        draw_batch_confirmation(fb);
    } else {
        tr_tab_bar(fb, TR_TAB_LIBRARY);
    }
}
static void render(app_ctx_t* ctx, uint8_t* fb) {
    lock_draw();
    if (s_image_open) { draw_image(fb); unlock_draw(); return; }
    if (s_view == SEARCH) { draw_search(fb); unlock_draw(); return; }
    if (s_view == READING && s_text) {
        top_sample();
        draw_reader(fb, s_page);
        if (s_note_open) draw_note(fb);
        if (tr_dict_is_open()) draw_lookup(fb);
    } else if (s_view == TOC) {
        ui_clear_page(fb);
        tr_status_bar(fb);
        // Metro 页头：上面一行“‹ 书名 · 1 / 3”，下面大标题“目录”。/ Metro header: "‹ title · 1 / 3" above the large
        // "目录".
        char head[96], page_no[32];
        snprintf(page_no, sizeof(page_no), " · %d / %d", ctx->leaf + 1, leaves());
        reading_title(s_page, head, sizeof(head) - sizeof(page_no));
        fit_text(head, TR_S(26), ui_content_width() - TR_S(48) - ttf_text_width_px(TR_S(26), page_no));
        strncat(head, page_no, sizeof(head) - strlen(head) - 1);
        tr_header(fb, head, T("目录"));
        if (toc_jump_shown()) {
            const EpdRect jump = toc_jump_rect();
            if (s_pressed_control == CONTROL_TOC_JUMP) square_outline(fb, jump, UI_GRAY_BLACK);
            tr_text(fb, jump.x + jump.width - TR_S(12), jump.y + (jump.height - TR_S(30)) / 2 - TR_S(4), TR_S(30),
                    toc_jump_label(ctx->leaf), EPD_DRAW_ALIGN_RIGHT, true);
        }
        if (s_message[0]) tr_text(fb, UI_MARGIN, TOC_TOP + TR_S(10), TR_S(28), s_message, EPD_DRAW_ALIGN_LEFT, false);
        else {
            const int here = (int)toc_here(s_page);
            for (int row = 0; row < BOOK_TOC_ROWS; ++row) {
                int i = ctx->leaf * BOOK_TOC_ROWS + row;
                if (i >= (int)book_toc_count()) break;
                EpdRect r = row_rect(row, true);
                char name[128];
                if (book_toc_title(i, name, sizeof(name)) != ESP_OK) snprintf(name, sizeof(name), T("第 %d 节"), i + 1);
                // Metro 列表项，不画分隔线；在读的一章粗体，右边方形“在读”标记。/ Metro items without dividers; the
                // chapter being read is bold with a square "在读" badge on the right.
                const bool current = i == here;
                if (s_pressed_control == row) square_outline(fb, r, UI_GRAY_BLACK);
                int right = r.x + r.width - TR_S(12);
                if (current) {
                    const int bh = TR_S(24) + TR_S(14);
                    right -= tr_badge(fb, right, r.y + (r.height - bh) / 2, T("在读"), true, TR_S(24)) + TR_S(16);
                }
                tr_item(fb, r.y, r.height, name, NULL, right, current, false);
            }
        }
        // 底部一排：上一页、返回阅读（黑底）、下一页；没有上 / 下一页就空着。按下时黑白对调。
        // The bottom row: previous page, back to reading (black), next page; a missing page leaves its slot empty.
        // Pressed, black and white swap.
        if (ctx->leaf > 0) pill_fit(fb, nav_rect(0), T("上一页"), s_pressed_control == 100, TR_BUTTON_PX);
        pill_fit(fb, nav_rect(1), T("返回阅读"), s_pressed_control != 101, TR_BUTTON_PX);
        if (ctx->leaf + 1 < leaves()) pill_fit(fb, nav_rect(2), T("下一页"), s_pressed_control == 102, TR_BUTTON_PX);
    } else {
        draw_shelf(ctx, fb);
        if (s_view == MANAGE) draw_manage(fb);
        if (s_resume_path[0]) draw_resume(fb);
    }
    unlock_draw();
}
static bool present(app_ctx_t* ctx, app_redraw_t redraw) {
    if (redraw == APP_REDRAW_NONE || redraw == APP_REDRAW_DONE) return true;
    int64_t start = esp_timer_get_time();
    if (s_unscanned && s_view == SHELF) scan_late(ctx);
    if (redraw == APP_REDRAW_PAGE || redraw == APP_REDRAW_FULL) render(ctx, ctx->fb);
    bool prep = kick_prep();
    int64_t drawn = esp_timer_get_time();
    enum EpdDrawError err;
    if (redraw == APP_REDRAW_FULL || s_full) err = update_display_full(ctx->hl);
    else if (redraw == APP_REDRAW_AREA) {
        if (s_reader_split) display_hold_power(true);
        err = update_display_area_with(ctx->hl, s_wave ? s_wave : tr_board_waveform(), s_mode, s_area);
        display_hold_power(false);
        if (s_reader_split) {
            // 页码即时更新；百分比不变时轨道像素不变，DU不会擦掉整条轨道。
            // Page numbers stay current; unchanged percentages leave the track unchanged, so DU never wipes the whole track.
            err = (enum EpdDrawError)(err | update_display_area_with(ctx->hl, tr_board_follow_waveform(),
                                                                     MODE_DU, footer_rect()));
            ESP_LOGI(TAG, "reader regions body_h=%d footer=diff pct=%u", s_area.height, percent(s_page));
        }
    }
    else err = update_display_mode(ctx->hl, APP_PAGE_REFRESH_MODE);
    int64_t displayed = esp_timer_get_time();
    if (prep) xSemaphoreTake(s_prep_done, portMAX_DELAY);
    if (redraw == APP_REDRAW_AREA && s_mode == MODE_DU && !s_full) {
        s_du_area = s_du_count ? ui_rect_union(s_du_area, s_area) : s_area;
        ++s_du_count;
        s_du_ms = esp_timer_get_time() / 1000;
    } else s_du_count = 0;
    ESP_LOGI(TAG, "present draw=%lld display=%lld join=%lld ms", (drawn - start) / 1000,
             (displayed - drawn) / 1000, (esp_timer_get_time() - displayed) / 1000);
    guard_draw_result(ctx->hl, err);
    s_full = false;
    s_reader_split = false;
    s_mode = MODE_GL16;
    s_wave = tr_board_waveform();
    return true;
}
static app_redraw_t paint_reading(app_ctx_t* ctx, enum EpdDrawMode mode) {
    int64_t started = esp_timer_get_time();
    lock_draw();
    bool cached = !s_toolbar && !s_clear_confirm && s_next_fb && s_next_page == (int)s_page;
    top_sample();
    if (cached) {
        memcpy(ctx->fb, s_next_fb, fb_bytes());
        // 预画时的时间可能是几分钟前的，顶上那一条重画。/ The page may have been drawn minutes ago: redraw its top strip.
        if (!ttf_font_is_builtin()) epd_fill_rect((EpdRect){0, 0, UI_LOCK_WIDTH, TOP_H - TR_S(10)}, UI_GRAY_WHITE, ctx->fb);
        draw_top(ctx->fb);
    }
    else draw_reader(ctx->fb, s_page);
    unlock_draw();
    ESP_LOGI(TAG, "paint cached=%d ms=%lld", cached, (esp_timer_get_time() - started) / 1000);
    s_mode = mode;
    if (mode == MODE_GL16 && app_settings_fast_turn() && !s_toolbar && !s_clear_confirm) {
        // 快速档：正文和页脚一次刷完，用 8 灰阶 GL16。/ Fast: body and footer in one pass with the 8-gray GL16.
        s_area = (EpdRect){0, 0, UI_LOCK_WIDTH, UI_LOCK_HEIGHT};
        s_reader_split = false;
        // 板子没有 8 灰阶表就用日常的。/ Boards without an 8-gray table use the everyday one.
        s_wave = tr_board_gray8_waveform() ? tr_board_gray8_waveform() : tr_board_waveform();
    } else {
        s_area = reader_area();
        s_reader_split = true;
    }
    return APP_REDRAW_AREA;
}
static void loading_detail(app_ctx_t* ctx, const char* text, const char* detail) {
    lock_draw();
    EpdRect r = {UI_MARGIN, UI_BAR_TOP + TR_S(8), ui_bar_rect(0, 1).width, TR_S(80)};
    ui_clear_rect_fast(ctx->fb, r);
    ui_text(ctx->fb, r.x, r.y, UI_PX_CAPTION, text, EPD_DRAW_ALIGN_LEFT, false);
    if (detail) ui_text(ctx->fb, r.x, r.y + TR_S(36), UI_PX_CAPTION, detail, EPD_DRAW_ALIGN_LEFT, false);
    unlock_draw();
    guard_draw_result(ctx->hl, update_display_area_with(ctx->hl, tr_board_waveform(), MODE_DU, r));
}
// 打开大图：block_index 是图片块，SIZE_MAX - 1 表示正文里的图片对象 src（每次重新解码）。/ Open the image view:
// block_index is an image block, or SIZE_MAX - 1 for the in-text image object src (decoded each time).
static app_redraw_t open_image_src(app_ctx_t* ctx, size_t block_index, const char* src) {
    blk_t* block = block_index < s_block_count ? &s_blocks[block_index] : NULL;
    if (!src) return APP_REDRAW_NONE;
    if (s_image_block != block_index || !s_image_pixels || !block) {
        free_image();
        invalidate_prep();
        loading_detail(ctx, T("正在加载图片…"), T("加载后可返回原阅读位置"));
        lock_draw();
        free(s_next_fb); s_next_fb = NULL;
        esp_err_t err = book_chapter_load_image(s_chapter, src, &s_image_pixels, &s_image_width, &s_image_height);
        unlock_draw();
        ensure_prep();
        s_image_block = block_index;
        if (err != ESP_OK) {
            s_image_error = err == ESP_ERR_NO_MEM ? T("内存不足，请返回后重试") :
                            err == ESP_ERR_NOT_FOUND ? T("图片文件缺失") :
                            err == ESP_ERR_INVALID_SIZE ? T("图片超出大小限制或文件损坏") : T("图片损坏或格式暂不支持");
        }
        if (block && block->image_repeated && !block->image_title) {
            char title[160] = {0};
            (void)book_chapter_title(block->image_first_chapter, title, sizeof(title));
            snprintf(s_image_origin, sizeof(s_image_origin), T("已读最早：第 %u 节 · %s"), (unsigned)block->image_first_chapter + 1, title);
        }
    }
    s_image_open = true;
    s_zoom = false;
    s_size_settle_ms = 0;
    invalidate_prep();
    return APP_REDRAW_PAGE;
}
static app_redraw_t open_image(app_ctx_t* ctx, size_t block_index) {
    if (block_index >= s_block_count || !s_blocks[block_index].image_src) return APP_REDRAW_NONE;
    return open_image_src(ctx, block_index, s_blocks[block_index].image_src);
}
// 点了链接：有脚注文字就弹出来；没有片段但指向书里别的章节就直接跳过去；外部链接不管。
// A tapped link: show the footnote text when there is one; jump straight to another chapter of the book when the
// link has no fragment; external links do nothing.
static app_redraw_t open_link(app_ctx_t* ctx, const char* href) {
    size_t target = SIZE_MAX;
    esp_err_t err = book_chapter_link(s_chapter, href, s_note, sizeof(s_note), &target);
    if (err == ESP_OK) {
        s_note_chapter = target;
        s_note_open = true;
        invalidate_prep();
        return APP_REDRAW_PAGE;
    }
    if (err == ESP_ERR_NOT_FOUND && target != SIZE_MAX && target != s_chapter) {
        save_progress();
        if (!load_chapter(ctx, target, 0, false)) {
            if (s_view == READING) { s_view = s_text ? TOC : SHELF; ctx->leaf = s_text ? toc_leaf() : 0; }
            return APP_REDRAW_PAGE;
        }
        s_auto_ms = ctx->now_ms;
        invalidate_prep();
        save_progress();
        return APP_REDRAW_PAGE;
    }
    return APP_REDRAW_NONE;
}
// 弹窗里点“转到”：到目标章节，用注释的第一行在正文里找位置，找不到就停在章首。/ "Go" in the popup: open the
// target chapter and find the note's first line in the text, staying at the chapter start when it is not found.
static app_redraw_t follow_note(app_ctx_t* ctx) {
    s_note_open = false;
    const size_t target = s_note_chapter;
    if (target == SIZE_MAX) return APP_REDRAW_PAGE;
    char key[48];
    size_t n = 0;
    while (s_note[n] && s_note[n] != '\n' && n < sizeof(key) - 1) n++;
    while (n && ((unsigned char)s_note[n] & 0xc0) == 0x80) n--;
    memcpy(key, s_note, n);
    key[n] = 0;
    save_progress();
    if (target != s_chapter && !load_chapter(ctx, target, 0, false)) {
        if (s_view == READING) { s_view = s_text ? TOC : SHELF; ctx->leaf = s_text ? toc_leaf() : 0; }
        return APP_REDRAW_PAGE;
    }
    const char* at = n >= 3 && s_text ? strstr(s_text, key) : NULL;
    if (at) {
        const size_t off = (size_t)(at - s_text);
        lock_draw();
        invalidate_prep();
        bool ok = true;
        while (ok && !book_layout_complete() && book_layout_page_start_offset(book_layout_page_count()) <= off)
            ok = book_layout_extend(2);
        if (ok) s_page = book_layout_page_for_offset(off);
        unlock_draw();
    }
    s_auto_ms = ctx->now_ms;
    invalidate_prep();
    save_progress();
    return APP_REDRAW_PAGE;
}

// EPUB 里有超大章节、或者自带的目录没用时，第一次打开要先切开或认章节，这里每 5% 刷一次进度，顺便让出 CPU。
// An EPUB with an oversized chapter is split onto the TF card on first open, and one with a useless table of contents
// is scanned for chapters; show the progress every 5% and yield.
static int s_split_pct = -1;
static void split_progress(void* ctx, unsigned pct, bool toc) {
    static bool was_toc;
    vTaskDelay(1);
    if (toc != was_toc) s_split_pct = -1;
    was_toc = toc;
    if (s_split_pct >= 0 && (int)pct < s_split_pct + 5 && pct < 100) return;
    s_split_pct = (int)pct;
    char detail[96];
    snprintf(detail, sizeof(detail), T("只在第一次打开时整理，已完成 %u%%"), pct);
    loading_detail(ctx, toc ? T("正在识别目录…") : T("正在整理超长章节…"), detail);
}

static void scan_notice(void* ctx) { loading_detail(ctx, T("正在解析图书…"), T("大书需要更多时间，请稍候")); }

static const char* book_error_message(esp_err_t err) {
    if (err == ESP_ERR_NO_MEM) return T("解析失败：内存不足，请稍后重试");
    if (err == ESP_ERR_INVALID_SIZE) return T("超出上限：32768 项或资源过大");
    if (err == ESP_ERR_NOT_SUPPORTED) return T("文件格式、压缩或加密暂不支持");
    if (err == ESP_ERR_NOT_FOUND) return T("书籍或章节缺失，请检查文件和卡");
    return T("解析失败：文件异常，请重新传入");
}

/* ---- 文件与进度 / Files and progress ---- */
static void free_book(void) {
    pending_progress_t* pending = pending_find(s_path);
    if (pending && !pending->dirty) pending_discard(s_path);
    invalidate_prep();
    free_image();
    s_note_open = false;
    tr_dict_close();   // 弹框借着正文 / The popup borrows the text
    book_layout_free();
    free(s_text);
    html_blocks_free(s_blocks, s_block_count);
    s_blocks = NULL;
    s_block_count = 0;
    s_text = NULL;
    s_text_len = 0;
    book_close();
    s_path[0] = 0;
    publish_open_path("");
}
/* ---- 分页缓存 / Page cache ---- */
// 当前章的缓存钥匙，和这一章的分页是否已经在卡上。/ The current chapter's cache key and whether its pages are already
// on the card.
static uint64_t s_cache_key;
static size_t s_cache_chapter = SIZE_MAX;
static bool s_cache_done;

// 字体也决定分页：用字体路径做盐。/ The font decides pagination too: salt with its path.
static uint64_t cache_salt(void) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (const char* p = ttf_font_path(); p && *p; ++p) { h ^= (uint8_t)*p; h *= 0x100000001b3ull; }
    return h;
}
// 排版开了头以后（持绘制锁）：卡上有同一把钥匙的分页就直接用。/ Once layout has begun (draw lock held): use the
// card's pages under the same key.
static void cache_try(size_t chapter) {
    s_cache_key = book_layout_key(cache_salt());
    s_cache_chapter = chapter;
    s_cache_done = false;
    uint32_t* starts;
    size_t n;
    if (s_path[0] && page_cache_load(s_path, chapter, s_cache_key, &starts, &n)) {
        s_cache_done = book_layout_adopt(starts, n);
        free(starts);
        ESP_LOGI(TAG, "page cache chapter=%u hit=%d pages=%u", (unsigned)chapter, s_cache_done, (unsigned)n);
    }
}
// 排完了还没存就存一次（持绘制锁）。/ Store once when pagination completes (draw lock held).
static void cache_store(void) {
    if (s_cache_done || !s_cache_key || s_cache_chapter == SIZE_MAX || !s_path[0] || !book_layout_complete()) return;
    s_cache_done = true;
    const size_t n = book_layout_page_count();
    uint32_t* starts = n ? malloc(n * sizeof(*starts)) : NULL;
    if (starts && book_layout_copy_pages(starts, n) == n) page_cache_save(s_path, s_cache_chapter, s_cache_key, starts, n);
    free(starts);
}
// 整章重排（持绘制锁）：先看缓存，没有再从头排完并存下。/ Re-paginate a whole chapter (draw lock held): the cache
// first, otherwise lay it all out and store it.
static bool layout_all(int px) {
    // 失败后调用方会恢复旧排版，那份分页不能记在这把钥匙下。/ After a failure the caller restores the old layout,
    // whose pages must not be stored under this key.
    s_cache_chapter = SIZE_MAX;
    if (!book_layout_begin_blocks(s_text, s_text_len, s_blocks, s_block_count, body_rect(), px)) return false;
    cache_try(s_chapter);
    if (!book_layout_complete() && !book_layout_extend(SIZE_MAX)) { s_cache_chapter = SIZE_MAX; return false; }
    cache_store();
    return true;
}

// 从目录跳转时是哪一条：位置要等那一章读进来才知道。/ The contents entry being jumped to: its position is known only
// once the chapter is loaded.
static size_t s_goto_toc = SIZE_MAX;
// 这么大的章节、或者图比这多，才先显示“正在加载”：小章节几十毫秒就好，刷一次提示反而更久。
// Only chapters this large, or with more pictures than this, show the loading note first: a small one is ready within tens
// of milliseconds, less than refreshing the note takes.
#define LOADING_NOTE_BYTES (48u * 1024u)
#define LOADING_NOTE_IMAGES 2
static uint32_t chapter_bytes(size_t chapter) {
    const uint32_t start = book_chapter_byte_offset(chapter);
    const uint32_t end = chapter + 1 < book_chapter_count() ? book_chapter_byte_offset(chapter + 1) : book_total_bytes();
    return end > start ? end - start : 0;
}
static bool many_images(const html_text_t* text) {
    int n = 0;
    for (size_t i = 0; i < text->count; ++i) {
        n += text->blocks[i].image_src != NULL;
        for (uint32_t k = 0; k < text->blocks[i].run_count; ++k) n += (text->blocks[i].runs[k].flags & HTML_RUN_OBJECT) != 0;
        if (n > LOADING_NOTE_IMAGES) return true;
    }
    return false;
}
static bool load_chapter(app_ctx_t* ctx, size_t chapter, size_t offset, bool last_page) {
    const size_t goto_toc = s_goto_toc;
    s_goto_toc = SIZE_MAX;
    const bool noted = chapter_bytes(chapter) > LOADING_NOTE_BYTES;
    if (noted) loading_detail(ctx, T("正在加载和排版…"), T("长章节需要更多时间，请稍候"));
    html_text_t loaded = {0};
    PERF_T0(t_load);
    esp_err_t err = book_chapter_load_blocks(chapter, &loaded);
    if (err == ESP_OK && goto_toc != SIZE_MAX) offset = book_toc_offset(goto_toc);
    // 正文里的图（行内、浮动、单独一段）在排版前按顺序解好：一章最多 48 张、1.5 MB 像素，超了的画成框，点开再看。
    // Images in the text (inline, floated, on a paragraph of their own) decode in order before layout: at most 48 per
    // chapter and 1.5 MB of pixels; the rest draw as boxes that open on a tap.
    if (err == ESP_OK) {
        if (!noted && many_images(&loaded))
            loading_detail(ctx, T("正在加载和排版…"), T("长章节需要更多时间，请稍候"));
        const EpdRect body = body_rect();
        book_chapter_load_objects(chapter, &loaded, (unsigned)body.width, (unsigned)body.height, 1536u * 1024u, 48);
    }
    PERF_LOG("chapter %u load+parse: %ld ms, %u B text", (unsigned)chapter, PERF_US(t_load) / 1000, (unsigned)loaded.len);
    PERF_T0(t_layout);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "chapter load failed: %s", esp_err_to_name(err));
        copy_text(s_message, sizeof(s_message), book_error_message(err));
        return false;
    }
    lock_draw();
    invalidate_prep();
    bool ok = book_layout_begin_blocks(loaded.utf8, loaded.len, loaded.blocks, loaded.count, body_rect(), s_px);
    if (ok) cache_try(chapter);
    // 先完成续读页；其余页由 tick 分批排版，上一章末页仍须定位到末尾。
    // Finish the resume page first; ticks paginate the rest, while previous-chapter navigation needs its end.
    while (ok && !book_layout_complete() &&
           (last_page || book_layout_page_start_offset(book_layout_page_count()) <= offset))
        ok = book_layout_extend(2);
    PERF_LOG("chapter %u first layout: %ld ms, %u pages so far", (unsigned)chapter, PERF_US(t_layout) / 1000,
             (unsigned)book_layout_page_count());
    if (!ok) {
        s_cache_chapter = SIZE_MAX;
        html_text_free(&loaded);
        bool restored = s_text && book_layout_build_blocks(s_text, s_text_len, s_blocks, s_block_count, body_rect(), s_px);
        unlock_draw();
        if (!restored) {
            free_book();
            s_view = SHELF;
            ctx->leaf = 0;
        }
        copy_text(s_message, sizeof(s_message), T("排版失败：内存不足或章节过长"));
        return false;
    }
    free(s_text);
    html_blocks_free(s_blocks, s_block_count);
    free_image();
    s_text = loaded.utf8;
    s_text_len = loaded.len;
    s_blocks = loaded.blocks;
    s_block_count = loaded.count;
    s_chapter = chapter;
    s_page = last_page ? book_layout_page_count() - 1 : book_layout_page_for_offset(offset);
    s_turn_dir = last_page ? -1 : 1;
    if (book_chapter_title(chapter, s_title, sizeof(s_title)) != ESP_OK)
        snprintf(s_title, sizeof(s_title), T("第 %u 节"), (unsigned)chapter + 1);
    copy_text(s_font_path, sizeof(s_font_path), ttf_font_path());
    s_message[0] = 0;
    unlock_draw();
    return true;
}
static bool load_toc(app_ctx_t* ctx, size_t i) {
    s_goto_toc = i;
    return load_chapter(ctx, book_toc_chapter(i), 0, false);
}
static bool open_book(app_ctx_t* ctx, const char* path) {
    // 封面缩略图约 1 MB PSRAM，读书时让给排版。/ Thumbnails hold ~1 MB of PSRAM; give it to layout while reading.
    book_cover_release();
    if (!strncmp(path, "/sdcard/", 8)) {
        tr_sd_info_t sd = {0};
        tr_board_sd_get_info(&sd);
        if (!sd.present || !sd.mounted) {
            copy_text(s_message, sizeof(s_message), T("TF 卡不可用，请重新挂载后打开"));
            return false;
        }
    }
    // 自动续读也不能绕过同路径旧文件的清理重试。
    // Automatic resume must also finish cleanup of the old file at this path.
    if (delete_retry_find(path)) {
        copy_text(s_message, sizeof(s_message), T("文件已删除，进度清理失败，请重试"));
        return false;
    }
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0 || (uint64_t)st.st_size > UINT32_MAX) {
        copy_text(s_message, sizeof(s_message), T("无法读取文件，请检查存储卡"));
        return false;
    }
    if (strncmp(path, "/flash/", 7) == 0 && st.st_size > BOOK_STORE_FLASH_FILE_MAX) {
        copy_text(s_message, sizeof(s_message), T("内置存储单本限 1 MB"));
        return false;
    }
    if (!pending_reserve(path)) {
        copy_text(s_message, sizeof(s_message), T("内存不足，无法保留待保存进度"));
        return false;
    }
    save_progress();
    free_book();
    if (!pending_reserve(path)) {
        copy_text(s_message, sizeof(s_message), T("内存不足，无法打开图书"));
        return false;
    }
    // TXT 只在要从头扫时才提示，小书和有目录缓存的一下就开。/ For TXT the note shows only when a scan from the start is
    // needed; small books and those with a cached index open at once.
    const char* ext = strrchr(path, '.');
    if (ext && !strcasecmp(ext, ".txt")) book_txt_set_scan_notice(scan_notice, ctx);
    else scan_notice(ctx);
    s_split_pct = -1;
    book_epub_set_progress(split_progress, ctx);
    // 持绘制锁释放下一页缓存，降低解析峰值。/ Release the next-page buffer under the drawing lock to reduce parsing peaks.
    lock_draw(); free(s_next_fb); s_next_fb = NULL; unlock_draw();
    int64_t open_started = esp_timer_get_time();
    esp_err_t err = book_open(path);
    book_epub_set_progress(NULL, NULL);
    book_txt_set_scan_notice(NULL, NULL);
    int64_t source_ms = (esp_timer_get_time() - open_started) / 1000;
    ensure_prep();
    if (err != ESP_OK) {
        pending_progress_t* pending = pending_find(path);
        if (pending && !pending->dirty) pending_discard(path);
        copy_text(s_message, sizeof(s_message), book_error_message(err));
        ESP_LOGW(TAG, "open failed: %s", esp_err_to_name(err));
        return false;
    }
    copy_text(s_path, sizeof(s_path), path);
    publish_open_path(path);
    s_file_size = (uint32_t)st.st_size;
    book_progress_t p = {0};
    bool resume = pending_restore(path, s_file_size, &p) || book_progress_load(path, s_file_size, &p);
    s_px = resume ? p.px : app_settings_book_px();
    if (s_px < BOOK_PX_MIN || s_px > BOOK_PX_MAX) s_px = 48;
    size_t chapter = resume && p.chapter < book_chapter_count() ? p.chapter : 0;
    if (!load_chapter(ctx, chapter, resume && p.chapter == chapter ? p.byte_off : 0, false)) {
        free_book();
        return false;
    }
    s_view = READING;
    s_toolbar = s_clear_confirm = s_batch_confirm = false;
    s_turns = s_unsaved = 0;
    s_size_settle_ms = 0;
    pending_mark_latest(s_path);
    save_progress();
    recent_reads_touch(s_path, false);
    ESP_LOGI(TAG, "opened kind=%d chapters=%u pages=%u px=%d source=%lld chapter=%lld ms", book_kind(), (unsigned)book_chapter_count(), (unsigned)book_layout_page_count(), s_px,
             (long long)source_ms, (long long)((esp_timer_get_time() - open_started) / 1000 - source_ms));
    return true;
}
static app_redraw_t resume_choice(app_ctx_t* ctx, bool confirmed) {
    if (!s_resume_path[0]) return APP_REDRAW_NONE;
    char path[BOOK_STORE_PATH_MAX];
    copy_text(path, sizeof(path), s_resume_path);
    s_resume_path[0] = 0;
    if (confirmed) open_book(ctx, path);
    return APP_REDRAW_PAGE;
}
/* ---- 书架数据 / Shelf data ---- */
static bool shelf_matches(const shelf_entry_t* item) {
    // 来源：0 全部、1 本地；书库里的书都是本地的，两档一样。/ Source: 0 all, 1 local; every book is local, so both match.
    return item->search_match;
}
static int compare_books(const void* a, const void* b) {
    const shelf_entry_t* x = a;
    const shelf_entry_t* y = b;
    if (shelf_matches(x) != shelf_matches(y)) return shelf_matches(x) ? -1 : 1;
    if (s_recent_sort && x->recent != y->recent) return x->recent > y->recent ? -1 : 1;
    int name = strcasecmp(x->name, y->name);
    return name ? name : strcmp(x->path, y->path);
}
static void sort_shelf(app_ctx_t* ctx) {
    if (s_count > 1) qsort(s_shelf, s_count, sizeof(*s_shelf), compare_books);
    s_visible_count = 0;
    while (s_visible_count < s_count && shelf_matches(&s_shelf[s_visible_count])) ++s_visible_count;
    ctx->leaf = 0;
}
static bool shelf_reserve(void) {
    if ((size_t)s_count < s_shelf_capacity) return true;
    if (s_count == INT_MAX) return false;
    size_t cap = s_shelf_capacity ? s_shelf_capacity * 2 : 32;
    if (cap > INT_MAX || cap > SIZE_MAX / sizeof(*s_shelf)) return false;
    shelf_entry_t* entries = heap_caps_realloc(s_shelf, cap * sizeof(*entries), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!entries) return false;
    s_shelf = entries;
    s_shelf_capacity = cap;
    return true;
}

// 在删除文件前预留记录，避免删除成功后才遇到内存不足。
// Reserve before unlink so allocation failure never loses a completed deletion's retry.
static delete_retry_t* delete_retry_reserve(const shelf_entry_t* entry) {
    delete_retry_t* existing = delete_retry_find(entry->path);
    if (existing) return existing;
    delete_retry_t* p = heap_caps_malloc(sizeof(*p), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) p = malloc(sizeof(*p));
    if (!p) return NULL;
    p->entry = *entry;
    p->next = s_delete_retries;
    s_delete_retries = p;
    return p;
}
static void delete_retry_discard(const char* path) {
    delete_retry_t** p = &s_delete_retries;
    while (*p) {
        if (!strcmp((*p)->entry.path, path)) {
            delete_retry_t* old = *p;
            *p = old->next;
            free(old);
            return;
        }
        p = &(*p)->next;
    }
}
// 按进度记录重算“继续阅读”卡片指向的书；清进度后也要重算，卡片不能停在已清的书上。
// Recompute the continue-card book from saved progress; clearing progress must also redo it so the card never points at a cleared book.
static void refresh_continue(void) {
    book_progress_recent_t last;
    s_continue[0] = 0;
    if (book_progress_recent(&last, 1) == 1) copy_text(s_continue, sizeof(s_continue), last.path);
}
// 列一个书目录：TF 卡用 FatFs 的 f_readdir 一次拿到名字、大小和是否文件夹，不再逐本 stat（FAT 上每次 stat 都从目录
// 开头找，书一多总耗时按平方涨）；内置存储或拿不到盘号时退回 readdir + stat。
// Lists a book folder: on the TF card FatFs f_readdir yields name, size and the folder flag in one pass instead of a
// stat per book (each FAT stat searches from the folder start, so the total grows with the square of the count); the
// internal storage, or no drive number, falls back to readdir + stat.
typedef struct {
    bool fat;
    FF_DIR fdir;
    FILINFO info;
    DIR* dir;
    bool stat_failed;   // 退回路径里有文件 stat 失败（跳过它接着列）/ A stat failed on the fallback path (skipped)
    const char* root;
    char path[300];
} lister_t;

static bool lister_open(lister_t* ls, const book_store_root_t* root) {
    memset(ls, 0, sizeof(*ls));
    ls->root = root->path;
    const int drive = root->is_flash ? -1 : tr_board_sd_fat_drive();
    const char* sub = strncmp(root->path, "/sdcard", 7) == 0 ? root->path + 7 : NULL;
    if (drive >= 0 && sub) {
        char fp[64];
        snprintf(fp, sizeof(fp), "%d:%s", drive, sub[0] ? sub : "/");
        if (f_opendir(&ls->fdir, fp) == FR_OK) { ls->fat = true; return true; }
    }
    ls->dir = opendir(root->path);
    return ls->dir != NULL;
}

// 1 一个文件，0 读完，-1 读错。/ 1 for a file, 0 at the end, -1 on a read error.
static int lister_next(lister_t* ls, const char** name, uint64_t* size) {
    for (;;) {
        if (ls->fat) {
            if (f_readdir(&ls->fdir, &ls->info) != FR_OK) return -1;
            if (!ls->info.fname[0]) return 0;
            if (ls->info.fattrib & (AM_DIR | AM_HID | AM_SYS)) continue;
            *name = ls->info.fname;
            *size = ls->info.fsize;
            return 1;
        }
        errno = 0;
        struct dirent* ent = readdir(ls->dir);
        if (!ent) return errno ? -1 : 0;
        int len = snprintf(ls->path, sizeof(ls->path), "%s/%s", ls->root, ent->d_name);
        if (len < 0 || (size_t)len >= sizeof(ls->path)) { *name = ent->d_name; *size = UINT64_MAX; return 1; }
        struct stat st;
        if (stat(ls->path, &st) != 0) { ls->stat_failed = true; continue; }
        if (!S_ISREG(st.st_mode) || st.st_size < 0) continue;
        *name = ent->d_name;
        *size = (uint64_t)st.st_size;
        return 1;
    }
}

static void lister_close(lister_t* ls) {
    if (ls->fat) f_closedir(&ls->fdir);
    else if (ls->dir) closedir(ls->dir);
}

static void scan_shelf(app_ctx_t* ctx) {
    s_unscanned = false;
    refresh_continue();
    s_count = 0;
    s_visible_count = 0;
    s_message[0] = 0;
    s_shelf_warning[0] = 0;
    book_store_root_t roots[2];
    int n = 0;
    esp_err_t root_err = book_store_roots(roots, &n);
    // 没插卡不算读取错误。/ A missing card is not a read error.
    bool truncated = false, skipped = false;
    bool unreadable = (root_err != ESP_OK && root_err != ESP_ERR_NOT_FOUND) || book_store_roots_degraded();
    s_storage[0] = 0;
    for (int i = 0; i < n; ++i) {
        char capacity[64];
        snprintf(capacity, sizeof(capacity), "%s%s %.1f MB", i ? " · " : "", roots[i].is_flash ? T("内置余") : T("TF余"), book_store_free_bytes(&roots[i]) / 1048576.0);
        strncat(s_storage, capacity, sizeof(s_storage) - strlen(s_storage) - 1);
        lister_t ls;
        if (!lister_open(&ls, &roots[i])) { unreadable = true; continue; }
        const char* ent_name;
        uint64_t ent_size;
        for (;;) {
            const int got = lister_next(&ls, &ent_name, &ent_size);
            if (got < 0) unreadable = true;
            if (got <= 0) break;
            if (!book_format_is_book(ent_name)) continue;
            shelf_entry_t candidate = {0};
            shelf_entry_t* item = &candidate;
            int len = snprintf(item->path, sizeof(item->path), "%s/%s", roots[i].path, ent_name);
            if (len < 0 || (size_t)len >= sizeof(item->path) || strlen(ent_name) >= sizeof(item->name)) { skipped = true; continue; }
            if (ent_size > UINT32_MAX) { skipped = true; continue; }
            if (!shelf_reserve()) { truncated = true; break; }
            copy_text(item->name, sizeof(item->name), ent_name);
            item->search_match = read_pico_search_match(item->name, s_query);
            item->size = (uint32_t)ent_size;
            item->is_flash = roots[i].is_flash;
            book_progress_t p;
            item->has_progress = book_progress_load(item->path, item->size, &p);
            item->pct = item->has_progress ? p.pct : 0;
            item->recent = item->has_progress ? p.last_open_s : 0;
            s_shelf[s_count++] = candidate;
        }
        if (ls.stat_failed) unreadable = true;
        lister_close(&ls);
    }
    // 同路径重新出现也先完成旧清理，避免新阅读进度被后续重试擦掉。
    // Finish old cleanup even if the path reappears, before new reading can create progress.
    for (delete_retry_t* p = s_delete_retries; p; p = p->next) {
        int i = 0;
        while (i < s_count && strcmp(s_shelf[i].path, p->entry.path)) ++i;
        if (i == s_count) {
            if (!shelf_reserve()) { truncated = true; continue; }
            ++s_count;
        }
        s_shelf[i] = p->entry;
        s_shelf[i].selected = false;
        s_shelf[i].search_match = read_pico_search_match(p->entry.name, s_query);
    }
    sort_shelf(ctx);
    if (!n) copy_text(s_storage, sizeof(s_storage), root_err == ESP_ERR_NOT_FOUND ? T("没有 TF 卡") : T("存储不可用，请检查 TF 卡"));
    if (truncated) snprintf(s_shelf_warning, sizeof(s_shelf_warning), T("内存不足，仅列 %d 本；释放后重扫"), s_count);
    else if (unreadable) copy_text(s_shelf_warning, sizeof(s_shelf_warning), T("部分目录或文件不可读，请检查后重扫"));
    else if (skipped) copy_text(s_shelf_warning, sizeof(s_shelf_warning), T("部分文件过大或名称过长，未列入"));
    else if (s_pending_invalidated) copy_text(s_shelf_warning, sizeof(s_shelf_warning), T("图书已更新，旧待保存进度已作废"));
    if (!s_count && !unreadable && !truncated)
        copy_text(s_message, sizeof(s_message), n ? T("暂无图书，请传入 TXT、EPUB 或 MOBI") : T("书都放在 TF 卡上，请插入 TF 卡"));
    ESP_LOGI(TAG, "shelf books=%d roots=%d", s_count, n);
}

// 补扫书架；已有的提示（为什么没打开）留着。/ Scan the shelf late, keeping a message that says why a book did not open.
static void scan_late(app_ctx_t* ctx) {
    char message[sizeof(s_message)];
    copy_text(message, sizeof(message), s_message);
    scan_shelf(ctx);
    if (message[0]) copy_text(s_message, sizeof(s_message), message);
}

static void refresh_capacity(void) {
    book_store_root_t roots[2];
    int count = 0;
    s_storage[0] = 0;
    book_store_roots(roots, &count);
    for (int i = 0; i < count; ++i) {
        char line[64];
        snprintf(line, sizeof(line), "%s%s %.1f MB", i ? " · " : "", roots[i].is_flash ? T("内置余") : T("TF余"), book_store_free_bytes(&roots[i]) / 1048576.0);
        strncat(s_storage, line, sizeof(s_storage) - strlen(s_storage) - 1);
    }
}
static void manage_apply(app_ctx_t* ctx) {
    if (!strcmp(s_path, s_managed.path)) free_book();
    esp_err_t err;
    if (s_delete_confirm && !s_file_removed) {
        delete_retry_t* retry = delete_retry_reserve(&s_managed);
        if (!retry) {
            copy_text(s_manage_message, sizeof(s_manage_message), T("内存不足，无法保留删除重试记录"));
            s_clear_confirm = false;
            return;
        }
        bool removed = false;
        err = book_store_delete(s_managed.path, &removed);
        if (removed) {
            retry->entry.removed = true;
            s_file_removed = true;
            // 封面缓存跟着书一起删，TF 卡不越用越大。/ Delete the cover cache with the book so the card does not keep growing.
            book_cover_forget(s_managed.path);
            pending_discard(s_managed.path);
            book_store_notify_changed();
            s_store_revision = book_store_revision();
            for (int i = 0; i < s_count; ++i) if (!strcmp(s_shelf[i].path, s_managed.path)) s_shelf[i].removed = true;
            refresh_capacity();
        } else delete_retry_discard(s_managed.path);
    } else {
        pending_discard(s_managed.path);
        err = book_progress_forget(s_managed.path);
        page_cache_forget(s_managed.path);
        book_epub_forget(s_managed.path);
        txt_index_forget(s_managed.path);
    }
    s_clear_confirm = false;
    if (err != ESP_OK) {
        copy_text(s_manage_message, sizeof(s_manage_message), s_file_removed ?
                  T("文件已删除，进度清理失败，请重试") : s_delete_confirm ?
                  T("文件删除失败，请检查存储后重试") : T("进度清理失败，请重新尝试"));
        return;
    }
    delete_retry_discard(s_managed.path);
    s_view = SHELF;
    int write = 0, leaf = ctx->leaf;
    for (int i = 0; i < s_count; ++i) {
        if (!strcmp(s_shelf[i].path, s_managed.path)) {
            if (s_file_removed) continue;
            s_shelf[i].has_progress = false; s_shelf[i].pct = 0; s_shelf[i].recent = 0;
        }
        s_shelf[write++] = s_shelf[i];
    }
    s_count = write;
    refresh_continue();
    sort_shelf(ctx);
    ctx->leaf = leaf < leaves() ? leaf : leaves() - 1;
}

/* ---- 输入与生命周期 / Input and lifecycle ---- */
static void sensor_set(app_ctx_t* ctx, bool on) {
    memset(&s_shake, 0, sizeof(s_shake));
    if (!ctx->sensor_ready) return;
    // 传感器的配置、保存和还原都在板子里（小纸 Pico 见 boards/read-pico/components/board/board.c）。
    // Configuring, saving and restoring the sensor is the board's job (Read Pico: see
    // boards/read-pico/components/board/board.c).
    if (on) {
        s_sensor_on = tr_board_shake_start(BOOK_SHAKE_THS_MG, BOOK_SHAKE_DUR);
    } else {
        tr_board_shake_stop();
        s_sensor_on = false;
    }
}
// 工具条上的“上一章 / 下一章”：跳到那一章开头，收起工具条，保存进度。/ The toolbar's previous / next chapter: jump to
// that chapter's start, close the toolbar and save progress.
static app_redraw_t jump_chapter(app_ctx_t* ctx, int dir) {
    if (!s_text || !chapter_jump_ok(dir)) return APP_REDRAW_NONE;
    save_progress();
    if (!load_toc(ctx, jump_target(dir))) {
        if (s_view == READING) { s_view = s_text ? TOC : SHELF; ctx->leaf = s_text ? toc_leaf() : 0; }
        return APP_REDRAW_PAGE;
    }
    s_toolbar = false;
    s_typeset = false;
    s_auto_ms = ctx->now_ms;
    invalidate_prep();
    save_progress();
    ESP_LOGI(TAG, "jump chapter=%u", (unsigned)s_chapter);
    return APP_REDRAW_PAGE;
}
static app_redraw_t turn_page(app_ctx_t* ctx, int dir) {
    if (!s_text || s_clear_confirm) return APP_REDRAW_NONE;
    if (dir > 0 && s_page + 1 >= book_layout_page_count() && !book_layout_complete()) {
        lock_draw();
        invalidate_prep();
        bool ok = book_layout_extend(2);
        if (ok) cache_store();
        unlock_draw();
        if (!ok) {
            free_book(); s_view = SHELF; ctx->leaf = 0;
            copy_text(s_message, sizeof(s_message), T("排版失败：内存不足或章节过长"));
            return APP_REDRAW_PAGE;
        }
    }
    bool changed = true;
    if (dir > 0 && s_page + 1 < book_layout_page_count()) ++s_page;
    else if (dir < 0 && s_page) --s_page;
    else if (dir > 0 && s_chapter + 1 < book_chapter_count()) { save_progress(); changed = load_chapter(ctx, s_chapter + 1, 0, false); }
    else if (dir < 0 && s_chapter) { save_progress(); changed = load_chapter(ctx, s_chapter - 1, 0, true); }
    else return APP_REDRAW_NONE;
    s_turn_dir = dir;
    if (!changed) { s_view = s_text ? TOC : SHELF; ctx->leaf = s_text ? toc_leaf() : 0; return APP_REDRAW_PAGE; }
    s_toolbar = false;
    s_last_turn_ms = ctx->now_ms;
    s_auto_ms = ctx->now_ms;   // 不管怎么翻的，自动翻页都从这页重新计时 / Any turn restarts the auto countdown
#if APP_GC16_EVERY > 0
    s_full = (++s_turns % APP_GC16_EVERY) == 0;
#else
    s_full = false;
#endif
    if (s_unsaved < 8) ++s_unsaved;
    if (s_unsaved >= 8 && !s_save_failed) save_progress();
    ESP_LOGI(TAG, "turn chapter=%u page=%u/%u pct=%u", (unsigned)s_chapter, (unsigned)s_page + 1, (unsigned)book_layout_page_count(), percent(s_page));
    stats_note(ctx);
    return paint_reading(ctx, MODE_GL16);
}
static app_redraw_t resize_text(app_ctx_t* ctx, int dir) {
    int next = s_px + dir * BOOK_PX_STEP;
    if (next < BOOK_PX_MIN || next > BOOK_PX_MAX) return APP_REDRAW_NONE;
    size_t off = book_layout_page_start_offset(s_page);
    save_progress();
    lock_draw();
    invalidate_prep();
    int old = s_px;
    if (!layout_all(next)) {
        bool restored = book_layout_build_blocks(s_text, s_text_len, s_blocks, s_block_count, body_rect(), old);
        unlock_draw();
        if (!restored) {
            free_book();
            s_view = SHELF;
            copy_text(s_message, sizeof(s_message), T("排版失败，请重新扫描并打开图书"));
            return APP_REDRAW_PAGE;
        }
        return APP_REDRAW_NONE;
    }
    s_px = next;
    s_page = book_layout_page_for_offset(off);
    unlock_draw();
    app_settings_set_book_px(s_px);
    save_progress();
    s_size_settle_ms = ctx->now_ms + BOOK_SIZE_SETTLE_MS;
    return paint_reading(ctx, MODE_DU);
}
// 换排版样式：按当前位置重排；失败就退回原样式。/ Change the style: re-paginate at the current position, or roll back.
static app_redraw_t restyle(app_ctx_t* ctx, int row, int opt) {
    app_book_style_t next = s_style;
    if (row == 0) next.line = (uint8_t)((opt + 3) & 3);
    else if (row == 1) next.para = (uint8_t)opt;
    else if (row == 2) next.margin = (uint8_t)opt;
    else if (row == 3) next.indent = opt != 0;
    else if (row == 4) next.underline = opt != 0;
    else if (row == 5) next.keep_blank = opt != 0;
    else if (row == TS_HYPHEN) next.no_hyphen = opt == 0;
    else if (row == TS_PRESET) next = with_preset(next, opt);
    else if (row == TS_TITLE) next.title = (uint8_t)opt;
    else next.drop_cap = opt != 0;
    if (same_style(&next, &s_style)) return APP_REDRAW_NONE;
    size_t off = book_layout_page_start_offset(s_page);
    save_progress();
    lock_draw();
    invalidate_prep();
    const app_book_style_t old = s_style;
    s_style = next;
    apply_style();
    if (!layout_all(s_px)) {
        s_style = old;
        apply_style();
        bool restored = book_layout_build_blocks(s_text, s_text_len, s_blocks, s_block_count, body_rect(), s_px);
        unlock_draw();
        if (!restored) {
            free_book();
            s_view = SHELF;
            copy_text(s_message, sizeof(s_message), T("排版失败，请重新扫描并打开图书"));
        }
        return APP_REDRAW_PAGE;
    }
    s_page = book_layout_page_for_offset(off);
    unlock_draw();
    app_settings_set_book_style(&s_style);
    save_progress();
    (void)ctx;
    return APP_REDRAW_PAGE;
}
// Treader：字体页不在菜单里了，直接引用。/ Treader: the font page left the menu, so reference it directly.
extern const app_desc_t app_font_pick;
void app_font_pick_return_to(const char* book);
static void goto_font(app_ctx_t* ctx) {
    save_progress();
    // 从字体页返回时再打开这本书。/ Coming back from the font page opens this book again.
    app_font_pick_return_to(s_path);
    ctx->request_app = &app_font_pick;
}
static app_redraw_t manage_action(app_ctx_t* ctx, uint16_t x, uint16_t y) {
    int count = s_clear_confirm || s_file_removed ? 2 : 3;
    for (int i = 0; i < count; ++i) if (ui_rect_hit(manage_rect(i, count), x, y)) {
        if (s_clear_confirm) { if (!i) s_clear_confirm = false; else manage_apply(ctx); }
        else if (!i) s_view = SHELF;
        else if (s_file_removed) manage_apply(ctx);
        else { s_clear_confirm = true; s_delete_confirm = i == 2; s_manage_message[0] = 0; }
        break;
    }
    return APP_REDRAW_PAGE;
}
// 成功项退出选择，已删文件的失败项仅重试元数据。/ Deselect successes; removed-file failures retry metadata only.
static void batch_apply(app_ctx_t* ctx) {
    unsigned done = 0, failed = 0;
    int write = 0;
    for (int i = 0; i < s_count; ++i) {
        shelf_entry_t item = s_shelf[i];
        bool discard = false;
        if (item.selected) {
            if (!strcmp(s_path, item.path)) free_book();
            esp_err_t err;
            if (s_batch_delete && !item.removed) {
                delete_retry_t* retry = delete_retry_reserve(&item);
                if (!retry) { ++failed; s_shelf[write++] = item; continue; }
                bool removed = false;
                err = book_store_delete(item.path, &removed);
                if (removed) {
                    retry->entry.removed = true;
                    item.removed = true; pending_discard(item.path);
                    book_cover_forget(item.path);
                    book_store_notify_changed(); s_store_revision = book_store_revision();
                } else delete_retry_discard(item.path);
            } else { pending_discard(item.path); err = book_progress_forget(item.path); page_cache_forget(item.path); book_epub_forget(item.path); txt_index_forget(item.path); }
            if (err == ESP_OK) {
                delete_retry_discard(item.path);
                ++done; item.selected = false; item.has_progress = false; item.pct = 0; item.recent = 0;
                discard = item.removed;
            } else ++failed;
        }
        if (!discard) s_shelf[write++] = item;
    }
    s_count = write;
    refresh_capacity();
    if (done) refresh_continue();
    int leaf = ctx->leaf;
    sort_shelf(ctx);
    ctx->leaf = leaf < leaves() ? leaf : leaves() - 1;
    s_batch_confirm = false;
    snprintf(s_batch_message, sizeof(s_batch_message), T("成功 %u 本，失败 %u 本%s"), done, failed, failed ? T("；所选可重试") : "");
}
static app_redraw_t batch_action(app_ctx_t* ctx, uint16_t x, uint16_t y) {
    if (s_batch_confirm) {
        if (ui_rect_hit(band_button(ASK_BTN_Y, 0, 2), x, y)) s_batch_confirm = false;
        else if (ui_rect_hit(band_button(ASK_BTN_Y, 1, 2), x, y)) batch_apply(ctx);
        return APP_REDRAW_PAGE;
    }
    for (int i = 0; i < 5; ++i) if (ui_rect_hit(batch_rect(i), x, y)) {
        if (!i) select_page(ctx->leaf);
        else if (i == 1) clear_selection();
        else if (i == 2) { clear_selection(); s_batch_message[0] = 0; scan_shelf(ctx); }
        else if (selected_count()) { s_batch_delete = i == 3; s_batch_confirm = true; }
        return APP_REDRAW_PAGE;
    }
    return APP_REDRAW_NONE;
}
static app_redraw_t action_at(app_ctx_t* ctx, uint16_t x, uint16_t y) {
    if (s_resume_path[0]) {
        for (int i = 0; i < 2; ++i) if (ui_rect_hit(band_button(ASK_BTN_Y, i, 2), x, y)) {
            return resume_choice(ctx, i != 0);
        }
        return APP_REDRAW_NONE;
    }
    if (s_view == MANAGE) return manage_action(ctx, x, y);
    if (s_view == SEARCH) {
        // 点页头“‹ 书库”那一行返回。/ Tapping the "‹ 书库" header line goes back.
        if (y < SEARCH_FIELD.y && x < UI_LOCK_WIDTH / 2) { search_finish(ctx, false); return APP_REDRAW_PAGE; }
        tr_kbd_result_t res = tr_kbd_touch(&s_search_kbd, x, y);
        if (res == TR_KBD_SUBMIT) { search_finish(ctx, true); return APP_REDRAW_PAGE; }
        if (res != TR_KBD_CHANGED) return APP_REDRAW_NONE;
        render(ctx, ctx->fb);
        s_area = (EpdRect){0, TR_S(70), UI_LOCK_WIDTH, UI_LOCK_HEIGHT - TR_S(70)};
        s_mode = MODE_DU;
        return APP_REDRAW_AREA;
    }
    if (s_view == BULK) { app_redraw_t result = batch_action(ctx, x, y); if (result != APP_REDRAW_NONE) return result; }
    if (s_view == READING) {
        if (s_image_open) return close_image();
        // 字体提示只在工具条收起时可点；工具条开着时顶栏（‹ 书库、书名）盖住了它。
        // The font hint is tappable only with the toolbar closed; an open toolbar's top bar ("‹ 书库", title) covers it.
        if (!s_toolbar && ttf_font_is_builtin() && y < TR_S(140)) { goto_font(ctx); return APP_REDRAW_NONE; }
        if (s_toolbar && s_typeset) {
            if (y >= TYPESET_Y) {
                if (ui_rect_hit(typeset_done_rect(), x, y)) { s_typeset = false; return APP_REDRAW_PAGE; }
                for (int i = 0; i < 2; ++i)
                    if (ui_rect_hit(typeset_tab_rect(i), x, y)) {
                        if (s_typeset_more == (i == 1)) return APP_REDRAW_NONE;
                        s_typeset_more = i == 1;
                        return APP_REDRAW_PAGE;
                    }
                for (int i = 0; i < TYPESET_ROWS; ++i) {
                    const int row = typeset_at(i);
                    for (int opt = 0; row >= 0 && opt < typeset_choices(row); ++opt)
                        if (ui_rect_hit(typeset_rect(row, opt), x, y)) {
                            if (row == TS_FONT) { goto_font(ctx); return APP_REDRAW_NONE; }
                            return restyle(ctx, row, opt);
                        }
                }
                return APP_REDRAW_NONE;
            }
            // 点正文区：收起面板和工具条，看效果。/ Tapping the page closes the panel and toolbar to show the result.
            if (y > TR_S(110)) { s_typeset = false; s_toolbar = false; invalidate_prep(); return APP_REDRAW_PAGE; }
        }
        if (s_toolbar) {
            for (int i = 0; i < BOOK_TOOL_COUNT; ++i) if (ui_rect_hit(tool_rect(i), x, y)) {
                invalidate_prep();
                if (i == 0) { save_progress(); s_view = TOC; ctx->leaf = toc_leaf(); }
                else if (i == 1 || i == 2) return resize_text(ctx, i == 1 ? -1 : 1);
                // 菜单回阅读首页（有底栏，能去任何功能），和中键一样；不是切到下一个功能。/ Menu goes to the reading home (its
                // tab bar reaches every feature), like the home key; it does not step to the next feature.
                else if (i == 3) {
                    save_progress();
                    s_toolbar = false;
                    ctx->request_app = tr_nav_tab_app(TR_TAB_HOME);
                    return APP_REDRAW_NONE;
                }
                else if (i == 4) { s_typeset = true; s_typeset_more = false; return APP_REDRAW_PAGE; }
                else if (i == 7 || i == 8) {
                    s_auto_level = auto_turn_step(s_auto_level, i == 7 ? -1 : 1);
                    app_settings_set_auto_turn(false, (uint8_t)s_auto_level);
                    return APP_REDRAW_PAGE;
                }
                else if (i == 9 || i == 10) return jump_chapter(ctx, i == 9 ? -1 : 1);
                else { save_progress(); free_book(); s_view = SHELF; scan_shelf(ctx); }
                return APP_REDRAW_PAGE;
            }
            EpdRect track = track_rect();
            if (ui_rect_hit(track, x, y)) {
                save_progress();
                uint32_t target = (uint64_t)(x - track.x) * book_total_bytes() / (track.width - 1);
                size_t ch = 0;
                while (ch + 1 < book_chapter_count() && book_chapter_byte_offset(ch + 1) <= target) ++ch;
                if (load_chapter(ctx, ch, 0, false)) {
                    uint32_t start = book_chapter_byte_offset(ch), end = chapter_end();
                    size_t off = end > start ? (uint64_t)(target - start) * s_text_len / (end - start) : 0;
                    // load_chapter 只排到第 0 页附近；持绘制锁续排到覆盖目标偏移，再定页，否则会落回章首并覆盖进度。
                    // load_chapter only lays out the first pages; extend under the draw lock until the target offset is
                    // covered, then pick the page, or the jump lands at the chapter start and overwrites the progress.
                    lock_draw();
                    invalidate_prep();
                    bool ok = true;
                    while (ok && !book_layout_complete() && book_layout_page_start_offset(book_layout_page_count()) <= off)
                        ok = book_layout_extend(2);
                    if (ok) s_page = book_layout_page_for_offset(off);
                    unlock_draw();
                    if (!ok) {
                        free_book(); s_view = SHELF; ctx->leaf = 0;
                        copy_text(s_message, sizeof(s_message), T("排版失败：内存不足或章节过长"));
                        return APP_REDRAW_PAGE;
                    }
                    save_progress();
                }
                return APP_REDRAW_PAGE;
            }
            // 点在工具条面板的空白处什么也不做，不要翻页。/ Taps on empty parts of the toolbar panel do nothing.
            if (y >= TOOL_PANEL_Y && y < UI_BAR_TOP) return APP_REDRAW_NONE;
        }
        if (!s_toolbar) {
            lock_draw();
            size_t block = book_layout_image_at(s_page, body_rect(), x, y, NULL);
            const html_obj_t* obj = block == SIZE_MAX ? book_layout_object_at(s_page, body_rect(), x, y, NULL) : NULL;
            unlock_draw();
            if (block != SIZE_MAX) return open_image(ctx, block);
            // 链接弹脚注；正文里的图打开大图。/ Links show footnotes; images in the text open the image view.
            if (obj && obj->src && obj->place == HTML_OBJ_LINK) {
                app_redraw_t result = open_link(ctx, obj->src);
                if (result != APP_REDRAW_NONE) return result;
            } else if (obj && obj->src && obj->pixels) {
                return open_image_src(ctx, SIZE_MAX - 1, obj->src);
            }
        }
        const int zone = tap_zone(x, y);
        if (zone) return turn_page(ctx, zone);
        s_toolbar = !s_toolbar;
            s_typeset = false;
        invalidate_prep();
        return APP_REDRAW_PAGE;
    }
    if (s_view == SHELF || s_view == BULK) {
        if (ui_rect_hit(chip_rect(0), x, y)) {
            s_filter = (s_filter + 1) % FILTER_STEPS; clear_selection(); s_batch_message[0] = 0;
            sort_shelf(ctx);
            return APP_REDRAW_PAGE;
        }
        if (ui_rect_hit(chip_rect(1), x, y)) {
            s_recent_sort = !s_recent_sort;
            sort_shelf(ctx);
            return APP_REDRAW_PAGE;
        }
        if (ui_rect_hit(chip_rect(2), x, y)) {
            s_message[0] = 0;
            s_view = s_view == BULK ? SHELF : BULK;
            s_batch_confirm = false;
            return APP_REDRAW_PAGE;
        }
        if (s_query[0] && ui_rect_hit(chip_rect(3), x, y)) {
            s_query[0] = 0;
            refresh_search_matches();
            clear_selection();
            sort_shelf(ctx);
            return APP_REDRAW_PAGE;
        }
#ifdef TREADER_FANQIE
        if (fanqie_chip_shown() && ui_rect_hit(chip_rect(3), x, y)) {
            app_fanqie_open_shelf();
            ctx->request_app = &app_fanqie;
            return APP_REDRAW_NONE;
        }
#endif
        if (ui_rect_hit(search_icon_rect(), x, y)) { search_begin(); return APP_REDRAW_PAGE; }
        if (ui_rect_hit(view_icon_rect(), x, y)) {
            // 换列表 / 网格，停在原来这页第一本所在的页。/ Switch list / grid and stay on the page holding the old
            // page's first book.
            const int first = ctx->leaf * BOOK_ROWS;
            app_settings_set_shelf_grid(!app_settings_shelf_grid());
            ctx->leaf = first / BOOK_ROWS;
            return APP_REDRAW_PAGE;
        }
        if (ui_rect_hit(opds_icon_rect(), x, y)) {
            ctx->request_app = &app_opds;
            return APP_REDRAW_NONE;
        }
        if (ui_rect_hit(import_icon_rect(), x, y)) {
            // 先到“设置 › 传书”选 Wi-Fi 还是 USB。/ Go to Settings > Transfer to pick Wi-Fi or USB.
            app_tr_settings_request_transfer();
            ctx->request_app = tr_nav_tab_app(TR_TAB_SETTINGS);
            return APP_REDRAW_NONE;
        }
        if (s_view == SHELF && s_save_failed && ui_rect_hit(save_retry_rect(), x, y)) {
            retry_progress();
            return APP_REDRAW_PAGE;
        }
        if (card_shown() && ui_rect_hit(card_rect(), x, y)) {
            open_book(ctx, s_shelf[continue_index()].path);
            return APP_REDRAW_PAGE;
        }
        if (s_view == SHELF && tr_nav_touch(ctx, x, y, TR_TAB_LIBRARY)) return APP_REDRAW_NONE;
    }
    if (s_view == TOC && toc_jump_shown() && ui_rect_hit(toc_jump_rect(), x, y)) {
        ctx->leaf = ctx->leaf + 1 < leaves() ? leaves() - 1 : 0;
        return APP_REDRAW_PAGE;
    }
    if (s_view == TOC && s_text && ui_rect_hit(toc_back_rect(), x, y)) {
        s_message[0] = 0;
        s_view = READING;
        s_toolbar = false;
        return APP_REDRAW_PAGE;
    }
    int nav = nav_hit(x, y);
    if (nav == 0 || nav == 2) {
        int next = ctx->leaf + (nav == 0 ? -1 : 1);
        if (next < 0 || next >= leaves()) return APP_REDRAW_NONE;
        ctx->leaf = next;
        return APP_REDRAW_PAGE;
    }
    if (nav == 1) {
        s_message[0] = 0;
        if (s_view == TOC && s_text) { s_view = READING; s_toolbar = false; }
        else { s_view = s_view == BULK ? SHELF : BULK; s_batch_confirm = false; }
        return APP_REDRAW_PAGE;
    }
    if (s_message[0] && !((s_view == SHELF || s_view == BULK) && s_visible_count)) return APP_REDRAW_NONE;
    int rows = s_view == TOC ? BOOK_TOC_ROWS : BOOK_ROWS;
    for (int row = 0; row < rows; ++row) if (ui_rect_hit(row_rect(row, s_view == TOC), x, y)) {
        int i = ctx->leaf * rows + row;
        if (s_view == BULK && i < s_visible_count) toggle_selection(i);
        else if (s_view == SHELF && i < s_visible_count) {
            if (s_shelf[i].removed) {
                s_managed = s_shelf[i]; s_view = MANAGE; s_file_removed = s_delete_confirm = true; s_clear_confirm = false;
                copy_text(s_manage_message, sizeof(s_manage_message), T("文件已删除，进度清理失败，请重试"));
            } else open_book(ctx, s_shelf[i].path);
        }
        else if (s_view == TOC && i < (int)book_toc_count()) {
            save_progress();
            if (load_toc(ctx, (size_t)i)) { s_view = READING; s_toolbar = false; save_progress(); }
        }
        return APP_REDRAW_PAGE;
    }
    return APP_REDRAW_NONE;
}
static void on_enter(app_ctx_t* ctx) {
    s_resume_path[0] = 0;
    ensure_prep();
    s_view = SHELF;
    ctx->leaf = 0;
    s_count = 0;
    s_px = app_settings_book_px();
    s_auto_level = app_settings_auto_turn(false);
    s_auto_ms = ctx->now_ms;
    s_auto_done = false;
    // 排版样式每次进书库读一次，排版前生效。/ Load the layout style on entry so it applies before any pagination.
    s_style = app_settings_book_style();
    if (app_settings_book_paper()) s_style = with_preset(s_style, 1);
    s_typeset = false;
    apply_style();
    s_scan_pending = true;
    s_unscanned = false;
    // 续读弹窗不再出现：书架顶部的“继续阅读”卡片代替它。/ No resume dialog: the continue card replaces it.
    s_resume_pending = false;
    // 传书页已停止并 join HTTP，安全注销且只丢弃对应路径的旧进度。
    // Transfer has stopped and joined HTTP; safely unregister only invalidated paths.
    pending_drop_invalidated();
    s_store_revision = book_store_revision();
    s_toolbar = s_clear_confirm = s_batch_confirm = false;
    s_pressed_control = -1;
    s_du_count = 0;
    s_full = false;
    s_size_settle_ms = 0;
    s_poll_ms = 0;
    book_cover_drop_pending();
    copy_text(s_storage, sizeof(s_storage), T("正在检测存储…"));
    copy_text(s_message, sizeof(s_message), T("正在扫描图书…"));
    tr_board_sd_start_probe();
    s_shake_enabled = app_settings_book_shake();
    if (s_shake_enabled) sensor_set(ctx, true);
    // 卡已经挂好就在进页时做完，只刷一次屏；没挂好的先显示“正在扫描”，由 on_tick 接着做。/ With the card already
    // mounted finish here and refresh once; otherwise show the scanning note and let on_tick go on.
    tr_sd_info_t info = {0};
    if (tr_board_sd_get_info(&info) != ESP_OK || !info.mounted) return;
    s_scan_pending = false;
    s_message[0] = 0;
    s_unscanned = true;   // present 画书架前会扫 / present scans before drawing the shelf
    if (s_open_request[0]) {
        char path[BOOK_STORE_PATH_MAX];
        copy_text(path, sizeof(path), s_open_request);
        s_open_request[0] = 0;
        (void)open_book(ctx, path);
    }
}
static void book_on_exit(app_ctx_t* ctx) {
    auto_turn_set_active(false);
    reading_stats_pause(ctx->now_ms, reading_stats_wall());
    s_resume_path[0] = 0;
    if (s_view == SEARCH) { tr_kbd_close(&s_search_kbd); s_view = SHELF; }
    s_pressed_control = -1;
    save_progress();
#ifdef TREADER_FANQIE
    fq_time_flush();
#endif
    sensor_set(ctx, false);
    // 拿着排版锁再释放书和删预排版任务：任务这时不可能画到一半（它不是在等通知就是在等这把锁）。
    // Free the book and delete the prep task while holding the draw lock: the task cannot be mid-draw then (it waits
    // either for a notification or for this lock).
    lock_draw();
    free_book();
    tr_dict_shutdown();
    if (s_prep_task) { vTaskDelete(s_prep_task); s_prep_task = NULL; }
    unlock_draw();
    free(s_shelf);
    s_shelf = NULL;
    s_shelf_capacity = 0;
    s_count = s_visible_count = 0;
    free(s_next_fb);
    s_next_fb = NULL;
    if (s_prep_done) { vSemaphoreDelete(s_prep_done); s_prep_done = NULL; }
    if (s_draw_lock) { vSemaphoreDelete(s_draw_lock); s_draw_lock = NULL; }
}
// 每次锁屏前（含浅睡）存一次进度；不画屏、不停传感器。没打开书时 save_progress 直接返回。
// Save progress before every lock, light sleep included; no drawing, no sensor shutdown. save_progress is a no-op with no book open.
static void book_on_lock(app_ctx_t* ctx) {
    reading_stats_pause(ctx->now_ms, reading_stats_wall());
    if (!s_text) return;
    lock_draw();
    save_progress();
#ifdef TREADER_FANQIE
    fq_time_flush();
#endif
    // 锁着时不占查词的内存和文件。/ Hold no lookup memory or files while locked.
    if (tr_dict_is_open()) { tr_dict_close(); invalidate_prep(); }
    unlock_draw();
}
// 先停止使用旧卡句柄与字体预渲染，主循环随后切换内置字体。
// Stop old-card handles and font preparation before the loop switches to the builtin font.
static void book_on_media_lost(app_ctx_t* ctx) {
    s_resume_path[0] = 0;
    reading_stats_drop();
    lock_draw();
    save_progress();
    free_book();
    tr_dict_shutdown();
    unlock_draw();
    s_view = SHELF;
    s_unscanned = false;
    s_count = s_visible_count = 0;
    ctx->leaf = 0;
    s_toolbar = s_clear_confirm = s_batch_confirm = false;
    s_pressed_control = -1;
    s_scan_pending = true;
    s_resume_pending = false;
    s_du_count = 0;
    s_size_settle_ms = 0;
    copy_text(s_storage, sizeof(s_storage), T("TF 卡已移除"));
    copy_text(s_message, sizeof(s_message), T("已停止阅读，正在检查内置图书"));
}
// 控件编号仅用于保持按下与抬起命中同一个目标。/ IDs pair a press with release on the same control.
static int control_at(app_ctx_t* ctx, uint16_t x, uint16_t y, EpdRect* rect) {
    if (s_resume_path[0]) {
        for (int i = 0; i < 2; ++i) {
            *rect = band_button(ASK_BTN_Y, i, 2);
            if (ui_rect_hit(*rect, x, y)) return 700 + i;
        }
        return -1;
    }
    if (s_view == SEARCH) {
        // 整个搜索页算一个控件：按下不画按压态，抬起交给键盘。/ The search page is one control: no press paint; release goes to the keyboard.
        *rect = (EpdRect){0, 0, UI_LOCK_WIDTH, UI_LOCK_HEIGHT};
        return 499;
    }
    if (s_view == BULK && s_batch_confirm) {
        for (int i = 0; i < 2; ++i) {
            *rect = band_button(ASK_BTN_Y, i, 2);
            if (ui_rect_hit(*rect, x, y)) return 600 + i;
        }
        return -1;
    }
    if (s_view == BULK) for (int i = 0; i < 5; ++i) { *rect = batch_rect(i); if (ui_rect_hit(*rect, x, y)) return 610 + i; }
    if (s_view == MANAGE) {
        int count = s_clear_confirm || s_file_removed ? 2 : 3;
        for (int i = 0; i < count; ++i) {
            *rect = manage_rect(i, count);
            if (ui_rect_hit(*rect, x, y)) return s_clear_confirm ? 300 + i : s_file_removed && i == 1 ? 403 : 400 + i;
        }
        return -1;
    }
    if (s_clear_confirm) {
        for (int i = 0; i < 2; ++i) {
            *rect = ui_row_rect(i, 2, TR_S(610), UI_BTN_H);
            if (ui_rect_hit(*rect, x, y)) return 300 + i;
        }
        return -1;
    }
    if (s_view == READING) {
        if (s_toolbar && s_typeset && y >= TYPESET_Y) {
            *rect = typeset_done_rect();
            if (ui_rect_hit(*rect, x, y)) return 860;
            for (int i = 0; i < 2; ++i) {
                *rect = typeset_tab_rect(i);
                if (ui_rect_hit(*rect, x, y)) return 861 + i;
            }
            for (int i = 0, row; i < TYPESET_ROWS; ++i)
                for (int opt = 0; (row = typeset_at(i)) >= 0 && opt < typeset_choices(row); ++opt) {
                    *rect = typeset_rect(row, opt);
                    if (ui_rect_hit(*rect, x, y)) return 800 + row * 4 + opt;
                }
            return -1;
        }
        if (s_toolbar && !s_typeset) for (int i = 0; i < BOOK_TOOL_COUNT; ++i) {
            if ((i == 9 || i == 10) && !chapter_jump_ok(i == 9 ? -1 : 1)) continue;
            *rect = tool_rect(i);
            if (ui_rect_hit(*rect, x, y)) return 200 + i;
        }
        if (!s_toolbar) {
            lock_draw();
            size_t block = book_layout_image_at(s_page, body_rect(), x, y, rect);
            unlock_draw();
            if (block != SIZE_MAX) return 1000 + (int)block;
        }
        return -1;
    }
    if (s_view == TOC) {
        *rect = toc_jump_rect();
        if (toc_jump_shown() && ui_rect_hit(*rect, x, y)) return CONTROL_TOC_JUMP;
        *rect = toc_back_rect();
        if (s_text && ui_rect_hit(*rect, x, y)) return CONTROL_TOC_BACK;
    }
    for (int i = 0; i < 3; ++i) {
        *rect = nav_rect(i);
        if (rect->width && ui_rect_hit(*rect, x, y)) return 100 + i;
    }
    if (s_view == SHELF || s_view == BULK) {
        for (int i = 0; i < 4; ++i) {
            if (i == 3 && !s_query[0] && !fanqie_chip_shown()) break;
            *rect = chip_rect(i);
            if (ui_rect_hit(*rect, x, y)) return 110 + i;
        }
        *rect = search_icon_rect();
        if (ui_rect_hit(*rect, x, y)) return 114;
        *rect = view_icon_rect();
        if (ui_rect_hit(*rect, x, y)) return 118;
        *rect = opds_icon_rect();
        if (ui_rect_hit(*rect, x, y)) return 119;
        *rect = import_icon_rect();
        if (ui_rect_hit(*rect, x, y)) return 115;
        *rect = save_retry_rect();
        if (s_view == SHELF && s_save_failed && ui_rect_hit(*rect, x, y)) return 116;
        *rect = card_rect();
        if (card_shown() && ui_rect_hit(*rect, x, y)) {
            // 点击判断用卡片本身；刷新区域放大 8 像素，包住画在外圈的按下描边。
            // Hit-test the card itself; widen the refresh area by 8 px to cover the pressed outline drawn outside it.
            *rect = ui_inset_rect(card_rect(), -TR_S(8));

            return CONTROL_CARD;
        }
        if (s_view == SHELF) {
            int tab = tr_tab_hit(x, y);
            if (tab >= 0) { *rect = tr_tab_area(); return 120 + tab; }
        }
    }
    if (s_message[0] && !((s_view == SHELF || s_view == BULK) && s_visible_count)) return -1;
    int rows = s_view == TOC ? BOOK_TOC_ROWS : BOOK_ROWS;
    int count = s_view == TOC ? (int)book_toc_count() : s_visible_count;
    for (int row = 0; row < rows && ctx->leaf * rows + row < count; ++row) {
        *rect = row_rect(row, s_view == TOC);
        if (ui_rect_hit(*rect, x, y)) {
            // 网格的按下描边画在格子外圈，刷新区域放大包住它。/ The grid's pressed outline sits outside the cell; widen
            // the refresh area to cover it.
            if (shelf_grid()) *rect = ui_inset_rect(*rect, -TR_S(8));
            return row;
        }
    }
    return -1;
}
static app_redraw_t paint_control(app_ctx_t* ctx, EpdRect rect) {
    render(ctx, ctx->fb);
    s_area = rect;
    // 按下用 DU；松开时工具条的方块键和书库的继续阅读要还原浅灰底，DU 会刷成白的，改用灰阶。/ Presses use DU; releases
    // restore the light gray of the toolbar keys and the shelf's continue card, which DU would leave white, so use grays.
    s_mode = s_pressed_control < 0 && (s_toolbar || s_view == SHELF) ? MODE_GL16 : MODE_DU;
    return APP_REDRAW_AREA;
}
// 看大图：点图在装进屏幕和放大两倍之间切换（放大时以点的地方为中心）；放大后滑动挪半屏；点图外面回到正文。
// The image view: tapping the image toggles between fitting the screen and 2x zoom (centered where tapped); swipes
// move half a screen while zoomed; tapping outside the image returns to the text.
static app_redraw_t image_gesture(const ui_gesture_event_t* ev) {
    if (!s_image_pixels || !s_image_width || !s_image_height || s_image_area.width <= 0 || s_image_area.height <= 0)
        return ev->type == UI_GESTURE_TAP ? close_image() : APP_REDRAW_NONE;
    const EpdRect a = s_image_area;
    if (ev->type == UI_GESTURE_TAP) {
        if (!ui_rect_hit(a, ev->x0, ev->y0)) return close_image();
        if (s_zoom) { s_zoom = false; return APP_REDRAW_PAGE; }
        s_zoom = true;
        s_zoom_cx = (int)((int64_t)(ev->x0 - a.x) * s_image_width / a.width);
        s_zoom_cy = (int)((int64_t)(ev->y0 - a.y) * s_image_height / a.height);
        return APP_REDRAW_PAGE;
    }
    if (!s_zoom) return APP_REDRAW_NONE;
    int dx = 0, dy = 0;
    if (ev->type == UI_GESTURE_SWIPE_L) dx = 1;
    else if (ev->type == UI_GESTURE_SWIPE_R) dx = -1;
    else if (ev->type == UI_GESTURE_SWIPE_U) dy = 1;
    else if (ev->type == UI_GESTURE_SWIPE_D) dy = -1;
    else return APP_REDRAW_NONE;
    // 放大两倍时窗口约是原图宽高的一半，滑一下挪四分之一图。/ At 2x the window is about half the image; a swipe
    // moves a quarter of it.
    s_zoom_cx += dx * s_image_width / 4;
    s_zoom_cy += dy * s_image_height / 4;
    if (s_zoom_cx < 0) s_zoom_cx = 0;
    if (s_zoom_cy < 0) s_zoom_cy = 0;
    if (s_zoom_cx > s_image_width) s_zoom_cx = s_image_width;
    if (s_zoom_cy > s_image_height) s_zoom_cy = s_image_height;
    return APP_REDRAW_PAGE;
}
// 开着字典时的长按：图片打开大图，字上查词，空白处照旧打开目录。/ A long press with the dictionary on: pictures open the image
// view, text is looked up, and blank areas open the contents as before.
static app_redraw_t long_press(app_ctx_t* ctx, int x, int y) {
    const EpdRect body = body_rect();
    lock_draw();
    const size_t block = book_layout_image_at(s_page, body, x, y, NULL);
    const html_obj_t* obj = block == SIZE_MAX ? book_layout_object_at(s_page, body, x, y, NULL) : NULL;
    size_t off = block == SIZE_MAX ? book_layout_text_at(s_page, body, x, y) : SIZE_MAX;
    unlock_draw();
    if (block != SIZE_MAX) return open_image(ctx, block);
    if (obj && obj->src && obj->pixels && obj->place != HTML_OBJ_LINK) return open_image_src(ctx, SIZE_MAX - 1, obj->src);
    if (off == SIZE_MAX || !tr_dict_open(s_text, s_text_len, off)) return open_toc(ctx);
    // 按着的那个字在下半页，弹框就放上面。/ With the pressed character in the lower half the popup goes to the top.
    EpdRect mark;
    lock_draw();
    if (book_layout_range_rects(s_page, body, off, off + 1, &mark, 1)) tr_dict_place(mark.y + mark.height / 2 > UI_LOCK_HEIGHT / 2);
    unlock_draw();
    invalidate_prep();
    return APP_REDRAW_PAGE;
}
static app_redraw_t lookup_gesture(app_ctx_t* ctx, const ui_gesture_event_t* ev) {
    if (ev->type == UI_GESTURE_SWIPE_L || ev->type == UI_GESTURE_SWIPE_R)
        return tr_dict_turn(ev->type == UI_GESTURE_SWIPE_L ? 1 : -1) ? APP_REDRAW_PAGE : APP_REDRAW_NONE;
    if (ev->type != UI_GESTURE_TAP) return APP_REDRAW_NONE;
    switch (tr_dict_touch(ev->x0, ev->y0)) {
    case TR_DICT_REDRAW: return APP_REDRAW_PAGE;
    case TR_DICT_CLOSE: return close_lookup();
    case TR_DICT_TOC: close_lookup(); return open_toc(ctx);
    case TR_DICT_SETTINGS:
        close_lookup();
        save_progress();
        ctx->request_app = &app_dict;
        return APP_REDRAW_NONE;
    default: return APP_REDRAW_NONE;
    }
}
static app_redraw_t gesture_event(app_ctx_t* ctx, const ui_gesture_event_t* ev) {
    // 碰屏幕就重新计时。/ Any touch restarts the auto-turn countdown.
    s_auto_ms = ctx->now_ms;
    s_auto_done = false;
    if (s_image_open) {
        s_pressed_control = -1;
        return image_gesture(ev);
    }
    if (s_note_open) {
        s_pressed_control = -1;
        if (ev->type != UI_GESTURE_TAP) return APP_REDRAW_NONE;
        if (s_note_chapter != SIZE_MAX && ui_rect_hit(s_note_go, ev->x0, ev->y0)) return follow_note(ctx);
        return close_note();
    }
    if (tr_dict_is_open()) {
        s_pressed_control = -1;
        return lookup_gesture(ctx, ev);
    }
    EpdRect start_rect = {0}, end_rect = {0};
    int start = control_at(ctx, ev->x0, ev->y0, &start_rect);
    int end = control_at(ctx, ev->x, ev->y, &end_rect);
    if (ev->type == UI_GESTURE_PRESS) {
        if (start >= 1000 || start == 499) { s_pressed_control = -1; return APP_REDRAW_NONE; }
        s_pressed_control = start;
        return start >= 0 ? paint_control(ctx, start_rect) : APP_REDRAW_NONE;
    }
    bool decorated = s_pressed_control >= 0;
    s_pressed_control = -1;
    if (ev->type == UI_GESTURE_LONG_PRESS && start == end) {
        if (s_view == SHELF && start >= 0 && start < BOOK_ROWS && !s_clear_confirm) {
            s_managed = s_shelf[ctx->leaf * BOOK_ROWS + start];
            s_view = MANAGE;
            s_clear_confirm = false;
            s_delete_confirm = s_file_removed = s_managed.removed;
            copy_text(s_manage_message, sizeof(s_manage_message), s_file_removed ? T("文件已删除，进度清理失败，请重试") : "");
            return APP_REDRAW_PAGE;
        }
        if (s_view == READING && !s_toolbar && !s_clear_confirm && ui_rect_hit(body_rect(), ev->x0, ev->y0)) {
            return app_settings_dict_on() ? long_press(ctx, ev->x0, ev->y0) : open_toc(ctx);
        }
    }
    if (ev->type == UI_GESTURE_TAP && !s_scan_pending) {
        if (start >= 0 && start == end) {
            app_redraw_t result = action_at(ctx, ev->x0, ev->y0);
            // 整页类控件（搜索页、标签、图标）没动作就什么也不刷。/ Page-wide controls with no action refresh nothing.
            if (result == APP_REDRAW_NONE && (start == 499 || (start >= 113 && start < 130))) return APP_REDRAW_NONE;
            return result != APP_REDRAW_NONE ? result : paint_control(ctx, start_rect);
        }
        if (start < 0 && end < 0 && s_view == READING && !s_clear_confirm)
            return action_at(ctx, ev->x0, ev->y0);
    }
    if (!s_clear_confirm && !s_scan_pending && !s_resume_path[0]) {
        if (s_view == READING && !s_toolbar && ui_rect_hit(body_rect(), ev->x0, ev->y0)) {
            if (ev->type == UI_GESTURE_SWIPE_L) return turn_page(ctx, 1);
            if (ev->type == UI_GESTURE_SWIPE_R) return turn_page(ctx, -1);
        } else if ((s_view == SHELF || s_view == TOC || (s_view == BULK && !s_batch_confirm)) &&
                   (ev->type == UI_GESTURE_SWIPE_U || ev->type == UI_GESTURE_SWIPE_D)) {
            int next = ctx->leaf + (ev->type == UI_GESTURE_SWIPE_U ? 1 : -1);
            if (next >= 0 && next < leaves()) { ctx->leaf = next; return APP_REDRAW_PAGE; }
        }
    }
    return decorated ? paint_control(ctx, start_rect) : APP_REDRAW_NONE;
}
static app_redraw_t on_key(app_ctx_t* ctx, int key) {
    s_auto_ms = ctx->now_ms;
    s_auto_done = false;
    s_pressed_control = -1;
    if (s_image_open && (key == UI_KEY_1 || key == UI_KEY_2 || key == UI_KEY_3)) return close_image();
    if (s_note_open && (key == UI_KEY_1 || key == UI_KEY_2 || key == UI_KEY_3)) return close_note();
    if (tr_dict_is_open()) {
        if (key == UI_KEY_3) return tr_dict_turn(1) ? APP_REDRAW_PAGE : APP_REDRAW_NONE;
        return key == UI_KEY_1 || key == UI_KEY_2 ? close_lookup() : APP_REDRAW_NONE;
    }
    if (s_resume_path[0]) {
        if (key == UI_KEY_1 || key == UI_KEY_3) {
            return resume_choice(ctx, key == UI_KEY_3);
        }
        if (key == UI_KEY_2) s_resume_path[0] = 0;
        return APP_REDRAW_PAGE;
    }
    if (s_scan_pending || s_clear_confirm) return APP_REDRAW_NONE;
    if (s_view == MANAGE) {
        if (key == UI_KEY_1) { s_view = SHELF; return APP_REDRAW_PAGE; }
        return APP_REDRAW_NONE;
    }
    if (s_view == SEARCH) { if (key == UI_KEY_1) { search_finish(ctx, false); return APP_REDRAW_PAGE; } return APP_REDRAW_NONE; }
    if (s_batch_confirm) { if (key == UI_KEY_1) { s_batch_confirm = false; return APP_REDRAW_PAGE; } return APP_REDRAW_NONE; }
    // 三键统一：左键只管返回，中键回阅读首页，右键阅读时翻下一页、目录里翻下一屏、书架上切到下一个功能。
    // The keys are uniform: left only goes back, the middle key goes to the reading home, and right turns to the next
    // page while reading, the next screen in the TOC, and the next feature on the shelf.
    if (key == UI_KEY_2) {
        if (s_view == READING || s_view == TOC) save_progress();
        s_toolbar = false;
        s_typeset = false;
        ctx->request_app = app_home_page();
        return APP_REDRAW_NONE;
    }
    if (key == UI_KEY_1) {
        if (s_view == READING) {
            if (s_typeset || s_toolbar) {
                s_typeset = false;
                s_toolbar = false;
                invalidate_prep();
                return APP_REDRAW_PAGE;
            }
            save_progress();
            free_book();
            s_view = SHELF;
            scan_shelf(ctx);
            return APP_REDRAW_PAGE;
        }
        if (s_view == TOC) {
            if (s_text) { s_view = READING; s_toolbar = false; }
            else { s_view = SHELF; ctx->leaf = 0; }
            return APP_REDRAW_PAGE;
        }
        if (s_view == BULK) { s_view = SHELF; return APP_REDRAW_PAGE; }
        return APP_REDRAW_NONE;
    }
    if (key != UI_KEY_3) return APP_REDRAW_NONE;
    if (s_view == READING) return turn_page(ctx, 1);
    if (s_view == SHELF) {
        ctx->request_menu = true;
        return APP_REDRAW_NONE;
    }
    if (ctx->leaf + 1 >= leaves()) return APP_REDRAW_NONE;
    ctx->leaf++;
    return APP_REDRAW_PAGE;
}
static app_redraw_t on_tick(app_ctx_t* ctx) {
    if (s_view != READING) reading_stats_pause(ctx->now_ms, reading_stats_wall());
    if (ctx->consumed) return APP_REDRAW_NONE;
    // 定时自动翻页：工具条、插图、确认框开着时暂停，翻到书尾就停，碰一下屏幕再继续。
    // Timed auto turn: paused by the toolbar, images and dialogs; stops at the end until the next touch.
    const bool auto_on = s_view == READING && s_text && !s_toolbar && !s_image_open && !popup_open() && !s_clear_confirm &&
                         s_auto_level > 0 && !s_auto_done;
    // 刚开始、或隔了很久才又跑到这里（锁屏、菜单）：从现在重新计时，不立刻翻。
    // Just started, or a long gap since the last tick (lock screen, menu): restart the countdown instead of turning.
    if (auto_on && (!s_auto_was_on || ctx->now_ms - s_auto_tick > 1500)) s_auto_ms = ctx->now_ms;
    s_auto_was_on = auto_on;
    s_auto_tick = ctx->now_ms;
    auto_turn_set_active(auto_on);
    if (auto_on && !(ctx->touch && ctx->touch->touched) && ctx->now_ms - s_auto_ms >= auto_turn_ms(s_auto_level)) {
        s_auto_ms = ctx->now_ms;
        const app_redraw_t r = turn_page(ctx, 1);
        if (r == APP_REDRAW_NONE) { s_auto_done = true; auto_turn_set_active(false); }
        return r;
    }
    // 新字典第一次用：弹框开着时一段一段建索引。/ A new dictionary's first use: index it in slices while the popup is up.
    if (tr_dict_tick()) return APP_REDRAW_PAGE;
    if (s_save_failed && ctx->now_ms - s_save_retry_ms >= 15000) {
        s_save_retry_ms = ctx->now_ms;
        bool failed = s_save_failed;
        retry_progress();
        if (failed != s_save_failed) { invalidate_prep(); return APP_REDRAW_PAGE; }
    }
    if (s_scan_pending && ctx->now_ms - s_poll_ms >= 500) {
        s_poll_ms = ctx->now_ms;
        tr_sd_info_t info = {0};
        if (tr_board_sd_get_info(&info) == ESP_ERR_NOT_FINISHED) return APP_REDRAW_NONE;
        s_scan_pending = false;
        scan_shelf(ctx);
        if (s_open_request[0]) {
            char path[BOOK_STORE_PATH_MAX];
            copy_text(path, sizeof(path), s_open_request);
            s_open_request[0] = 0;
            s_resume_pending = false;
            if (open_book(ctx, path)) return APP_REDRAW_FULL;
        }
        if (s_resume_pending) {
            s_resume_pending = false;
            char path[BOOK_STORE_PATH_MAX];
            if (book_progress_last_path(path, sizeof(path))) {
                for (int i = 0; i < s_count; ++i) if (!s_shelf[i].removed && !strcmp(s_shelf[i].path, path)) {
                    copy_text(s_resume_path, sizeof(s_resume_path), path);
                    copy_text(s_resume_name, sizeof(s_resume_name), s_shelf[i].name);
                    break;
                }
            }
        }
        return APP_REDRAW_PAGE;
    }
    if (s_du_count && (s_du_count >= UI_SETTLE_DU_MAX ||
        ctx->now_ms - s_du_ms >= UI_SETTLE_IDLE_MS)) {
        s_area = s_du_area;
        s_mode = MODE_GL16;
        ESP_LOGI(TAG, "settle du=%u", s_du_count);
        return APP_REDRAW_AREA;
    }
    if (s_text && strcmp(s_font_path, ttf_font_path())) {
        size_t off = book_layout_page_start_offset(s_page);
        save_progress();
        lock_draw();
        invalidate_prep();
        bool ok = layout_all(s_px);
        if (ok) s_page = book_layout_page_for_offset(off);
        copy_text(s_font_path, sizeof(s_font_path), ttf_font_path());
        unlock_draw();
        if (!ok) { free_book(); s_view = SHELF; copy_text(s_message, sizeof(s_message), T("字体重排失败，请重新打开图书")); }
        return APP_REDRAW_PAGE;
    }
    if (s_size_settle_ms && ctx->now_ms >= s_size_settle_ms) {
        s_size_settle_ms = 0;
        if (s_view == READING && !s_image_open && !popup_open()) return paint_reading(ctx, MODE_GL16);
    }
    if (s_view == READING && !s_image_open && s_text && !book_layout_complete() &&
        !s_toolbar && !(ctx->touch && ctx->touch->touched)) {
        lock_draw();
        invalidate_prep();
        bool ok = book_layout_extend(2);
        if (ok) cache_store();
        unlock_draw();
        if (!ok) {
            free_book(); s_view = SHELF; ctx->leaf = 0;
            copy_text(s_message, sizeof(s_message), T("排版失败：内存不足或章节过长"));
            return APP_REDRAW_PAGE;
        }
        // 页数完成后随下次交互更新，避免阅读中重复刷屏。
        // Display the final page count on the next interaction, avoiding unsolicited refreshes.
    }
    // 分页刚完成（或关掉弹层）后还没有预画好的页：现在画，画完才返回（见文件头的冻结）。/ No page drawn ahead once
    // pagination completes or an overlay closes: draw it now and join before returning (see the Frozen note at the top).
    if (s_view == READING && s_text && book_layout_complete() && !s_size_settle_ms && !s_du_count &&
        !(ctx->touch && ctx->touch->touched) && kick_prep())
        xSemaphoreTake(s_prep_done, portMAX_DELAY);
    // 书架上缺的封面一次生成一张，全部生成完整页重画一次。/ Build missing shelf covers one per tick; redraw once when done.
    if ((s_view == SHELF || s_view == BULK) && !s_toolbar && !(ctx->touch && ctx->touch->touched) && book_cover_tick())
        return APP_REDRAW_PAGE;
    if (s_shake_enabled && s_sensor_on && ctx->now_ms - s_sensor_ms >= 40) {
        s_sensor_ms = ctx->now_ms;
        if (!tr_board_shake_armed()) sensor_set(ctx, true);
        const int shaken = tr_board_shake_read();
        if (shaken >= 0) {
            bool suppressed = s_view != READING || s_image_open || popup_open() || s_toolbar || s_clear_confirm ||
                              (ctx->touch && ctx->touch->touched) || ctx->now_ms - s_last_turn_ms < 800;
            if (book_shake_feed(&s_shake, shaken > 0, suppressed, ctx->now_ms)) return turn_page(ctx, 1);
        }
    }
    return APP_REDRAW_NONE;
}
static EpdRect area_hint(app_ctx_t* ctx) { (void)ctx; return s_area; }

// 触摸和按键处理完记一次阅读动作（或离开看书页时停止计时）。/ After touch and key handling, note a reading action
// (or stop timing when the reader was left).
// 实体翻页键：阅读时翻上一页 / 下一页（工具条开着先收起），书架、目录、批量页翻上一屏 / 下一屏；弹层和确认框开着时不理。
// Physical page keys: while reading they turn to the previous / next page (closing the toolbar first), and on the
// shelf, TOC and bulk pages they move a screen; ignored while an overlay or confirmation is up.
static app_redraw_t on_page(app_ctx_t* ctx, int dir) {
    s_auto_ms = ctx->now_ms;
    s_auto_done = false;
    s_pressed_control = -1;
    if (tr_dict_is_open()) return tr_dict_turn(dir) ? APP_REDRAW_PAGE : APP_REDRAW_NONE;
    if (s_image_open || s_note_open || s_resume_path[0] || s_scan_pending || s_clear_confirm || s_batch_confirm)
        return APP_REDRAW_NONE;
    if (s_view == READING) {
        if (s_typeset) return APP_REDRAW_NONE;
        s_toolbar = false;
        return turn_page(ctx, dir);
    }
    if (s_view != SHELF && s_view != TOC && s_view != BULK) return APP_REDRAW_NONE;
    const int next = ctx->leaf + dir;
    if (next < 0 || next >= leaves()) return APP_REDRAW_NONE;
    ctx->leaf = next;
    return APP_REDRAW_PAGE;
}
static app_redraw_t page_stats(app_ctx_t* ctx, int dir) {
    const app_redraw_t r = on_page(ctx, dir);
    stats_note(ctx);
    return r;
}
static app_redraw_t gesture_stats(app_ctx_t* ctx, const ui_gesture_event_t* ev) {
    const app_redraw_t r = gesture_event(ctx, ev);
    stats_note(ctx);
    return r;
}
static app_redraw_t key_stats(app_ctx_t* ctx, int key) {
    const app_redraw_t r = on_key(ctx, key);
    stats_note(ctx);
    return r;
}

const app_desc_t app_book = {
    .title = N_("书库"), .detail = N_("TF 卡上的 TXT、EPUB 与 MOBI"), .enter_full = true, .owns_keys = true, .tab_nav = true,
    .render = render, .present = present, .on_enter = on_enter, .on_exit = book_on_exit,
    .on_media_lost = book_on_media_lost, .on_lock = book_on_lock,
    .on_gesture = gesture_stats, .on_key = key_stats, .on_page = page_stats,
    .on_tick = on_tick, .area_hint = area_hint,
};
