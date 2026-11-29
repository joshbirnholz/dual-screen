#!/bin/sh
# Standalone native sender for Linux or macOS. No GamePad SDK is required.
set -eu
cd "$(dirname "$0")"
mkdir -p build/host
sh third_party/wupstream/build.sh
${CC:-cc} -O2 -Wall -Wextra -Ithird_party/wupstream \
    host/sketch.c host/menu_render.c host/fonts.c \
    third_party/build/host/libwupstream.a -lpthread -lm -o build/host/dualscreen-gamepad-probe
