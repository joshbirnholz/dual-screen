# Wii U GamePad streamed keyboard — current handoff

Last reconciled against the working tree and saved validation logs: **2026-11-30**.

## Status: PAUSED

The user explicitly requested pausing because usage is nearly exhausted. Their latest request is to make this document accurate. **Do not resume implementation until asked.** No keyboard build or rendering job remains running.

The keyboard is an **uncommitted, unreleased implementation in progress**. Desktop builds, focused checks and actual-app screenshots exist; full release validation and real GamePad testing do not. The most recent requested Shift/Caps Lock, disabled-key, Space badge and sound changes are **not implemented**.

This document replaces the earlier chronological updates. The implementation and geometry below describe current code, not earlier revisions.

## User requirements

- Render an LVGL-backed touch keyboard on the host PC and stream it through the existing Wii U GamePad menu overlay. Do not add a native WUP keyboard or switch away from hardware video decoding.
- Activate only for an actual Wii U GamePad bottom-screen companion for now. Keep the component reusable for other clients later; do not enable it on them yet.
- Support Cemu text requests (e.g. BotW horse names) and Dualscreen text fields (DS nickname, controller profile names).
- Show the text alert and editable text above the keyboard. **No separate Cancel/OK buttons beside the field**; confirmation/cancellation are available on the keyboard/guide.
- Follow the supplied Switch/Switch 2 keyboard layout and proportions, but use Dualscreen’s colors, Inter font and chosen DS accent.
- Uniform key gaps and key font size; backspace symbol rather than “Delete”; Nintendo button badges; right-aligned tappable control guide. Guide uses arrows for L/R, left-stick click Shift, X Cancel, A Select, + OK.
- Accent-filled OK with readable text; an accent selection ring that remains distinct on selected OK. Text-entry border must be uniformly white.
- Latest pending requests are listed separately below.

## Repositories and instructions

- Workspace: `/Users/compc/dual-screen`; branch `codex/wup`; HEAD `5fa0bd75` (`Include C++ memory functions explicitly for Linux`). All keyboard work is still in the working tree.
- **Preserve the unrelated pre-existing user edit `apple/ios_scene_lifecycle.m`. Do not stage or revert it.**
- Read `CLAUDE.md`: commit features separately; full `ctest --test-dir build -j4 --output-on-failure` must pass before every push; keep README, guide, technical/build docs and ROADMAP current when shipping.
- The actual auto-update base is `claude/emulator-display-streaming-xnfjj0`, not literal main. Cemu base is `claude/dualscreen-frame-link`.
- `/Users/compc/cemu-dualscreen` is clean. No native WUP or Cemu source changes were made for this keyboard. Shared external-link/audio sources were not changed.
- The prior completed release in this chat was host 280, WUP v0.8.18, Cemu 52 for physical amiibo scan/write-back. These are historical release facts, not a fresh check of GitHub’s latest state.
- No skill was used. Do not spawn agents unless explicitly requested.
- Sandbox is read-only: edits, builds, rendering and CTest commands have required `exec_command` with `sandbox_permissions: require_escalated`. Even `ctest -N` tries to write logs; use escalation or inspect generated test files for enumeration.

## Current implementation

### Component and dependency

New files:

- `src/ui/touch_keyboard.hpp`, `src/ui/touch_keyboard.cpp`
- `cmake/keyboard_lv_conf.h`
- `tests/test_touch_keyboard.cpp`

`TouchKeyboard : MenuPage` uses LVGL 9.2.2 for UTF-8 textarea editing, character limits and keyboard maps/mode switching. Dualscreen renders keys/text with its existing QuadRenderer, Inter TextRenderer and `ui_theme()` accent. LVGL has a headless display with a paused refresh timer; it does not rasterize another framebuffer. Nothing new runs on the physical pad.

Layout/hit-testing now normalize key rectangles onto a common grid rather than using LVGL’s weighted rectangles, which gave the bottom row different spacing. The code still includes LVGL’s private button-matrix header and accesses `btn_cnt`; the source comment about reading button rectangles is now stale and can be cleaned up. All four configured maps share 48 keys: 11 on each of four rows and four on the bottom, with Space spanning eight columns.

Public device-neutral policy functions:

- `set_hosted_keyboard_enabled`, `hosted_keyboard_enabled`, `hosted_keyboard_supported`
- `set_hosted_keyboard_rendering`, `hosted_keyboard_rendering`, `hosted_keyboard_open`

App enables only for `host_session->is_gamepad_companion()`, plus explicit developer previews. Without `DS_HOSTED_KEYBOARD`, the component compiles as a portable stub.

`CMakeLists.txt` fetches LVGL v9.2.2 from:

`https://codeload.github.com/lvgl/lvgl/tar.gz/refs/tags/v9.2.2`

SHA256: `129b4e00e06639fa79d7e8a6cab3c1ecce2445b1a246652ccd34f22e7b17ad6f`.

Fetch is enabled for desktop and excluded for Android/IOS/TVOS and system names iOS/tvOS/NintendoSwitch. `dualscreen_core` links LVGL and privately defines `DS_HOSTED_KEYBOARD`. `cmake/companion_sources.cmake` and `switch/Makefile` include the new cpp, which is a stub in those companion builds.

**Pending:** LVGL MIT attribution and license packaging in `THIRD_PARTY.md`/distribution assets. Cross-platform build verification is also pending.

Local CMake cache uses:

`FETCHCONTENT_SOURCE_DIR_LVGL=/tmp/dualscreen-wup-homebrew-nfc/libwup/third_party/lvgl`

The downloaded archive is `/tmp/dualscreen-lvgl-v9.2.2.tar.gz`. CI should fetch normally; do not commit the local cache path. Avoid repeatedly reconfiguring: build-stamp changes can trigger broad recompilation.

### Actual geometry and appearance

All geometry is in virtual 854x480 coordinates, uniformly scaled and centered:

- Keyboard panel starts at y180 (37.5% of screen height).
- Matrix starts `(36,223)`, width 702, height 211. Shared 11-column/five-row grid has **2px gaps** at 1x, scaled uniformly at larger sizes.
- Bottom-row short keys align with the columns above. Space spans eight columns.
- Right column: x740, width78. Backspace y223/h41; Return y266/h83; OK y351/h83. Bottom edge is y434; gaps match the matrix.
- Text alert/title is above a wide field; field border is white and caret accented. No top Cancel/OK buttons are rendered or navigated to.
- Key label size is uniformly 16 (TextRenderer scale 16/8), including Return, OK and Space. Backspace uses `⌫`.
- OK always has DS accent fill; foreground is black or white selected by contrast.
- Selected key gets an external accent ring with a dark inset, drawn after all keys so adjacent keys cannot cover it. This remains distinct on filled OK.
- B/Y/+ badges currently draw at 24px in the top-right corner of Backspace/Space/OK. **Moving Y next to Space is pending.**
- Footer is right-aligned at x818/y451: L “←”, R “→”, left-stick click “Shift”, X “Cancel”, A “Select”, + “OK”. Guide entries 2000..2005 are touchable through the same MenuPage tap path.

Entry IDs: matrix keys 2..49; Backspace 1000, Return 1001, OK 1002. Legacy activation IDs 0 Cancel/1 OK still exist, but have no rendered rectangles. Guide IDs 2000 L, 2001 R, 2002 Shift, 2003 Cancel, 2004 Select, 2005 OK.

### Forms, streaming and input

- `TextEntryPopup` lazily owns a shared_ptr<TouchKeyboard>, routes editing/update/taps to it and copies text back. Normal clients retain the existing popup.
- Full keyboard renders only in the GamePad overlay rendering context. The TV continues showing the original text alert, updated with the same text.
- SettingsScreen and ButtonMappingScreen bypass platform text editors when hosted keyboard is enabled. WUP profile naming is handled by the host rather than marked `naming_elsewhere`.
- Close paths release keyboard state in TextEntryPopup, SettingsScreen and GameDialogScreen. `ButtonMappingScreen::close()` currently calls `naming_.close()` twice; harmless cleanup remains.
- WUP GameDialog is included in session `settings_open` so the overlay streams and GamePad menu input/game-input gating engages. WUP menu-press dispatch accepts GameDialog and routes to `impl.handle_ui`, not SettingsScreen.
- `HostSession::set_gamepad_keyboard` tracks active entry. Only while typing, X/Y map to existing Quit/Reset menu actions (Cancel/Space here), and L3 maps to existing Minus action → `UiAction::MenuMinus` for Shift. No wire-protocol extension was needed.
- Current shortcuts: A select, B backspace, X cancel, Y space, L/R insertion cursor, + OK, HOME cancel, L3/Minus Shift. Navigation does not wrap. First controller press after touch restores the ring without activating.
- Steam keyboard is suppressed while hosted keyboard is enabled.
- Current Shift is only a persistent lower/upper toggle; no one-shot Shift or Caps Lock state yet. Current Return confirms just like OK, and Backspace/Return are not disabled or dimmed yet.

## Latest requests — NOT implemented

1. Move the Y badge beside the word “Space,” centered as a combined word+badge group, matching Switch 2.
2. Replace the Shift text with an up arrow: outlined when off, filled when Shift is enabled; add the small dimmed dot that lights for Caps Lock. Implement behavior as well as visuals. A proposed approach to evaluate is off → one-shot Shift → Caps Lock → off, with one-shot reset after insertion; this cycle is a proposal, not an additional user-specified rule. Preserve L3 and footer Shift.
3. Dim and disable Backspace/Return appropriately across rendering, hit-testing, activation and navigation. Backspace should be unavailable at insertion position 0. Current textareas are single-line, so disabling Return rather than duplicating OK is the likely appropriate behavior. Keep OK confirmation, including valid empty DS nicknames.
4. Play the normal Dualscreen menu sounds for keyboard interaction when sound effects are enabled, on the host and GamePad, without duplicate sounds.

The last implementation turn for these requests only inspected source. No changes for these four items have been made.

### Sound investigation to resume

- Existing sounds: `src/audio/ui_sounds.hpp` defines MoveCursor, Confirm, Cancel, Error, OpenQuickMenu, SaveState, ToggleOn, ToggleOff, Bump. Reuse the normal player/selected sound pack and settings.
- `UiSoundJudge::observe` in `src/audio/ui_sounds.cpp` uses focus/rest state and pending inputs. It cannot currently observe keyboard edits/focus: `App::Impl::sound_view()` gives GameDialog only `game_dialog_screen.focus()`, which returns 0 for keyboard. Generic B means Cancel to the judge, but deletes here.
- App calls `ui_sound_judge.observe` then `play_ui_sound` each frame. A semantic keyboard sound event consumed here with priority over the generic event was considered but **not implemented**. Enriching sound-view state is another option. Keep audio in the existing app path; do not open a new audio device/player inside LVGL.
- `App::Impl::play_ui_sound` forwards via `host_session->publish_menu_sound` only for `view.menu || view.in_game`. GameDialog is not explicitly included in either condition, so verify forwarding for typing and after close/confirm.
- Host player respects its enabled flag, but `play_ui_sound` itself has no `settings.ui_sounds` guard before forwarding. Verify mute propagation so disabled effects cannot still sound on the pad. This is an investigation finding, not a tested fix.

## Validation and artifacts

### Completed

- Desktop app builds with LVGL and the current palette preview changes.
- Focused keyboard tests cover touch typing/slide-off, UTF-8 cursor insertion/deletion, existing Shift/symbol/accent maps, limits, old popup behavior when disabled, form confirmation/empty text, Cemu serial/text/cancel behavior, uniform gaps at 1x/2x and selecting/confirming OK.
- Last focused CTest run: **test_game_dialog, test_touch_keyboard, lint_menu_pages — 3/3 passed**. Log: `/tmp/dualscreen-keyboard-grid-ctest.log`.
- Generated test file currently registers **71 tests**. The full suite has **not** been run for keyboard work.
- Actual app screenshots were inspected at 854x480. Palette capture generated 32 screenshots (16 colors × regular-key/OK selection), and verified each OK fill against palette RGB. Log: `/tmp/dualscreen-keyboard-accent-renders.log`.

### Not completed

- Actual streaming to a physical GamePad; real Cemu/DS settings/profile end-to-end testing; disconnect/reconnect and input-leak checks.
- Full suite, new dependency’s Linux/Windows CI, fresh dependency fetch/cross-platform verification.
- Keyboard license attribution, user/technical/build docs and ROADMAP updates.
- Commit, push, PR, publication. No keyboard release exists from this work.

### Saved screenshots

- `docs/images/gamepad-keyboard-preview.png`: first key selected.
- `docs/images/gamepad-keyboard-ok-preview.png`: OK selected.
- `docs/images/gamepad-keyboard-accents/index.html`: full-size 32-image gallery.
- `docs/images/gamepad-keyboard-accents/overview-normal.png` and `overview-selected-ok.png`: labeled 4×4 contact sheets.
- All 32 individual gallery PNGs exist and are 854x480. These are actual app captures, not recolored mockups. They predate the four pending requests above.

### Reproduce previews

Run the existing desktop build with SDL dummy audio, for example:

```
SDL_AUDIODRIVER=dummy ./build/dualscreen --windowed \
  --start-screen gamepad-keyboard-ok-preview \
  --screenshot-at-seconds 1 --screenshot /tmp/gamepad-keyboard.ppm \
  --exit-after-seconds 2
```

Use `gamepad-keyboard-preview` for regular selection; `gamepad-keyboard-ok-preview` for selected OK. Append `-0` through `-15` to either for each DS palette color. Overrides are developer-preview only and do not change saved settings. Preview uses the actual form (`Epona`, limit 9), Nintendo glyphs and an 854x480 window, without a host/Cemu.

The preview intentionally bypasses normal no-Cemu dialog cleanup. There is no build still running and no pending exec session to resume.

Palette script: `/tmp/dualscreen-render-keyboard-accents.py`; source archive/cache paths above are also temporary and may disappear. Save the script into tools if maintaining this capture workflow.

Tooling caveats: `--simulate-touch` only holds mouse-down and never releases, so it cannot verify completed taps. Footer action activation is unit-tested, but real footer tap completion is not hardware-verified. `--simulate-key` did not produce a usable selected-OK capture; deterministic preview mode was used instead. Do not change production behavior merely to chase these hooks.

## Resume checklist (only after user asks)

1. Implement the four pending requests; add focused behavioral/sound tests and inspect fresh actual-app screenshots.
2. Verify real form routing, parent close/disconnect cleanup, input gating and unchanged behavior for non-WUP companions. Review host physical text editing and rendering-context reset.
3. Review symbols/accent layout controls: both `ABC`/`abc` currently display “Shift,” which can give duplicate labels on those pages. No predictive suggestions or IME are implemented; do not draw fake suggestions.
4. Clean up duplicate `naming_.close()` and stale private-header comment; assess whether public LVGL key-count access can remove the private dependency.
5. Add LVGL MIT attribution/package notice; update required docs/ROADMAP and affected screenshots. Verify cross-platform source lists and builds.
6. Full build and full 71-test suite before pushing. Commit only intended keyboard files, preserving the unrelated iOS edit. Merge/release through the correct auto-update base if authorized to finish shipping. Host-side keyboard changes do not inherently require a WUP version bump.

Earlier native-keyboard investigation: linking WUP kit_ask_text added about 210 KiB and exceeded native app memory by 41 KiB before heap; it also owns both framebuffers. The user chose host rendering to avoid those native costs. This is background context, not unfinished native implementation work.
