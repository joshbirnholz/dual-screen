#!/bin/sh
# Build the private GamePad encoder; CC/AR and a cross prefix may target MinGW.
set -eu
cd "$(dirname "$0")"
target=${WUPSTREAM_TARGET:-$(uname -s)}
case "$target" in
  windows|MINGW*|MSYS*)
    cross=${WUPSTREAM_CROSS_PREFIX:-x86_64-w64-mingw32-}
    CC=${CC:-${cross}gcc}; AR=${AR:-${cross}ar}
    B=${WUPSTREAM_BUILD_DIR:-../build/windows-x86_64}
    set -- --host=x86_64-w64-mingw32 --cross-prefix="$cross" ;;
  *) CC=${CC:-cc}; AR=${AR:-ar}; B=${WUPSTREAM_BUILD_DIR:-../build/host}; set -- ;;
esac
export CC AR
mkdir -p "$B"; B=$(cd "$B" && pwd); X=$B/x264
if [ ! -f "$X/libx264.a" ] || [ ! -f "$X/.dualscreen-pic" ]; then
  if [ ! -d "$X/.git" ]; then
    git init -q "$X"
    git -C "$X" fetch -q --depth 1 https://code.videolan.org/videolan/x264.git b35605ace3ddf7c1a5d67a2eb553f034aef41d55
    git -C "$X" checkout -q FETCH_HEAD
    git -C "$X" apply "$PWD/x264-drh-mode.patch"
  fi
  ASM=; case "$(uname -m)" in x86*|i?86|amd64) command -v nasm >/dev/null || ASM=--disable-asm;; esac
  (cd "$X" && ./configure "$@" --enable-pic --enable-static --disable-cli --disable-opencl --bit-depth=8 $ASM &&
    make -j"${WUP_JOBS:-4}" libx264.a && touch .dualscreen-pic)
fi
"$CC" -O2 -fPIC -Wall -I"$X" -c wupstream.c -o "$B/wupstream.o"
cp "$X/libx264.a" "$B/libwupstream.a"
"$AR" rs "$B/libwupstream.a" "$B/wupstream.o"
printf 'built %s/libwupstream.a\n' "$B"
