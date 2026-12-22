# imgui-bevel

Bevelled controls for [Dear ImGui](https://github.com/ocornut/imgui), lit from the top left. Keys stand raised and sink when you hold them or latch them on. Sliders, combo boxes and check boxes sit in wells sunk into the surface. A popover is raised above the surface, and panels are framed by an etched groove.

Colour themes switch at runtime. **Navy** is the default; **Crimson** and **hax0r** (dark), **Frost**, **Bone** and **Daylight** (light) are included, a `ThemePicker` lets the user choose, and a theme of your own takes a few lines. JetBrains Mono is bundled, so one call gives the designed look.

<img src="docs/navy.png" alt="The demo in the Navy theme, with the settings popover open" width="49%"> <img src="docs/frost.png" alt="The demo in the Frost theme, with the settings popover open" width="49%">

<details>
<summary>Crimson, hax0r, Bone and Daylight</summary>

<img src="docs/crimson.png" alt="The demo in the Crimson theme, with the settings popover open" width="49%"> <img src="docs/hax0r.png" alt="The demo in the hax0r theme, with the settings popover open" width="49%">
<img src="docs/bone.png" alt="The demo in the Bone theme, with the settings popover open" width="49%"> <img src="docs/daylight.png" alt="The demo in the Daylight theme, with the settings popover open" width="49%">

</details>

## The controls

| Control | What it is |
|---|---|
| `KeyGroup` | A row of keys in a trough, with text or icons. You decide which keys are latched on, which are greyed out, and what a click does. `SetHeight` fits it into a smaller row, such as a status line, and `SetVertical` stands the keys one above the other. An icon key can carry a small badge, such as a number, and a coloured dot in its corner, such as one that says that something records or is in use; `SetDot` switches it. It can also show another icon while it is on, such as a closed padlock for an open one. A text key can have a small icon before its label. Keys can be painted in the warning colour, such as one whose action has failed. |
| `SegmentedControl` | A `KeyGroup` with exactly one key on, such as a choice of view. |
| `PushButton` | A raised key standing on its own. It can be greyed out. |
| `Checkbox` | A sunken box with a check mark, then a caption. |
| `StopSlider` | A slider over a fixed number of stops that shows your text, with optional tick marks. |
| `ComboBox` | A drop-down list in a sunken well. Its options can have a note, a strip of colours, such as those of a colour map, and be greyed out. |
| `FrequencyDial` | Eleven digits in a well, up to 99.999 GHz. The mouse wheel steps the digit under the mouse, with a carry, a right click sets it and those after it to zero, and a click lets the user type a frequency. It can be locked, with a padlock, or greyed out, with or without a frequency. |
| `NumberField` | A well into which the user types a number, within limits. A unit, such as MHz, can stand at its right end. |
| `TextField` | A well into which the user types a line of text, with a hint while it is empty. |
| `LevelMeter` | A well that fills up with the level, and a mark that holds the peak. At full scale it takes the palette's warning colour. Without the mark, for a level known exactly such as a buffer's, it warns when told. |
| `ScrubBar` | A timeline in a well, such as that of a recording. The part already played is tinted and a raised grab marks the position. A click jumps and a drag scrubs; over it, a tag shows the time under the mouse. It can show the level along the whole length, and markers. |
| `Popover` | A raised panel with a notch that points at the key that opened it, holding a form or a list of `ListRow`s. Give it an area to stay in, the edge it sits on and the way it extends, or just the key it hangs from. `BeginTooltip` shows it the same way as a tooltip, in each frame that asks for it, and `BeginDialog` in the middle of an area as a dialog, with everything behind it dimmed. |
| `EditableList` | A list in a popover of things that the user named, such as bookmarks or presets. A click picks one, a double click renames it in place, and a small cross removes it. Beside the names there can be a number, a time, a note and a small tag. Rows can be greyed out, with a tooltip that says why, and some can be fixed, such as presets that come with the app. |
| `DockWindow` | A small raised window for a sidebar, holding a form. The chevron in its header folds it away, and the header then shows a summary. Keys, such as a cog, can stand in the header. A selected window has its title in the accent colour, and a click on the header can select it. The summary can also read as news, upright in the accent or warning colour, and then shows while the window is open too. The header's keys can change. `BeginFlownOut` draws the same window in a `Popover`, such as one that flies out of a `Rail`. |
| `SidePanel` | A column of docked windows under a heading with a key that folds it. Headings with keys, such as one that adds a window, can stand between the windows. When they don't fit, they scroll together, with a scrollbar in the same style. The last ones can stand at the bottom of the column while there is room. |
| `Rail` | A side panel folded to a narrow strip of icon keys, such as one for each window, which can fly the window out as a popover. The last keys can stand at its bottom. |
| `Form` | The layout inside a popover or a docked window: headings, also with keys at their right end, labelled rows of controls, keys or text, rows without a label that give the control the whole width, small print and etched rules. A note with a padlock says why something can't be changed. A row can end with its unit, with a small mark that explains it in a tooltip, or with keys that belong to its control. Keys that don't fit behind the label's column move left. Small print can have a button beside it, as a dialog needs it. |
| `Paragraph` | Text of several lines, which breaks at a given width, with a line height that you choose in `GetStyle().fonts.lineHeight`. `Tooltip` shows one in a tooltip, in the same size wherever it is called. |
| `GreyedOut` | Greys out whatever is drawn while it exists, such as a slider, a field or a list that can't be used at the moment. |
| `EtchedPanel` | A child window framed by an etched groove. |
| `Splitter` | The gap between two regions, with an etched grip. Dragging it moves the boundary, and a double click restores the default. |
| `ScrollBar` | A trough with a raised thumb, lying or upright, for a view that shows only a part of something, such as a zoomed plot. Dragging the thumb moves the view, and a click beside it brings it there. The thumb fills the trough while everything is visible. |
| `ThemePicker` | A key with a contrast icon that opens a list of the registered themes, each beside a sample key in its colours. |
| `icons` | Painters for the keys' icons: play, back to the start, stop, eject, cog, plus, cross, a bookmark and one with a plus, a record dot and its ring, and chevrons that fold and unfold a panel. `IconScale` sizes your own icons the same way. |
| `Bevel` | The painter behind all of them, for drawing your own controls in the same style. |

Each control is a member object: configure it once, then render it every frame with your state. Your code keeps the state; the control only shows it and reports changes.

```cpp
#include <imgui_bevel/Form.hpp>
#include <imgui_bevel/Popover.hpp>
#include <imgui_bevel/SegmentedControl.hpp>
#include <imgui_bevel/StopSlider.hpp>

class Toolbar
{
public:
	void Render()
	{
		_view.Render(_viewIndex);              // true when the user picked another view

		ImGui::SameLine();
		if (ImGui::Button("Settings"))
			_settings.Open();
		// The popover hangs from the item that opens it
		if (_settings.Begin(ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax())))
		{
			bevel::Form::Section("AUDIO");
			bevel::Form::Row("Volume", 84.0f);     // where the controls begin, in px at 1x scale
			_volume.Render(_volumeStop, 11, std::format("{} %", _volumeStop * 10));
			_settings.End();
		}
	}

private:
	static constexpr std::array<const char*, 3> kViews{"List", "Grid", "Map"};
	bevel::SegmentedControl _view{"view", kViews};
	bevel::Popover _settings{"settings", 320.0f};   // width in px at 1x scale
	bevel::StopSlider _volume{"volume", true};      // with tick marks
	int _viewIndex = 0;
	int _volumeStop = 5;
};
```

The [demo](demo/main.cpp) uses every control.

## Requirements

- C++20.
- Dear ImGui 1.92 or newer, with dynamic fonts and `style.FontScaleDpi`. This is checked at compile time.
- CMake 3.22 or newer, and an ImGui target in your build.

## Adding it to a project

imgui-bevel compiles against your app's ImGui target and does not bring its own ImGui. Your ImGui config and backends therefore stay yours, and both sides always agree on them. It is always a static library: ImGui keeps its state behind one global context, so the controls must link into the same binary as your ImGui.

Get the source by one of these:
- as a git subtree or a submodule, then `add_subdirectory()`;
- through `FetchContent`.

Then link it:

```cmake
# After your ImGui target exists
add_subdirectory(third_party/imgui-bevel)
target_link_libraries(myapp PRIVATE imgui_bevel)
```

| Option | Default | Effect |
|---|---|---|
| `IMGUI_BEVEL_IMGUI_TARGET` | `imgui` | The name of your ImGui target |
| `IMGUI_BEVEL_FONTS` | `ON` | Bundles JetBrains Mono for `bevel::LoadDefaultFonts()` |

## Setup

Once, after `ImGui::CreateContext()`:

```cpp
#include <imgui_bevel/DefaultFonts.hpp>
#include <imgui_bevel/Style.hpp>

ImGui::CreateContext();
bevel::LoadDefaultFonts();                          // optional: JetBrains Mono, the designed look
ImGuiStyle& style = ImGui::GetStyle();
style.ScaleAllSizes(dpiScale);
style.FontSizeBase = bevel::GetStyle().fonts.bodySize;
style.FontScaleDpi = dpiScale;                      // the controls scale with it
bevel::ApplyImGuiColors(bevel::GetStyle().colors);  // optional: plain ImGui widgets in the same colours
```

## Themes

`bevel::GetStyle()` holds the palette, whether it is a light theme's (`isLight`), the fonts and the corner radius. Every control reads it each frame, so a change shows on the next frame.

A theme is a name, a `Palette` and `isLight`. The library registers its own five in a theme registry (`ThemeRegistry.hpp`); you add yours with the same call, and a `ThemePicker` lists them all. `isLight` also tells your own drawing, such as a chart, which background it is on.

```cpp
#include <imgui_bevel/ThemePicker.hpp>
#include <imgui_bevel/ThemeRegistry.hpp>

// Do nothing: Navy

// Your own, registered at startup: name only the colours you change; the rest stay Navy
constexpr bevel::Palette Teal{
	.accent = IM_COL32(20, 184, 166, 255),
	.accentText = IM_COL32(45, 212, 191, 255),
	.accentTextHover = IM_COL32(153, 246, 228, 255),
	.grabHighlight = IM_COL32(153, 246, 228, 255),
	.grabShadow = IM_COL32(15, 118, 110, 255),
};
bevel::RegisterTheme({"Teal", Teal, false});        // returns its index in bevel::Themes()

// Switch, at any time: the controls, isLight and ImGui's own colours
bevel::ApplyTheme(*bevel::FindTheme("crimson"));    // names match ignoring case

// Or let the user pick: the picker paints, you apply (and may save the choice)
bevel::ThemePicker _themePicker{"theme"};           // a member
int picked = _themePicker.Render(_themeIndex);      // the picked index, or -1
if (picked >= 0)
	bevel::ApplyTheme(bevel::Themes()[_themeIndex = picked]);

// Rounder or squarer corners on every control (px at 1x scale)
bevel::GetStyle().cornerRadius = 6.0f;
```

The palettes themselves are in `Themes.hpp` (`bevel::themes::Navy` and the rest), for use without the registry: set `GetStyle().colors` and call `ApplyImGuiColors(palette, isLight)`.

A light theme spells every field. Keep its surface off white so the lit edge has room, make the accent texts darker than the accent, and lower `popoverShadow` and `onInnerShadow` (the shipped ones use black at 0.18 and 0.15).

`bevel::Palette` holds 30 colours in groups. Designated initializers must follow the order of these groups. Start with the accent group: on its own, it gives a new theme. Change the surface, key and well groups together, keeping the lightness steps between them, so the bevels keep their depth.

| Group | Fields | What they paint |
|---|---|---|
| Text | `text`, `valueText`, `mutedText` | Values and hovered labels; form row labels; idle key labels and section headings |
| Accent | `accent`, `accentText`, `accentTextHover`, `grabHighlight`, `grabShadow` | The slider grab; labels of keys latched on and check marks; their hover; the grab's lit and dark edges |
| Surface | `background`, `outline`, `etchHighlight` | What the controls sit on; the darkest line around frames and standalone keys; the light line of an etched frame |
| Keys | `keyFace…`, `keyHighlight…`, `keyShadow`, `keyOnHighlight`, `onInnerShadow` | Raised keys in each state: the face, the lit top/left edge, the dark bottom/right edge; a latched key's inner shadow |
| Wells | `wellFill`, `wellShadow`, `wellHighlight`, `sliderTick` | Sunk wells: the fill, the dark top/left edge, the lit bottom/right edge, slider stop marks |
| Popover | `popoverBg`, `popoverHighlight`, `popoverInnerShadow`, `popoverShadow`, `listHoverTint` | The raised panel's fill, its inner lit and dark edges, its drop shadow; the tint behind a list row under the mouse |

## Fonts

- **Bundled font:** `bevel::LoadDefaultFonts()` adds JetBrains Mono Regular, SemiBold and Italic to the font atlas and sets them in `bevel::GetStyle().fonts`. Call it before adding your own fonts, and Regular becomes ImGui's default font.
  - An app that never calls it doesn't link the font data; it costs only compile time.
  - Configure with `-DIMGUI_BEVEL_FONTS=OFF` to skip even that.
- **Your own fonts:** set `bevel::GetStyle().fonts.regular`, `.semiBold` and `.italic`. If no font is set, the controls use the current font at their own sizes.
- **Which control uses which font:**
  - Toolbar keys (`KeyGroup`, `SegmentedControl`) and check box captions use the font you have pushed, so they match your toolbar.
  - Values in fields push `regular` at `smallSize` (12).
  - Popover section headings push `semiBold` at `captionSize` (11).
  - A popover's content is set in `regular` at `bodySize` (13).
  - `italic` sets the notes of a `ComboBox`'s options. It is also there for your own emphasized text, such as a placeholder or a hint, as the demo sets its popover's note: push it at the size of the text around it.

    ```cpp
    ImGui::PushFont(bevel::GetStyle().fonts.italic, 0.0f);  // 0: keep the current size
    ImGui::TextUnformatted("(none)");
    ImGui::PopFont();
    ```
- **Sizes** are px at 1x scale. ImGui multiplies them by `style.FontScaleDpi`.
- **Sizes from a design:** a size means the same as in CSS and design tools, so you can copy it. ImGui itself counts the height of a line as the size of a font, where CSS counts the em square, and draws the same size smaller: JetBrains Mono by a quarter. `LoadDefaultFonts()` and `AddEmbeddedFont()` make up for it.
  - A line is as tall as the size, as with `line-height: 1`, and the baseline is where CSS has it, to half a pixel.
  - Text of several lines, such as small print, has a line height of 1.4. Set `GetStyle().fonts.lineHeight` for another one.
  - Fonts that you add with ImGui's own functions keep ImGui's sizes. With another font loader than ImGui's default, `stb_truetype`, the letters stand a little too high.
  - With Claude Code, the skill `design-sync` in `.claude/skills` keeps an app and its design in step: it knows how CSS sizes become those in the code, and measures the pages of a design. Claude Code finds it in a subtree of your project as well.
- **`imgui_bevel_embed_fonts()`** compiles your own font files into your binary the same way:

  ```cmake
  imgui_bevel_embed_fonts(myapp NAMESPACE myapp::fonts HEADER myapp/EmbeddedFonts.hpp
      FONTS InterRegularTtf=fonts/Inter-Regular.ttf)
  ```

  It generates `myapp/EmbeddedFonts.hpp`, which declares `std::span<const unsigned char> myapp::fonts::InterRegularTtf()`. Add the font to ImGui's atlas with `bevel::AddEmbeddedFont(myapp::fonts::InterRegularTtf())`, which leaves the bytes in place rather than copying them.

## Building the demo

Built on its own, the project fetches ImGui 1.92.8 and builds the demo, which needs GLFW and OpenGL (`sudo apt install libglfw3-dev`):

```bash
cmake -S . -B build
cmake --build build -j$(nproc)
./build/demo/imgui_bevel_demo              # or --theme crimson, hax0r, frost, bone, daylight, teal
```

`-DIMGUI_BEVEL_BUILD_DEMO=OFF` builds only the library, without GLFW.

## License

MIT, see [LICENSE](LICENSE). The bundled JetBrains Mono is under the SIL Open Font License 1.1, see [fonts/JetBrainsMono/OFL.txt](fonts/JetBrainsMono/OFL.txt).

imgui-bevel was extracted from [wifiscan](https://github.com/lukas-hosek/wifiscan), where it is developed.
