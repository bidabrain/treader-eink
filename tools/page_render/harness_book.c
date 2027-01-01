/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 中文：书库页（书架、管理、弹窗、搜索、阅读工具条、排版面板、目录）的渲染测试。
 * English: Render bench for the library page (shelf, manage mode, dialogs, search, reader toolbar, layout panel, TOC).
 * 冻结：只在电脑上跑。/ Frozen: host-only.
 */
#include "app_book.c"   // 按 -I 找：当前源码或 SRC_ROOT / Found via -I: current sources or SRC_ROOT
#include "page_render.h"
#include "nvs.h"

// 书库的列表 / 网格设置要写 NVS；这里没有存储，打开失败就只改内存里的值。/ The list / grid setting writes NVS; there is
// no storage here, so a failed open keeps the value in memory only.
esp_err_t nvs_open(const char* ns, nvs_open_mode_t m, nvs_handle_t* h) { (void)ns; (void)m; (void)h; return ESP_FAIL; }

const char* hr_page = "book";

/* ---- 书和排版的替身 / Book and layout stand-ins ---- */

static size_t s_hr_chapters = 1;
size_t book_chapter_count(void) { return s_hr_chapters; }
esp_err_t book_chapter_title(size_t i, char* out, size_t cap) {
    if (i % 3 == 2)
        snprintf(out, cap, "第%u章 一个非常非常长的章节标题，用来看目录里的截断效果如何", (unsigned)i + 1);
    else snprintf(out, cap, "第%u章 归来", (unsigned)i + 1);
    return ESP_OK;
}
// 目录一章一条。/ One contents entry per chapter.
size_t book_toc_count(void) { return book_chapter_count(); }
bool book_toc_separate(void) { return false; }
esp_err_t book_toc_title(size_t i, char* out, size_t cap) { return book_chapter_title(i, out, cap); }
size_t book_toc_chapter(size_t i) { return i; }
size_t book_toc_offset(size_t i) { (void)i; return 0; }
size_t book_toc_at(size_t chapter, size_t end) { (void)end; return chapter; }
uint32_t book_total_bytes(void) { return 1000000; }
uint32_t book_chapter_byte_offset(size_t i) { return (uint32_t)(i * 1000000 / (s_hr_chapters ? s_hr_chapters : 1)); }
bool book_layout_complete(void) { return true; }
size_t book_layout_page_count(void) { return 12; }
size_t book_layout_page_start_offset(size_t page) { return page * 100; }
// 正文画成浅灰块：正文不随显示大小变。/ The body is a light gray block: it does not follow the display size.
void book_layout_draw_page(uint8_t* fb, size_t page, EpdRect rect, int px) {
    (void)page; (void)px;
    epd_fill_rect(rect, 0xE0, fb);
}
#ifndef HR_BASELINE
// 点排版面板会重排，这里都算成功。/ Tapping the layout panel re-paginates; here that always succeeds.
bool book_layout_begin_blocks(const char* t, size_t n, const blk_t* b, size_t c, EpdRect r, int px) { return true; }
bool book_layout_build_blocks(const char* t, size_t n, const blk_t* b, size_t c, EpdRect r, int px) { return true; }
void book_layout_set_style(int line, int para, bool indent, bool underline, bool clean) {}
void book_layout_set_hyphenate(bool on) {}
void book_layout_set_decor(book_title_t title, bool drop) {}
size_t book_layout_page_for_offset(size_t off) { return off / 100; }
uint64_t book_layout_key(uint64_t salt) { return 1; }
bool page_cache_load(const char* p, size_t c, uint64_t k, uint32_t** s, size_t* n) { return false; }
size_t book_layout_copy_pages(uint32_t* out, size_t cap) { return 0; }
void app_font_pick_return_to(const char* book) { (void)book; }
#ifdef TREADER_FANQIE
void fq_time_mark(const char* path, uint32_t when) { (void)path; (void)when; }
#endif
#endif
// 键盘画成浅灰块（键盘自己有测试）。/ The keyboard is a light gray block (it has its own bench).
void tr_kbd_draw(uint8_t* fb, const tr_kbd_t* kbd) {
    (void)kbd;
    epd_fill_rect((EpdRect){0, TR_KBD_TOP, TR_W, TR_H - TR_KBD_TOP}, 0xE0, fb);
}

/* ---- 盖在上面的一层 / Layers on top ---- */

// 确认条、工具条和排版面板盖在页面上：下面的页面被盖住或压暗，另有镜头查它。这里整页画好留底，清掉排版记录，只把上面这层
// 再画一遍，检查查的是这一层自己。改动前的代码没有这些函数，基线照旧整页查。
// Bands, the toolbar and the layout panel lie over the page: the page beneath is covered or dimmed and has its own
// shots. Draw the whole page, keep it, clear the layout records and draw only the layer again so the checks cover
// the layer itself. The pre-change code lacks these functions; the baseline checks the whole page as before.
#ifndef HR_BASELINE
static void hr_layer(void (*draw)(uint8_t*)) {
    const size_t n = fb_bytes();
    uint8_t* saved = malloc(n);
    memcpy(saved, hr_fb, n);
    hr_begin();
    memcpy(hr_fb, saved, n);
    free(saved);
    draw(hr_fb);
}
static void hr_toolbar_layer(uint8_t* fb) { draw_toolbar(fb, s_page); }
#define HR_LAYER(f) hr_layer(f)
#else
#define HR_LAYER(f) ((void)0)
#endif

/* ---- 书架数据 / Shelf data ---- */

static shelf_entry_t s_hr_books[9];
static void hr_book(int i, const char* name, uint8_t pct, bool progress, bool removed, bool selected) {
    shelf_entry_t* e = &s_hr_books[i];
    memset(e, 0, sizeof(*e));
    snprintf(e->name, sizeof(e->name), "%s", name);
    snprintf(e->path, sizeof(e->path), "/sdcard/books/%s", name);
    e->pct = pct;
    e->has_progress = progress;
    e->removed = removed;
    e->selected = selected;
    e->size = 1234567;
    e->search_match = true;
}
static void hr_fill_shelf(int n) {
    hr_book(0, "三体.txt", 42, true, false, true);
    hr_book(1, "诡秘之主：一个特别特别长的书名用来测试截断和徽章的位置.txt", 17, true, false, false);
    hr_book(2, "大奉打更人.txt", 100, true, false, true);
    hr_book(3, "百年孤独.epub", 0, false, false, false);
    hr_book(4, "已删除的书.txt", 30, true, true, false);
    hr_book(5, "活着.txt", 55, true, false, false);
    hr_book(6, "围城.epub", 0, false, false, false);
    hr_book(7, "红楼梦.txt", 88, true, false, false);
    hr_book(8, "平凡的世界.txt", 9, true, false, false);
    s_shelf = s_hr_books;
    s_count = s_visible_count = n;
}
static void hr_reset(void) {
    s_view = SHELF;
    s_query[0] = s_message[0] = s_shelf_warning[0] = s_batch_message[0] = s_manage_message[0] = 0;
    s_resume_path[0] = s_continue[0] = 0;
    s_save_failed = s_batch_confirm = s_clear_confirm = s_delete_confirm = s_file_removed = false;
    s_toolbar = s_typeset = s_image_open = false;
    s_filter = 0;
    s_recent_sort = false;
    s_pressed_control = -1;
    s_text = NULL;
    hr_fill_shelf(9);
}

#ifdef TREADER_FANQIE
// 真按一下筛选行的“番茄”：按下有反应、松手去番茄页；管理时不去。/ Really tap "Fanqie" in the filter row: the press reacts
// and the release opens the Fanqie page; not in manage mode.
const app_desc_t app_fanqie;
static int s_hr_fanqie_opened;
void app_fanqie_open_shelf(void) { s_hr_fanqie_opened++; }
static void hr_check_fanqie_tap(app_ctx_t* ctx) {
    const EpdRect r = chip_rect(3);
    const uint16_t x = r.x + r.width / 3, y = r.y + r.height / 2;
    for (int manage = 0; manage < 2; manage++) {
        ui_gesture_event_t ev = {.type = UI_GESTURE_PRESS, .x0 = x, .y0 = y, .x = x, .y = y};
        s_view = manage ? BULK : SHELF;
        ctx->request_app = NULL;
        s_hr_fanqie_opened = 0;
        gesture_event(ctx, &ev);
        const bool pressed = s_pressed_control >= 0;
        ev.type = UI_GESTURE_TAP;
        gesture_event(ctx, &ev);
        const bool opened = s_hr_fanqie_opened == 1 && ctx->request_app == &app_fanqie;
        if (pressed == manage || opened == manage) { fprintf(stderr, "fanqie entry tap failed (manage %d)\n", manage); exit(1); }
    }
    ctx->request_app = NULL;
    s_view = SHELF;
    printf("fanqie entry tap ok\n");
}
#endif

void hr_scenes(void) {
    app_ctx_t ctx = {.fb = hr_fb};
#ifdef TREADER_FANQIE
    hr_reset();
    hr_check_fanqie_tap(&ctx);
#endif

    // 书架：继续阅读卡片、各种标记。/ Shelf: continue card, every kind of mark.
    hr_reset();
    snprintf(s_continue, sizeof(s_continue), "%s", s_hr_books[1].path);
    ctx.leaf = 0;
    render(&ctx, hr_fb);
    hr_allow_fit();
    hr_shot("shelf_card");
    ctx.leaf = 1;
    render(&ctx, hr_fb);
    hr_allow_fit();
    hr_shot("shelf_card_page2");

    // 书架：搜索中（没有卡片），按最近。/ Shelf while searching (no card), sorted by recent.
    hr_reset();
    snprintf(s_query, sizeof(s_query), "santi");
    s_recent_sort = true;
    s_filter = 2;
    ctx.leaf = 0;
    render(&ctx, hr_fb);
    hr_allow_fit();
    hr_shot("shelf_search");

    // 书架：进度未保存，按下第一行。/ Shelf: progress save failed, first row pressed.
    hr_reset();
    s_save_failed = true;
    s_pressed_control = 0;
    render(&ctx, hr_fb);
    hr_allow_fit();
    hr_shot("shelf_save_failed");

    // 网格：有卡片、搜索中（没有卡片）、按下一格、管理里选中。/ Grid: with the card, while searching (no card), a
    // pressed cell, and selections in manage mode.
    hr_reset();
    app_settings_set_shelf_grid(true);
    snprintf(s_continue, sizeof(s_continue), "%s", s_hr_books[1].path);
    ctx.leaf = 0;
    render(&ctx, hr_fb);
    hr_allow_fit();
    hr_shot("grid_card");
    hr_reset();
    snprintf(s_query, sizeof(s_query), "santi");
    s_pressed_control = 1;
    render(&ctx, hr_fb);
    hr_allow_fit();
    hr_shot("grid_search");
    hr_reset();
    s_view = BULK;
    s_shelf[0].selected = s_shelf[2].selected = true;
    render(&ctx, hr_fb);
    hr_allow_fit();
    hr_no_bar_check();
    hr_shot("grid_bulk");
    s_shelf[0].selected = s_shelf[2].selected = false;
    app_settings_set_shelf_grid(false);

    // 空书架。/ Empty shelf.
    hr_reset();
    s_count = s_visible_count = 0;
    snprintf(s_message, sizeof(s_message), HR_T("暂无图书，请传入 TXT、EPUB 或 MOBI"));
    render(&ctx, hr_fb);
    hr_shot("shelf_empty");
    // 有书但筛选没结果。/ Books exist but the filter matches none.
    hr_reset();
    s_visible_count = 0;
    s_filter = 1;
    render(&ctx, hr_fb);
    hr_shot("shelf_filter_none");

    // 管理书库（批量）。/ Bulk manage mode.
    hr_reset();
    s_view = BULK;
    ctx.leaf = 0;
    render(&ctx, hr_fb);
    hr_allow_fit();
    hr_no_bar_check();
    hr_shot("bulk");
    s_batch_confirm = true;
    s_batch_delete = true;
    render(&ctx, hr_fb);
    HR_LAYER(draw_batch_confirmation);
    hr_allow_fit();
    hr_no_bar_check();
    hr_shot("bulk_confirm");
    s_batch_confirm = false;
    snprintf(s_batch_message, sizeof(s_batch_message), "成功 3 本，失败 1 本；所选可重试");
    render(&ctx, hr_fb);
    hr_allow_fit();
    hr_no_bar_check();
    hr_shot("bulk_message");

    // 单本详情弹窗。/ Single-book detail dialog.
    hr_reset();
    s_view = MANAGE;
    s_managed = s_hr_books[1];
    snprintf(s_managed.name, sizeof(s_managed.name),
             "诡秘之主：一个特别特别长的文件名用来测试换行，看看三行四行的时候弹窗怎么排（网上下载版本）.txt");
    render(&ctx, hr_fb);
    HR_LAYER(draw_manage);
    hr_allow_fit();
    hr_shot("manage");
    s_clear_confirm = s_delete_confirm = true;
    snprintf(s_manage_message, sizeof(s_manage_message), HR_T("文件删除失败，请检查存储后重试"));
    render(&ctx, hr_fb);
    HR_LAYER(draw_manage);
    hr_allow_fit();
    hr_shot("manage_confirm");
    s_clear_confirm = false;
    s_file_removed = true;
    snprintf(s_managed.name, sizeof(s_managed.name), "短.txt");
    render(&ctx, hr_fb);
    HR_LAYER(draw_manage);
    hr_allow_fit();
    hr_shot("manage_removed");

    // 续读弹窗。/ Resume dialog.
    hr_reset();
    snprintf(s_resume_path, sizeof(s_resume_path), "/sdcard/books/三体.txt");
    snprintf(s_resume_name, sizeof(s_resume_name), "三体.txt");
    render(&ctx, hr_fb);
    HR_LAYER(draw_resume);
    hr_allow_fit();
    hr_shot("resume");

    // 搜索页。/ Search page.
    hr_reset();
    s_view = SEARCH;
    snprintf(s_search_kbd.text, sizeof(s_search_kbd.text), "guimizhizhu");
    render(&ctx, hr_fb);
    hr_no_bar_check();
    hr_shot("search");

    // 阅读页：正文、工具条、排版面板。/ Reader: body, toolbar, layout panel.
    hr_reset();
    static char text[] = "x";
    s_text = text;
    s_text_len = 1;
    s_view = READING;
    s_hr_chapters = 30;
    s_chapter = 5;
    s_page = 3;
    s_px = 48;
    snprintf(s_title, sizeof(s_title), "第6章 一个非常长的章节名字，看看页脚怎么截断");
    render(&ctx, hr_fb);
    hr_no_bar_check();
    hr_allow_fit();   // 长章名带省略号 / The long chapter name ends in an ellipsis
    hr_shot("reader");
    s_toolbar = true;
    s_auto_level = 3;
    render(&ctx, hr_fb);
    HR_LAYER(hr_toolbar_layer);
    hr_allow_fit();
    hr_no_bar_check();
    hr_shot("reader_toolbar");
    s_pressed_control = 204;
    render(&ctx, hr_fb);
    HR_LAYER(hr_toolbar_layer);
    hr_allow_fit();
    hr_no_bar_check();
    hr_shot("reader_toolbar_pressed");
#ifndef HR_BASELINE   // 改动前没有上一章 / 下一章 / No previous / next chapter before this change
    s_pressed_control = 210;
    render(&ctx, hr_fb);
    HR_LAYER(hr_toolbar_layer);
    hr_allow_fit();
    hr_no_bar_check();
    hr_shot("reader_toolbar_next_pressed");
    s_pressed_control = -1;
    s_chapter = 0;
    render(&ctx, hr_fb);
    HR_LAYER(hr_toolbar_layer);
    hr_allow_fit();
    hr_no_bar_check();
    hr_shot("reader_toolbar_first");
    s_chapter = 29;
    s_save_failed = true;
    render(&ctx, hr_fb);
    HR_LAYER(hr_toolbar_layer);
    hr_allow_fit();
    hr_no_bar_check();
    hr_shot("reader_toolbar_last_unsaved");
    s_save_failed = false;
    s_chapter = 5;
#endif
    s_pressed_control = -1;
    s_typeset = true;
#ifndef HR_BASELINE
    // 真的点一遍：页签、标题、预设（留着空行也要关掉）、字体。/ Really tap through: tabs, titles, a preset (which must also
    // drop kept blank lines) and the font row.
    {
        const app_book_style_t keep = s_style;
#define HR_TAP(r) do { const EpdRect t = (r); action_at(&ctx, t.x + t.width / 2, t.y + t.height / 2); } while (0)
#define HR_WANT(c) do { if (!(c)) { printf("TAP FAIL: %s\n", #c); exit(1); } } while (0)
        HR_TAP(typeset_tab_rect(1));
        HR_WANT(s_typeset_more);
        HR_TAP(typeset_rect(TS_TITLE, BOOK_TITLE_LINE));
        HR_WANT(s_style.title == BOOK_TITLE_LINE);
        HR_TAP(typeset_rect(TS_BLANK, 1));
        HR_WANT(s_style.keep_blank);
        HR_TAP(typeset_tab_rect(0));
        HR_WANT(!s_typeset_more && typeset_value(TS_PRESET) == -1);
        for (int i = 0; i < 3; ++i) {
            HR_TAP(typeset_rect(TS_PRESET, i));
            HR_WANT(typeset_value(TS_PRESET) == i && !s_style.keep_blank);
        }
        HR_TAP(typeset_rect(TS_LINE, 0));
        HR_WANT(s_style.line == 3 && typeset_value(TS_PRESET) == -1);
        HR_TAP(typeset_rect(TS_FONT, 0));
        HR_WANT(ctx.request_app == &app_font_pick);
        ctx.request_app = NULL;
        s_style = keep;
        apply_style();
        s_toolbar = s_typeset = true;
    }
#endif
    render(&ctx, hr_fb);
    HR_LAYER(draw_typeset);
    hr_no_bar_check();
    hr_shot("reader_typeset");
#ifndef HR_BASELINE
    s_typeset_more = true;
    render(&ctx, hr_fb);
    HR_LAYER(draw_typeset);
    hr_no_bar_check();
    hr_shot("reader_typeset_more");
    s_typeset_more = false;
#endif
    s_typeset = false;
    s_toolbar = false;
    s_save_failed = true;
    render(&ctx, hr_fb);
    hr_no_bar_check();
    hr_shot("reader_save_failed");
    s_save_failed = false;

    // 目录。/ TOC.
    s_view = TOC;
    ctx.leaf = 0;
    render(&ctx, hr_fb);
    hr_allow_fit();
    hr_no_bar_check();
    hr_shot("toc");
    ctx.leaf = 1;
    s_chapter = 12;
    render(&ctx, hr_fb);
    hr_allow_fit();
    hr_no_bar_check();
    hr_shot("toc_page2");
    // 目录最后一页：按钮变成“第一章”。/ The TOC's last page: the button reads HR_T("第一章").
    ctx.leaf = leaves() - 1;
    render(&ctx, hr_fb);
    hr_allow_fit();
    hr_no_bar_check();
    hr_shot("toc_last");

    // 图片预览（没加载成功）。/ Image preview (load failed).
    s_view = READING;
    s_image_open = true;
    s_image_error = HR_T("图片超出大小限制或文件损坏");
    snprintf(s_image_origin, sizeof(s_image_origin), "已读最早：第 3 节 · 第3章 一个非常非常长的章节标题");
    render(&ctx, hr_fb);
    hr_allow_fit();
    hr_no_bar_check();
    hr_shot("image_error");
    s_image_open = false;
    s_image_error = NULL;
    s_image_origin[0] = 0;

    // 看大图：装进屏幕和放大两倍。/ Image view: fitted and zoomed 2x.
    static uint8_t pixels[300 * 400];
    for (int y = 0; y < 400; ++y)
        for (int x = 0; x < 300; ++x)
            pixels[y * 300 + x] = (x / 30 + y / 40) % 2 ? 0x30 : (uint8_t)(0x80 + (x + y) * 0x60 / 700);
    s_image_pixels = pixels;
    s_image_width = 300;
    s_image_height = 400;
    s_image_open = true;
    render(&ctx, hr_fb);
    hr_allow_fit();
    hr_no_bar_check();
    hr_shot("image_fit");
    s_zoom = true;
    s_zoom_cx = 220;
    s_zoom_cy = 300;
    render(&ctx, hr_fb);
    hr_allow_fit();
    hr_no_bar_check();
    hr_shot("image_zoom");
    s_zoom = false;
    s_image_open = false;
    s_image_pixels = NULL;
    s_image_width = s_image_height = 0;

    // 脚注弹窗。/ Footnote popup.
    s_note_open = true;
    snprintf(s_note, sizeof(s_note), "%s", "1. 银杏又名白果树，是现存种子植物中最古老的孑遗植物，叶子在秋天变成金黄色。\n"
             "古人常把银杏叶夹在书里防蛀，也当书签用。");
    s_note_chapter = 7;
    render(&ctx, hr_fb);
    hr_allow_fit();
    hr_no_bar_check();
    hr_shot("reader_note");
    s_note_chapter = SIZE_MAX;
    snprintf(s_note, sizeof(s_note), "%s", "See Hamlet, Act III, Scene 1.");
    render(&ctx, hr_fb);
    hr_allow_fit();
    hr_no_bar_check();
    hr_shot("reader_note_short");
    s_note_open = false;
    s_text = NULL;
    s_hr_chapters = 1;
    ctx.leaf = 0;
}
