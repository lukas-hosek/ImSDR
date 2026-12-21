---
name: design-sync
description: Keep an app that uses imgui-bevel and its design (a claude.ai Design canvas, or any HTML and CSS mockup) the same size for size, text included. Use when setting up a project with imgui-bevel that has a design, when implementing a part of the design, when updating the design to the app, and when asked whether the app looks like it.
---

# A design and the app, the same size for size

With imgui-bevel, a size in the code is the size in the design, in px at 1x scale. That holds for text too, which plain ImGui draws smaller: it counts the height of a line as the size of a font, and CSS counts the em square. Fonts that come from `bevel::LoadDefaultFonts()` or `bevel::AddEmbeddedFont()` count as in CSS.

So never make up for a difference with another font size or a factor: find the size that was copied wrong.

## In a new project
- Load every font with one of these two functions. ImGui's own `AddFont…` functions make the letters smaller
- Scale only with `style.FontScaleDpi` and `bevel::DpiScale()`, so that the sizes in the code stay those of the design
- Check it once: in JetBrains Mono, each letter is 0.6 font sizes wide, so ten of them at 15 px take 90 px at 1x scale. A test of this, and of the line being as tall as the size, keeps it so
- Write into the project's own CLAUDE.md where the design is and that this skill applies. A skill of the project can add what is special about its design: the size of the window, and where the app departs on purpose

## What a size of the design is in the code
| Design | Code |
|---|---|
| `font-size: 12px` | `12`, or the one of `bevel::GetStyle().fonts` that has it: `bodySize` 13, `smallSize` 12, `captionSize` 11 |
| `line-height: 1` | ImGui's own text: a line is as tall as the font size |
| `line-height: 1.4`, text of several lines | `bevel::Paragraph`, or what uses it, such as `Form::Caption`. `fonts.lineHeight` sets another one |
| any other `line-height` of one line | add `(line-height − 1) × font size / 2` to the padding above and below |
| `border: 1px` around a padding | add 1 to the padding, where the code counts it from the outer edge, as it does for anything drawn with `Bevel` |
| `--labelW` of a form | `controlColumn` of `Form::Row`, which counts from the window's edge: add the window's border and padding, 11 in a `DockWindow`, docked or flown out, and 14 in any other `Popover` |
| `margin: 4px 0` of a rule | `Form::Rule(4)`, as the form's spacing comes on top of it in both |
| `gap` between flex items | belongs to neither of the two, so it needs a constant of its own |
| `title="…"` | `bevel::Tooltip`, never `ImGui::SetTooltip`, which takes over the font of the control |

From the design to the code, add these; from the code to the design, take them away again. Example: a tag with `padding: 2px 5px`, `border: 1px` and `font: 10px/12px` has its text 6 px from its left edge and 4 px from its top.

The controls have the sizes of the Design System "imgui-bevel" already. Where a design uses its classes unchanged, there is nothing to copy.

## Measuring the design
`plate.py` (next to this file) renders pages in Chromium, offline and with the library's font files, and lists where each text is, with its font. `side` needs Pillow, the rest only Python.

```sh
P="python3 <library>/.claude/skills/design-sync/plate.py"
$P render <scratchpad>/design Main Settings --out <scratchpad>/plates   # a .png and a .txt of each
$P render <scratchpad>/design Settings --size 340,420 --out <scratchpad>/plates
$P side <scratchpad>/side.png <scratchpad>/plates/Main.png <scratchpad>/app.png 0 0 700 450   # X Y W H
```

It takes `<Name>.dc.html` or `<Name>.html` from one folder. For a claude.ai Design canvas, collect these files there with the claude-artifacts tools, in the session scratchpad:
- `<Name>.dc.html`: the plate, and those that it mounts (`dc-import name="…"`). `read_file` with `paths` saves them as files, without their text passing through you
- `support.js`: the canvas's `artifact-type/dc-runtime.js`, see `list_files`
- `_blob/<id>`: the stylesheets that the plates link to as `/_blob/<id>`, from `read_asset`

## Comparing
1. Run the app at 1x scale, with its window as large as the design's. At any other scale, sizes are rounded differently
2. Bring it into the state that the design shows, take a screenshot, and look at both with `side`
3. Compare the numbers in the `.txt` with the pixels of the screenshot. Up to 1 px is rounding: the app places text and edges on whole pixels, and a browser doesn't. More than that is a size that was copied wrong
4. Look at everything around the text too: the space around rules, the gaps between columns, the borders
5. Look for text that no longer fits with the longest content it can have, not only with the design's examples

## Updating the design to the app
Only when the user asks for it. Take the sizes from the constants in the code by the table above, not from a screenshot. Then `render` the changed page and compare it like any other. Afterwards the app must still match every page that mounts the changed one.

If a control itself has changed, the Design System has to follow as well, see the library's CLAUDE.md.
