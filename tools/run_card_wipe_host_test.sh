#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
# 重置清卡的主机测试。/ Host test of the reset's card clearing.
# 冻结：只在电脑上跑，只碰临时目录。/ Frozen: host-only, touching a temporary folder alone.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir "$tmp/card"
cc -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -Imain/book \
    tools/card_wipe_host_test.c main/book/card_wipe.c -o "$tmp/test"
"$tmp/test" "$tmp/card"
