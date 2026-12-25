#!/bin/sh
set -eu
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
  -Itools/app_loop_stubs -Imain/app -Imain/ui -Imain/book -Itools/ui_gesture_stubs \
  -include main/perf_diag.h -DAPP_TOUCH_HOST_TEST tools/app_loop_host_test.c main/app/app_loop.c main/app/app_touch.c main/ui/ui_gesture.c \
  -o "$out/test"
"$out/test"
cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
  -Itools/app_loop_stubs -Imain/app -Imain/ui -Itools/ui_gesture_stubs \
  tools/ui_menu_host_test.c main/ui/ui_menu.c boards/read-pico/components/board/keys.c -o "$out/menu"
"$out/menu"
