# Roadmap

The ongoing list of work to do, in the order it is to be done. Take the top
item that is not done; when it ships, delete it from here (the commit history
keeps the record). New requests go in where they belong in the order, not at
the end by default. Items refer to each other by name, not number, so the
numbers can change freely.

## Next up

- **Companion peripheral hardware checks.** Camera/microphone backends are implemented
  for Apple, Android, Windows/Linux and eligible Web Play browsers, with physical
  amiibo read/write on NFC-capable iPhones and Android. Validate phone camera and
  microphone capture in Nintendo Land, background/reconnect, front-camera handoff
  across iPhone Duo transitions, webcam hotplug, browser role changes and physical
  NFC read/write/recovery. Source and protocol tests do not replace these checks.

- **Wii U GamePad companion (receiver only).** The v0.7 integration passes
  real-game testing on wired SteamOS: video, touch, controls, audio and HOME
  work well. The v0.8 build adds the normal host picker/game icons, app icon,
  Nintendo button symbols and touchable guides, filtered pre-encode resizing,
  a GamePad-specific quick-menu view/battery, factory-calibrated motion,
  paired Remote Start and microphone forwarding (libretro; temporary Linux
  capture source for Cemu). Focused software checks pass. Validate the new
  features on hardware. v0.8.3 is confirmed working for buttons, touch,
  video, audio and HOME after removing startup UIC calibration queries.
  v0.8.4 routes GamePad menu buttons through focus restoration and maps +
  to Settings. A separate Motion Setup utility saves CRC-checked factory
  calibration once; the companion reads the file without UIC queries.
  v0.8.5 adds connected-GamePad brightness (5–100% in General), controller
  notice overlays, and clean video recovery frames at least every two seconds.
  Focused checks cover slider visibility/limits, dropped-command retry/ack,
  overlay blending and periodic keyframes. Long-session video corruption was
  reported on hardware; its cause and recovery behavior still need logs.
  v0.8.6 puts cached Quick Start game icons directly on the unified Home
  page, removes the separate Remote Start menu, and uses launch/status
  popups on Home. Native touch launch, sorting across paired computers,
  cache persistence and navigation pass focused checks; hardware validation
  remains. SteamOS and Windows release builds now package the private
  encoder; CI builds the pinned-SDK GamePad companion and Motion Setup as
  nightly assets. Motion Setup failed on hardware with an ambiguous error;
  v0.8.7 splits factory-read/checksum and storage errors and saves a report.
  The hardware report returned all-zero EEPROM data, before any save attempt.
  v0.8.8 matches the reference flasher's 60 us command/argument gap with
  setup-only, bounded SPI reads. The next report contains a valid neighboring
  volume-record CRC, confirming transport works; calibration addresses were
  0x100 too low. v0.8.9 uses configuration base 0x1100 with a physical EEPROM
  blob regression fixture. v0.8.9 factory reading and saving are confirmed on
  hardware. v0.8.10 initializes motion directly in the main companion at each
  launch, in memory, before networking/video; no setup app or calibration file
  is required. Hardware confirms live motion but axes feel rotated by 90 degrees;
  audio/video corrupt and input stops seconds after connecting. v0.8.11 stops
  the decoder before replacing its ring at a keyframe (the kernel copied first),
  and L+R at launch records guided raw poses/rotations without streaming.
  The completed recording measures accel (-1,-2,+0), gyro (+1,+2,+0) in
  zero-based raw axes; v0.8.12 applies these in the host. Gyro gain units remain
  unverified. The stream log shows a clean 12 seconds followed by repeated
  decoder rejection, not rising packet loss. v0.8.12 restores requested-only
  IDRs, ends unrecoverable decoder loops and logs engine/ring registers.
  Hardware confirms v0.8.12 has correct axes and stable video/audio, with no
  stalls or corruption in the latest session. Keep that streaming path unchanged.
  The next host update keeps a real GamePad in its controller role across view
  swaps, exposes raw menu presses for Change Order, restores remote controllers
  when reconnecting the GamePad slot, and corrects the measured gyro rate scale
  with in-memory stationary bias correction. Validate role changes/rebinding and
  immediate motion response on hardware. Build 269 is confirmed working for
  controller ownership/rebinding and responsive motion. Microphone did not
  work through the normal Steam launch: the Cemu path required a separate
  virtual-device helper. Direct, feature-negotiated PCM forwarding now connects
  GamePad capture to Cemu MIC automatically; microphone input is now confirmed working on hardware.
  Validate brightness/notices, cursor rings/settings,
  calibration/motion and microphone routing on hardware, and finish encoder
  support/performance checks for the remaining hosting platforms. v0.8.13 adds
  startup HTTPS checks, a consent prompt, readback SHA-256/package verification
  and atomic app replacement; install it manually once to bootstrap self-updates.
  It also requests bounded recent-game lists, supports longer IDs, retries saved
  paired addresses. v0.8.14 opens Home immediately, checks updates on a
  background worker and offers only available updates while Home is idle.
  GamePad brightness applies live while dragging its shared settings slider,
  without a numeric percentage. v0.8.15 adds game-requested camera capture through the hardware encoder,
  complete-frame recovery, shared-memory forwarding and a dedicated Cemu decoder
  worker. Capture/transport/real H.264 decoding pass software checks; validate
  camera input and concurrent long-session video/audio on hardware.
  v0.8.15 hardware testing found failed post-launch joining, mismatched native
  confirmation styling, irrelevant profile notices, no camera feed and a TV
  backdrop on the GamePad menu. v0.8.16 joins by paired address with retries,
  uses the shared alert style, filters profile notices by screen, and layers the
  GamePad menu over its own blurred paused image or live unpaused stream. Cemu
  now reports the camera handle in CAM frame-ready events (not the buffer size).
  Hardware retest (Mario Chase) still showed no camera feed. v0.8.19 drains the
  encoder every tick (a paused read glued frames together), keeps 6 radio queue
  places free and resends refused parts instead of skipping them, which lost
  pieces of nearly every frame. Hardware now confirms camera images reach
  Nintendo Land/Cemu (host 301, Cemu 61). Earlier runs showed GamePad
  disconnects and degraded streaming while Cemu continued; v0.8.27 retest below.
  v0.8.25 is based on v0.8.24 and its pinned SDK: camera buffers use the
  encoder-ring bound to leave about 29 KiB more heap free; an implicit encoder
  restart replaces an in-flight old frame with the new keyframe. Matching
  desktop/module ABI 7 logs actual GamePad delivery/decoder and camera status.
  Verify first camera startup, reconnect, and video with/without capture on hardware.
  A v0.8.25 retest has improved video but no complete camera picture on host
  build 301, which lacks the new host snapshots. v0.8.26 saves a camera report
  on normal exit for diagnosis with that existing host; retrieve
  `/dualscreen-camera-report.txt` from the Homebrew Menu FTP server.
  Both v0.8.26 reports identify capture-buffer allocation failure (-1000),
  including 82 failed attempts after reconnect, with no sensor reads. v0.8.27
  reuses Home's inactive 128 KiB reply arena for camera buffers, removing
  101,376 bytes of capture heap allocation without increasing static storage.
  Home RPC is cancelled on join and guarded from using the arena during capture.
  Software ownership/reopen checks pass. v0.8.27 is hardware verified on
  kernel 9 with host 301/Cemu 61: smooth game video and camera, no crashes or
  unexpected disconnects in the reported session. The camera opened on its
  first attempt and captured 9,205 frames; 55,241 fragments were submitted
  with no refused sends, radio waits or app-side dropped frames. Cemu received
  its first camera image about 198 ms after CAMOpen and closed capture normally
  after about 154 seconds. Preserve this validated streaming/capture path.
  The updater bootstraps missing network time, retries transient failures and
  records a quiet idle-Home report. Verify these fixes on hardware; an older
  installation that never offers updates needs v0.8.16 installed once manually.
  Passive Quick Start failures quietly hide unavailable games without status
  text; explicit launch dialogs retain their feedback. Large-library/icon/
  launch and updater failure-path checks pass; validate both flows on hardware.
  v0.8.17 adds on-demand physical amiibo reads with the NFC-capable SDK pinned
  at a2c1047. Kernel 6 is required for scanning; older kernels keep streaming.
  A worker reads complete NTAG215 dumps, latches held tags, and retries delivery
  until acknowledged. The host validates and saves distinct PC copies for Cemu’s
  existing loader. v0.8.18 adds same-figure authenticated write-back, protected-page checks,
  full read-back verification and durable interrupted-write journals. Older
  combinations retain PC-only saves. Software lifecycle/transport/cache checks pass; verify physical
  scans, save/re-tap recovery, removal and AV responsiveness on kernel-6 hardware.
  Expand native text glyph coverage and duplicate-game grouping. Preserve the validated streaming timing;
  Mac-over-Wi-Fi delivery instability remains unresolved.
  The streamed GamePad keyboard (drawn on the PC, LVGL editing) is in: verify it on
  hardware with a Cemu name prompt, the DS nickname and a profile name -- typing,
  Shift/Caps Lock, sounds, disconnect while open, and that other companions keep
  their own keyboards.

### After remapping

- The background service should also be able to make the device visible
  for save data syncing even when Dualscreen isn't open, making automatic
  save file syncing more useful.

- **Microphone source selection.** Companion capture now feeds compatible
  libretro cores and updated Cemu builds. Add local-host capture and investigate
  audio capture APIs on Switch hardware. Game Options: **Microphone:
  This Device / *device name* / Blow Only / Off** -- Blow Only plays breath
  noise while a button is held.

- The app should be able to make it as easy as possible to connect with
  other devices running Dualscreen, even if those devices aren't on the same
  network, or there is no Internet or Wifi connection at all. This could mean
  enabling a device to be used as a hotspot so that other devices can connect
  to it. Dualscreen should be able to facilitate both sides of this to make
  things as easy as possible. On Switch, one switch playing a DS game could
  connect to another Switch acting as a companion, and be able to connect
  using the Switch's native local wireless. Should look into what, if any,
  similar options are available on other platforms.

## Low priority

- **Screenshot, mappable to a button.** Both screens as laid out, saved
  where Steam keeps screenshots on a Deck.

- **Rewind and fast-forward for DS.** Hold to rewind, from the save state
  support already there.

- **Game library.** A grid of games with art. Mostly covered by Steam
  shortcuts, and starting a session from a connected
  device gives it a list anyway.

- **Hand a game off to another device.** "Continue on *device*": its resume
  point moved over and started there. Save states only load in the same
  core (a Deck and an Android tablet running the same melonDS DS can trade
  them; the Switch's own melonDS port cannot), so elsewhere it falls back to
  the in-game save, which Save Sync already moves.

## Not possible for now

- **The 3DS keyboard as a Dualscreen popup.** Azahar's libretro core answers a
  game's keyboard itself with its default stub (`RegisterDefaultApplets`) and
  never asks the frontend; it would take a fork of the core.
