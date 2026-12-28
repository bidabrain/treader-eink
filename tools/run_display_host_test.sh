#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 mindreset
# SPDX-License-Identifier: Apache-2.0
# 编译真实显示出口，只替换硬件边界。/ Compile the production display path, replacing hardware boundaries only.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build/book-tests
cc -std=c11 -Wall -Wextra -Werror -g -fsanitize=address,undefined \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -Itools/display_host_stubs -Icomponents/tr_board/include -Imain -Imain/app \
    tools/display_host_test.c main/display.c boards/read-pico/components/board/panel.c -o build/book-tests/display
build/book-tests/display
# 再按刷完马上断电的板子（Metalio）编一次。/ Once more as a board that powers down after each update (Metalio).
cc -std=c11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -DBOARD_RAILS_IDLE_MS=0 \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -Itools/display_host_stubs -Icomponents/tr_board/include -Imain -Imain/app \
    tools/display_host_test.c main/display.c boards/read-pico/components/board/panel.c -o build/book-tests/display_off
build/book-tests/display_off
