#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
# 在仓库根运行：用真实页面代码在电脑上画 100%（出厂、演示页和 compare.sh 的基线）和正常 / 大 / 特大三档（115 / 130 / 145），写到 build/page-render/<页>/*.png 并打印检查结果。
# 用法：tools/page_render/run.sh [页名…]（默认全部 harness）。在 gcc 容器里跑：
#   docker run --rm -v "$PWD:/w" -w /w gcc:14 bash tools/page_render/run.sh all
# SRC_ROOT 指向另一份源码时（compare.sh 用）画那份代码；OUT 改输出目录。每个页面用自己的目标文件目录，可以同时跑。
# 界面语言默认中文、英文、韩文都画（LANGS="zh en ko"）：中文写到 OUT/<页>，其他写到 OUT/<语言>/<页>。
# Run from the repository root: draw real pages at the normal / large / largest sizes into
# build/page-render/<page>/*.png and print the checks. Usage: tools/page_render/run.sh [page…] (all harnesses by
# default), inside a gcc container as shown above. SRC_ROOT points at another source tree (compare.sh uses it); OUT
# changes the output directory. Each page builds in its own object directory, so pages can run at the same time.
# All three UI languages are drawn by default (LANGS="zh en ko"): Chinese into OUT/<page>, the others into
# OUT/<language>/<page>.
set -euo pipefail
SRC=${SRC_ROOT:-.}
OUT=${OUT:-build/page-render}
CJSON=$(dirname "$(find managed_components -name cJSON.h | head -1)")
INC="-Itools/page_render/stubs -Itools/page_render -I$CJSON -I$SRC/main -I$SRC/main/app -I$SRC/main/ui -I$SRC/main/font \
-I$SRC/main/apps -I$SRC/main/book -I$SRC/main/pico -I$SRC/main/factory"
# 驱动在 drivers/、板子自己的组件在 boards/*/components/；更早的源码（compare.sh 的基线）全在 components/。
# Drivers live in drivers/ and board components in boards/*/components/; older sources (compare.sh's baseline) keep
# everything in components/.
for d in "$SRC"/drivers/epdiy "$SRC"/components/epdiy; do [ -d "$d" ] && INC="$INC -I$d/src -I$d/include"; done
for d in "$SRC"/components/*/include "$SRC"/drivers/*/include "$SRC"/boards/*/components/*/include \
    managed_components/*/include; do [ -d "$d" ] && INC="$INC -I$d"; done
CFLAGS="-std=gnu11 -O1 -g -w -fno-pie -no-pie -DPAGE_RENDER_HOST ${HR_EXTRA_CFLAGS:-}"
COMMON="tools/page_render/page_render.c $SRC/main/ui/tr_ui.c $SRC/main/ui/ui_kit.c $SRC/main/ui/datamatrix.c \
$SRC/main/font/ttf_font.c $SRC/main/settings.c"
# 有界面翻译表的源码（2.0 起）才画多种语言；更早的（compare.sh 的基线）只有中文。/ Only sources with the UI
# translation table (2.0 on) draw several languages; older ones (compare.sh's baseline) are Chinese only.
LANGS=${LANGS:-zh en ko}
if [ -f "$SRC/components/tr_i18n/tr_i18n.c" ]; then
    COMMON="$COMMON $SRC/components/tr_i18n/tr_i18n.c $SRC/components/tr_i18n/tr_i18n_table.c"
else
    LANGS=zh
fi
pages=("$@")
if [ ${#pages[@]} -eq 0 ]; then
    for h in tools/page_render/harness_*.c; do pages+=("$(basename "${h%.c}" | sed 's/^harness_//')"); done
fi
for p in "${pages[@]}"; do
    OBJ="$OUT/obj-$p"
    # 番茄小说页只在番茄版里；FANQIE=1 时别的页也按番茄版画。/ The Fanqie page exists in the Fanqie edition only; FANQIE=1
    # draws the other pages as that edition too.
    edition=""
    { [ "$p" = fanqie ] || [ -n "${FANQIE:-}" ]; } && edition="-DTREADER_FANQIE=1 -I$SRC/main/fanqie -Itools/fanqie_stubs"
    mkdir -p "$OBJ"
    (cd main/assets && ld -r -b binary -o "../../$OBJ/builtin_ttf.o" builtin.ttf)
    OBJS="$OBJ/builtin_ttf.o"
    # Treader 2.0 logo 位图（旧基线没有就不链）。/ The Treader 2.0 logo bitmaps (skipped when the baseline lacks them).
    for lg in logo_v logo_h; do
        if [ -f "$SRC/main/assets/$lg.bin" ]; then
            (cd "$SRC/main/assets" && ld -r -b binary -o "$OLDPWD/$OBJ/$lg.o" "$lg.bin")
            OBJS="$OBJS $OBJ/$lg.o"
        fi
    done
    if [ -f "$SRC/main/assets/builtin_ko.ttf" ]; then
        (cd "$SRC/main/assets" && ld -r -b binary -o "$OLDPWD/$OBJ/builtin_ko_ttf.o" builtin_ko.ttf)
        OBJS="$OBJS $OBJ/builtin_ko_ttf.o"
    fi
    for f in $COMMON; do
        o="$OBJ/$(basename "${f%.c}").o"
        gcc $CFLAGS $INC -c "$f" -o "$o"
        OBJS="$OBJS $o"
    done
    extra=""
    # 基线源码里还没有的文件（compare.sh 画旧代码时）跳过。/ Files the baseline sources lack yet (compare.sh drawing
    # older code) are skipped.
    [ -f "tools/page_render/extra_$p.txt" ] && extra=$(sed "s#@SRC@#$SRC#g" "tools/page_render/extra_$p.txt" |
        while read -r f; do [ -f "$f" ] && echo "$f"; done)
    gcc $CFLAGS $INC $edition "tools/page_render/harness_$p.c" $extra $OBJS -lz -lm \
        -Wl,--unresolved-symbols=ignore-all -Wl,--wrap=tr_tab_bar -Wl,--wrap=tr_fit -Wl,--wrap=ttf_draw_text_px \
        -Wl,--wrap=ttf_draw_text_px_bw -Wl,--wrap=tr_icon -Wl,--wrap=tr_icon_on -Wl,--wrap=time -Wl,--wrap=tr_pager -o "$OBJ/render"
    for lang in $LANGS; do
        dest="$OUT"
        [ "$lang" = zh ] || dest="$OUT/$lang"
        mkdir -p "$dest"
        PR_LANG=$lang "$OBJ/render" sdcard/fonts/ChillDuanSansVF.ttf "$dest"
    done
done
