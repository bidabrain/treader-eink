#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
# 韩文两步式组字回归。/ Korean two-set composition regression.
set -euo pipefail
mkdir -p build
gcc -std=c11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -Icomponents/hangul_ime/include \
    tools/hangul_ime_host_test.c components/hangul_ime/hangul_ime.c -o build/hangul_ime_test
build/hangul_ime_test
