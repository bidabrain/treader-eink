#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 mindreset
# SPDX-License-Identifier: Apache-2.0
# 在仓库根目录运行；产物仅在build。/ Run from the repository root; artifacts stay in build.
# EPUB主机解压替身需要zlib开发包。/ The EPUB host inflate shim requires zlib development headers.
set -euo pipefail
mkdir -p build/book-tests
python tools/gen_book_fixtures.py
flags=(-std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -g -fsanitize=address,undefined -fno-omit-frame-pointer -Imain/book -Icomponents/tr_i18n/include)
gcc "${flags[@]}" -Itools/book_epub_stubs -Itools/zip_host_stubs tools/book_source_host_test.c main/book/book_source.c main/book/book_txt.c main/book/txt_index.c main/book/gbk.c main/book/text_enc.c main/book/book_epub.c main/book/toc_detect.c main/book/book_mobi.c main/book/zip_reader.c main/book/html_text.c main/book/html_css.c main/book/book_image.c tools/book_epub_stubs/book_jpegdec_host.c main/book/vendor/tjpgd.c -lz components/tr_i18n/tr_i18n.c components/tr_i18n/tr_i18n_table.c -o build/book-tests/source
gcc "${flags[@]}" -Itools/book_layout_stubs -Itools/book_source_host_stubs tools/book_layout_host_test.c main/book/book_layout.c main/book/hyphen_en.c components/tr_i18n/tr_i18n.c components/tr_i18n/tr_i18n_table.c -o build/book-tests/layout
gcc "${flags[@]}" -Itools/book_storage_stubs tools/book_storage_host_test.c main/book/book_progress.c -o build/book-tests/progress
gcc "${flags[@]}" -Itools/book_storage_stubs tools/reading_stats_host_test.c main/book/reading_stats.c -o build/book-tests/stats
gcc "${flags[@]}" -Itools/book_storage_stubs tools/book_store_host_test.c -o build/book-tests/store
gcc "${flags[@]}" tools/book_policy_host_test.c -o build/book-tests/policy
gcc "${flags[@]}" -Imain/book tools/page_cache_host_test.c main/book/page_cache.c -o build/book-tests/page_cache
gcc "${flags[@]}" -D_XOPEN_SOURCE=700 -Itools/book_epub_stubs -Itools/zip_host_stubs tools/txt_index_host_test.c main/book/txt_index.c main/book/book_txt.c main/book/gbk.c main/book/text_enc.c -o build/book-tests/txt_index
gcc "${flags[@]}" -Itools/opds_stubs tools/opds_host_test.c main/book/opds.c -o build/book-tests/opds
gcc "${flags[@]}" -Iboards/read-pico/components/read_pico_pmu/include tools/read_pico_battery_host_test.c boards/read-pico/components/read_pico_pmu/read_pico_battery.c -o build/book-tests/battery
gcc "${flags[@]}" -Itools/book_epub_stubs -Itools/zip_host_stubs tools/book_mobi_host_test.c main/book/book_mobi.c main/book/html_text.c main/book/html_css.c main/book/book_image.c tools/book_epub_stubs/book_jpegdec_host.c main/book/vendor/tjpgd.c -lz components/tr_i18n/tr_i18n.c components/tr_i18n/tr_i18n_table.c -o build/book-tests/mobi
# 调小单文件上限，让 long.azw3 的每个文件按片段分组。/ Shrink the file limit so long.azw3 groups each file by fragments.
gcc "${flags[@]}" -DMOBI_SMALL_PARTS -DPART_MAX=40000u -DGROUP_MAX=20000u -Itools/book_epub_stubs -Itools/zip_host_stubs tools/book_mobi_host_test.c main/book/book_mobi.c main/book/html_text.c main/book/html_css.c main/book/book_image.c tools/book_epub_stubs/book_jpegdec_host.c main/book/vendor/tjpgd.c -lz components/tr_i18n/tr_i18n.c components/tr_i18n/tr_i18n_table.c -o build/book-tests/mobi_groups
gcc "${flags[@]}" tools/hyphen_en_host_test.c main/book/hyphen_en.c -o build/book-tests/hyphen
build/book-tests/source build/book-fixtures/books/*.txt build/book-fixtures/books/*.epub tools/mobi_fixtures/*.mobi tools/mobi_fixtures/*.azw3
build/book-tests/layout
build/book-tests/progress
build/book-tests/stats
build/book-tests/store
build/book-tests/policy
build/book-tests/page_cache
txt_tmp=$(mktemp -d)
build/book-tests/txt_index "$txt_tmp"
rm -rf "$txt_tmp"
build/book-tests/opds
build/book-tests/battery
build/book-tests/hyphen
build/book-tests/mobi
build/book-tests/mobi_groups
gcc "${flags[@]}" -Itools/ui_gesture_stubs -Imain/ui tools/ui_gesture_host_test.c main/ui/ui_gesture.c -o build/book-tests/gesture
gcc "${flags[@]}" -ffunction-sections -fdata-sections -Wl,--gc-sections -Itools/ui_gesture_stubs -Imain/ui tools/ui_kit_host_test.c main/ui/ui_kit.c -o build/book-tests/ui_kit
build/book-tests/gesture
build/book-tests/ui_kit
gcc "${flags[@]}" -ffunction-sections -fdata-sections -Wl,--gc-sections -Itools/ui_gesture_stubs -Imain/ui tools/ui_blit_host_test.c main/ui/ui_kit.c -o build/book-tests/ui_blit
build/book-tests/ui_blit
mkdir -p build/book-tests/recent
gcc "${flags[@]}" -DRECENT_DIR=\"build/book-tests/recent\" -Itools/opds_stubs -Itools/book_storage_stubs -Imain/book tools/recent_reads_host_test.c main/book/recent_reads.c -o build/book-tests/recent_reads
build/book-tests/recent_reads
gcc "${flags[@]}" -Itools/html_text_stubs tools/html_text_host_test.c main/book/html_text.c main/book/html_css.c components/tr_i18n/tr_i18n.c components/tr_i18n/tr_i18n_table.c -o build/book-tests/html
build/book-tests/html
