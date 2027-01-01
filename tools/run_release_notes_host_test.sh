#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
# 更新内容从 CHANGELOG 到设备的测试，在仓库根运行。/ Test of the changes from CHANGELOG to device; run from the repository root.
set -euo pipefail
out=build/release-notes-test
mkdir -p "$out"
python3 tools/release_notes.py 9.9.9 > "$out/notes.md"
gcc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -Icomponents/treader_net \
    tools/release_notes_host_test.c components/treader_net/notes.c -o "$out/test"
"$out/test" "$out/notes.md"
