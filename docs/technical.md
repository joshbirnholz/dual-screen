# How Dualscreen works

The technical side of Dualscreen, for anyone working on it or curious about
it. For what it does and how to use it, see the [README](../README.md) and the
[guide](guide.md); for building it, [building.md](building.md).

- [How it fits together](#how-it-fits-together)
- [What streaming a screen costs](#what-streaming-a-screen-costs)
- [Latency](#latency), [screen smoothing](#screen-smoothing-and-sending-a-screen)
- [Motion](#motion)
- [Layouts](#layouts)
- [Menu sounds](#menu-sounds)
- [Where things are kept](#where-things-are-kept), [settings.json](#settingsjson), [the command line](#the-command-line)
- [Tests](#tests)
- [Not built yet](#not-built-yet)


## How it fits together

```
ScreenSource ──► two textures (top, bottom) ──► Compositor ──► window
   │                     per frame                  │
   │                                           OutputRouter
   │                                   (this window, a system video layer,
   │                                    or the other device)
   ▲                                                 │
   └──────────── InputSink ◄──── InputManager ◄──────┘
                 (buttons + touch in the console's own coordinates)
```

- **`ScreenSource`** (`src/core/screen_source.hpp`) produces two textures per
  frame plus their native resolution. One implementation wraps a libretro
  core (`LibretroCoreScreenSource`, melonDS DS or Azahar, `dlopen`'d and pinned to
  one internal layout); another takes frames from an emulator running as a
  separate program (`ExternalScreenSource`, Cemu over
  `src/core/external_frame_link.*`, which the Cemu fork shares byte for byte).
  The compositor and the layout system never learn which.
- **`InputSink`** (`src/input/ds_input.hpp`) takes button state and a touch
  point already in the console's coordinates, from this device's own input or
  from the other device's, over the network, through the same interface.
- **`OutputRouter`** (`src/render/compositor.hpp`) decides for each screen
  whether it is drawn in this window, handed to a system video layer (an
  iPhone's, iPad's or Apple TV's), or sent to the other device.
- The other device is a **companion** (`companion/`), the same session,
  protocol and menu code compiled for the Switch, Android, Apple devices and
  the desktop app's own Connect screens. See `src/net/` for the protocol.
- Every menu page is a **`MenuPage`** (`src/ui/menu_page.hpp`): it hears every tap in one place and
  says where it is scrolled in a measure that is the same at any screen size;
  the `lint_menu_pages` test fails for a page that reads its own pointers
  instead, and every screen has to say whether the other device shows it.

## What streaming a screen costs

A DS screen is 256x192. In RGB565, deflated, one frame of *moving* content
measures around 40 KB here — about **20 Mbit/s at 60fps, per screen**. A layout
that puts both screens on the companion doubles that. That is a lot to ask of a
handheld's Wi-Fi, and it is why a mostly-static screen streams fine while a
scrolling one struggles.

Three things keep it as low as it can go:

- **Only the tiles that changed are sent.** A screen is cut into 16x16 tiles
  and a frame carries a bitmap of which ones differ from the last frame that
  device was actually sent. A screen where a marker blinked measured 809 bytes
  against 42 KB for the whole frame; a screen that scrolls changes every tile
  and costs what it always did, within a couple of percent.
- **A frame is only sent when the picture actually changed**, and a frame that
  cannot be sent promptly is dropped rather than queued, so a device that
  cannot keep up falls behind in frames rather than in seconds.
- **The pixels stay in RGB565 all the way to the texture** on a device whose
  renderer can upload that, which is a whole pass over every frame and half the
  bytes to the GPU that never happen.

**Which of the two a session uses** is decided by the host, per screen, as it
goes — there is no setting for it:

- **A screen of 200,000 pixels or more goes as H.264** from its first frame: a
  Wii U GamePad, or a 3DS top screen at 2x render scale and up. At that size
  tiles cost many times what video does.
- **A smaller screen goes as tiles**, which are lossless and, at DS size, cost
  less than video does — until its tiles are measured at more than 2.5 MB/s
  (a busy 3D scene on a 3DS screen at a raised render scale). Then it goes to
  video, and stays there for 20 seconds before the tiles are given another try.
- **Tiles whenever video is not possible**: a build without FFmpeg, a companion
  that cannot decode it, or an encoder that just failed (tried again 30
  seconds later).

Each switch is logged (`the top screen goes as video now: ...`) with the
reason, and the first frame after one is a whole picture, so the two ends
never disagree about what is on screen. `--video-codec tiles|h264` forces one
or the other for a run, for comparing the two on your own machines; forced to
H.264 with no way to send it, the session says so on screen rather than
quietly sending tiles.

**When the wifi loses data.** Video is a chain: each picture is a
difference from the one before, so a picture that never arrives breaks every
picture after it until one that stands on its own (a keyframe) comes. A 720p
picture is dozens of datagrams, and losing any one of them used to lose the
picture: the screen held while a keyframe was asked for, and the keyframe --
dozens more datagrams -- could lose one just the same. That was a picture
frozen for seconds at a time. Three things stand in front of that now:

- **Recovery pieces.** Every video picture carries about a fifth again as
  many datagrams of Reed-Solomon recovery data (never fewer than two) -- the
  scheme Moonlight and Sunshine use. Any of them stands in for any missing
  datagram, so a picture comes through whole however its losses fall, up to
  as many as it has recovery pieces. Nothing to wait for; building them costs
  the host well under a millisecond for an ordinary picture.
- **Asking again.** A picture missing more than that is set aside and its
  missing datagrams -- or, for a small picture lost outright, the whole of
  it -- are asked for by name, the moment its last recovery piece has
  arrived and nothing more of it can be coming. On a home network the answer
  takes a few milliseconds. The pictures behind it wait and are shown after
  it, in order. How long an answer is waited for before asking again is
  learned from how long answers have actually been taking, the way TCP times
  its resends (between 8 and 30ms); after three unanswered askings, or 90ms,
  a keyframe is asked for instead. A keyframe's own missing pieces are asked for up to
  eight times, or 300ms, since giving up on one leaves nothing to show until
  another arrives whole. A copy of a piece that arrives after its
  picture is finished with -- both askings answered -- is recognised and
  dropped, and a picture is never shown behind a newer one.
- **A smaller picture.** A link that keeps losing pictures anyway -- two or
  more in a second, two seconds running -- gets a picture 20% smaller, and
  after ten calm seconds a larger one again. A larger picture that runs into
  trouble within 30 seconds doubles the calm it takes next time, up to 80
  seconds. Pictures recovered by asking again do not count as lost. The size rather than the bitrate, because the Deck's
  hardware encoder does not honour the bitrate it is asked for; fewer pixels
  is fewer bytes either way.

The companion reads the network on a thread of its own, so all of this
happens as datagrams land rather than once a refresh when the app gets round
to it: a missing piece is asked for, and the answer put in place, while the
app is waiting for the display. `DUALSCREEN_RECEIVE_THREAD=0` reads in the
app's loop instead, as before.

Both ends log what happened each second at the level a console shows:
`latency: ...` on the companion (pictures shown, frames lost, pieces rebuilt,
frames repaired and how long the answers took, pictures passed over waiting
for a keyframe) and `sending:
...` on the host (pictures sent, KB/s against the video allowance, round
trip, how long the send queue held things, keyframes and pieces asked for).

If a companion still cannot keep up, in order of how much they buy:

1. **Use the Separate Screens layout.** One screen per device rather than
   both on each: half the bandwidth, immediately.
2. **Get it onto a wire.** A USB Ethernet adapter in a Switch's dock is 100
   Mbit/s with none of the jitter, and needs nothing from this app — it is the
   same TCP either way. Docked Wi-Fi is usually better than handheld too.
3. **Turn the render scale down** on a 3DS game. A screen streamed at 3x is
   nine times the pixels of one at 1x.

## Latency

A tap on the companion's screen has to cross the network, be run by the game,
and come back as a picture before the player sees it land. A game that asks
for a moving target to be tapped, like the Goombas running across the screen in
Mario & Luigi: Bowser's Inside Story, stops being playable once that round trip
is too long. What keeps it short:

- **A frame leaves the host the moment it is made**, not on the host's next
  pass round its loop, which used to add up to a whole frame.
- **Video is encoded on a thread of its own**, the way Sunshine does it. The
  game's thread copies the picture (half a millisecond at 720p) and carries
  on; the encoder thread encodes it with nothing queued ahead of it and sends
  it the moment it is done. Encoding on the game's thread cost it 11ms a 720p
  frame with a software encoder, and on a Deck meant running VAAPI a frame
  deep -- a whole frame of latency on every picture -- so that a busy GPU's
  17ms waits did not stall the game. `DUALSCREEN_VAAPI_ASYNC_DEPTH=2` puts
  the old depth back, for comparing.
- **The companion draws each frame just before its display refreshes**, not
  straight after the last refresh, so the newest picture is the one shown --
  up to a refresh sooner. It measures the display's rhythm and its own work
  and backs off after a missed refresh; `DUALSCREEN_FRAME_DELAY=0` turns it
  off.
- **On an iPhone, iPad or Apple TV the system shows the video**, not GL. The
  decoded picture goes straight to an `AVSampleBufferDisplayLayer` laid over
  the window where the screen belongs -- no texture, no shader, and none of
  Apple's GL, which is a layer over Metal and the part of that platform most
  prone to stalling. While the quick menu is open the picture goes back
  through GL, which has to see it to blur it; the same decoded picture serves
  either way, so switching costs nothing. If the layer fails it is left
  alone and GL draws everything, as before; `DUALSCREEN_VIDEO_LAYER=0` does
  the same on purpose.
- **The companion holds a frame only as long as the link's own unevenness
  needs.** On a calm link that is a couple of milliseconds, not the whole frame
  it used to insist on. The pacing clock also keeps the stream's exact rate:
  in whole milliseconds, 16.67ms rounded to 17, the clock ran 2% slow, and
  the picture drifted up to four frames behind before catching up.
- **A backlog is let go rather than carried.** A companion drawing at the
  game's own rate shows one frame per refresh whatever happens, so the extra
  frame a Wi-Fi hiccup leaves queued would otherwise stay queued for the rest
  of the session. It is caught up on by letting one frame go unseen. How
  promptly depends on **Streaming Quality** in Settings:
  Responsive does it at once, Balanced (the default) after two frames, and
  Smooth after six.
- **A tap quicker than a frame still counts.** A press and release that both
  arrive between two of the host's frames used to reach the game as a release
  alone, which is a tap that never happened. The release now waits until the
  game has run one frame with the press.
- **The companion sends what was touched before it decodes what arrived**, and
  sends each change twice more on the next two passes, so one lost datagram
  does not lose a tap.

Measured on one machine, both ends drawing at 60Hz, from sending a tap to the
first picture made with it: over loopback, 33–84ms and drifting before this
work, and a steady 17ms after. Over a simulated Wi-Fi link (2–10ms per
datagram, and stalls of 15–35ms about twice a second) it is 33ms typical,
letting roughly one frame a second go unseen to stay there.

The companion measures this for real, too. The host tells it which picture
each input first reached, and with `--verbose` the companion logs a line like
`latency: input to picture 33ms typical, 33 to 50ms, over 15 inputs` about
once a second while inputs are changing. That covers everything this app
controls. It does not cover the display's own delay or the game's.

To reproduce those numbers on one machine, three switches exist for measuring
only. `--latency-probe` on the companion taps its own screen every 60ms.
`DUALSCREEN_TEST_VSYNC_HZ=60` makes either end wait for a refresh the way a
real display would, even under Xvfb. `DUALSCREEN_TEST_LINK=wifi` on the
companion delays what arrives the way the simulated link above does.


## Screen smoothing, and sending a screen

**Screen Smoothing** is a request rather than an instruction, and what happens to it depends on
how the screen actually lands. One texture pixel per display pixel is drawn
untouched whatever the setting says — there is nothing to resample, and sampling
it anyway could only soften it. That still happens wherever a screen's own
arithmetic lands it exactly on its own pixel size — the small screen of either
focus layout does this at some window sizes — but it is caught wherever it
happens rather than something any one layout is built around.

A screen with *more* texture than there is room for is always resampled, setting
or no setting: that is what a core rendering at 2x into a smaller rect produces,
and point-sampling a reduction throws away exactly the pixels the higher
resolution was paid for. "Keep it crisp" is a statement about being magnified,
which is the case it was asked for.

Screens go over the wire as deflated RGB565, which measures around 1.3 Mbit/s
for both screens at 60fps on DS-like content — no video encoder involved, and
comfortably within wifi. Only screens the current layout actually needs are
sent, and an unchanged frame is not sent at all.

A 3DS game is served the same way, but it takes more work to get there: Citra
renders on the GPU, so there is no copy of the frame in memory to send. At 1x
the screens stream at the console's own resolution — 400x240 and 320x240 — as
tiles. At 2x and 3x they are big enough to go as H.264 (see **Which of the two
a session uses**), and go at the render scale, so a companion gets the sharper
picture too; deflated RGB565 is a general-purpose byte codec whose cost grows
with every pixel a render scale multiplies, and at those sizes it made for a
choppy stream rather than a sharper one.

The send queue's backlog limit follows the same reasoning: it is measured in
frame-times (roughly three frames' worth of whatever was last actually sent)
rather than a fixed byte count, so a companion that cannot keep up sees
dropped frames whether it is looking at a DS's picture or something several
times the size, instead of a limit tuned for one and silently wrong for the
other.

Adding a layout is meant to be adding data, not code. A layout says how its
screens are *arranged* — along which axis, at what relative sizes, how far apart,
aligned to which edge — and the rectangles are solved for at draw time
(`src/layout/layout_registry.cpp`). That is what lets the same description serve
a 3DS, whose two screens are different sizes and shapes, or a Wii U's TV and
GamePad: new data rather than new arithmetic. Touch mapping reads the same
solved rectangles — including any quarter turn, inverted — so a new layout gets
working touch for free, sideways or not.

## Motion

What crosses the link is raw: rotation in radians per second and acceleration in
metres per second squared, exactly as the sensors report them, with the moment
each was taken. Nothing here turns that into an orientation, because Cemu
already does, with sensor fusion tuned to what a real GamePad reports. Sending
it a second opinion about which way is up would be worse than sending it none.

The physical Wii U GamePad sends raw UIC samples and factory calibration.
Its axis map is measured from six gravity poses and directed turns. The factory
speed byte's units are undocumented: treating it as degrees per second produced
only 8.56° and 16.12° during gravity-measured 55.45° and 100.86° turns. The host
uses a measured 6.4 gain, agreeing with those independent angles within 3%.
`tools/analyze-gamepad-motion.py` reproduces the comparison from a guided CSV.
This scale is measured on the tested GamePad; broader hardware validation remains.
A stable interval of at least 750 ms learns the resting gyro offset in memory,
without a setup app or saved calibration. Once learned, it stays fixed during
gameplay; opening a menu allows another stationary update. Angular velocity is
not smoothed, so a turn starts and stops with the sensor samples. As with any
stationary detector without an external reference, a sufficiently slow, steady
yaw during initial settling can be mistaken for a resting offset; resting the
GamePad briefly with a menu open refreshes it.

On a Switch, which of its six-axis axes is which is not documented anywhere and
was got wrong repeatedly, so it is no longer asserted: the app works it out from
the console's own accelerometer, since the direction the ground lies in turns
with the console exactly as fast as the console turns. It settles after a few
seconds of ordinary handling and says what it found in the log. Until then the
last known-best guess stands, which is why a console left flat on a table keeps
whatever it started with.

And when a device whose motion is already correct is hosting for one whose
motion is not, holding the two together and moving them as one makes the host
log both readings side by side and work out what stands between them — see
`MotionComparison`. Two readings of one motion settle in a minute what
reasoning about conventions did not settle in seven attempts.

A 3DS reads it too, through libretro's own sensor interface
(`RETRO_ENVIRONMENT_GET_SENSOR_INTERFACE`) — but **only on `azahar_libretro`**.
`citra_libretro` has no motion support at all (one TODO in its source and
nothing else), so a 3DS gyro cannot work on it however much this side
implements. Azahar asks for the interface, has motion switched on by default,
and is looked for first. Whichever device holds the bottom screen is the one being
tilted, exactly as for a Wii U, and the same three sources feed it: a pad's own
sensors, the machine's, or a DSU server. libretro documents the units (g, and
radians a second) but never says what its sensor axes mean, so in practice they
mean whatever the core reading them assumes — here, the 3DS's own frame, since
Azahar passes them to its motion device untouched. Azahar's SDL path defines
the difference and is what this mirrors.

## Layouts

The arrangements are measured off the Wii U's own output rather than eyeballed:
the sizes, the gaps and the alignments all come from its Screen Settings shots.
In the two focus layouts the small screen sits where that screen sits on a real
DS — the touch screen low, the upper screen high — so one pair is bottom-aligned
and the other top-aligned.

On a display no bigger than a Deck's — a Switch's 1280x720 included — `standard`
fills it with the **screens** rather than with the picture around them. Fitting
the whole console in leaves the screens at a fraction of the display with the
rest given over to plastic and grey: measured on a 1280x720 panel, a 3DS's two
screens came to 89% of the height of a picture only 694 pixels wide. The console
is scaled up until the screens span the display and the artwork simply runs off
the top and bottom, which is what a handheld held in two hands should look like.
A display with room to spare still gets the whole console, uncropped.

`standard` draws an illustration of the console itself and puts the two screens
exactly where its own are, on a #252525 surround rather than black — that is the
artwork's own background colour, so the picture has no visible edge. There is one
picture per console, a DS and a 3DS, and the game being played decides which is
drawn. See [THIRD_PARTY.md](../THIRD_PARTY.md) for a note about where those images
came from.

Both are scaled to fit whatever display they are drawn on, the same picture
the Wii U Virtual Console's own Screen Settings shows at any size — filling
the screen rather than sitting pinned to the artwork's own pixel size on a
small display.

## Menu sounds

They are dry plastic ticks and pops, the closest to a modern console's menus,
and this project's own: synthesised from sine waves and noise by
`python3 assets/synth_ui_sounds.py` into `assets/ui_sounds/click/`, so they
carry nobody else's licence. `python3 assets/make_ui_sounds.py` trims them to
the sound, converts them to 48 kHz stereo and packs them into
`assets/ui_sounds.bin`, which is built into the app.

They play on an audio device of their own, opened at start-up, not with the
game's sound, which is queued a tenth of a second deep and paused while a menu
is up. On a Switch that is the console's plain audio output, beside the audio
renderer SDL plays the game through, fed by a thread that runs just above
the app's own so a busy frame cannot leave it with nothing to play; voices that
overlap are summed and then eased under full scale rather than clipped. Where SDL can open only one device at a
time -- Android, and a run with `SDL_AUDIODRIVER=dummy` -- there are no menu
sounds, since the game's sound needs that device; the log says which at

## Where things are kept

```
~/.config/dualscreen/settings.json          app-level defaults
~/.config/dualscreen/gamecontrollerdb.txt   optional controller mapping overrides
~/.config/dualscreen/games/<rom-sha1>.json  per-game layout
~/.local/share/dualscreen/saves/<rom>.srm   cartridge saves
~/.local/share/dualscreen/saves/<rom>.savestate1..4   save states
~/.local/share/dualscreen/saves/<rom>.srm.sync  which game a save is, and its versions
~/.local/share/dualscreen/saves/earlier/<rom>/  Earlier Saves, the newest 10
~/.local/share/dualscreen/saves/CTR-<title id>.srm.sync  a 3DS game's save record
~/.local/share/dualscreen/saves/WUP-<title id>.srm.sync  a Wii U game's save record
~/.local/share/dualscreen/saves/Azahar/sdmc/   Azahar's 3DS saves
~/.local/share/dualscreen/system/           where BIOS/firmware files are looked for
~/.local/share/dualscreen/dualscreen.log    this run's log
~/.local/share/dualscreen/rom-hashes.json   games' hashes, reused while path, size and time match
```

On Windows, what is under `~/.config/dualscreen` above is in
`%APPDATA%\dualscreen`, and what is under `~/.local/share/dualscreen` (saves,
cores, Cemu and the log) is in `%LOCALAPPDATA%\dualscreen`.

### settings.json

```json
{
  "last_browse_dir": "/home/deck/Emulation/roms/nds",
  "system_dir": "/home/deck/.local/share/dualscreen/system",
  "core_path": "",
  "core_path_3ds": "",
  "azahar_for_dualscreen": false,
  "update_channel": "release",
  "default_bilinear_filtering": false,
  "default_render_scale": 1,
  "audio_target": "both",
  "cursor_mode": "shown",
  "left_handed_layouts": ["upper_focus"],
  "stick_deadzone": 0.35,
  "trigger_deadzone": 0.3,
  "vsync": true,
  "wii_u_alone": "auto",
  "ui_sounds": true
}
```

`left_handed_layouts` names the layouts flipped for a left hand with the
stylus button under the layouts; every other layout is drawn right-handed. An
older file's single `"handedness": "left"` is turned into every layout that has
a hand, once.

`vsync` (**Vsync** in Settings) is off unless turned on. Off, a game played
here runs at its own rate -- a DS's is 59.83 frames a second -- and each
frame goes to the display as soon as it is drawn, which keeps input as quick
as it can be, above all a companion's. But a display refreshes 60 times a
second, so every few seconds a refresh has no new frame and shows the last
one again, and frames finishing near a refresh land on either side of it: a
small hitch every so often, however fast the game is running. On, and while
no other device is connected, a game whose rate is that close to the
display's runs one frame for each refresh, the way melonDS's own Switch app
does -- 0.3% fast for a DS game, which the sound follows without being heard
-- so every refresh shows a new frame. On a Switch that does not cost a
refresh of input either: the window has three buffers, which would let two
finished frames wait to be shown, so each frame is started by the clock
rather than whenever a buffer is free -- the display's period measured from
the first couple of seconds, a hair faster -- and when one does find another
still waiting, the next refresh is left to it. If the display stops keeping
up -- a frame held a tenth of a second, or several finding the queue full in
one second -- vsync is held off for ten seconds (twice as long each time it
happens again soon after, up to two minutes), so that the picture suffers
rather than the game. The game log's `speed:` lines count frames shown late,
how long drawing a frame took, and, locked to the display, refreshes left to
a waiting frame and frames that waited for a buffer.

`update_channel` is **Settings > System > Update Channel**: `"release"` (the
default) or `"nightly"`; see [Update channels](building.md#update-channels).

`azahar_for_dualscreen` is **Settings > System > 3DS Emulator**: false for the
buildbot's Azahar, true for [Azahar for Dualscreen](guide.md#azahar-for-dualscreen),
which is the one then downloaded and kept up to date. The fork's additions are
a small C API its libretro core exports, `dualscreen_azahar_get_api()`
(`src/core/dualscreen_azahar.h`, a copy of the fork's own header):
`LibretroCore` looks it up by name, and with any other core it is simply
absent. Through it the app holds an amiibo to the console, answers the game's
software keyboard, and hands the 3DS cameras the connected device's decoded
camera pictures.

`camera` is **Settings > System > Camera**: absent or `""` for the first
camera connected, `"off"` for none, otherwise a camera's name as the system
gives it (V4L2's card name on Linux, Media Foundation's friendly name on
Windows, AVFoundation's localized name on a Mac). A companion applies it in
`peripheral::ClientPeripherals` -- Off answers the host's camera request with
Unavailable -- and a host playing a camera game with no device sending one
captures its own through the same class, encoding to H.264 as a companion
would.

`wii_u_alone` is `"auto"`, `"tv"` or `"gamepad"`, and starts as `"auto"`.
See [Wii U games](guide.md#wii-u-games). It replaces `wii_u_screen_alone`,
which is no longer read. Paths (`core_path`, `core_path_3ds`, `wii_u_program`,
`wii_u_mlc_path`, `system_dir`) are edited here rather than in the app. The BIOS folder
is the default one above unless `system_dir` names another, and the Settings screen
reports what it finds in it.

## The command line

```
dualscreen --game <path>     start a game straight away, in its last layout
dualscreen                   open the home screen
dualscreen --connect bottom  join the first game found as its bottom screen
                             (or top), skipping the menus
```

`dualscreen --help` lists every option. Besides those above: `--core` (a
libretro core for this run), `--layout` (a layout id for this run; see
`--list-layouts`), `--system-dir`, `--windowed`, `--verbose`, `--service` (the
Remote Start service), `--external-socket` (where a Wii U emulator hands its
screens over), `--video-codec tiles|h264` and `--trace-core-gl`.

Some options exist only for tests and measuring: `--exit-after-seconds`,
`--exit-after-frames`, `--screenshot <file>` with `--screenshot-at-seconds`,
`--simulate-key`, `--simulate-touch`, `--start-screen` and `--latency-probe`.
`tools/readme-screenshots.sh` uses them to render the pictures in the README.
`--start-screen gamepad-keyboard-preview` (or `gamepad-keyboard-ok-preview`,
with OK selected, or `gamepad-keyboard-caps-preview`, with Caps Lock on and
the cursor at the start) shows the GamePad keyboard on its own, as it would
be streamed; add `-0` to `-15` for each DS favorite color.

## The GamePad keyboard

With a real Wii U GamePad as the companion (`HostSession::is_gamepad_companion()`),
`TextEntryPopup` hands a field to `TouchKeyboard` (`src/ui/touch_keyboard.cpp`)
instead of the platform's keyboard. LVGL 9.2.2, fetched by CMake on desktops,
keeps the text, the cursor, the character limit and the key maps, on a
headless display that never draws: Dualscreen lays the keys out on its own
grid and draws them with its own renderer, font and accent into the GamePad's
streamed menu overlay. Nothing new runs on the GamePad. The television keeps
the ordinary popup. The GamePad's X and Y are menu Quit and Reset, as in any
menu, and while the keyboard is open L3 is sent as menu Minus: the keyboard
reads them as Cancel, Space and Shift. Each press tells App which menu sound it earned (the keyboard has three of
its own, `KeyCursor`, `KeyType` and `KeyDelete`, in `assets/ui_sounds.bin`)
(`take_hosted_keyboard_sound()`); while the keyboard is open those are the
only menu sounds, played on the PC and mixed into the GamePad's audio, and the
GamePad's follow the PC's **Sound Effects** setting.

## Tests

```sh
ctest --test-dir build --output-on-failure
```

The full suite takes about six minutes. `tests/CMakeLists.txt` lists every
test; a few of the main ones:

- `test_layout` — placement geometry, the console shell keeping its proportions
  in any window, handedness mirroring a layout rather than duplicating it, touch
  mapping round-trips for every layout in both hands, quarter turns included, and
  when a screen is resampled on its way to the display rather than point-sampled.
- `test_config` — SHA-1 against the FIPS vectors, path handling, config
  round-trips including preservation of keys a future version might add.
- `test_browser` — which files the game browser offers, how it sorts and where
  it starts, the held-input gate that keeps a menu press out of the game, and
  that a duplicated press navigates once rather than entering a folder and
  backing straight out of it.
- `test_controller_mapping` — that the DS mapping swaps A/B and X/Y on an
  Xbox-layout pad and leaves a Nintendo-layout pad alone, that menus are
  unaffected by that setting, and that duplicate presses from two devices
  collapse to one menu action.
- `test_core_host` — loads a **mock libretro core** (`tests/mock_core`) and
  checks option forcing, geometry, video capture, the frontend's own validation
  of what the core accepted, the cartridge-save round trip, and a save state
  that puts the game back where it was when loaded. Also that run-ahead shows
  a touch in the frame it was read on a game that lags a frame
  (`MOCK_CORE_GAME_LAG`), is heard only once, and leaves the game exactly one
  frame on. Also checks
  that a screen read back for streaming is never sharper than what was
  actually rendered and never softer than the console's own resolution,
  whatever resolution is asked for.
- `test_quick_settings` — taps a grid over the quick menu and counts which
  taps do what, so the render-scale option is checked by being *found* rather
  than by being told where it is: present on a 3DS game, absent on a DS game,
  and every other option still reporting its own intent and no one else's.
  Also the list's order, moving across to its right-hand side and back, and
  the save state confirmations.
- `test_save_points` — save state files round-trip (state, picture and time),
  a truncated or foreign file is refused rather than handed to the core, and
  the picture is both screens one above the other whichever byte order they
  came in.
  `test_quick_settings` covers the menu side: the list's order, moving across
  and back, and asking before loading or overwriting and only then.
- `test_controller_input` — drives an SDL **virtual game controller** through
  the whole input path, so the face-button mapping is verified end to end with
  no hardware, and the left stick reaches the circle pad — pressing the d-pad
  too only on a console that has no stick of its own.
- `test_protocol` — every message round-trips, then the decoders are attacked:
  truncation at every byte offset, an absurd length field, and random-byte fuzz.
- `test_net` — real sockets over loopback: a beacon a browser receives, a TCP
  session carrying framed messages, a peer close reported as a disconnect.
- `test_session` — a real host paired with a real companion: that the split
  layout sends one screen and other layouts send both, that a companion is
  granted the screen it asked for, that audio arrives and stops when switched
  off, that a layout request reaches the host and its answer comes back, that
  the companion's reported window size reaches the host (and is unknown, not
  wrong, before it has said), and that either end can end the session. Also
  the latency pieces: the pacing clock keeping a 60fps stream's exact rate,
  the hold's floor, how promptly each setting lets a standing backlog go, and
  a tap quicker than a frame still reaching the game.
- `two_device_headless` / `two_device_top_headless` — launch **two real
  processes** under `Xvfb`, one hosting and one joining, and check each ends up
  showing its own half. Run twice, once for each screen the companion can ask
  for, because those behaving identically was a real bug.
- `two_device_3ds_headless` / `two_device_3ds_top_headless` — the same pair with
  a host whose core renders on the GPU, which has to read each screen back off
  the card to send it. Reaching into the frame as though there were pixels there
  sent an empty top screen and then segfaulted the host on the bottom one; these
  catch that (the host exits 139) and, in the `top` case, that the colours
  survive the trip.
- `switch_client_headless` / `switch_client_top_headless` — the Switch
  companion joining a **real host**, both processes under `Xvfb`, checking it
  ends up drawing the screen it asked for. The client is one program with a
  small guarded section for the console's own start-up, so everything under the
  window is the same code that runs on the Switch.
- `smoke_headless` — runs the real binary against the mock core under `Xvfb`,
  screenshots every layout, and checks pixel by pixel that each screen landed
  where the layout says. It also holds a synthetic touch and verifies the
  crosshair the core draws comes back **exactly under the touch point** — which
  only happens if the whole window → DS → pointer → framebuffer → split →
  composite path agrees. It then launches the binary twice against one save
  directory and checks the game starts fresh the first time and restored the
  second. The 3DS half of it runs every shared layout twice, at 1x and at 2x,
  and checks the screens land in exactly the same places both times — a render
  scale that moved anything would be a different feature. On the Standard layout
  it probes pairs of points either side of each screen's edge, so the game has to
  be inside the artwork's screen hole and plastic has to be just outside it.

The mock core means all of this runs with no melonDS core and no commercial ROM.

## Not built yet

Cheats, rewind and shaders. More than one companion per host. A Switch 2
that plays DS games itself. See [research-notes.md](research-notes.md) for
what was verified against the real melonDS DS core, and
[cemu-integration.md](cemu-integration.md) for the Wii U side.

The Switch, Switch 2, Android and Windows builds are built by CI on every push
(see [building.md](building.md)), and the iOS build is checked by
`.github/workflows/ios.yml`, but none of them can be run in CI on the real
hardware, so how they behave on a device is checked by hand.

### GamePad microphone input to Cemu

Cemu advertises `kExternalFeatureMicrophone`; only then does the host request
GamePad capture and send `Microphone` messages over the existing game link.
They carry a connection byte and 32 kHz mono little-endian signed PCM, resampled
from the GamePad's 48 kHz capture. Messages contain at most 50 ms of samples;
each receiver retains at most 100 ms, dropping oldest audio on overflow and
clearing on disconnect. Cemu feeds 96 samples per 3 ms MIC update, padding an
underrun with silence. Its capture queue has a separate small mutex so the audio
thread never waits on video conversion or control-socket writes. While connected
this input takes precedence over Cemu's local audio input. Older Cemu builds
without the feature keep their existing capture-device behavior.

### GamePad native updates

The native companion checks `dualscreen-gamepad.json` in a background worker over
certificate-verified HTTPS. Home opens immediately; the worker never draws or
reads controls. A completed offer waits for idle Home, and failed/current-version
checks stay silent. The worker uses a 32 KB stack; app shutdown signals it to
stop without waiting for DNS/TLS, with libwup cleaning up remaining threads. CI generates its native version, size and SHA-256
from the actual `.wup`; it publishes the package before the manifest. PC build
numbers do not trigger needless reinstalls of an unchanged native version.
The GamePad streams a bounded download to a sibling `.update` file, closes it,
checks the saved bytes' SHA-256 and package identity/version, then uses LittleFS
rename to replace its own file atomically. Data files are preserved. No update prompts or installation writes interrupt streaming. The updater uses about
90 KB more image space than the prior app; the full v0.8.14 build retains about
186 KB of heap (before the transient background-worker stack). Host tests exercise the real install flow with host SHA-256,
network and filesystem stubs, including corruption, cancellation and storage
failures. HTTPS and native installation still require hardware confirmation.

GamePad Quick Start adds an optional `limit: 32` to the authenticated `list`
request. The service sorts by last-played time before limiting; clients without
that field keep the complete catalog. This prevents large catalogs from
exceeding the native JSON/token bounds. Game IDs have 512-byte buffers; the
Home cache holds at most 16 entries, and the native receiver hides unavailable libraries without status/error text on
Home; explicit launch failures still use the launch dialog.

### Real GamePad camera input

Hardware validation (2026-12-03): GamePad v0.8.27 / kernel 9 / desktop 301 / Cemu 61 sustained camera capture from 00:05:54.561 to 00:08:28.678. Cemu reported its first received image at 00:05:54.759 (198 ms after open) and a normal camera close. The GamePad recorded one successful open, 9,205 captured frames, 55,241 submitted fragments, seven encoder starts, and zero refused sends, radio waits or app-side dropped frames. The host log contains no unexpected disconnect; the user reported smooth game/camera video and no crashes. Encoder-start count alone does not identify why those restarts occurred; this session establishes successful recovery and capture, not zero network loss.

GamePad v0.8.27 removes camera-buffer heap allocation. `session_scratch.h` overlays the two 50,688-byte capture buffers with Home's existing 131,073-byte Remote Start reply buffer. Joining already cancels that RPC before accepting video; the main thread runs both phases, and explicit ownership guards block request startup and receive/parsing during capture. Camera close or failed SDK open releases ownership. No streaming decoder storage is reused, and static RAM does not grow by the buffer size. This addresses the repeated -1000 (allocation failed) camera open results seen on hardware. v0.8.28 drops the diagnostic report file v0.8.26 and v0.8.27 wrote at exit; the `c` status packet and the desktop snapshots remain.

GamePad v0.8.25 is based on v0.8.24 with SDK d74e60b. Its two capture buffers each hold 50,688 bytes, the pinned kernel's `ENC_END - ENC_RING` upper bound in `cam_enc_frame`, rather than the 65,536-byte wire limit. This saves 29,696 bytes of heap; the v0.8.24 app has only about 133 KiB total heap before runtime allocations. An implicit encoder restart discards the old pending frame, swaps buffers when necessary, and retains the new run's keyframe. The encoder is still drained constantly and camera packets retain the upstream queue reserve and retry behavior.

Desktop private module ABI 7 adds camera snapshots (`camera(..., -3)`) and stream snapshots (`-4`); each takes an output buffer sized for its corresponding status struct. Neither query starts capture. The ABI bump prevents an older module interpreting an unsupported query as a capture request. GamePad v0.8.25 adds a 32-byte versioned `c` packet containing open/read results, encoder starts, captured frames and successful fragment submissions. The existing `D`/`T` packets supply delivery, decoder and abort status, including on older receivers. The desktop logs snapshots every three seconds and the final delivery snapshot on disconnect. Counts and maximum gaps are cumulative within the connection. `GamePad delivery` measures the private GamePad path; the ordinary zero-picture streaming counters do not. `open-result=-1000` denotes allocation failure, negative read results mean the SDK reports capture off/failed, and zero means no frame at that poll. `status=0` means no camera-status packet has arrived. Decoder abort status identifies an intentional recovery exit, not a CPU crash.

A Cemu game’s CAMOpen/CAMClose controls capture on the real GamePad. The native companion uses libwup’s concurrent hardware camera encoder and sends at most four 1 KiB fragments per main-loop pass, with nonblocking UDP, after game-video/audio/input service. The private host module reassembles only complete ordered camera frames, rebuilds Annex B H.264 headers, and requests a new encoder run after loss. Receiver capability 10 gates this feature; the camera-era private module ABI is 4 (NFC read builds use ABI 5; write-back builds use ABI 6). Older receivers continue their normal streaming behavior.

The external Cemu link carries camera images through feature-negotiated shared-memory slots and tiny serial announcements. A separate Cemu worker decodes to NV12 with ih264d; the game’s camera callback copies the last complete image with checked size/pitch. Queues are bounded throughout. Camera recovery is independent of the GamePad’s receiving-video decoder.

GamePad menu images use the same alpha overlay channel as corner notices, with
notices restored when the menu closes. Publishing game pixels continues while
menus are open, so an unpaused Wii U game stays live underneath. Paused GamePad
backdrops are independent of the TV’s captured still. Controller profile notices
are filtered by screen at rendering and when sharing ordinary companion state.

The native updater starts libwup’s network-time client if no clock was handed
over. It checks metadata in the background with bounded retries, retaining
normal TLS verification, and saves HTTP/TLS/clock diagnostics only when idle
Home consumes the result. Native v0.8.16 bootstraps this recovery behavior.

### Real GamePad NFC

Receiver capability 11 and private module ABI 5 add NFC. H feedback-request bit 2 enables a kernel-6 reader worker; it reads only Type 2 NTAG215 tags with seven-byte UIDs and 135 pages. It reads pages 0–132 in bounded batches to form the 532-byte dump Cemu expects, verifies the read UID, and publishes only a complete snapshot. NFC open/poll/read/release/close calls belong to the worker, not the AV/input loop. A held figure is latched until removal is observed; stop/generation changes cancel partial scans. Receiver 12 adds the write-back protocol described below.

`F` feedback carries reader state and sequence, optionally followed by exactly 532 tag bytes. The PC sends a `J` acknowledgment after consuming a snapshot. Retransmissions are deduplicated, payload queues are bounded, and older receivers never get the NFC request bit. The app validates amiibo layout/check bytes before saving a unique PC file and using the existing feature-negotiated Cemu `ScanAmiibo` message. Read-only scans use the existing external link; physical write-back requires feature 8192. Each scan has a separate PC copy so future scans cannot overwrite a game’s emulated writes to an earlier copy.

Receiver 12 / private ABI 6 accepts `W` version 1, transaction ID and two 532-byte snapshots; `Z` reports status with the same ID, and `X` cancels. Retransmitted requests are idempotent. The worker matches UID and current pages, authenticates once with NTAG215 PWD_AUTH, writes only changed pages 4–12 and 32–129, verifies each page and then the entire snapshot. It never writes identity, model/salt, lock, configuration or password pages. Any failed or ambiguous authentication blocks further authentication for the app session. See the [NXP NTAG215 command specification](https://www.nxp.com/docs/en/data-sheet/NTAG213_215_216.pdf) and [UID-derived amiibo password description](https://github.com/tobywf/pyamiibo/blob/master/docs/amiibo.rst).

External feature 8192 marks actual physical scans with an optional trailing ScanAmiibo byte. Cemu sends control 35 (serial, path, before/after snapshots), then waits for control 36's verified result while servicing the serialized link independently of GPU frames. Virtual file scans preserve their original behavior. The host validates the scan path and baseline, atomically saves a CRC-protected pending journal before writing, and retains it on failure. Recovery requires every current page to equal its old or intended value; unknown/torn data is refused. Cemu gets success only after whole-tag read-back verification. Older feature/capability combinations stay read-only.

### Native and browser companion peripherals

The optional four-byte `Hello.peripheral_capabilities` extension advertises
camera, microphone, raw NFC read and verified NFC write. Old Hello payloads
remain valid. Protocol messages 33–35 carry requests, return data and physical
write jobs over the existing reliable stream; clients without capabilities
receive no requests. Camera payloads are Annex B H.264, normalized to 640×480
for Cemu's existing decoder and bounded to its 100,000-byte slot. Microphone
payloads are mono signed 16-bit little-endian PCM at 32 kHz. Mailboxes and
socket backlogs are bounded; camera overflow waits for a new keyframe.

AVFoundation/VideoToolbox own Apple capture on a serial queue. Camera discovery
never chooses a rear iPhone/iPad camera. Preferred-device notifications,
connection/interruption events and a periodic default-device check refresh the
front-camera choice; rotation is applied before aspect-fill normalization.
Android uses Camera2, ImageReader, MediaCodec and AudioRecord on workers.
Windows uses an asynchronous Media Foundation reader; Linux reads V4L2 YUYV
webcams. Both desktop paths use the existing H.264 encoder and SDL audio
capture. Missing or unplugged desktop cameras are retried while requested.

Every native request gets a fresh local callback token, distinct from the
host's wire generation. This rejects old OS callbacks even if a new host reuses
an earlier wire generation. NFC has its own token and wire generation, so
changing camera or microphone requests leaves a physical save intact. Write
jobs also carry a local epoch to reject delayed results after cancellation or
ID reuse. Backgrounding, disconnecting and stopping clear pending media.

CoreNFC MiFare and Android NfcA exchanges share `peripheral/amiibo_io.cpp`.
Only standard NTAG215 amiibo layouts and matching seven-byte UIDs are accepted.
Before writing, the complete tag must match the original/intended pages. The
worker authenticates once, writes changed eligible pages in the existing
GamePad order, verifies each page immediately and then reads the entire dump
back. Authentication failure latches for the client process. The host retains
its existing physical-save journal and Cemu acknowledgment behavior.

Web Play advertises only camera/microphone capabilities. Its assigned GamePad
viewer returns binary message 19 using the shared payload decoder. Other
viewers, stale generations, oversized packets and unrequested inputs are
rejected. WebCodecs emits Annex B video from a VGA canvas; an AudioWorklet
converts capture to 32 kHz PCM. Visibility/device-change events reconcile the
capture graph. Web NFC is NDEF-oriented and cannot issue amiibo raw commands.

`test_peripherals` covers bounded queues, interruption, callback token reuse,
NFC independence, write epochs, front-camera selection, malformed messages,
protected pages, wrong UID, authentication failure, interrupted write recovery
and read-back corruption. `test_web_play` covers role and generation gating.
Physical capture, fold transitions and phone NFC still require device tests;
SDK compilation and simulated raw-tag tests do not validate RF or camera
hardware behavior.
