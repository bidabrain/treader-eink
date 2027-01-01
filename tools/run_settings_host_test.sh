#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
# 设置默认值测试，在仓库根运行。/ Settings defaults test; run from the repository root.
set -euo pipefail
out=build/settings-test
mkdir -p "$out"
inc="-Itools/page_render/stubs -Imain -Imain/app -Imain/ui"
for d in components/*/include; do inc="$inc -I$d"; done
gcc -std=gnu11 -g -w -fno-pie -no-pie $inc tools/settings_host_test.c main/settings.c components/tr_i18n/tr_i18n.c components/tr_i18n/tr_i18n_table.c \
    -Wl,--unresolved-symbols=ignore-all -o "$out/test"
run() { nv="$out/$1"; shift; rm -f "$nv"; for s in "$@"; do "$out/test" "$s" "$nv"; done; }
run new fresh still change own reset still plain old
run used upgrade old
