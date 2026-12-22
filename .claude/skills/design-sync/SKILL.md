---
name: design-sync
description: Keep ImSDR and its design canvas the same size for size. Use when implementing a plate or a change to it, when updating the canvas to the current app, and when asked whether the app looks like the design.
---

# ImSDR and its design canvas

Read `src/third-party/imgui-bevel/.claude/skills/design-sync/SKILL.md` first. It is the procedure for any app that uses the library: what a size in CSS is in the code, how to render and measure plates with its `plate.py`, how to compare, and how to update the design. This file adds what is special about ImSDR.

- **The canvas** and how to read it: see "Design" in `.claude/CLAUDE.md`. Most Hybrid* plates need `Hybrid`, `Spectrum`, `AirspyWindow`, `RtlSdrWindow`, `PopSdr`, `PopAirspy`, `PopRtlSdr`, `PopRadio` and `PopDisplay` beside them
- **The plates of the main window** are 1440 × 900. Run the app with the `gui-test` skill: `SDL_VIDEO_X11_SCALING_FACTOR=1 $G start`, then `$G resize 1440 900`
- **Popover plates** are as wide as the popover in the app: 350 for the settings of a module, which `--size 350,420` renders, and 340 for Display
- `plate.py` runs in the project venv: `.venv/bin/python src/third-party/imgui-bevel/.claude/skills/design-sync/plate.py`
- `tests/ui/TextSizeTest.cpp` checks that text has the size that it has in CSS
- Control columns and the margins of rules that the panels share are in `src/modules/panels/IModulePanel.hpp`

## Where the app departs from the plates on purpose
Nowhere at 1x scale. At others, the digits of a dial are still a whole number of screen pixels apart, so a dial can be a few pixels narrower or wider than the plate would be at that scale.

List every departure here, and tell the user about it.
