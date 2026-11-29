#!/bin/sh
# Keep patched x264 private: only the module entry point is exported.
set -eu
cd "$(dirname "$0")"
target=${WUPSTREAM_TARGET:-$(uname -s)}
case "$target" in
 windows|MINGW*|MSYS*)
   cross=${WUPSTREAM_CROSS_PREFIX:-x86_64-w64-mingw32-}
   CC=${CC:-${cross}gcc}; AR=${AR:-${cross}ar}
   WUPSTREAM_BUILD_DIR=${WUPSTREAM_BUILD_DIR:-$PWD/third_party/build/windows-x86_64} ;;
 *) CC=${CC:-cc}; AR=${AR:-ar}; WUPSTREAM_BUILD_DIR=${WUPSTREAM_BUILD_DIR:-$PWD/third_party/build/host} ;;
esac
export CC AR WUPSTREAM_BUILD_DIR
sh third_party/wupstream/build.sh
mkdir -p build/host
case "$target" in
 Darwin)
   printf '_dswp_get_api\n' > build/host/module.exports
   "$CC" -O2 -dynamiclib host/module.c "$WUPSTREAM_BUILD_DIR/libwupstream.a" \
     -Wl,-exported_symbols_list,build/host/module.exports -lpthread -lm \
     -o build/host/libdualscreen_gamepad.dylib ;;
 Linux)
   printf '{ global: dswp_get_api; local: *; };\n' > build/host/module.exports
   "$CC" -O2 -fPIC -shared host/module.c "$WUPSTREAM_BUILD_DIR/libwupstream.a" \
     -Wl,--version-script=build/host/module.exports -Wl,-Bsymbolic -lpthread -lm -ldl \
     -o build/host/libdualscreen_gamepad.so ;;
 windows|MINGW*|MSYS*)
   printf 'EXPORTS\n dswp_get_api\n' > build/host/module.def
   "$CC" -O2 -shared host/module.c build/host/module.def "$WUPSTREAM_BUILD_DIR/libwupstream.a" \
     -Wl,--exclude-all-symbols -static-libgcc -lws2_32 -lwinmm -lpthread -lm \
     -o build/host/dualscreen_gamepad.dll ;;
 *) echo 'The GamePad module supports desktop macOS, Linux and MinGW Windows.' >&2; exit 1 ;;
esac
