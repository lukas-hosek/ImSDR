---
name: design-sync
description: Keep ImSDR and its design canvas the same size for size. Use when implementing a plate or a change to it, when updating the canvas to the current app, and when asked whether the app looks like the design.
---

# ImSDR and its design canvas

Read `src/third-party/imgui-bevel/.claude/skills/design-sync/SKILL.md` first. It is the procedure for any app that uses the library: what a size in CSS is in the code, how to render and measure plates with its `plate.py`, how to compare, and how to update the design. This file adds what is special about ImSDR.

- **The canvas** and how to read it: see "Design" in `.claude/CLAUDE.md`. Most Hybrid* plates need `Hybrid`, `Spectrum`, `PopSdr`, `PopRadio` and `PopDisplay` beside them
- **The plates of the main window** are 1440 × 900. Run the app with the `gui-test` skill: `SDL_VIDEO_X11_SCALING_FACTOR=1 $G start`, then `$G resize 1440 900`
- **Popover plates** are 340 wide, which `--size 340,420` renders
- `plate.py` runs in the project venv: `.venv/bin/python src/third-party/imgui-bevel/.claude/skills/design-sync/plate.py`
- `tests/ui/TextSizeTest.cpp` checks that text has the size that it has in CSS
- Control columns and the margins of rules that the panels share are in `src/modules/panels/IModulePanel.hpp`

## Where the app departs from the plates on purpose
- The tooltip of Buffer and Dropped is 30 px wider than plate P, for "Baseband player" and for hundreds of gaps
- The digits of a dial are a whole number of pixels apart, so a dial is up to 4 px narrower or wider

Keep this list up to date, and say so to the user when it grows.
