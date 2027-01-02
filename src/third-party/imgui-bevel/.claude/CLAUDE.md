# imgui-bevel

Bevelled controls for Dear ImGui, in C++20. They are lit from the top left: keys stand raised and sink when held or latched on, wells (troughs, slider and combo fields, checkboxes) are sunk into the surface, a popover is raised above it, and frames and rules are etched into it. Colour themes switch at runtime: Navy is the default; Crimson (charcoal with a red accent), hax0r (near black with a green one), Frost, Bone and Daylight (light) ship too, and a `ThemePicker` lets the user choose. JetBrains Mono is bundled, so one call gives the designed look. The code is MIT; the bundled fonts are SIL OFL 1.1.

It was extracted from wifiscan (github.com/lukas-hosek/wifiscan), which is still its main user.

## Where it is developed
- Active development happens inside the apps that use it, each with the library as a git subtree and its own branch in this repository:
  - ImSDR: `src/third-party/imgui-bevel`, branch `imsdr`
  - wifiscan: `third_party/imgui-bevel`, branch `wifiscan`
- In a subtree the app's own CLAUDE.md applies as well; it has the subtree's push and pull commands. The branches are merged into `main`, and each app gets the other's changes by pulling `main`
- A standalone checkout of this repository is for merging the app branches into `main`, tagging releases, and work on the demo
- To tell which one you are in, run `git rev-parse --show-toplevel`: in a subtree it is the app's root
- Paths in this file are relative to the library's root, so in a subtree its build dir is `build/` inside the subtree folder
- wifiscan uses Navy. A change here doesn't have to keep its look: the user brings wifiscan in line when it gets the change

## Build
- Build system: CMake. Build dir is `build/`
- Build: `cmake --build build -j$(nproc)`
- `CMakeLists.txt` lists sources explicitly. Add new .cpp files by hand
- Built on its own (top level), CMake fetches ImGui v1.92.8 with FetchContent and builds it as a core-only static `imgui` target. It also builds the demo (`build/demo/imgui_bevel_demo`), which alone adds the GLFW/OpenGL3 backends and needs GLFW. `IMGUI_BEVEL_BUILD_DEMO` exists only then. Inside another project it does neither, and links that project's ImGui target (`IMGUI_BEVEL_IMGUI_TARGET`, default `imgui`)
- The library is always `STATIC`: ImGui's global context must be the app's, and the unused fonts drop out only of a static archive
- Needs ImGui 1.92 or newer, for `PushFont(font, size)` and `style.FontScaleDpi`
- `IMGUI_BEVEL_FONTS` (on by default) embeds JetBrains Mono for `LoadDefaultFonts()`. `cmake/ImGuiBevelEmbedFonts.cmake` defines `imgui_bevel_embed_fonts()`, which apps also use for their own fonts, adding them to the atlas with `AddEmbeddedFont()` (`Style.hpp`). `AddEmbeddedFont` lives in `Style.cpp`, not `DefaultFonts.cpp`, so using it never links the bundled fonts
- There are no tests

## Run
- `./build/demo/imgui_bevel_demo [--theme NAME]`: any registered theme, the demo's own Teal included
- The agent shell has no real terminal. It can open the demo on the X display (`:0`) for a visual check with the gui-test skill, `.claude/skills/gui-test`: `python3 .claude/skills/gui-test/gui.py start|shot|click|move|key|stop`. The demo's own arguments go after `--`: `start -- --theme crimson`. Follow the skill's rules: screenshots go in the session scratchpad, and only the demo window is captured

## Layout
- `include/imgui_bevel/`: the public headers. `src/`: their implementations, and the internal `ScopedFont.hpp`, `ScopedPalette.hpp`, `EmSquare.hpp` and `Padlock.hpp`, the shape that `Bevel::DrawPadlock()` and the padlock icons share
- `Style.hpp`: `bevel::GetStyle()` (palette, `isLight`, fonts, `cornerRadius`), `DpiScale()`, `ApplyImGuiColors()` and the list-row tint alphas (`kListSelectedAlpha` etc.). It is global, like `ImGui::GetStyle()`. The controls read it every frame, so a change shows on the next frame
- `Palette.hpp`: `bevel::Palette`, 31 colours in groups: text, accent, surface, keys, wells, popover, and one for warnings. Every field defaults to Navy, so `Palette{}` is Navy and a custom theme names only the fields it changes. Keep each group together: designated initializers follow declaration order
- `Themes.hpp`: the shipped palettes `bevel::themes::Navy`, `Crimson` and `Hax0r` (dark), `Frost`, `Bone` and `Daylight` (light). A light palette spells every field. A new shipped theme is one more `constexpr Palette` there, registered in `RegisterBuiltInThemes()` (`src/ThemeRegistry.cpp`)
- `ThemeRegistry.hpp`: `Theme` (name, palette, `isLight`), `RegisterTheme`, `Themes`, `FindTheme`, `ApplyTheme`. The built-ins are registered through `RegisterTheme` on first use, like an app's own. `isLight` picks the light mappings in `ApplyImGuiColors` and tells apps which background their own colours must suit
- `DefaultFonts.hpp`: `LoadDefaultFonts()` adds JetBrains Mono Regular, SemiBold and Italic (from `fonts/JetBrainsMono/`) to the font atlas and to `GetStyle().fonts`. They sit in their own object files, so an app that never calls it doesn't link them
- A font size counts the em square, as in CSS and so in the designs, not the height of a line as in ImGui. `src/EmSquare.cpp` does it for every font that `AddEmbeddedFont()` adds, with `ImFontConfig::ExtraSizeScale` and a font loader that wraps ImGui's for `stb_truetype` to put the baseline where CSS has it. A line is as tall as the size, as in ImGui, so letters reach out of it a little and a control must not derive its layout from how tall they are
- `Bevel`: paints everything: keys, wells, the slider grab, the raised frames of popovers and docked windows, the popover's notch, small raised tags, etched frames and rules, the padlock and the tints of a list's rows. It is draw-list only; the controls handle interaction and call it to paint. `GetStyle().cornerRadius` sets every radius
- The controls: `KeyGroup` (keys in a trough; `SetHeight` for a smaller row, `SetVertical` for keys one above the other, `SetKeys` for keys that come and go, `SetDot` for a dot that does; icon painters get the key's rect, and an icon key can have a badge and a dot in its corner, while a label of an icon key only names it; with an `iconOn` it shows another icon while it is on, also greyed out; a text key can have a `leadingIcon` before its label; a greyed-out key that is on keeps its pressed look; the warning mask paints a key's content in `warn`), `SegmentedControl`, `PushButton`, `Checkbox`, `StopSlider`, `ComboBox` (options can have a note and a strip of colours, and be greyed out), `FrequencyDial` (an `int64_t` in Hz, in a `DialState`, which may show dashes for none; the wheel steps a digit, a right click zeroes it and those after it, a click opens a text field), `NumberField` (a `double`, changed with every key the user types, with an optional unit at its right end), `TextField` (a line of text, the same way, with a hint while empty; a text longer than a name needs its `maxLength`), `LevelMeter` (holds the peak by itself, or shows a level without one, or one that is too low; `SetHeight` for one that has to stand out, `SetMark` for a line at a level that matters), `ScrubBar` (a position in seconds along a length, with an optional envelope and markers; a drag scrubs and the hover tag shows the time), `Popover` (`Begin` either hangs it under a key or places it on an edge of an area, `BeginTooltip` places it there as a tooltip, and `BeginDialog` in the middle of an area as a dialog that only the caller closes; has list rows), `EditableList` (the rows of a popover that the user renames and removes, except those that aren't `editable`; it reports each change, which the caller makes; call `FinishRenaming` in every frame in which it isn't drawn, or the name being typed is lost when the popover closes; it draws the cross before the row, which would take its click), `DockWindow` (raised like a popover, folds to its header; a selected one has an accent title, and reports clicks on its header; `SummaryTone` sets the summary upright in the accent or warning colour, and then shows it while the window is open too; one that is a little too long comes closer to the title and the keys before it is cut off; `SetHeaderKeys` for keys that come and go; `BeginFlownOut` draws the same window, without the chevron, in a `Popover` with `PopoverMargins::DockWindow`), `SidePanel` (a column of docked windows under a heading with a fold key, and headings with keys between them; `AlignRestToBottom` puts the windows that follow at its bottom while there is room; scrolls with its own scrollbar when overfull; its width belongs to the caller), `Rail` (the folded side panel: a raised strip of vertical key troughs, under the key that unfolds it; `KeysAtBottom` for the last one), `EtchedPanel`, `Splitter` (its size belongs to the caller, in screen px), `ScrollBar` (lies either way; which part is visible belongs to the caller, as a `double` in any unit, and so does the mouse wheel; `SidePanel` has one) and `ThemePicker` (a contrast-icon key opening the registered themes, each with a sample painted in its palette through `detail::ScopedPalette`). Each is a member object, configured once and rendered every frame with the caller's state, which the caller owns
- `Form`: static methods that lay out the rows inside a `Popover` or a `DockWindow`. `Section` can have keys at its right end; it takes `SetNextItemWidth`, which `SidePanel::Section` uses for its inset. `Popover::Section`, `Row` and `Rule` are the older names of three of them. `Rule` takes a margin, as designs differ in it. `Info` and `Unit` belong behind the control that was drawn last. `KeysAtEnd` does too, but the `Row` before it has to leave the room for its keys, with the same gap. `KeyRow` moves keys that don't fit left towards the label. `LockNote` is a caption behind a padlock, and `CaptionRow` one with a button beside it
- `Paragraph.hpp`: text of several lines with `fonts.lineHeight` between them, for which ImGui has no setting, and with a break after an underscore in words that are too long for a line, such as names of files. And `Tooltip()`, which shows one in `fonts.regular` at `smallSize` wherever it is called. The controls use it for all small print
- `GreyedOut.hpp`: an object that greys out what is drawn into the current window while it lives. It fades the vertices afterwards, by an alpha that the caller can choose, so it works with every control, and disables ImGui's items for the mouse. `KeyGroup`, `PushButton` and `FrequencyDial` have their own greyed-out look instead
- `Icons.hpp`: icon painters for `KeySpec`, scaled with the key's font by `IconScale`, which apps' own painters use too
- ImGui draws a window's scrollbar inside `Begin`, so `Bevel::DrawRaisedWindow` repeats it on top of the frame. Anything else painted over a whole window afterwards would hide it again
- Fonts:
  - `KeyGroup`, `SegmentedControl`, the `Checkbox` caption and a `Rail`'s keys use the caller's current font. The keys of a `Form::Section`, and so of a `SidePanel`'s headings, push `fonts.regular` at `smallSize`, like a `DockWindow`'s header keys.
  - Field values push `fonts.regular` at `smallSize`, a form's section headings and a docked window's title push `fonts.semiBold` at `captionSize`, and `Popover::Begin` and `DockWindow::Begin` push `fonts.regular` at `bodySize`. A form's small print is `fonts.regular` at `captionSize`.
  - A `FrequencyDial` has sizes of its own (`SetSize`), and its label pushes `fonts.semiBold`.
  - The notes of a `ComboBox`'s options push `fonts.italic` at `captionSize`. It is also for the app's own emphasized text, set at the size of the text around it.
- A text key's padding follows the font, 11 px at 15 px: a form's keys are smaller than a toolbar's
- Sizes in code are px at 1x scale. They are multiplied by `DpiScale()` and rounded to whole pixels, so one-pixel edges stay crisp
- `demo/main.cpp`: a GLFW + OpenGL3 window with every control (a scroll bar under the wave picks the cycles that are visible, and a take below it shows the scrub bar), a theme picker at the right end of the toolbar, and a theme of its own (Teal) registered to show the API
- `docs/`: the README screenshots, one per shipped theme: `navy.png`, `crimson.png`, `hax0r.png`, `frost.png`, `bone.png`, `daylight.png`

## Design system
- The controls are designed in the claude.ai Design System "imgui-bevel": https://claude.ai/artifact/N2LaX7UvqztMoBiP9RSoWe (slug `aa3fb890-278e-4d7f-968a-ef03dbdc9d97`). It is private to the maintainer
- It has every control in every state, Navy and Daylight side by side, the bevel's anatomy, all five palettes with what each colour paints, and the typography rules
- Its `tokens.json` mirrors `Palette.hpp`, `Themes.hpp`, the font sizes in `Style.hpp` and the controls' metrics (px at 1x). The previews, `components/*/preview.html`, are static renditions hand-written from the controls' code and styled by `components/bundle.css`, the bevel recipe in CSS. There is no JS bundle
- The user may ask to bring it up to date with the code, after a new control, a new theme or a changed metric, or to use it as the reference when designing a new control or theme
- The skill `design-sync` (`.claude/skills/design-sync`) is for apps that use the library and have a design of their own: how sizes in CSS become those in the code, and a script that renders and measures the pages of a design. Keep its table in step with the controls

## Coding guidelines
- Write human-readable, self-explaining code.
- Use self-explaining names for variables and classes.
- Use namespaces to separate logical parts: the public API is in `namespace bevel`, the presets in `bevel::themes`, and internals in `bevel::detail` or an anonymous namespace in the .cpp.
- Use virtual interfaces where a class has, or is expected to have, more than one implementation, or where callers should depend only on the contract.
- Prefer methods to free helper functions if the routine logically belongs to a class.
- Add short comments to non-trivial code sections. Explain **why, not how**
- Do not duplicate code.
- Formatting: `.clang-format` (Allman braces, tabs, 120 columns).
- Keep it generic. It depends only on ImGui and the standard library. Names, comments and examples never refer to an app: say "a settings popover", not "the HackRF settings".

Every file starts with this header:
```cpp
// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
```

### Naming conventions:
- Namespaces `namespace bevel`
- Interface classes: IPascalCase `class IIconPainter`
- Implementation classes: PascalCase `class StopSlider`
- Function variables: camelCase `int stopCount;`
- Member variables: prefixed by underscore `std::string _id;`
- Fields of plain data structs (`Palette`, `Fonts`, `KeySpec`): camelCase with no underscore, so designated initializers read well `Palette{.accent = ...}`
- Free functions, member functions and member types: PascalCase `float DpiScale();`
