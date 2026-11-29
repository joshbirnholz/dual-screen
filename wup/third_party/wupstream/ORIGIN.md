# WUP Stream host library

From ravensclawx/wup-homebrew, commit
`a2d9e19c018dbba7610539aaf523a097a7db3a97`, `wup-stream/host/`.
The original standalone wup-stream repository was unavailable when this was added.

Copyright ravensclawx and contributors, GPL-3.0-or-later; see COPYING.
x264 is fetched at the revision in build.sh and retains its own COPYING file.
The GamePad-specific patch is upstream's, not a generic H.264 bitstream converter.

Local changes: build only the static library; harden allocation/initialization
failures and serialization; permit discovery only of this Dualscreen probe.
Track display phase gradually without deriving its frequency from short Wi-Fi
jitter windows, and log video scheduling lateness/keyframes. Apply the ordinary Dualscreen
media socket markings and macOS thread QoS; report send-gap and receiver
radio-policy diagnostics.
The sketch test derives from upstream's host/examples/sketch.c.

The private probe input feedback also carries menu-open and menu-visual state.
Those fields are snapshotted with controller input for the host-rendered menu;
HOME no longer requires native display/decoder transitions on the pad.

`drcverify.py` is recovered unchanged from the same commit's
`wup-stream/tools/drcverify.py`. It reconstructs the assumed H.264 headers
and checks the headerless GamePad stream using FFmpeg.
