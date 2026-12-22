# hax0r theme: plan

Design: the canvas page "hax0r theme · proposal" and [hax0r-architecture.md](hax0r-architecture.md).

**Progress:** all 4 steps done.

## Steps
- [x] **1. The theme hax0r in imgui-bevel.**
  - `themes::Hax0r` in `Themes.hpp`, registered after Crimson.
  - The library's README and CLAUDE.md, the comment in `ThemeRegistry.hpp`, its `gui-test` skill, and `docs/hax0r.png`, a screenshot of the demo like those of the other themes.
  - `theme_row()` in `tests/long_run`, as the list is one row longer.

  *Tests:* in `StatusBarTest`:
  - the theme is found by its name and is a dark one;
  - the themes come in the order of the design, all dark ones before the light ones.

  Then, with `gui-test`: the demo in hax0r with every control, and the app at 1440 × 900 against the plates HaxPicker and HaxMain.

  *Done:* all tests pass and the build has no warnings. The demo was checked with its popover, lists, greyed-out controls and a meter that clips. The app was checked with a recording of known signals: the list of themes, the radio's settings, and the player. The colours in the screenshot are exactly those of the palette. The session keeps the theme. The first row of the theme list is at y = 692, as `theme_row()` has it now.
- [x] **2. The waterfall palettes Crimson and hax0r.**
  - Two entries in `WaterfallPalette.cpp`, after Navy.
  - `change_display()` in `tests/long_run`.

  *Tests:*
  - in `SpectrumViewTest`, that the palettes Navy, Crimson and hax0r get lighter all the way, and begin with the `wellFill` of their theme;
  - in `DisplayPopoverTest`, the longer list and a click on Crimson.

  Then, with `gui-test`: both palettes with the signals of `tests/signals/band.py`, against the plates HaxMain, HaxCrimson and HaxPopDisplay.

  *Done:* all tests pass and the build has no warnings. In the app, the list has the order of the design, and both palettes show the noise, the stations and the keyed CW signal clearly. The palette stays when the theme changes, and the session keeps it by name.
- [x] **3. The warning colour in the documents.** What a warning looks like depends on the theme now, so architecture.md, interfaces.md, the `gui-test` skill and the comments say "the warning colour" instead of "amber". No code changes.

  *Tests:* the build has no warnings, and all tests pass.

  *Done:* both. `docs/features.md` still says "amber" once, for the wrap-up.
- [x] **4. Review** of the whole branch by the `reviewer` agent.

  *Done:* it found no bugs in the app or the library, and five small things.
  - Fixed: the long run visited only dark themes, as the light ones moved down; imgui-bevel's README still counted five themes; a comment was longer than 120 columns; and the architecture file left out the contrast of a warning on a key.
  - Fixed in part: the table below read as if the long run now reached every row of every list. It reaches the first nine.
  - Left as it is: a list of more than nine rows scrolls, which `pick_row()` doesn't do, so the long run still never picks the wide filters of the HackRF. That is older than this branch and has nothing to do with the theme.

`docs/features.md` follows in the wrap-up.

## Deviations from the plan
| Step | The plan said | Done instead | Why |
|---|---|---|---|
| 2 | Only `change_display()` changes in `tests/long_run` | `LIST_ROW` is 18 instead of 16, too | The rows of the lists are 18 px apart in the app, so a click on the sixth palette hit the fifth. In the list of bins, the clicks were off from the sixth row on |

## Checks for the user
- [ ] How the theme looks on your own display, in the light in which you use it: whether the tint of the background is as faint as you want it.
- [ ] Both waterfall palettes with real signals: whether weak ones stand out enough from the noise.
