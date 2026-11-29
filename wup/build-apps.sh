#!/bin/sh
# Build only the distributable GamePad apps; no desktop encoder is needed.
set -eu
cd "$(dirname "$0")"
: "${WUP_SDK:?Set WUP_SDK to the pinned wup-homebrew checkout}"
PYTHON=${PYTHON:-python3}
if [ -n "${LLVM_BIN:-}" ]; then PATH="$LLVM_BIN:$PATH"; export PATH; fi
"$PYTHON" "$WUP_SDK/libwup/tools/wupbuild.py" companion
"$PYTHON" "$WUP_SDK/libwup/tools/wupbuild.py" motion_setup
