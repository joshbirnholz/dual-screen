# Working on Dualscreen

## The work list

`ROADMAP.md` is the ongoing, ordered list of work. Read it at the start of a
session. Work from the top unless asked otherwise. When an item ships, delete
it from the list in the same push; when something new is asked for, add it
where it belongs in the order; when an item is dropped, remove it. Keep the
list current -- it is how work carries across sessions.

## How changes are made

- Commit and push each fix or feature on its own.
- Run the tests touched while working; run the full suite (`cd build && ctest
  -j4`, about 6 minutes) before every push, and push only when it passes.
- The Cemu fork (joshbirnholz/cemu-dualscreen, branch
  `claude/dualscreen-frame-link`) shares `src/core/external_frame_link.{hpp,cpp}`
  with this repo as `src/dualscreen/core/`, and `src/audio/audio_stretch.{hpp,cpp}`
  as `src/dualscreen/audio/`; the two copies stay identical.
- The Azahar fork (joshbirnholz/azahar-dualscreen, branch `dualscreen`)
  shares `src/citra_libretro/dualscreen/dualscreen_azahar.h` with this repo as
  `src/core/dualscreen_azahar.h`; the two stay identical below the copy's
  opening note.

## How the app should feel

- Every menu works the same with a pad, touch, mouse and wheel, on whichever
  device it is drawn; every page is a `MenuPage` (see `src/ui/menu_page.hpp`
  and the `lint_menu_pages` test). With two devices, a page of the host's is
  one page on both: cursor, popups and scroll the same -- but for Settings and
  its pages, which are each device's own.
- Selection works as a Switch's: a finger held on a row, button or choice
  fills it, sliding off to scroll takes that back, and lifting chooses it --
  one tap. A finger going down anywhere hides the cursor's ring, and a popup
  put up after a tap has nothing highlighted; the pad's next press brings
  the cursor back where it was without moving it. The fill is only ever
  for a finger held there; the cursor is always a ring, popups' buttons and
  dropdowns' choices included. Behind an alert nothing is ringed; behind a
  dropdown, only the row it was opened from, with a dim ring and no fill. Smooth
  scrolling, no wrap-around; held directions repeat every 75 ms; the cursor
  never moves unexpectedly.
- B goes back one level; the menu button closes everything.
- Title Case for menu labels (but "Save slot", as the Switch spells it).
- Values right-aligned; no yellow or orange text. Devices are named by their
  names. Dialogs speak in the future tense ("will change"). Info-level log
  lines are worded as a player would say them.
- Steam Input is the only source of truth for what a button does.

## The README and the docs

Josh's rules for the documentation, to keep from now on:

- `README.md` is for people using Dualscreen, not for people working on it:
  what it is, its features, which devices it runs on, how to install it, how
  to use it at a high level, a short section on building it, and links to
  the other docs. Keep it short. No implementation details, internal names,
  log lines, measurements or history there.
- The details go in `docs/`: `docs/guide.md` for everything the app does and
  every setting, in depth; `docs/technical.md` for how it works (streaming,
  latency, files, `settings.json`, the command line, tests);
  `docs/building.md` for building every platform and how updates are
  published.
- When a change adds, removes or renames a feature, a setting or a menu
  entry, update the README's feature list (if it is a feature a user would
  care about) and the guide in the same push. Check what the docs say
  against the code rather than against older docs.
- The screenshots in `docs/images/` must show the app as it is now. After a
  change to anything they show, run `tools/readme-screenshots.sh` (it renders
  them offscreen with the mock cores) and commit the new pictures.
