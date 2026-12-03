# Wii U GamePad companion

The receiver-only companion runs on the GamePad itself using [libwup](https://github.com/ravensclawx/wup-homebrew). It receives games from updated desktop Dualscreen hosts and does not host or emulate games. Support for the other hosting platforms remains in progress.

**Current status: GamePad v0.8.27, host build 301 and Cemu build 61 passed real-game camera testing on wired SteamOS.** The latest Nintendo Land session had smooth game video and camera input with no crashes or unexpected disconnects. Audio, touch, controls, HOME, responsive motion, controller ownership/rebinding and microphone input were confirmed in earlier hardware tests. GamePad v0.8.13 adds native self-updates.

Version 0.8 uses the normal companion picker layout, discovers and assembles game icons, includes the app's Homebrew Menu icon, and draws Nintendo button artwork in tappable control guides. Games and streamed menus are filtered to the GamePad's resolution before encoding. The host renders a separate menu view with the GamePad screen icon, the GamePad's reported battery, and Nintendo button prompts. The decoder timing and two-frame cushion are unchanged.

The private encoder module builds for desktop Linux, macOS and Windows (MinGW). SteamOS and Windows nightly downloads include it; Android, iOS and Switch host encoding remains unfinished. A host without the module refuses the connection with an explanation. This is not yet the promised support for every hosting platform. The old hardware-test app and sender remain separate for comparisons.

## Install from the nightly release

Update the SteamOS or Windows host through **Settings → System → Check for Updates**. Its download includes the GamePad encoder module, so a separate source build is not needed.

Download [the GamePad companion](https://github.com/joshbirnholz/dual-screen/releases/download/nightly/dualscreen-gamepad.wup) and copy it to `/apps/dualscreen.wup` with the Homebrew Menu's FTP server. Motion initializes automatically from the GamePad's factory values at each launch. No separate setup app or calibration file is required. [Motion Setup](https://github.com/joshbirnholz/dual-screen/releases/download/nightly/dualscreen-gamepad-motion-setup.wup) is an optional troubleshooting utility. No firmware is bundled or replaced.

Install v0.8.13 or later manually once to enable self-updates. On later launches the
GamePad checks the nightly release over HTTPS in the background and offers **OK** (update) or **Back**
when a newer GamePad version is available. Home opens immediately; only an available update opens a prompt, while Home
is idle. Failed or offline checks stay silent. Downloads and installation run
only after choosing Update, before connecting to a host. From v0.8.16, the background worker requests network time when no clock was
handed over by the Homebrew Menu, then retries transient connection failures. From v0.8.23, when the network blocks
NTP it takes the time from a plain HTTP Date header instead (as the Homebrew Menu does), so the check no longer gives up
with no clock (`status=-2` in the log).
Certificate verification stays enabled. Checks record their clock/HTTP/TLS result
in `/apps/dualscreen-update.log` when Home is idle; the network worker does not write
flash during a game stream. If an older app never offers an update, install
v0.8.16 manually once to receive this recovery behavior. The download is staged
beside the installed app, checked against the release SHA-256 and its package
header, then atomically replaces that app. Cancellation or a failed check keeps
the installed app. After an update, reopen Dualscreen from the Homebrew Menu.
CI publishes the native package and its update manifest together.

## Normal-host integration test (v0.8)

Build an updated host and its private encoder module:

```sh
cmake -S . -B build
cmake --build build --target dualscreen -j4
sh wup/build-module.sh
```

Place `wup/build/host/libdualscreen_gamepad.so` (Linux) or `libdualscreen_gamepad.dylib` (macOS) beside the host executable. Alternatively, set `DUALSCREEN_GAMEPAD_MODULE` to its absolute path. `tools/build-steamos.sh` now builds and copies the module beside its normal host executable. On macOS, the root desktop/test build additionally needs `-DDUALSCREEN_PORTABLE=OFF`.

Build the GamePad apps using the SDK command below. Copy **`wup/build/apps/dualscreen.wup`** to the GamePad, launch it, and choose a host running a game. A connects; B leaves the picker. Both devices must use this updated build: the normal protocol is now version 28, which prevents older hosts from mistaking raw GamePad video for ordinary H.264.

The host composes the selected companion layout into 854×480 video and maps touch through the same placement and rotation. HOME opens/closes the host menu; D-pad/A/B work its pages; + opens Settings, X and Y are the menu's X and Y (Identify and Change Order on a Wii U's Controls), and touch operates the streamed host UI. Game buttons go through the game's Button Mapping on the host, as any controller's do. Disconnect leaves the GamePad app through normal kernel teardown. Keep Ethernet on the host for the first real-game test. Verify gameplay, both sticks, audio, layout changes, touch, HOME/Continue and Disconnect. Motion uses timestamped raw input and factory calibration read directly into memory before networking and video start. Version 0.8.10 does not read or write `/dualscreen-motion.dat`; it reads the correct EEPROM records with the validated staged-command timing at every launch. Factory records must pass CRC and scale validation, and input polling must advance before the host picker opens. The optional Motion Setup utility remains available for troubleshooting; it writes a detailed report to `/dualscreen-motion-setup.log`. Factory reading and saving were confirmed on hardware with v0.8.9; integrated initialization and physical motion direction/sensitivity still need hardware verification.

To record motion axes, hold **L + R while opening Dualscreen** (v0.8.11). Follow the nine timed poses and rotations on screen, then retrieve `/dualscreen-motion-test.csv` through the Homebrew Menu's FTP server. This optional diagnostic runs before networking and video, so it can measure motion without a game connection; it writes a measurement log, not a calibration file. Ordinary startup still reads factory values into memory only.

Version 0.8.11 stops the decoder through its empty-frame rejection path before submitting a keyframe, keeping video open. This avoids the pinned kernel's keyframe copy occurring while the decoder can still read the overwritten ring. The v0.8.11 hardware retest still produced a decoder failure; this ordering fix alone did not resolve the lockup. The matching v0.8.12 host now applies the axes measured from the completed guided recording. For the streaming retest, keep the PC on Ethernet with Wi-Fi disabled. If launching through Steam, set its launch options to `WUPSTREAM_DEBUG=1 %command% > /home/deck/dualscreen-gamepad-stream.log 2>&1`; this captures the private encoder/receiver diagnostics that are not part of `dualscreen.log`. Send that file if the lockup recurs.

With v0.8.5 on both ends, **Settings → General → GamePad Brightness** appears only while a compatible real GamePad is connected. Pad buttons or touch adjust its physical backlight from 5–100% for the current session; leaving the app restores the Homebrew Menu level. Controller notices and other Dualscreen corner alerts are composited into the GamePad feed during gameplay and menus. Version 0.8.12 restores recovery-on-request rather than periodically restarting a healthy decoder. Four failed decoder submissions within 1.5 seconds end the session before a prolonged recovery loop; debug logs include engine and ring state. This contains the observed failure but does not establish that the underlying decoder fault is fixed. The measured motion axes are corrected in the matching host build; gyro gain units still need verification.

### Remote Start

Enable **Remote Start** on the PC, then join a running game from the updated GamePad app once. The normal host grants the same pairing token it gives other companions; the GamePad saves it in its own filesystem. Reopen Dualscreen: games from paired computers appear automatically as icons along the bottom of Home. There is no separate Remote Start menu. The GamePad requests the 32 most recently played games per PC and shows up to 16 Quick Start tiles across paired computers. It can retry a paired PC at its saved address when UDP discovery is unavailable. Unavailable libraries are hidden without status or error messages on Home. Press Down from the last host to reach the icons, Left/Right to move among them, and Up to return to the host list; touch works too. Choosing an icon opens a confirmation popup on Home. A paired sleeping computer can be woken with its advertised hardware addresses. Starting a different game while one is running requires confirmation before closing it. After launch, the GamePad joins the matching game beacon automatically.

### TV remote

From v0.8.21, the GamePad's TV button on Home opens a TV remote (from v0.8.22 also during a game: video closes while it is open, the stream keeps running with game input withheld, and video reopens on the host's next keyframe; + and - are Volume Up and Down) (Hisense, Insignia, LG, Roku, Samsung, Sony, TCL, Toshiba or Vizio; tap the brand to change it). It sends through the GamePad's infrared port, which needs Homebrew Menu 2.5.0 or later; older ones show a notice instead. The choice is kept in `/dualscreen-tv-remote.dat`. `wup/tests/picker_preview.c` renders it (`tv`, `tv-numbers`, `tv-remotes`) without a GamePad.

### Microphone

The GamePad records 48 kHz mono PCM when requested. Compatible libretro cores receive it through the standard microphone interface at their requested sample rate. While the GamePad is connected, supported melonDS cores switch from synthesized blow noise to recorded microphone input; disconnect restores the previous blow/hold behavior.

For Wii U games, update both Dualscreen and its Cemu build. A connected
GamePad's microphone feeds Cemu automatically through the game connection,
including when Dualscreen is launched from Steam. No audio-device selection or
launcher script is required. Disconnecting the GamePad restores Cemu's ordinary
configured input. This works on the supported Linux and Windows hosts; the
existing GamePad app remains compatible. Physical capture quality still needs
hardware verification.

The optional `wup/run-with-microphone.sh` helper remains available for older
Linux Cemu builds that lack direct microphone support. It exposes a temporary
**Dualscreen GamePad** capture source, selected in Cemu's audio input settings.

The decoder pacing, two-frame cushion, fragment repair and audio reorder buffer come from the validated probe. The private module exposes only a versioned function table; its patched x264 symbols are hidden so they cannot replace a normal host's FFmpeg/x264 implementation. Audio is resampled to 48 kHz and sent from a separate 5 ms clock with bounded buffering; the host's UI sounds are mixed into that stream.

Focused software verification:

```sh
sh wup/test.sh
cmake --build build --target test_gamepad_wire gamepad_host_driver test_protocol test_session -j4
ctest --test-dir build -R '^(test_protocol|test_session|test_gamepad_wire)$' --output-on-failure
python3 wup/tests/session_smoke.py
python3 wup/tests/remote_start_smoke.py
```

The loopback test runs the actual C discovery/control client against `HostSession` and the real private encoder, with a UDP decoder stub. It checks joining, game controls, host-menu actions, continuous menu video, audio packets and disconnect. It does not validate the hardware decoder or the host's GPU menu readback. The Remote Start test uses the actual launch service and checks persisted pairing, the game list, icon decoding and an authorized launch. The core test checks microphone handle/state lifecycle and delivery at a requested 16 kHz rate. The wire test checks the GamePad's packet encoder against the ordinary C++ protocol and verifies bounded beacon parsing and touch mapping.


Real-GamePad testing with the x86-64 Linux sender over Ethernet produced 2,945 frames (about 49 seconds) with one initial keyframe, no recovery requests, decoder stops/rejections, retransmissions, skipped refreshes, late video sends, audio underruns or reorder-buffer overruns. Video send gaps were 16.7 ms; the largest arrival gap was 24 ms, and queued audio stayed around 35–40 ms. The user reported no visible or audible issues. Keep this v0.6 path as the known working baseline.

The Mac-over-Wi-Fi run remained unstable, with repeated decoder stops, audio interruptions and visible vertical wrapping. The supplied recording shows bottom button indicators reappearing higher on the display. The wired result establishes that this behavior is not inevitable for the GamePad decoder, but does not identify its exact cause: CPU, OS and the sending network connection all changed. A mostly static drawing probe also does not establish performance for busy game content or every hosting platform.

Version **0.6 streams the test menu from the host**. HOME/Continue change only input/menu state while video stays open; the app no longer stops/reopens the decoder or switches its memory into native menu drawing. Real-GamePad testing confirms HOME works again with this streamed-menu path. The red-screen trigger is avoided in that test; the underlying SDK fault has not been diagnosed. Disconnect now ends the test app and returns to the Homebrew Menu through normal libwup/kernel cleanup, rather than drawing a waiting screen after stopping video.

A solid red screen is the kernel's fatal-fault screen. HOME cannot dismiss it. Hold Power until the GamePad turns off, then restart it.

## Hardware probe (v0.6)

1. Use wup-homebrew **2.x**, with its standalone kernel and current video API. Version 1 ran around Nintendo's firmware and is not compatible with this build. Connect to Wi-Fi in the Homebrew Menu.
2. Copy `build/apps/dualscreen_hardware_test.wup` to `/apps/dualscreen_hardware_test.wup` over the Homebrew Menu's FTP File Sharing, or use its Netloader:

   ```sh
   python3 "$WUP_SDK/libwup/tools/wuplink.py" build/apps/dualscreen_hardware_test.wup
   ```

   For Netloader, press Y in the Homebrew Menu first.
3. Open **Dualscreen Hardware Test** on the GamePad. On the Mac that built it, run:

   ```sh
   ./build/host/dualscreen-gamepad-probe
   ```

   Discovery uses UDP broadcast. If it cannot find the pad, supply its IP:

   ```sh
   ./build/host/dualscreen-gamepad-probe 192.168.1.50
   ```

4. Draw on the screen. The picture is held and encoded on the computer, so the line follows a complete input/video round trip. A steady 440 Hz tone sounds while touching; moving vertically does not change its pitch. Left/Right change the ink; Up/Down change brush size. X clears the page and briefly rumbles. The dots at the bottom show buttons; two dots at the right show the sticks.
5. Press HOME to open the **streamed** test menu. Choose **Continue** with A or touch; B or HOME also resumes. These actions leave the decoder and media stream running. **Disconnect to Homebrew Menu** ends the GamePad test app and closes the Mac sender. Reopen the test app to connect again. B on the initial waiting screen returns to the Homebrew Menu.

Please report whether the picture is correct, drawing feels responsive, sound works, both sticks/buttons respond, and HOME/Continue and Disconnect avoid the red screen. A photo or description of any corruption helps distinguish bitstream errors from network loss.

The test is 854×480 at approximately 59.94 Hz, CRF 18 with a 10 Mbit/s ceiling. The sender holds a two-frame cushion to avoid starving the hardware decoder; this is a starting point for measurement, not a final latency claim. It repeats the latest picture at each refresh if the source stalls. To try a lower network load:

```sh
WUPSTREAM_KBPS=6000 ./build/host/dualscreen-gamepad-probe
```

Audio is generated on a separate 48 kHz sample clock in 5 ms chunks, so a repeated or delayed picture does not interrupt the test tone. Display-phase corrections are limited to 100 microseconds per feedback window; network jitter no longer adjusts the nominal refresh frequency.

For streamed-menu version **0.6**, replace the installed `.wup` as well as rebuilding the Mac sender. First test HOME, Continue and Disconnect. Capture `GamePad live:` lines if the red screen returns. The Mac sender must also be restarted with the new executable for the streamed menu to work. The startup message must say `GamePad receiver v0.6`. To inspect receiver and host timing statistics:

```sh
WUPSTREAM_DEBUG=1 ./build/host/dualscreen-gamepad-probe
python3 "$WUP_SDK/libwup/tools/wuplog.py"
```

The sender applies the same DSCP marking and macOS video service class as normal Dualscreen sessions, and raises only its own media threads' QoS. Startup should print `Mac media priority: IP=set Wi-Fi service=set` on macOS. Version 0.6 makes no direct radio-control calls. The experimental ioctl queries timed out on the installed firmware. Radio settings are left to the homebrew kernel.

The receiver reports once a second while `WUPSTREAM_DEBUG=1`:

- `recovery` / `repair`: application video resets and requested packet pieces.
- `decode-reject` / `decoder-stop`: frames the SDK refused and transitions into hardware keyframe-needed state. Menu reopening is excluded from the hardware stop count.
- `video-queue` / `video-gap` / `loop-gap`: hardware queued frames, largest video packet arrival gap and largest active receiver-loop gap in milliseconds.
- `audio-missing` / `audio-overrun` / `audio-empty`: audio packet gaps replaced with silence, bounded reorder-buffer resets and playback queue underrun transitions.
- `audio-queue`: playback queue depth in milliseconds, including the SDK's startup lead. The small reorder buffer defers writes when this queue is full; it no longer drops every packet above the target depth.
- `menu`: 1 while the streamed menu is open. Video decoding and audio packet handling continue, so this state should not itself cause a decoder restart.

Each `GamePad live:` row is followed by `Mac delivery:`. `video-send-gap` and `audio-send-gap` measure the largest intervals between source sends in milliseconds, so they can be compared with GamePad arrival gaps. Version 0.6 prints `receiver-mode=streamed-menu kernel-api=N`, identifying the menu path and installed kernel API version. Capture both rows together.

Counters are cumulative within the running test app. After Disconnect, the Mac also prints audio scheduling hitches, video keyframes, skipped refreshes, late video sends and worst send lateness. Include several live lines captured while drawing, plus the final lines, when reporting remaining freezes or crackling.

## Build

Use a current wup-homebrew checkout, tested against revision `d74e60bfa010a9ebf6c5566281ddf2331c61060e` (2.9.0). Needs LLVM/Clang, LLD, Python with Pillow and Meson, Ninja, Git, make and a host C compiler. The script builds a native test sender on macOS/Linux; Windows and console encoder integration are future work. The first build downloads the SDK's pinned dependencies and patched x264 source.

```sh
export WUP_SDK=/absolute/path/to/wup-homebrew
# Set PYTHON to your virtual environment's Python if needed.
sh build.sh
sh test.sh
python3 tests/sender_smoke.py
```

Artifacts: `build/apps/dualscreen.wup`, `build/apps/dualscreen_hardware_test.wup` and `build/host/dualscreen-gamepad-probe`. Build products are ignored by Git. The receiver uses about 600 KiB of fixed reassembly storage, rejects oversized and malformed fragments, requests missing pieces, and falls back to a keyframe after a 45 ms repair deadline. The SDK owns the decoder/display buffers.

## SteamOS / Linux Ethernet comparison

The host-only sender needs no GamePad SDK:

```sh
sh build-host.sh
```

A prebuilt **x86-64 Linux** package is at `build/packages/dualscreen-gamepad-probe-linux-x86_64.tar.gz`. It contains a static musl binary, `run.sh`, licenses and corresponding source. Keep the GamePad v0.6 app. On the SteamOS PC, connect Ethernet, disable its Wi-Fi for the comparison, extract the archive in your home folder and run `./run.sh` in Desktop Mode. Stop the Mac sender and reopen the GamePad test before connecting the PC. An IP argument bypasses discovery: `./run.sh <GamePad-IP>`.

The sender is cross-compiled and its ELF architecture, static linkage, archive hashes and executable permissions have been checked. The user subsequently verified it on a real SteamOS PC over Ethernet with no reported issues in the roughly 49-second probe run described above. The legacy `Mac delivery:` label describes the current sender, including on Linux. `Wi-Fi service=unavailable` is expected on Linux because that particular service-class socket option is Apple-specific; IP traffic marking still applies. Changing the computer also changes CPU/OS, so this is a useful comparison rather than a test changing only the Mac's Wi-Fi connection.

`build-linux-static.py` preserves the Zig 0.14.1 + NASM cross-build recipe. Native Linux builds need a compiler, make, Git and optionally NASM for optimized x86 assembly. SteamOS users should use the prebuilt package or a development container rather than modify the read-only OS.

## Software bitstream validation

The recovered upstream checker reconstructs the headers the GamePad decoder assumes, then uses FFmpeg to decode the stream. Run it against a loopback capture:

```sh
DSWP_BITSTREAM_DUMP="$PWD/build/tests/probe.h264" python3 tests/sender_smoke.py
python3 third_party/wupstream/drcverify.py build/tests/probe.h264 - 854 480
```

The current capture decoded all 308 encoded frames without errors, including menu changes. Sampled decoded images showed stable screen geometry. This narrows the investigation toward delivery/recovery and the device display path; it does not establish the hardware cause. With `-` as the source, the checker's printed PSNR compares the decoded file to itself and is not a quality measurement.

## Remaining work

- Validate v0.8's physical motion axes/gain, microphone, picker interactions and separate menu rendering on the real GamePad.
- Confirm the new Linux build and busy-game scaling cost, preserving the verified low-latency transport.
- Package and measure the specialized encoder on Windows, mobile and console hosts. Desktop results do not establish those devices' CPU budget.
- Home keeps up to 16 game shortcuts across six paired computers, with six icons visible at once. Each computer's background library reply is bounded to 128 games / 128 KiB. Visible icons and shortcuts are cached locally for sleeping computers. Test larger libraries, revocation and wake behavior; wake relays and grouping duplicate games across computers remain future work.
- Native picker fonts currently cover ASCII. Expand glyph coverage for non-Latin game titles.

The old hardware probe still uses its separate test discovery. The normal companion negotiates a GamePad media capability over Dualscreen's standard session, and Remote Start uses the existing authenticated service and pairing rules.

The SDK and recovered WUP Stream source are GPL-3.0-or-later. See `third_party/wupstream/ORIGIN.md` and `COPYING`; the SDK's Inter font retains its SIL Open Font License. Preserve corresponding source and notices when distributing the binary.

## Camera input

GamePad v0.8.15 and updated desktop/Cemu builds forward the physical camera automatically when a Wii U game opens it. Capture stops when the game closes its camera or the GamePad disconnects. There is no camera setup utility, virtual capture device, or saved image file. Update all three components before testing a game that uses the camera; older GamePad apps keep their existing streaming behavior without camera capture.

Camera images now reach Nintendo Land on hardware, but a subsequent GamePad disconnect and worse video delivery were reported. Version 0.8.25 builds on v0.8.24, reduces camera heap use by about 29 KiB and preserves the new keyframe after an automatic encoder restart. These changes still need hardware verification. Update the desktop host and its bundled encoder module together (private ABI 7) to record `GamePad delivery` and `GamePad camera` status in `dualscreen.log`; no extra Cemu update is needed for those diagnostics. The delivery counters also work with earlier GamePad apps.

Version 0.8.26 also works with host build 301 for camera diagnosis: after a normal disconnect/exit, the GamePad saves `/dualscreen-camera-report.txt`. Reproduce the camera issue, disconnect back to the Homebrew Menu, then retrieve that file through the menu's FTP server. The report contains allocation/open results, encoder starts, captured frames, radio waits and refused sends for the last capture request; it contains no pictures. It is overwritten on normal exit and is not saved after a crash or power-off. Camera-report writes happen after streaming and background workers stop.

Two v0.8.26 reports confirmed camera-buffer allocation failure before the sensor opened. Version 0.8.27 shares the camera buffers with Home's inactive reply storage, so camera startup no longer needs those heap allocations. Hardware testing with host 301/Cemu 61 on kernel 9 confirms successful first-attempt camera startup, smooth game and camera video, and no crashes in the latest session. It keeps the saved report for troubleshooting.

The hardware encoder supplies 640×480 video while the GamePad continues receiving its game screen. Bounded, nonblocking camera sends run after the existing video/audio/input service. The PC reassembles complete frames and requests a fresh independent frame after packet loss; decoding runs on Cemu’s own camera worker, outside its renderer and control loop.

Remote Start joins the paired computer by its address and available screen, just like the normal companion. The game’s emulator-reported title may differ from its library name. Failed initial connection attempts remain eligible for retry for up to two minutes. Start/Replace alerts use a centered button row and the usual bottom-right A/B symbol guide.

The GamePad menu is a separate overlay over its own receiving stream. When a Wii U game pauses, its GamePad image supplies the blurred still; when the game continues, its GamePad picture stays live beneath the darkening. Profile-switch notices are filtered per screen on native and ordinary companions.

## Physical amiibo scanning

Version 0.8.18 supports physical amiibo scanning and verified save write-back for Cemu. Update the desktop host (including its packaged private encoder module), the GamePad app, and use a GamePad Homebrew Menu with **kernel 6 NFC support**. Dualscreen app updates do not replace the Homebrew Menu or kernel. Older kernels remain usable for streaming.

Enter the game’s amiibo scanning screen and hold a figure against the NFC mark. The reader opens only while Cemu reports an active amiibo-detection window and gameplay is active, and closes for menus, stopped detection, disconnect, and app exit, unless a save is in progress. Lift the figure before another scan. Unsupported NFC tags and incomplete reads are rejected. A complete read is retried over UDP until the PC acknowledges it, without delivering duplicate scans while the figure is held.

The reader and its startup/RF timeouts run on a separate low-priority worker. The existing main loop only publishes small status/tag packets and accepts acknowledgments; it never performs NFC hardware operations or writes tags itself. No tag data is saved to GamePad flash. The PC validates the 532-byte NTAG215 dump and keeps each scan separately under its Dualscreen app-data `amiibo/gamepad` directory. With updated Cemu and host builds, scans from a write-capable GamePad are marked physical. Cemu's saves then authenticate and write only changed game-data pages on the same figure, and wait for complete read-back verification before reporting success. Keep the figure still until the saving notice clears. Identity, factory-locked, password, lock and configuration pages are never written. Figures with unexpected layouts or changed data are refused. One unsuccessful or ambiguous authentication disables writing until the app is restarted; no password guessing or repeated authentication attempts occur.

The PC retains the scan copy and a checksummed pending-write backup before any physical write. If RF contact is lost, re-tap the same figure to resume when every page still matches either the original or intended data. Unknown/torn page contents are refused rather than overwritten. Multi-page NFC writes cannot be atomic; keep the backup after an interrupted save. No tag data or calibration is saved to GamePad flash. Older GamePad/Cemu combinations remain read-only, and choosing a dump in the amiibo file browser remains a virtual scan. Physical reading/writing and AV responsiveness require testing on real kernel-6 hardware.

Native sanitizer tests cover kernel guards, partial reads, removal/re-tapping, protected pages, authentication failures, interrupted writes, cancellation and ACK retries. Real host/module loopback checks cover lost write/status packets, older clients and old kernels while AV, microphone, camera and menu input remain active. Physical hardware verification is still required.
