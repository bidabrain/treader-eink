#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
# 番茄小说的主机测试（带内存泄漏检查）。/ Host test of the Fanqie code, with leak checking.
# 冻结：只在电脑上跑，只写临时目录，不联网。/ Frozen: host-only, writing a temporary folder alone, no networking.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cjson=managed_components/espressif__cjson/cJSON
gcc -std=gnu11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -DTREADER_FANQIE=1 '-DFQ_CARD="card"' \
    -Itools/fanqie_stubs -Itools/opds_stubs -Imain/fanqie -Imain/book -Icomponents/treader_net/include \
    -Icomponents/tr_i18n/include -I"$cjson" tools/fanqie_host_test.c main/fanqie/fanqie_store.c main/fanqie/fanqie_net.c \
    components/tr_i18n/tr_i18n.c components/tr_i18n/tr_i18n_table.c "$cjson/cJSON.c" -lm -o "$tmp/test"
cd "$tmp" && ./test
