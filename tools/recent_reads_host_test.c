/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：最近阅读顺序的主机测试：挪到最前、去重、书和漫画分开记、最多 12 项、最前面不变时不写卡、坏行跳过。
 * English: Host test for the recent order: move to front, no duplicates, books and comics kept apart, at most 12
 * entries, no card write when the first entry is unchanged, bad lines skipped.
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "recent_reads.h"

#define FILE_PATH RECENT_DIR "/recent.txt"

static int list(recent_read_t* out) { return recent_reads_list(out, RECENT_READS_MAX); }

int main(void) {
    recent_read_t r[RECENT_READS_MAX];
    remove(FILE_PATH);
    assert(list(r) == 0);

    recent_reads_touch("/sdcard/books/a.epub", false);
    recent_reads_touch("/sdcard/comics/s/01.cbz", true);
    recent_reads_touch("/sdcard/books/b.txt", false);
    assert(list(r) == 3);
    assert(!strcmp(r[0].path, "/sdcard/books/b.txt") && !r[0].comic);
    assert(!strcmp(r[1].path, "/sdcard/comics/s/01.cbz") && r[1].comic);
    assert(!strcmp(r[2].path, "/sdcard/books/a.epub"));

    // 再开一次旧的：挪到最前，不重复。/ Reopening an old one moves it to the front without a duplicate.
    recent_reads_touch("/sdcard/comics/s/01.cbz", true);
    assert(list(r) == 3 && r[0].comic && !strcmp(r[1].path, "/sdcard/books/b.txt"));

    // 最前面不变时不写卡：文件修改时间不变。/ No card write when the front is unchanged: the file time stays.
    struct stat st1, st2;
    assert(stat(FILE_PATH, &st1) == 0);
    sleep(1);
    recent_reads_touch("/sdcard/comics/s/01.cbz", true);
    assert(stat(FILE_PATH, &st2) == 0 && st1.st_mtime == st2.st_mtime);

    // 最多 12 项，最旧的掉出去。/ At most 12, the oldest drops out.
    for (int i = 0; i < 20; i++) {
        char p[64];
        snprintf(p, sizeof(p), "/sdcard/books/%02d.txt", i);
        recent_reads_touch(p, false);
    }
    assert(list(r) == RECENT_READS_MAX && !strcmp(r[0].path, "/sdcard/books/19.txt") &&
           !strcmp(r[RECENT_READS_MAX - 1].path, "/sdcard/books/08.txt"));

    // 坏行跳过。/ Bad lines are skipped.
    FILE* f = fopen(FILE_PATH, "w");
    fputs("x\t/bad\nb\t\nc\t/sdcard/comics/x.cbz\nb/no-tab\nb\t/sdcard/books/ok.txt\n", f);
    fclose(f);
    assert(list(r) == 2 && r[0].comic && !strcmp(r[1].path, "/sdcard/books/ok.txt"));

    // 太长或带换行的路径不记。/ Over-long paths or ones with a newline are not recorded.
    recent_reads_touch("/sdcard/books/a\nb.txt", false);
    assert(list(r) == 2 && r[0].comic);

    remove(FILE_PATH);
    puts("recent_reads host test passed");
    return 0;
}
