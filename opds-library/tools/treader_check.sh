#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：用 Treader 固件的 OPDS 解析器检查测试存下的目录页（tests/test_app.py 在设了 OPDS_FEED_DIR 时存）。
# English: Check the catalog pages saved by the tests (tests/test_app.py, with OPDS_FEED_DIR set) using the Treader
# firmware's OPDS parser.
set -euo pipefail
feeds="${1:?usage: treader_check.sh <feed dir>}"
root="$(cd "$(dirname "$0")/../.." && pwd)"
out="$(mktemp -d)"
gcc -std=c11 -Wall -Wextra -I"$root/tools/opds_stubs" -I"$root/main/book" \
  "$root/opds-library/tests/treader_feed_check.c" "$root/main/book/opds.c" -o "$out/check"
"$out/check" \
  "$feeds/root.xml" nav "$feeds/authors.xml" nav "$feeds/comics.xml" nav \
  "$feeds/recent.xml" acq "$feeds/books.xml" acq "$feeds/author.xml" acq \
  "$feeds/series.xml" acq "$feeds/singles.xml" acq "$feeds/search.xml" acq
