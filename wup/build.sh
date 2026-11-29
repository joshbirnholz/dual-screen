#!/bin/sh
# Build the hardware test sender and a .wup using an explicitly selected SDK.
set -eu
cd "$(dirname "$0")"
: "${WUP_SDK:?Set WUP_SDK to a wup-homebrew checkout (containing libwup)}"
PYTHON=${PYTHON:-python3}
sh build-host.sh
# Put the SDK's clang and linker first; macOS's system clang cannot link ARM ELF.
LLVM_BIN=${LLVM_BIN:-/opt/homebrew/opt/llvm/bin}
if [ -d "$LLVM_BIN" ]; then PATH="$LLVM_BIN:$PATH"; export PATH; fi
if [ -d /opt/homebrew/opt/lld/bin ]; then PATH="/opt/homebrew/opt/lld/bin:$PATH"; export PATH; fi
"$PYTHON" "$WUP_SDK/libwup/tools/wupbuild.py" probe

sh build-apps.sh
