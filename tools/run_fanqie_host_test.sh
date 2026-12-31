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
flags=(-std=gnu11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -DTREADER_FANQIE=1 '-DFQ_CARD="card"'
    -Itools/fanqie_stubs -Itools/opds_stubs -Imain/fanqie -Imain/book -Icomponents/treader_net/include
    -Icomponents/tr_i18n/include -I"$cjson")
i18n=(components/tr_i18n/tr_i18n.c components/tr_i18n/tr_i18n_table.c)
data=(main/fanqie/fanqie_store.c main/fanqie/fanqie_sync.c)
jobs=(main/fanqie/fanqie_net.c main/fanqie/fanqie_account.c main/book/book_txt.c main/book/txt_index.c main/book/text_enc.c main/book/gbk.c)
libs=("$cjson/cJSON.c" -lm)
gcc "${flags[@]}" tools/fanqie_sync_host_test.c "${data[@]}" "${libs[@]}" -o "$tmp/sync" &
gcc "${flags[@]}" tools/fanqie_host_test.c "${data[@]}" "${jobs[@]}" "${i18n[@]}" "${libs[@]}" -o "$tmp/test" &
gcc "${flags[@]}" tools/fanqie_account_host_test.c "${data[@]}" "${jobs[@]}" "${i18n[@]}" "${libs[@]}" -o "$tmp/account" &
for job in $(jobs -p); do wait "$job"; done
for t in sync test account; do (mkdir "$tmp/$t.d" && cd "$tmp/$t.d" && "../$t"); done
