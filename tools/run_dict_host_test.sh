#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
# 查词引擎的主机测试，用 sdcard/dict/ 里的字典；需要 zlib 开发头文件。
# Host test of the lookup engine using the dictionaries in sdcard/dict/; needs the zlib development headers.
# 冻结：只在电脑上跑。/ Frozen: host-only.
set -euo pipefail
export UBSAN_OPTIONS=halt_on_error=1
cd "$(dirname "$0")/.."
rm -rf build/dict-test
mkdir -p build/dict-test/real
cp -r sdcard/dict/* build/dict-test/real/
rm -f build/dict-test/real/*/*.tdx
cc -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
    -Itools/book_epub_stubs -Itools/zip_host_stubs -Imain/book tools/dict_host_test.c main/book/dict.c -lz -o build/dict-test/test
build/dict-test/test > build/dict-test/asan.log || { cat build/dict-test/asan.log; exit 1; }
# 不带 sanitizer 再跑一遍：这样 mallinfo2 数的才是真的占用。/ Run again without sanitizers so mallinfo2 counts real usage.
rm -rf build/dict-test/[a-d]-* build/dict-test/real/*/*.tdx
cc -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -O1 -Itools/book_epub_stubs -Itools/zip_host_stubs -Imain/book \
    tools/dict_host_test.c main/book/dict.c -lz -o build/dict-test/plain
build/dict-test/plain
