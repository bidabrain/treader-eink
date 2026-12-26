/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 按固定名单清设备自己的文件夹。只用 POSIX 文件接口，主机测试 tools/run_card_wipe_host_test.sh。
 *
 * Clears the device's own folders from a fixed list. POSIX file calls only; host test tools/run_card_wipe_host_test.sh.
 *
 * 冻结：只删名单里的文件夹。treader/ 里别的东西（1.x 留下的验证码密钥等）和书、漫画、字体、词库、字典、壁纸都不删。
 * Frozen: only the listed folders are deleted. Anything else in treader/ (such as one-time-code secrets left by 1.x) and
 * books, comics, fonts, the lexicon, dictionaries and wallpapers all stay.
 */

#include "card_wipe.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define PATH_CAP 640
#define DEPTH_MAX 8

// 删 path 整个文件夹；各层共用这一块路径缓冲，返回前还原。删不掉的跳过，其余照删。
// Delete the folder at path; every level shares this one path buffer and restores it. What will not go is skipped and
// the rest still goes.
static bool wipe_tree(char* path, int depth) {
    struct stat st;
    if (stat(path, &st)) return errno == ENOENT;
    if (!S_ISDIR(st.st_mode)) return unlink(path) == 0;
    if (depth > DEPTH_MAX) return false;
    DIR* d = opendir(path);
    if (!d) return false;
    const size_t len = strlen(path);
    bool ok = true;
    for (struct dirent* e; (e = readdir(d));) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        const int n = snprintf(path + len, PATH_CAP - len, "/%s", e->d_name);
        if (n < 0 || (size_t)n >= PATH_CAP - len || !wipe_tree(path, depth + 1)) ok = false;
        path[len] = 0;
    }
    closedir(d);
    return rmdir(path) == 0 && ok;
}

bool card_wipe_data(const char* root) {
    static const char* const DIRS[] = {".treader", "comics/.treader", "treader/wifi", "treader/opds", "treader/fanqie"};
    char* path = malloc(PATH_CAP);
    if (!path) return false;
    bool ok = true;
    for (size_t i = 0; i < sizeof(DIRS) / sizeof(DIRS[0]); i++) {
        snprintf(path, PATH_CAP, "%s/%s", root, DIRS[i]);
        if (!wipe_tree(path, 0)) ok = false;
    }
    // 空了才删得掉。/ Only goes when empty.
    snprintf(path, PATH_CAP, "%s/treader", root);
    (void)rmdir(path);
    free(path);
    return ok;
}
