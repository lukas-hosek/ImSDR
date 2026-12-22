# hax0r theme: architecture

Design: the canvas page "hax0r theme · proposal". Plan: [hax0r-plan.md](hax0r-plan.md).

A sixth theme, dark with green accents, a waterfall palette that matches it, and one that matches Crimson. All three are only colours: no control, layout, setting or file format changes.

## The theme, in imgui-bevel

`bevel::themes::Hax0r` in `Themes.hpp`, a `constexpr Palette` after `Crimson`. `RegisterBuiltInThemes()` registers it as `{"hax0r", themes::Hax0r, false}`, also after Crimson. The list shows the themes in the order in which they are registered, the dark ones first: Navy, Crimson, hax0r, Frost, Bone, Daylight. The name is in lowercase where the user sees it. wifiscan gets the theme with its next pull.

| Field | Colour | Field | Colour |
|---|---|---|---|
| `text` | 230, 237, 232 | `keyFaceOnHover` | 26, 31, 27 |
| `valueText` | 201, 211, 203 | `keyHighlight` | 74, 83, 76 |
| `mutedText` | 157, 172, 161 | `keyHighlightHover` | 87, 97, 90 |
| `accent` | 23, 205, 79 | `keyShadow` | 19, 23, 20 |
| `accentText` | 76, 247, 113 | `keyOnHighlight` | 46, 55, 49 |
| `accentTextHover` | 172, 255, 189 | `wellFill` | 12, 16, 13 |
| `grabHighlight` | 172, 255, 189 | `wellShadow` | 0, 0, 0 |
| `grabShadow` | 0, 110, 41 | `wellHighlight` | 43, 52, 46 |
| `background` | 11, 15, 12 | `sliderTick` | 77, 86, 79 |
| `outline` | 5, 7, 5 | `popoverBg` | 24, 29, 25 |
| `etchHighlight` | 40, 47, 42 | `popoverHighlight` | 61, 70, 63 |
| `keyFace` | 40, 47, 42 | `popoverInnerShadow` | 11, 15, 12 |
| `keyFaceHover` | 48, 57, 51 | `warn` | 254, 120, 2 |
| `keyFaceHeld` | 27, 32, 28 | | |
| `keyFaceOn` | 21, 26, 22 | | |

The three translucent fields, `onInnerShadow`, `popoverShadow` and `listHoverTint`, keep Navy's values, as in Crimson.

- **Neutrals:** each has the luma of its Navy counterpart, to within 1 of 255, so the bevels look as deep. Their tint is a green, weaker than Navy's blue everywhere: about half as strong in the keys and popovers, and four fifths in the background, which has little tint in Navy too.
- **Contrast:** 5.8:1 at the lowest for labels, values and small print, on an idle key, which is the same as in Navy. A warning on a key, such as REC after a failed recording, has 5.2:1, and 4.5:1 while the mouse is on it. Navy's amber has 6.8:1 and 6.0:1.
- **`warn` is orange**, not Navy's amber, which is too close to the greens. It colours what `warn` colours in every theme: warning texts, and a level meter that clips or runs full. Green-blind people can hardly tell it from the accent at the end of a meter. That is accepted, as the other themes don't have the problem.

Nothing in ImSDR needs the new theme by name. The spectrum's trace, fill, grid and bands are mixed from the palette, the session stores the theme by name, and the picker makes its list as long as there are themes. The red of REC is the same in every theme.

## The waterfall palettes, in ImSDR

Two more entries in `kPalettes` in `ui/WaterfallPalette.cpp`, "Crimson" and "hax0r". They follow Navy, so that the palettes of the themes are together and in the order of the themes: Classic, Navy, Crimson, hax0r, Turbo, Gray. Classic stays the first, which is the default. The view's settings store the palette by name, so the new order doesn't change what the user picked. The GPU gets 256 colours as with every other palette.

| Stop | Crimson | Lightness (OKLab) | hax0r | Lightness | Comes from |
|---|---|---|---|---|---|
| 1 | 16, 15, 15 | 0.17 | 12, 16, 13 | 0.17 | the theme's `wellFill`, so that an empty waterfall and the spectrum match |
| 2 | 37, 16, 16 | 0.20 | 12, 40, 20 | 0.25 | |
| 3 | 103, 21, 21 | 0.34 | 5, 93, 38 | 0.42 | |
| 4 | 239, 68, 68 | 0.64 | 23, 205, 79 | 0.74 | the theme's `accent` |
| 5 | 252, 165, 165 | 0.81 | 172, 255, 189 | 0.93 | the theme's `accentTextHover`, the colour of the trace |
| 6 | 255, 255, 255 | 1.00 | 255, 255, 255 | 1.00 | |

Both only get lighter from stop to stop, so a stronger signal is always brighter. Stops 2 and 3 set how the noise floor looks. They are darker in Crimson: as light as in Navy, the red of the noise competed with the signals.

The theme doesn't switch the palette: it is picked in Display.

## What else changes

- **`tests/long_run`:** the theme list opens upwards, so a sixth theme moves its first row up by 31 px, to y = 692. `theme_row()` has to follow, or the run would end on Crimson instead of Navy, and it reads its pictures by their colours. `change_theme()` begins one row further down, so that it still visits a light theme. `change_display()` picks one of six palettes. The rows of a list are 18 px apart, not 16 as `LIST_ROW` had it, or it would never reach the last palette.
- **The word "amber"** in architecture.md, interfaces.md, features.md, the `gui-test` skill and the comments becomes "the warning colour", as it is orange in hax0r.
- **imgui-bevel's own texts:** the list of themes in its README, its CLAUDE.md and `ThemeRegistry.hpp`, and a screenshot of the demo, `docs/hax0r.png`, beside those of the other themes.
- **docs/features.md:** the theme in the list under the status bar, and the two waterfall palettes.

Its design system on claude.ai also lists the palettes. It is updated only if the user asks.

## Tests

- `StatusBarTakesItsThemeByName` also picks "hax0r" and checks that it is a dark theme, and a new test checks the order of the themes.
- `DisplayPopoverTest` expects six palettes. `PalettesRunThroughTheirStops` covers the new ones without a change.
- A new test in `SpectrumViewTest.cpp` checks that the Navy, Crimson and hax0r palettes get lighter all the way and begin with the `wellFill` of their theme.
- With the `gui-test` skill: the app in hax0r and in Crimson, each with its own waterfall palette, against the plates at 1440 × 900, and the lists of themes and palettes. The same with imgui-bevel's demo, which shows every control.
