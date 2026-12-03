#!/bin/sh
# Build only the distributable GamePad apps; no desktop encoder is needed.
set -eu
cd "$(dirname "$0")"
: "${WUP_SDK:?Set WUP_SDK to the pinned wup-homebrew checkout}"
PYTHON=${PYTHON:-python3}
if [ -n "${LLVM_BIN:-}" ]; then PATH="$LLVM_BIN:$PATH"; export PATH; fi
# The update channel the GamePad app checks: the one this build is for
# (DUALSCREEN_CHANNEL, as CI sets it; Nightly when nothing says).
if [ "${DUALSCREEN_CHANNEL:-nightly}" = release ]; then
    printf '#define DSWU_CHANNEL "release"\n' > companion/update_channel.h
else
    rm -f companion/update_channel.h
fi
"$PYTHON" "$WUP_SDK/libwup/tools/wupbuild.py" companion
"$PYTHON" "$WUP_SDK/libwup/tools/wupbuild.py" motion_setup
