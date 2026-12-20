/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：最近阅读顺序的读写，见 recent_reads.h。文件一行一项：“b”或“c”、制表符、路径；先写临时文件再改名。
 *
 * English: Reading and writing the recent order, see recent_reads.h. One line per entry: "b" or "c", a tab, the path;
 * written to a temporary file and renamed.
 */
#include "recent_reads.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "esp_heap_caps.h"
#include "esp_log.h"

#define TAG "recent"
#ifndef RECENT_DIR
#define RECENT_DIR "/sdcard/.treader"   // 主机测试改到临时目录 / Host tests point it at a temp folder
#endif
#define RECENT_FILE RECENT_DIR "/recent.txt"
#define RECENT_TMP RECENT_DIR "/recent.tmp"

int recent_reads_list(recent_read_t* out, int max) {
    FILE* f = fopen(RECENT_FILE, "r");
    if (!f) return 0;
    char line[RECENT_READS_PATH_MAX + 8];
    int n = 0;
    while (n < max && fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = 0;
        if ((line[0] != 'b' && line[0] != 'c') || line[1] != '\t' || !line[2]) continue;
        if (strlen(line + 2) >= RECENT_READS_PATH_MAX) continue;
        bool dup = false;
        for (int i = 0; i < n && !dup; i++) dup = !strcmp(out[i].path, line + 2);
        if (dup) continue;
        out[n].comic = line[0] == 'c';
        strcpy(out[n].path, line + 2);
        n++;
    }
    fclose(f);
    return n;
}

void recent_reads_touch(const char* path, bool comic) {
    if (!path || !path[0] || strlen(path) >= RECENT_READS_PATH_MAX || strchr(path, '\n')) return;
    recent_read_t* list = heap_caps_malloc(sizeof(recent_read_t) * RECENT_READS_MAX, MALLOC_CAP_SPIRAM);
    if (!list) return;
    const int n = recent_reads_list(list, RECENT_READS_MAX);
    if (n > 0 && list[0].comic == comic && !strcmp(list[0].path, path)) {
        heap_caps_free(list);
        return;
    }
    mkdir(RECENT_DIR, 0775);
    FILE* f = fopen(RECENT_TMP, "w");
    bool ok = f != NULL;
    if (ok) {
        ok = fprintf(f, "%c\t%s\n", comic ? 'c' : 'b', path) > 0;
        int kept = 1;
        for (int i = 0; ok && i < n && kept < RECENT_READS_MAX; i++) {
            if (!strcmp(list[i].path, path)) continue;
            ok = fprintf(f, "%c\t%s\n", list[i].comic ? 'c' : 'b', list[i].path) > 0;
            kept++;
        }
        if (fclose(f) != 0) ok = false;
    }
    heap_caps_free(list);
    if (!ok || (remove(RECENT_FILE), rename(RECENT_TMP, RECENT_FILE)) != 0) {
        remove(RECENT_TMP);
        ESP_LOGW(TAG, "write failed");
    }
}
