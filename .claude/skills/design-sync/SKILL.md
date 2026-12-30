---
name: design-sync
description: Keep ImSDR and its design canvas the same size for size. Use when implementing a plate or a change to it, when updating the canvas to the current app, and when asked whether the app looks like the design.
---

# ImSDR and its design canvas

Read `src/third-party/imgui-bevel/.claude/skills/design-sync/SKILL.md` first. It is the procedure for any app that uses the library: what a size in CSS is in the code, how to render and measure plates with its `plate.py`, how to compare, and how to update the design. This file adds what is special about ImSDR.

- **The canvas**, how to read it, its pages, and the way of a design from "· planned" to "· implemented": see "Design canvas" in `.claude/CLAUDE.md`
- **What the plates are made of:** `Hybrid` is the main window and the interactive mock. The other plates of the main window, Hybrid*, Lock*, `BbSidebar`, `AhrptMain`, `AhrptWide` and TitleTabs*, only mount it, with attributes for the state that they show. They need these beside them: `Hybrid`, `Spectrum`, `HackRfWindow`, `AirspyWindow`, `RtlSdrWindow`, `RadioWindow`, `AhrptWindow`, `PopSdr`, `PopAirspy`, `PopRtlSdr`, `PopRadio`, `PopAhrpt` and `PopDisplay`. The windows and popovers are shared too with `HackRfDetails`, `AirspyDetails`, `AirspySpurs`, `RtlSdrDetails`, `RadioStates`, `AhrptStates` and the other PopRadio*: change a control once, in its component
- **The defaults of `Hybrid`** are the mock: an RTL-SDR, one radio, and nothing open. `source="live"` is the HackRF, `radio2="{{ true }}"` adds the second radio, `ahrpt="{{ true }}"` the MetOp AHRPT decoder, and `pop="r1set"` opens the first one's settings. The others are those that its script reads from `this.props`
- **The plates of the main window** are 1440 × 900. Run the app with the `gui-test` skill: `SDL_VIDEO_X11_SCALING_FACTOR=1 $G start`, then `$G resize 1440 900`
- **Popover plates** are as wide as the popover in the app: 350 for the settings of a module, which `--size 350,420` renders, and 340 for Display
- `plate.py` runs in the project venv: `.venv/bin/python src/third-party/imgui-bevel/.claude/skills/design-sync/plate.py`
- `tests/ui/TextSizeTest.cpp` checks that text has the size that it has in CSS
- **Themes:** the colours of every theme but Navy, the default, are in a stylesheet of the canvas, as `.th-<theme>`, copied from `Themes.hpp` of imgui-bevel. When a theme changes, upload a new stylesheet and link the plates to it
- Control columns and the margins of rules that the panels share are in `src/modules/panels/IModulePanel.hpp`

## Updating the canvas
1. Read `project/canvas.json` and the plates to change right before the work, and keep the version: the user may have edited them
2. Change the plates in the session scratchpad and render them. `plate.py` shows only their first state, so also click what works on them, with events sent from a script in the page, and look at every plate that mounts a changed one
3. In `canvas.json`: a plate or a note belongs to the page in its `page`, a new plate also goes into `order` and a new note into `noteOrder`. 80 px between plates in a row, 120 px between rows, notes to the right of the plates, and nothing overlaps. The notes name plates by their letters: check these after moving one
4. Move or rename a page as CLAUDE.md says. Update the list of pages in the note "What is on this canvas" on "Basic design", and what `docs/features.md` says about the page
5. Publish the changed files and `canvas.json` together, based on the version from step 1

## Where the app departs from the plates on purpose
Nowhere at 1x scale. At others, the digits of a dial are still a whole number of screen pixels apart, so a dial can be a few pixels narrower or wider than the plate would be at that scale.

List every departure here, and tell the user about it.
