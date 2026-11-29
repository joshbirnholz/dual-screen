#!/usr/bin/env bash
# Run an updated Linux host with the GamePad exposed as a capture device.
set -euo pipefail
if [ "$#" -eq 0 ]; then
    echo "Usage: bash wup/run-with-microphone.sh ./build/dualscreen [arguments...]" >&2
    exit 1
fi
command -v pactl >/dev/null || { echo "pactl is needed to create the GamePad microphone source." >&2; exit 1; }
task_mic_dir=$(mktemp -d "${XDG_RUNTIME_DIR:-/tmp}/dualscreen-gamepad-mic.XXXXXX")
task_mic_fifo="$task_mic_dir/capture"
mkfifo -m 600 "$task_mic_fifo"
task_mic_module=
cleanup() {
    if [ -n "$task_mic_module" ]; then pactl unload-module "$task_mic_module" >/dev/null 2>&1 || true; fi
    rm -f "$task_mic_fifo"
    rmdir "$task_mic_dir" 2>/dev/null || true
}
trap cleanup EXIT
task_mic_module=$(pactl load-module module-pipe-source \
    "file=$task_mic_fifo" source_name=dualscreen_gamepad \
    'source_properties=device.description="Dualscreen GamePad"' \
    format=s16le rate=48000 channels=1 channel_map=mono)
echo 'GamePad microphone: select "Dualscreen GamePad" as the input device in Cemu.'
echo 'The microphone source is removed when this host exits.'
DUALSCREEN_GAMEPAD_MIC_FIFO="$task_mic_fifo" "$@"
