---
name: gui-test
description: Launch the imgui-bevel demo on the X display, drive it with keys, clicks and hovers, and take screenshots to check a control's look and behaviour in any theme. Use when asked to check, test, run or screenshot the demo or a control.
---

# Testing the imgui-bevel demo

`gui.py` (next to this file) does all of it with python-xlib and PIL. It runs `build/demo/imgui_bevel_demo` of the checkout it sits in, so it works standalone and inside a project that holds the library as a subtree. `GUI_TEST_BINARY` overrides the binary. The session here is X11 on `:0`. Don't use `xwd` or `gnome-screenshot`: xwd's pixels on an NVIDIA X server come out grey and striped when converted naively, and gnome-screenshot may fail.

```sh
G=.claude/skills/gui-test/gui.py
cmake -S . -B build && cmake --build build -j$(nproc)   # from the library's root
python3 $G start                  # launches the demo in Navy, waits for its window
python3 $G start -- --theme daylight                    # the demo's own arguments go after --
python3 $G shot <scratchpad>/a.png            # the whole window, 1:1 pixels
python3 $G shot <scratchpad>/z.png 0 0 800 120         # window-relative crop x y w h, to read small text
python3 $G move X Y               # leave the pointer there: the next shot shows the hover look
python3 $G click X Y              # window-relative, the same pixels as a full shot
python3 $G drag X1 Y1 X2 Y2       # e.g. a slider's grab
python3 $G key Escape             # closes an open popup
python3 $G wait 1
python3 $G stop                   # Escape and q, then waits until it exits
```

## Rules
- **A demo the user opened.** If `start` says the demo already runs, that instance is the user's. Ask them to close it. Never kill it, and don't click in it.
- **Screenshots go in the session scratchpad.** Give the user their full paths.
- **`shot` captures only the demo's window** and raises it first. Never grab the whole screen: the other windows are the user's private business.
- **Not while the screen is locked.** A shot would capture the lock screen, and keys would go into its password field. Every command but `wait` and `geometry` refuses then; wait until the user unlocks it.
- Keys, moves and clicks activate the window first, so they never land in another app.

## The demo
- One window, sized for the monitor's DPI scale. Two etched panes:
  - **Top pane:** the toolbar, then the dock beside a waveform, and the take below the waveform.
    - The **TUNE dial** is at the left end of the toolbar. A click opens a field for the frequency: type it, then `key Return`. The wheel steps a digit, but `gui.py` can't turn the wheel.
    - Toolbar, right-aligned: a key group of **▶** (run or pause the wave, latched on while it runs; a tooltip on hover) and the **cog**, then the **Sine | Square | Saw** segmented control, then the **theme picker** (a contrast-circle key) last. The picker opens a list of Navy, Crimson, hax0r, Frost, Bone, Daylight and the demo's Teal; a click switches the theme live.
    - The toolbar keys use a 15 px font; everything else uses the bundled fonts at their own sizes.
    - The **dock** is a side panel with one window, OUTPUT: a text field, a number field with a Mute key behind it, and a level meter. A click on the window's header selects it, and its chevron folds it. **«** folds the dock to a rail, whose key flies OUTPUT out. The splitter beside the dock drags its width.
    - The **take**: keys for start, stop and eject, then two bookmark keys, the time and a scrub bar with markers. Eject opens a dialog that only its button closes. The first bookmark key marks the place and opens the list with the name being edited; the second opens the list. There a click jumps to a mark, a double click renames it and the cross removes it. A mark behind the end of the take is greyed out.
  - The splitter between the panes drags their heights.
  - **Bottom pane:** a **CHANGES** section heading and a list of every change, as selectable rows.
- **The cog opens the settings popover** below it, with its notch pointing at the cog. The cog stays latched on while it is open. Rows from the top:
  - SIGNAL: Amplitude (slider with ticks, 5 stops, 20–100 %), Cycles (slider without ticks, 1–8), Line (combo: Thin, Medium, Thick), Fill (checkbox).
  - DISPLAY: Grid (checkbox), Speed (slider with ticks, 4 stops, 0.25–2×), Dial (checkbox: locks the dial and the dock's Gain, which shows the greyed-out looks and the padlocks).
  - Footer: the note "Changes apply live" and a **Reset** push button.
- `key Escape` or a click outside closes the popover. With no popup open, Escape or `q` quits the demo.
- **Sliders** move in stops. A click on the track jumps the grab there, so click at `left + (right − left) · stop / (stops − 1)`. Here `left` and `right` are the track's ends inset by half the grab width (5 px × DPI scale). Crop-shot the row to read the value, and nudge by a few px if it landed one stop off.
- **Combos:** click to open, shot to find the item, click it. `move` over an item shows its hover row.
- **Held looks** (a key or button pressed but not yet released) can't be shot: `click` and `drag` release before they return. Judge them from the code.

## Known quirks
- **The first click after the pointer enters the window can be lost.** Click an empty spot first, e.g. in the wave pane.
- Positions depend on the DPI scale: find them in a full shot rather than reusing numbers from another machine.
