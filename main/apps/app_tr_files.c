/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 文件管理：按文件夹浏览整张 TF 卡，看文件大小和修改时间，改名、删除（文件夹连里面的东西一起）、新建文件夹。
 * 从设置 › 存储管理进入，不在菜单里。
 *
 * File manager: browse the whole TF card by folder, see sizes and modification times, rename, delete (folders with
 * everything in them) and create folders. Opened from Settings › Storage; not in the menu.
 *
 * 样式同设置首页：页头写上一层（根目录是“存储管理”，其余是上一层文件夹），点页头返回；一行一项，左边按类型画图标，
 * 名字下面写类型和大小（根目录里 Treader 的文件夹写用途），文件夹右边有箭头；系统文件夹排在最后、颜色变淡。文件详情是
 * 图标加名字，信息放在浅灰圆角区里；按钮在屏幕底部一排；删除的确认是从顶上落下的白条，下面压暗。
 * Styled like the settings home: the header names the level above ("storage" at the root, else the parent folder) and
 * a tap on it goes back; one item per row with an icon for its type, the type and size under the name (Treader's own
 * folders at the root say what they are for) and a chevron on folders; system folders come last and are paler. A file's
 * details are its icon and name over a light gray rounded information area; buttons are a row at the screen bottom; the
 * delete confirmation is a band dropping from the top over the dimmed page.
 *
 * 冻结：删除要点两次确认；系统文件夹（.treader、treader/ 和点开头的）只能看，不能删、改名或在里面新建；正在读的书和
 * 正在用的字体不能删或改名；删书、删漫画时一起清掉它们的进度和分页缓存；后台联网任务在跑时不改卡上的东西。
 * Frozen: deleting needs two confirmations; system folders (.treader, treader/ and dot-named ones) are view-only, with
 * no delete, rename or new folder inside; the open book and the font in use cannot be deleted or renamed; deleting
 * books and comics also forgets their progress and page cache; nothing on the card changes while a background
 * network job runs.
 */

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "app.h"
#include "book_format.h"
#include "book_progress.h"
#include "book_store.h"
#include "comic_store.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "page_cache.h"
#include "book_epub.h"
#include "txt_index.h"
#include "tr_board.h"
#include "tr_i18n.h"
#include "tr_kbd.h"
#include "tr_lock.h"
#include "tr_nav.h"
#include "tr_time.h"
#include "tr_ui.h"
#include "treader_net.h"
#include "ttf_font.h"
#include "ui_kit.h"
#include "ui_menu.h"

#define TAG "tr_files"
#define ROOT "/sdcard"
#define PATH_CAP 320
#define ENTRY_MAX 512
// 删文件夹时最多往下走几层。/ How deep folder deletion goes.
#define DEPTH_MAX 8

#define LIST_Y (TR_HEAD_BOTTOM + TR_S(50))
// 放大后行距收紧，一页多排几项。/ At larger sizes rows get tighter so a page holds more.
#define ROW_H (ui_scale_pct >= 130 ? TR_S(73) : ui_scale_pct > 100 ? TR_S(80) : TR_S(88))
#define INFO_H TR_S(68)
#define BTN_Y TR_BOTTOM_BUTTON_Y(false)
#define PAGER_Y (BTN_Y - TR_S(80))

extern const app_desc_t app_tr_card;

typedef enum { V_LIST, V_ITEM, V_ASK, V_EDIT } view_t;
typedef enum { EDIT_RENAME, EDIT_MKDIR } edit_t;

typedef struct {
    char name[256];
    bool dir;
    bool prot;       // 系统的，只能看 / System item, view-only
    uint32_t size;
} entry_t;

static view_t s_view;
static edit_t s_edit;
static view_t s_edit_from;        // 键盘关掉后回哪里 / Where the keyboard returns to
static bool s_armed;              // 删除已经点过一次 / Delete tapped once already
static char s_dir[PATH_CAP];      // 当前文件夹 / Current folder
static char s_item[PATH_CAP];     // 正在看的文件或文件夹 / File or folder being looked at
static bool s_item_dir;
static struct stat s_item_st;
static char s_msg[128];
static entry_t* s_entries;
static int s_count, s_page;
static bool s_truncated, s_list_err;
EXT_RAM_BSS_ATTR static tr_kbd_t s_kbd;

/* ---- 路径和保护 / Paths and protection ---- */

static const char* base_name(const char* path) {
    const char* slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

static bool at_root(void) { return !strcmp(s_dir, ROOT); }

// 系统文件夹和它下面的东西：.treader、treader、点开头的名字、System Volume Information。
// System folders and what is in them: .treader, treader, dot-named entries and System Volume Information.
static bool is_protected(const char* path) {
    const char* p = path + strlen(ROOT);
    while (*p == '/') {
        ++p;
        const char* end = strchr(p, '/');
        const size_t n = end ? (size_t)(end - p) : strlen(p);
        if (n && p[0] == '.') return true;
        if (p == path + strlen(ROOT) + 1 && ((n == 7 && !strncmp(p, "treader", 7)) ||
                                             (n == 25 && !strncmp(p, "System Volume Information", 25))))
            return true;
        if (!end) break;
        p = end;
    }
    return false;
}

static bool has_ext(const char* name, const char* ext) {
    const size_t n = strlen(name), e = strlen(ext);
    return n > e && !strcasecmp(name + n - e, ext);
}

// 正在用、不能动的文件：在读的书、当前字体。/ Files in use that must not change: the open book and the font.
static const char* in_use(const char* path) {
    if (app_book_path_is_open(path)) return T("正在阅读的书不能删除或改名");
    const char* font = ttf_font_path();
    if (font && !ttf_font_is_builtin() && !strcmp(font, path)) return T("正在使用的字体不能删除或改名");
    return NULL;
}

// 文件夹里有没有正在用的文件（只看路径前缀）。/ Whether a folder holds a file in use (by path prefix).
static bool dir_in_use(const char* dir) {
    const size_t n = strlen(dir);
    const char* font = ttf_font_path();
    if (font && !ttf_font_is_builtin() && !strncmp(font, dir, n) && font[n] == '/') return true;
    char last[BOOK_STORE_PATH_MAX];
    return book_progress_last_path(last, sizeof(last)) && !strncmp(last, dir, n) && last[n] == '/' &&
           app_book_path_is_open(last);
}

static bool valid_name(const char* name) {
    if (!name[0] || !strcmp(name, ".") || !strcmp(name, "..") || name[0] == '.' || strlen(name) > 200) return false;
    for (const char* p = name; *p; ++p)
        if (strchr("/\\:*?\"<>|", *p) || (unsigned char)*p < 0x20) return false;
    return true;
}

/* ---- 列目录 / Listing ---- */

static int compare(const void* a, const void* b) {
    const entry_t* x = a;
    const entry_t* y = b;
    // 系统的排最后，再是文件夹在前。/ System items last, then folders first.
    if (x->prot != y->prot) return x->prot ? 1 : -1;
    if (x->dir != y->dir) return x->dir ? -1 : 1;
    return strcasecmp(x->name, y->name);
}

static int per_page(void) {
    // 一页放得下就用到按钮上方，不留翻页器的位置。/ When everything fits one page, use the room down to the buttons and
    // leave none for the pager.
    const int full = (BTN_Y - TR_S(16) - LIST_Y) / ROW_H;
    const int n = s_count <= full ? full : (PAGER_Y - TR_S(12) - LIST_Y) / ROW_H;
    return n > 1 ? n : 1;
}

static int pages(void) { return s_count ? (s_count + per_page() - 1) / per_page() : 1; }

static void list_dir(void) {
    s_count = 0;
    s_truncated = s_list_err = false;
    if (!s_entries) s_entries = heap_caps_malloc(sizeof(entry_t) * ENTRY_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    DIR* d = s_entries ? opendir(s_dir) : NULL;
    if (!d) { s_list_err = true; return; }
    for (struct dirent* e; (e = readdir(d));) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (s_count == ENTRY_MAX) { s_truncated = true; break; }
        entry_t* it = &s_entries[s_count];
        snprintf(it->name, sizeof(it->name), "%s", e->d_name);
        char path[PATH_CAP];
        if (snprintf(path, sizeof(path), "%s/%s", s_dir, e->d_name) >= (int)sizeof(path)) continue;
        struct stat st;
        if (stat(path, &st)) continue;
        it->dir = S_ISDIR(st.st_mode);
        it->prot = is_protected(path);
        it->size = it->dir ? 0 : (uint32_t)st.st_size;
        s_count++;
    }
    closedir(d);
    qsort(s_entries, (size_t)s_count, sizeof(entry_t), compare);
    if (s_page >= pages()) s_page = pages() - 1;
}

static void open_dir(const char* dir) {
    snprintf(s_dir, sizeof(s_dir), "%s", dir);
    s_page = 0;
    list_dir();
}

static void go_up(void) {
    char* slash = strrchr(s_dir, '/');
    if (!slash || at_root()) return;
    // 回到上一层时翻到刚才那个文件夹所在的页。/ Going up shows the page holding the folder just left.
    char left[256];
    snprintf(left, sizeof(left), "%s", slash + 1);
    *slash = 0;
    s_page = 0;
    list_dir();
    for (int i = 0; i < s_count; ++i)
        if (!strcmp(s_entries[i].name, left)) { s_page = i / per_page(); break; }
}

static void format_size(uint64_t bytes, char* out, size_t cap) {
    if (bytes < 1024) snprintf(out, cap, "%u B", (unsigned)bytes);
    else if (bytes < 1024 * 1024) snprintf(out, cap, "%.1f KB", bytes / 1024.0);
    else if (bytes < 1024ull * 1024 * 1024) snprintf(out, cap, "%.1f MB", bytes / 1048576.0);
    else snprintf(out, cap, "%.2f GB", bytes / 1073741824.0);
}

/* ---- 改动 / Changes ---- */

// 删一个文件，书和漫画连同进度、分页缓存。/ Delete one file; books and comics also lose progress and page cache.
static bool remove_file(const char* path) {
    if (unlink(path) && errno != ENOENT) return false;
    const char* name = base_name(path);
    if (book_format_is_book(name)) {
        book_progress_forget(path);
        page_cache_forget(path);
        book_epub_forget(path);
        txt_index_forget(path);
    } else if (has_ext(name, ".cbz")) {
        comic_progress_forget(path);
    }
    return true;
}

static bool remove_tree(const char* path, int depth) {
    if (depth > DEPTH_MAX) return false;
    DIR* d = opendir(path);
    if (!d) return false;
    bool ok = true;
    char* child = malloc(PATH_CAP);
    if (!child) { closedir(d); return false; }
    for (struct dirent* e; ok && (e = readdir(d));) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (snprintf(child, PATH_CAP, "%s/%s", path, e->d_name) >= PATH_CAP) { ok = false; break; }
        struct stat st;
        if (stat(child, &st)) { ok = false; break; }
        ok = S_ISDIR(st.st_mode) ? remove_tree(child, depth + 1) : remove_file(child);
    }
    closedir(d);
    free(child);
    return ok && (rmdir(path) == 0 || errno == ENOENT);
}

static void changed(const char* path) {
    if (!strncmp(path, ROOT "/books", strlen(ROOT "/books"))) book_store_notify_changed();
    char wall[PATH_CAP];
    if (tr_lock_wallpaper_get(wall, sizeof(wall)) && !strncmp(wall, path, strlen(path)) &&
        (wall[strlen(path)] == 0 || wall[strlen(path)] == '/'))
        tr_lock_wallpaper_set(NULL);
}

static void do_delete(void) {
    const bool ok = s_item_dir ? remove_tree(s_item, 0) : remove_file(s_item);
    ESP_LOGI(TAG, "delete %s: %d", s_item, ok);
    changed(s_item);
    snprintf(s_msg, sizeof(s_msg), "%s", ok ? T("已删除") : T("删除失败，可能有文件正被占用或卡是只读的"));
    list_dir();
    s_view = V_LIST;
}

static void finish_edit(void) {
    const char* name = s_kbd.text;
    char path[PATH_CAP];
    if (!valid_name(name) || snprintf(path, sizeof(path), "%s/%s", s_dir, name) >= (int)sizeof(path)) {
        snprintf(s_msg, sizeof(s_msg), "%s", T("名字不能为空，不能以点开头，也不能有 / \\ : * ? \" < > |"));
    } else if (s_edit == EDIT_MKDIR) {
        const bool ok = mkdir(path, 0775) == 0;
        snprintf(s_msg, sizeof(s_msg), "%s", ok ? T("文件夹已建好") : T("新建失败，可能已有同名的文件或文件夹"));
    } else {
        struct stat st;
        // 只改大小写时 FAT 上旧名字也算存在，不拦。/ On FAT a case-only change finds the old name too; allow it.
        const bool clash = strcasecmp(base_name(s_item), name) && stat(path, &st) == 0;
        const bool ok = !clash && rename(s_item, path) == 0;
        if (ok) {
            const char* old = base_name(s_item);
            if (book_format_is_book(old)) { book_progress_forget(s_item); page_cache_forget(s_item); book_epub_forget(s_item); txt_index_forget(s_item); }
            changed(s_item);
            changed(path);
        }
        snprintf(s_msg, sizeof(s_msg), "%s", ok ? T("已改名") : T("改名失败，可能已有同名的文件或文件夹"));
    }
    tr_kbd_close(&s_kbd);
    list_dir();
    s_view = V_LIST;
}

static void open_item(const char* path) {
    snprintf(s_item, sizeof(s_item), "%s", path);
    memset(&s_item_st, 0, sizeof(s_item_st));
    stat(s_item, &s_item_st);
    s_item_dir = S_ISDIR(s_item_st.st_mode);
    s_armed = false;
    s_msg[0] = 0;
    s_view = V_ITEM;
}

static void open_edit(edit_t edit, view_t from) {
    s_edit = edit;
    s_edit_from = from;
    tr_kbd_open(&s_kbd, edit == EDIT_RENAME ? base_name(s_item) : "", tr_lang() == TR_LANG_KO, T("确定"));
    s_view = V_EDIT;
}

// 能不能改这一项；不能时给出原因。/ Whether this item may change, with the reason when not.
static const char* locked_reason(void) {
    if (is_protected(s_item)) return T("系统文件夹，只能查看");
    if (!s_item_dir) return in_use(s_item);
    if (dir_in_use(s_item)) return T("里面有正在阅读的书或正在使用的字体，不能删除或改名");
    return NULL;
}

/* ---- 绘制 / Drawing ---- */

// 文件夹在页头里的名字：根目录叫“TF 卡”。/ A folder's name in the header: the root is "TF card".
static const char* dir_label(const char* dir) { return strcmp(dir, ROOT) ? base_name(dir) : T("TF 卡"); }

// 包含 path 的那个文件夹的名字。/ The name of the folder holding path.
static const char* parent_label(const char* path) {
    static char parent[PATH_CAP];
    snprintf(parent, sizeof(parent), "%s", path);
    char* slash = strrchr(parent, '/');
    if (slash && slash != parent) *slash = 0;
    return dir_label(parent);
}

static void header(uint8_t* fb, const char* crumb, const char* title) {
    tr_header(fb, crumb, title);
}

// 底部的按钮：系统文件夹里没有，根目录只有“新建文件夹”（占整行），其余再加“这个文件夹…”。返回个数。
// The bottom buttons: none inside system folders, only "new folder" (full width) at the root, plus "this folder…"
// elsewhere. Returns the count.
static int list_buttons(const char** labels) {
    if (is_protected(s_dir)) return 0;
    labels[0] = T("新建文件夹");
    if (at_root()) return 1;
    labels[1] = T("这个文件夹…");
    return 2;
}

// 扩展名（不带点）；没有、太长或不像扩展名时返回 NULL。/ The extension without its dot, or NULL when there is none, it is
// too long or does not look like one.
static const char* ext_of(const char* name) {
    const char* dot = strrchr(name, '.');
    if (!dot || dot == name || !dot[1] || strlen(dot + 1) > 5) return NULL;
    bool letter = false;
    for (const char* p = dot + 1; *p; ++p) {
        const char c = *p | 0x20;
        if (c >= 'a' && c <= 'z') letter = true;
        else if (*p < '0' || *p > '9') return NULL;
    }
    return letter ? dot + 1 : NULL;
}

// 类型：扩展名大写，没有就写“文件”。/ The type: the extension in capitals, or "file" without one.
static void type_text(const char* name, char* out, size_t cap) {
    const char* ext = ext_of(name);
    snprintf(out, cap, "%s", ext ? ext : T("文件"));
    if (!ext) return;
    for (char* p = out; *p; ++p) if (*p >= 'a' && *p <= 'z') *p = (char)(*p - 'a' + 'A');
}

static tr_icon_t item_icon(const char* path, bool dir) {
    const char* name = base_name(path);
    if (dir) return TR_ICON_FOLDER;
    if (has_ext(name, ".cbz")) return TR_ICON_COMIC;
    if (has_ext(name, ".ttf") || has_ext(name, ".otf") || has_ext(name, ".ttc")) return TR_ICON_FONT;
    if (has_ext(name, ".jpg") || has_ext(name, ".jpeg") || has_ext(name, ".png") || has_ext(name, ".bmp"))
        return TR_ICON_IMAGE;
    // books 外面的 TXT 多半是说明。/ A TXT outside books is most likely a note.
    if (book_format_is_book(name) && (!has_ext(name, ".txt") || !strncmp(path, ROOT "/books/", strlen(ROOT "/books/"))))
        return TR_ICON_BOOK;
    return TR_ICON_FILE;
}

// 文件夹名字下面的说明：系统的写只能查看，根目录里 Treader 的文件夹写用途。/ The line under a folder: view-only for
// system ones, the purpose for Treader's folders at the root.
static const char* dir_note(const entry_t* e) {
    static const struct { const char* name; const char* note; } NOTES[] = {
        {"books", N_("书籍")}, {"comics", N_("漫画")}, {"fonts", N_("字体")}, {"ime", N_("拼音词库")},
        {"wallpapers", N_("壁纸")}, {"update", N_("固件升级包")},
        {"dict", N_("字典")},
    };
    if (e->prot) return T("系统文件夹，只能查看");
    if (at_root())
        for (size_t i = 0; i < sizeof(NOTES) / sizeof(NOTES[0]); ++i)
            if (!strcasecmp(e->name, NOTES[i].name)) return T(NOTES[i].note);
    return T("文件夹");
}

static void draw_row(uint8_t* fb, int y, const entry_t* e, const char* path, bool last) {
    const int px = TR_S(32), sub = TR_S(24), tx = TR_MARGIN + TR_S(64);
    const int right = TR_W - TR_MARGIN - (e->dir ? TR_S(30) : 0);
    const uint8_t ink = e->prot ? TR_GRAY_UNSELECTED : UI_GRAY_BLACK;
    tr_icon_sized(fb, item_icon(path, e->dir), TR_MARGIN + TR_S(20), y + ROW_H / 2, 40, ink, UI_GRAY_WHITE);
    char name[256], line[64];
    snprintf(name, sizeof(name), "%s", e->name);
    if (e->dir) {
        snprintf(line, sizeof(line), "%s", dir_note(e));
    } else {
        // 类型写在下面，名字就不带扩展名，长书名多露出几个字。/ The type is on the second line, so the name drops its
        // extension and long titles show more.
        const char* ext = ext_of(name);
        char type[16], size[24];
        type_text(name, type, sizeof(type));
        format_size(e->size, size, sizeof(size));
        snprintf(line, sizeof(line), "%s · %s", type, size);
        if (ext) name[ext - name - 1] = 0;
    }
    tr_fit(name, px, right - tx);
    const int top = y + (ROW_H - px - sub - TR_S(8)) / 2 - TR_S(2);
    tr_text_on(fb, tx, top, px, name, EPD_DRAW_ALIGN_LEFT, false, ink, UI_GRAY_WHITE);
    tr_text_on(fb, tx, top + px + TR_S(8), sub, line, EPD_DRAW_ALIGN_LEFT, false, e->prot ? ink : TR_GRAY_SECONDARY,
               UI_GRAY_WHITE);
    if (e->dir) tr_chevron_small(fb, TR_W - TR_MARGIN - TR_S(6), y + ROW_H / 2, TR_S(8), TR_GRAY_SECONDARY);
    if (!last) tr_hline(fb, y + ROW_H, tx, TR_W - TR_MARGIN - tx, true);
}

static void draw_list(uint8_t* fb) {
    header(fb, at_root() ? T("存储管理") : parent_label(s_dir), dir_label(s_dir));
    // 上一步的结果，平时写有几项。/ The last step's result, otherwise how many items there are.
    if (s_msg[0]) {
        tr_message(fb, TR_MARGIN, TR_HEAD_BOTTOM, TR_HEAD_BOTTOM - TR_S(10), TR_W - 2 * TR_MARGIN, TR_S(26), s_msg,
                   EPD_DRAW_ALIGN_LEFT, false);
    } else if (s_count) {
        int dirs = 0;
        for (int i = 0; i < s_count; ++i) dirs += s_entries[i].dir;
        char line[64];
        if (s_truncated) snprintf(line, sizeof(line), T("只列出前 %d 项"), ENTRY_MAX);
        else snprintf(line, sizeof(line), T("文件夹 %d · 文件 %d"), dirs, s_count - dirs);
        tr_text_dim(fb, TR_MARGIN, TR_HEAD_BOTTOM, TR_S(24), line, EPD_DRAW_ALIGN_LEFT);
    }
    if (s_list_err || !s_count) {
        const int y = LIST_Y + TR_S(200);
        tr_icon_sized(fb, s_list_err ? TR_ICON_CARD : TR_ICON_FOLDER, TR_W / 2, y, 96, TR_GRAY_UNSELECTED, UI_GRAY_WHITE);
        char text[96];
        snprintf(text, sizeof(text), "%s", s_list_err ? T("没有 TF 卡，或这个文件夹打不开") : T("空文件夹"));
        const int px = tr_fit_shrink(text, TR_S(30), TR_W - 2 * TR_MARGIN);
        tr_text_dim(fb, TR_W / 2, y + TR_S(76), px, text, EPD_DRAW_ALIGN_CENTER);
    }
    const int first = s_page * per_page();
    for (int i = 0; i < per_page() && first + i < s_count; ++i) {
        const entry_t* e = &s_entries[first + i];
        char path[PATH_CAP];
        if (snprintf(path, sizeof(path), "%s/%s", s_dir, e->name) >= (int)sizeof(path)) continue;
        draw_row(fb, LIST_Y + i * ROW_H, e, path, i + 1 == per_page() || first + i + 1 == s_count);
    }
    if (pages() > 1) tr_pager(fb, PAGER_Y, s_page, pages());
    const char* labels[2];
    const bool filled[2] = {false, false};
    const int n = s_list_err ? 0 : list_buttons(labels);
    if (n) tr_buttons(fb, BTN_Y, labels, filled, n);
}

// 信息区里的一行：灰色的名目在左，值在右。/ One line of the information area: a gray label left, the value right.
static void info_row(uint8_t* fb, int y, int h, const char* label, const char* value) {
    const int px = TR_S(28), in = TR_MARGIN + TR_S(24), ty = y + (h - px) / 2 - TR_S(2);
    tr_text_on(fb, in, ty, px, label, EPD_DRAW_ALIGN_LEFT, false, TR_GRAY_SECONDARY, TR_GRAY_SURFACE);
    char v[PATH_CAP];
    const int w = TR_W - 2 * in - ttf_text_width_px(px, label) - TR_S(24);
    snprintf(v, sizeof(v), "%s", tr_tail_fit(value, px, w));
    tr_text_on(fb, TR_W - in, ty, px, v, EPD_DRAW_ALIGN_RIGHT, false, UI_GRAY_BLACK, TR_GRAY_SURFACE);
}

static void draw_item(uint8_t* fb) {
    header(fb, parent_label(s_item), s_item_dir ? T("文件夹") : T("文件"));
    // 图标在左，完整名字在右边折行。/ The icon on the left with the full name wrapping beside it.
    const int icon = 72, side = TR_S(icon), nx = TR_MARGIN + side + TR_S(20), nw = TR_W - TR_MARGIN - nx;
    const int lh = TR_S(44), px = TR_S(32);
    int lines = tr_wrap(NULL, nx, 0, nw, px, lh, base_name(s_item), 3);
    if (lines < 1) lines = 1;
    const int text_h = lines * lh, block = text_h > side ? text_h : side;
    tr_icon_sized(fb, item_icon(s_item, s_item_dir), TR_MARGIN + side / 2, TR_HEAD_BOTTOM + block / 2, icon, UI_GRAY_BLACK,
                  UI_GRAY_WHITE);
    tr_wrap(fb, nx, TR_HEAD_BOTTOM + (block - text_h) / 2 + (lh - px) / 2 - TR_S(2), nw, px, lh, base_name(s_item), 3);

    const char* label[4];
    char value[4][PATH_CAP];
    int n = 0;
    label[n] = T("类型");
    if (s_item_dir) snprintf(value[n], sizeof(value[n]), "%s", T("文件夹"));
    else type_text(base_name(s_item), value[n], sizeof(value[n]));
    n++;
    if (!s_item_dir) {
        label[n] = T("大小");
        format_size((uint64_t)s_item_st.st_size, value[n++], sizeof(value[0]));
    }
    if (s_item_st.st_mtime > 946684800) {
        struct tm tm;
        localtime_r(&s_item_st.st_mtime, &tm);
        label[n] = T("修改时间");
        strftime(value[n++], sizeof(value[0]), "%Y-%m-%d %H:%M", &tm);
    }
    // 位置从“TF 卡”写起，不写挂载点 /sdcard。/ The location starts at "TF card" rather than the /sdcard mount point.
    label[n] = T("位置");
    const char* rel = s_item + strlen(ROOT);
    const char* slash = strrchr(rel, '/');
    snprintf(value[n++], sizeof(value[0]), "%s%.*s", T("TF 卡"), slash ? (int)(slash - rel) : 0, rel);

    const char* why = locked_reason();
    const char* note = why;
    if (!note && !s_item_dir && book_format_is_book(base_name(s_item)))
        note = T("改名后这本书的阅读进度会从头算；删除时进度一起删掉。");
    if (s_msg[0]) note = s_msg;
    const int note_px = TR_S(26), note_lh = TR_S(36), w = TR_W - 2 * TR_MARGIN;
    const int note_h = note ? tr_wrap(NULL, TR_MARGIN, 0, w, note_px, note_lh, note, 3) * note_lh : 0;

    // 大字号、长名字时信息行压矮，说明不碰按钮。/ With large sizes and long names the rows get shorter, so the note stays
    // clear of the buttons.
    int y = TR_HEAD_BOTTOM + block + TR_S(20);
    const int pad = TR_S(10), gap = TR_S(20);
    const int fit = (BTN_Y - TR_S(12) - note_h - gap - 2 * pad - y) / n;
    const int h = fit < INFO_H ? fit : INFO_H;
    tr_surface(fb, (EpdRect){TR_MARGIN, y, w, n * h + 2 * pad});
    for (int i = 0; i < n; ++i) info_row(fb, y + pad + i * h, h, label[i], value[i]);
    y += n * h + 2 * pad + gap;
    if (note) tr_wrap(fb, TR_MARGIN, y, w, note_px, note_lh, note, 3);
    if (!why) {
        const char* labels[2] = {T("改名"), T("删除")};
        const bool filled[2] = {false, false};
        tr_buttons(fb, BTN_Y, labels, filled, 2);
    }
}

// 删除确认条：从顶上落下，问一句、名字、说明，下面“删除 / 再点一次确认”（黑底，在左）和“取消”；点过一次后按钮
// 下面提醒不能撤销（这一行总留着位置）。fb 为 NULL 时只量，返回按钮上沿，band_h 写整条的高度。
// The delete band drops from the top with the question, the name and a note, then "delete / tap again" (filled,
// left) and "cancel"; after the first tap a line under the buttons warns it cannot be undone (its room is always
// kept). A NULL fb only measures; returns the buttons' top and writes the band height.
static int draw_ask(uint8_t* fb, int* band_h) {
    const int w = TR_W - 2 * TR_MARGIN, top = TR_S(96);
    const char* note = s_item_dir ? T("里面的所有文件和文件夹都会一起删除，无法恢复。") : T("删除后无法恢复。");
    const int n1 = tr_wrap(NULL, TR_MARGIN, 0, w, TR_S(30), TR_S(44), base_name(s_item), 3);
    const int y2 = top + TR_S(80) + (n1 > 0 ? n1 : 1) * TR_S(44) + TR_S(14);
    const int n2 = tr_wrap(NULL, TR_MARGIN, 0, w, TR_S(28), TR_S(42), note, 3);
    const int btn_y = y2 + n2 * TR_S(42) + TR_S(30);
    const int h = btn_y + TR_BUTTON_H + TR_S(24) + TR_S(28) + TR_S(40);
    if (band_h) *band_h = h;
    if (!fb) return btn_y;
    for (int y = h; y < TR_H; y += 2)
        for (int x = (y / 2) % 2; x < TR_W; x += 2) epd_draw_pixel(x, y, 0x80, fb);
    tr_band(fb, h);
    tr_text(fb, TR_MARGIN, top, TR_S(44), s_item_dir ? T("删除这个文件夹？") : T("删除这个文件？"), EPD_DRAW_ALIGN_LEFT, true);
    tr_wrap(fb, TR_MARGIN, top + TR_S(80), w, TR_S(30), TR_S(44), base_name(s_item), 3);
    tr_wrap(fb, TR_MARGIN, y2, w, TR_S(28), TR_S(42), note, 3);
    const char* labels[2] = {s_armed ? T("再点一次确认") : T("删除"), T("取消")};
    const bool filled[2] = {true, false};
    tr_buttons(fb, btn_y, labels, filled, 2);
    if (s_armed)
        tr_text(fb, TR_MARGIN, btn_y + TR_BUTTON_H + TR_S(24), TR_S(28), T("这一步不能撤销"), EPD_DRAW_ALIGN_LEFT, true);
    return btn_y;
}

static void draw_edit(uint8_t* fb) {
    header(fb, dir_label(s_dir), s_edit == EDIT_RENAME ? T("改名") : T("新建文件夹"));
    // 提示一行、下面是输入框，贴着键盘往上排；放不下提示就只留输入框（标题已经说了要做什么）。
    // A hint line over the field, stacked up from the keyboard; without room for the hint only the field stays (the
    // title already says what to do).
    const int room = TR_KBD_TOP - TR_S(6);
    int fh = TR_S(80), fy = TR_HEAD_BOTTOM + TR_S(40);
    bool hint = true;
    if (fy + fh > room) {
        fh = TR_S(72);
        fy = room - fh;
        hint = fy - TR_S(40) >= TR_HEAD_BOTTOM - TR_S(4);
    }
    if (hint)
        tr_text_dim(fb, TR_MARGIN, fy - TR_S(40), TR_S(28), s_edit == EDIT_RENAME ? T("新名字") : T("新文件夹的名字"),
                    EPD_DRAW_ALIGN_LEFT);
    // K 版输入框：圆角细框。/ K-style text field: a rounded hairline frame.
    const EpdRect f = {TR_MARGIN, fy, TR_W - 2 * TR_MARGIN, fh};
    tr_field(fb, f);
    const char* tail = tr_tail_fit(s_kbd.text, TR_S(34), f.width - TR_S(60));
    const int ty = f.y + (fh - TR_S(34)) / 2 - TR_S(2);
    tr_text(fb, f.x + TR_S(20), ty, TR_S(34), tail, EPD_DRAW_ALIGN_LEFT, false);
    epd_fill_rect((EpdRect){f.x + TR_S(22) + ttf_text_width_px(TR_S(34), tail), ty - TR_S(2), 3, TR_S(44)}, UI_GRAY_BLACK,
                  fb);
    tr_kbd_draw(fb, &s_kbd);
}

static void render(app_ctx_t* ctx, uint8_t* fb) {
    (void)ctx;
    ui_clear_page(fb);
    tr_status_bar(fb);
    if (s_view == V_ITEM) draw_item(fb);
    else if (s_view == V_ASK) {
        draw_item(fb);
        draw_ask(fb, NULL);
    }
    else if (s_view == V_EDIT) draw_edit(fb);
    else draw_list(fb);
}

/* ---- 事件 / Events ---- */

static app_redraw_t back(app_ctx_t* ctx) {
    if (s_view == V_EDIT) { tr_kbd_close(&s_kbd); s_view = s_edit_from; return APP_REDRAW_PAGE; }
    if (s_view == V_ASK) { s_view = V_ITEM; s_armed = false; return APP_REDRAW_PAGE; }
    if (s_view == V_ITEM) { s_view = V_LIST; s_msg[0] = 0; return APP_REDRAW_PAGE; }
    s_msg[0] = 0;
    if (at_root()) { ctx->request_app = &app_tr_card; return APP_REDRAW_NONE; }
    go_up();
    return APP_REDRAW_PAGE;
}

static bool busy(void) {
    if (!tr_net_busy()) return false;
    snprintf(s_msg, sizeof(s_msg), "%s", T("后台联网还在进行，等它结束再操作。"));
    return true;
}

static app_redraw_t list_touch(int x, int y) {
    const char* labels[2];
    const int n = s_list_err ? 0 : list_buttons(labels);
    const int b = n ? tr_buttons_hit(BTN_Y, n, (uint16_t)x, (uint16_t)y) : -1;
    if (b >= 0) {
        if (b == 0) {
            if (busy()) return APP_REDRAW_PAGE;
            snprintf(s_item, sizeof(s_item), "%s", s_dir);
            open_edit(EDIT_MKDIR, V_LIST);
            return APP_REDRAW_PAGE;
        }
        open_item(s_dir);
        return APP_REDRAW_PAGE;
    }
    const int pg = tr_pager_hit(PAGER_Y, x, y);
    if (pages() > 1 && pg) {
        const int next = s_page + pg;
        if (next < 0 || next >= pages()) return APP_REDRAW_NONE;
        s_page = next;
        return APP_REDRAW_PAGE;
    }
    if (y < LIST_Y) return APP_REDRAW_NONE;
    const int row = (y - LIST_Y) / ROW_H, i = s_page * per_page() + row;
    if (row >= per_page() || i >= s_count) return APP_REDRAW_NONE;
    char path[PATH_CAP];
    if (snprintf(path, sizeof(path), "%s/%s", s_dir, s_entries[i].name) >= (int)sizeof(path)) return APP_REDRAW_NONE;
    s_msg[0] = 0;
    if (s_entries[i].dir) open_dir(path);
    else open_item(path);
    return APP_REDRAW_PAGE;
}

static app_redraw_t on_touch(app_ctx_t* ctx, const tr_touch_t* touch) {
    const int x = touch->x, y = touch->y;
    if (s_view == V_EDIT) {
        if (tr_header_hit((uint16_t)x, (uint16_t)y)) return back(ctx);
        const tr_kbd_result_t res = tr_kbd_touch(&s_kbd, x, y);
        if (res == TR_KBD_SUBMIT) {
            if (!busy()) finish_edit();
            else { tr_kbd_close(&s_kbd); s_view = V_LIST; }
            return APP_REDRAW_PAGE;
        }
        if (res != TR_KBD_CHANGED) return APP_REDRAW_NONE;
        render(ctx, ctx->fb);
        return APP_REDRAW_AREA;
    }
    if (s_view == V_ASK) {
        // 条下面（压暗的页面）和“取消”都是取消；左边的删除要点两次。/ The dimmed page below the band and
        // "cancel" both cancel; delete on the left takes two taps.
        int band_h;
        const int b = tr_buttons_hit(draw_ask(NULL, &band_h), 2, (uint16_t)x, (uint16_t)y);
        if (b == 1 || (b < 0 && y >= band_h)) { s_view = V_ITEM; s_armed = false; return APP_REDRAW_PAGE; }
        if (b != 0) return APP_REDRAW_NONE;
        if (!s_armed) { s_armed = true; return APP_REDRAW_PAGE; }
        s_armed = false;
        if (busy() || locked_reason()) { s_view = V_ITEM; return APP_REDRAW_PAGE; }
        // 删的是当前文件夹本身时，删完回到上一层。/ When the current folder itself is deleted, go up afterwards.
        if (!strcmp(s_item, s_dir)) {
            char* slash = strrchr(s_dir, '/');
            if (slash) *slash = 0;
        }
        do_delete();
        return APP_REDRAW_PAGE;
    }
    if (tr_header_hit((uint16_t)x, (uint16_t)y)) return back(ctx);
    if (s_view == V_LIST) return list_touch(x, y);
    const int b = tr_buttons_hit(BTN_Y, 2, (uint16_t)x, (uint16_t)y);
    if (b < 0) return APP_REDRAW_NONE;
    const bool left = b == 0;
    if (locked_reason()) return APP_REDRAW_NONE;
    if (busy()) return APP_REDRAW_PAGE;
    s_msg[0] = 0;
    if (left) {
        // 改的是当前文件夹本身时，改完回到上一层列出。/ Renaming the current folder lists its parent afterwards.
        if (!strcmp(s_item, s_dir)) {
            char* slash = strrchr(s_dir, '/');
            if (slash) *slash = 0;
            s_page = 0;
        }
        open_edit(EDIT_RENAME, V_ITEM);
        return APP_REDRAW_PAGE;
    }
    s_armed = false;
    s_view = V_ASK;
    return APP_REDRAW_PAGE;
}

// 键盘打字只推键盘和输入框那块。/ Typing pushes only the keyboard and field area.
static EpdRect area_hint(app_ctx_t* ctx) {
    (void)ctx;
    return (EpdRect){0, TR_S(70), TR_W, TR_H - TR_S(70)};
}

static app_redraw_t on_key(app_ctx_t* ctx, int key) {
    if (key != UI_KEY_1) return APP_REDRAW_NONE;
    return back(ctx);
}

static app_redraw_t on_tick(app_ctx_t* ctx) {
    (void)ctx;
    tr_time_poll();
    return APP_REDRAW_NONE;
}

static void on_enter(app_ctx_t* ctx) {
    (void)ctx;
    s_view = V_LIST;
    s_armed = false;
    s_msg[0] = 0;
    open_dir(ROOT);
}

static void page_on_exit(app_ctx_t* ctx) {
    (void)ctx;
    tr_kbd_close(&s_kbd);
    free(s_entries);
    s_entries = NULL;
    s_count = 0;
}

// 卡拔掉了：放掉列表，回到根目录。/ The card went away: drop the list and return to the root.
static void on_media_lost(app_ctx_t* ctx) {
    (void)ctx;
    tr_kbd_close(&s_kbd);
    s_view = V_LIST;
    snprintf(s_dir, sizeof(s_dir), "%s", ROOT);
    s_count = 0;
    s_list_err = true;
}

const app_desc_t app_tr_files = {
    .title = N_("文件管理"),
    .detail = N_("浏览 TF 卡，改名、删除、新建文件夹"),
    .enter_full = true,
    .tab_nav = true,
    .render = render,
    .on_enter = on_enter,
    .on_exit = page_on_exit,
    .on_media_lost = on_media_lost,
    .on_touch = on_touch,
    .on_key = on_key,
    .on_tick = on_tick,
    .area_hint = area_hint,
};
