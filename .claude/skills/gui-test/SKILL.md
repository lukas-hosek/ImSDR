---
name: gui-test
description: Launch ImSDR in a nested X display or on the user's, drive it with the mouse and keys, and take screenshots to check its look and behaviour. Use when asked to check, test, run or screenshot the app, and after a UI change.
---

# Testing ImSDR's GUI

`gui.py` (next to this file) launches `build/imsdr` and drives it over X11, by default in a nested display that leaves the user's pointer alone. It needs an X session (`:0` here). `GUI_TEST_BINARY` and `GUI_TEST_TITLE` point it at another app, such as the imgui-bevel demo.

```sh
G=".venv/bin/python .claude/skills/gui-test/gui.py"   # from the repository root
$G start                          # launches the app in a nested display, waits for its window
$G start --native                 # or on the user's screen, with their pointer
$G start -- --vulkan-validation <file>.sigmf-meta   # the app's own arguments go after --
$G shot <scratchpad>/a.png        # the whole window, 1:1 pixels
$G shot <scratchpad>/z.png 0 0 800 120   # crop x y w h, to read small text
$G diff <scratchpad>/a.png <scratchpad>/b.png   # the area that changed, or "identical"
$G move X Y                       # hover look
$G press X Y                      # keeps holding, for a held look; then shot, then release
$G release
$G click X Y [--double] [--button right]
$G wheel X Y 3                    # notches: positive is up, negative is down
$G drag X1 Y1 X2 Y2 [--button middle|right]
$G key shift+a Return             # X keysym names, for text fields
$G resize 1024 640                # asks for a size of the window, in pixels, and prints the one it got
$G wait 1
$G stop                           # closes the window, waits until the app exits, then closes the nested display
```

Coordinates are relative to the window's content, the same pixels as a full `shot`. They depend on the window size and DPI scale, so find them in a fresh shot. `SDL_VIDEO_X11_SCALING_FACTOR=2 $G start …` runs the app at 2x scale, and `=1` at 1x. To compare it with the design, use 1x and the `design-sync` skill.

The radio's band lies over the spectrum, with a tag at the top. In every mode but WFM, its edges can be dragged once the view is zoomed in far enough (the wheel over the spectrum), and the selected radio has grips on them. A click on a window's header selects its module. A left click beside the tag, the centre line and the edges, or anywhere in the waterfall, tunes the selected radio or the slice to that frequency, on the grid of its "Snap to", when the button is released: with the offset lock on, the SDR moves by as much, and otherwise only if the band wouldn't fit. The second click of a double click does nothing. The dashed line is the centre of the span, not a control: it lies behind the bands.

Under the frequencies lies a scroll bar, whose thumb stands for the visible part of the span and fills it without a zoom. Dragging it, or anything in the view with the middle button, moves that part once the view is zoomed in. It also moves by itself, just far enough to show a radio or the slice that is tuned with its dial, a drag, a click or a bookmark. The right button tunes the SDR, and does nothing with a file.

From left to right, the top bar has the Play key, the source picker, the dial of the SDR, the converter's key, the dial of the radio and the key of the offset lock, and at its right end the two keys of the bookmarks and the Display key, whose popover sets the FFT, the waterfall's palette and speed, and the frame cap. The key of the offset lock has an open padlock, and while it is on a closed one in the accent colour: then whatever tunes the SDR moves the radios and the slice along. Its place depends on what the second dial shows. It is greyed out with a file. The converter's key has a dot in the accent colour while a converter is in use. Its popover lists the presets, then an LO and how it is mixed; what is set by hand shows as "Manual" in the list until "Save as preset…" adds it, with its name ready to be typed over. The first bookmark key adds one of the selected module, and opens the list with its name ready to be typed over; the second only opens the list, where a click tunes, a double click renames and the small × removes. In the spectrum, they are the tags along the bottom. They are kept in `build/gui-test/config/imsdr/bookmarks.json`, which can be edited while the app isn't running. Below it is the sidebar: under its heading, RECEIVER, the window of the active source, then a heading DEMODULATORS whose + key adds a radio, then the windows of the radios, each with a × key that removes it. Their chevrons fold them, and their cogs open more settings. A radio's header has REC left of its cog: pressed while the source is stopped, it arms; the header shows "armed", then the time and the size, or an error in the warning colour (amber in Navy, orange in hax0r), folded or open, and the rail key a red dot while it records. With a filter wider than the span, it shows "span too narrow" in that colour instead, as the recorder's does with such a slice. The radio's window starts with a row of mode keys, WFM to CW, then Filter, Squelch, Volume and the audio meter; the cog's popover has the options of the current mode, then in AM, USB, LSB and CW the AGC, with the keys Off, Slow and Fast and its sliders (Gain alone while it is off, no Hang in AM), so the rows below it move with the mode, then RECORDING with the format, folder, name and "record when open". At the bottom of the sidebar, or of the rail, is the window of the baseband recorder, BASEBAND, with REC in its header, which shows the same as a radio's. It records the source's whole span, or with the Slice key a part of it, which shows on the spectrum like a radio, tagged "IQ". Once its title is clicked, the second dial tunes it; the window has no field for its centre. While it records, the SDR is locked, and the note about it in the source's window moves the windows below it down, also the recorder's REC key: a padlock on its dial, which moves everything behind it 15 px to the right, the rate, filter, decimation and PPM greyed out in the source's window and popover, the converter's popover, and the recorder's own Capture, Width and Format. With Slice the window has one row more, so its header is higher up. Quitting finishes the recordings, under a dialog if that takes a while; `stop` then gives up waiting after a few seconds, but the app exits by itself. A preloaded `write()` that sleeps makes the disk slow enough to see it. To see a failed recording, put a file where `build/gui-test/home/ImSDR/Recordings`, or `Baseband` beside it for the recorder, would be. The key in the RECEIVER heading folds the sidebar to a rail of icon keys, which fly the windows out beside it, with the same width and header but without the chevron and the × key; the rail's top key unfolds it. When the windows don't fit, they scroll together, and the scrollbar takes the room at the sidebar's right edge, so the keys there move left. The splitter right of the sidebar sets its width. While the player is the source, a transport bar runs along the bottom of the view: keys back to the start, Play and Stop, the time, the scrub bar with the level along the file (a click jumps, a drag scrubs, hovering shows the time), the same two keys for bookmarks of places in the file, which the scrub bar marks, and the eject key, which goes back to the SDR. The source picker lists the HackRF, the Airspy R2, the RTL-SDR and the player, also those that aren't plugged in, greyed out. The Airspy's window begins with the keys of the gain mode: Sensitive and Linear have one slider, Level, and Manual has three, where LNA and Mixer have an Auto key at their right end. Manual makes the window two rows taller, so everything below moves down. Its Rate has the keys 12, 10, 6 and 2.5. Under Decimate, Filter is a slider with an Auto key, which is on at first: then the slider is greyed out and shows the width that was chosen, 9.4 MHz at 10 MS/s, and less with decimation, such as 3.5 MHz with 4×. A narrower filter weakens the lower end of the span. With firmware older than 1.0.0-rc7, the header says "firmware too old" at 12 and 6, and Play fails with the reason in the status bar; to see it, preload an `airspy_version_string_read()` that returns `AirSpy NOS v1.0.0-rc6`. The HackRF's Filter, also under Decimate, works the same: Auto is on at first, with 6 MHz at 8 MS/s. The RTL-SDR's window has one Gain slider and only the DC block under Correct. Its Rate is a slider with nine stops, and its Filter has the keys 2.1 and 2.8. Below 26.5 MHz, Gain reads "auto" and is greyed out with Filter, a note about HF under the span moves everything below down by one row, or two lines above 14.4 MHz, and the waterfall gets a gap of 0.3 s, or 0.7 s on the way back up. **Never switch on a Bias-T**, of any SDR, unless the user says so: it puts voltage on the antenna port. The window of the HackRF and that of the player have a row "Correct" with the keys DC block and IQ balancer; in the player, opening a file turns both off, and the balancer is greyed out for a slice and for a file that was recorded with it. The balancer needs about a second with strong signals before the images sink. The player's cog opens its FILE popover, where the file's sample format, rate and centre can be edited; the text below them tells where they are from. A raw file, such as `pass.cs8`, whose name has no `6000000SPS_1701300000Hz`, plays with guesses: then the header says "Values are guesses" until the first edit. The status bar along the bottom shows the source, Rate, Buffer, Dropped and CPU; hovering Buffer or Dropped shows a tooltip with a row per module, and both turn to the warning colour once samples were lost. Stopping the app for a second with `kill -STOP` and `kill -CONT` makes the HackRF and the RTL-SDR lose samples. The theme key is in the bottom right corner.

## Nested or native
The nested display is Xephyr (packages `xserver-xephyr` and `xinput`), an X server that shows its screen of 1600 × 1000 in a window. `nested_display.py` gives it that window, which is minimized as soon as it appears and never takes the focus. The app has a pointer and a focus of its own there, and the user can go on working. They can open the window from the panel to watch. What they do over it is ignored, only closing it ends the app. The commands after `start` use the display that `start` chose.

Use `--native` only for what the nested display can't show, and tell the user before, as it takes their pointer:
- **Speed:** Vulkan runs on the real GPU in both, but showing a frame in the nested display is slow and takes a whole CPU core.
- **The desktop:** what its window manager and its file dialogs do, and the icon.
- **A window larger than 1600 × 1000**, such as 1440 × 900 at 2x scale.

A file that ImSDR can't play, such as `x.ziq`, opens a dialog in the middle of the window that says why, and only its OK key closes it. This also goes for one on the command line of `start`.

In the nested display, SDL runs the program `zenity` for a file dialog, so that it doesn't open on the user's screen. Put a script of that name first in the `PATH` to answer it: it prints the path, or ends with 1 to cancel. `tests/long_run/app.py` does it.

`tests/long_run` uses the app like this for hours, at random. Its `controls.py` has the positions of all controls at 1440 × 900.

## Rules
- **An instance the user opened is theirs.** `start` refuses to run beside one, as it may hold the SDR. Ask the user to close it; never kill it or click in it.
- **Screenshots go in the session scratchpad.** Give the user their full paths.
- **Capture only the app's window**, as `shot` does. The rest of the screen is the user's private business.
- **Native: not while the screen is locked.** A shot would capture the lock screen, and keys would go into its password field. Every command but `stop`, `geometry`, `diff` and `wait` refuses then; wait until the user unlocks it.
- Native, it moves the user's real pointer and takes the focus, so keep runs short. Always `release` what you `press`, and `stop` at the end.
- **The app is silent**: `start` sets `SDL_AUDIO_DRIVER` to `dummy`, unless it is set already. To check what would be heard, set it to `disk` and `SDL_AUDIO_DISK_OUTPUT_FILE` to a file in the scratchpad: that gets the samples as 32-bit floats, 48 kHz stereo.
- **Saved state is separate**: `start` sets `XDG_CONFIG_HOME` to `build/gui-test/config`. Delete that folder for a first-run state: otherwise the app starts as it was left, also with its window size and the file it played. `session.json` there tells exactly what is set. It also sets `HOME` to `build/gui-test/home`, so recordings go to `Recordings` and `Baseband` in `build/gui-test/home/ImSDR`, and a folder shows as `~/ImSDR/Recordings` as it would for the user.

## What the app has to do for this to work
- Title its window exactly `ImSDR`
- Keep its state in `$XDG_CONFIG_HOME/imsdr`, falling back to `~/.config/imsdr`
- Quit cleanly when the window is closed

## A signal to look at
`.venv/bin/python -m tests.signals.band <scratchpad>/band` writes a recording with one signal of every kind at 100 MHz. Pass its `.sigmf-meta` file to `start`, then click the Play key in the top left corner. The radio begins at 100 MHz. The player's span can't be moved, so tune the radio with the wheel over its dial's digits: the WFM station is at 99.4 MHz, six notches down on the 100 kHz digit. A right click on a digit sets it and those after it to zero, except on the first digit that isn't zero. A click on the dial opens a field to type the frequency into (`key 9 9 period 4 Return`). Or drag the radio's tag at the top of the spectrum: it moves on the mode's grid, 100 kHz in WFM. A few seconds later its window shows the RDS caption under the meter.

## Known quirks
- A `drag` to a place outside the window stops on the way with the button still pressed. `release` it before going on.
- A `drag` is slower than a real one: it waits 50 ms after each of its 10 movements, so it retunes the SDR only 20 times a second. A mouse does it in every frame. To check that, use `--native` for the display's full refresh rate, and send the movements every few milliseconds with `xtest.fake_input()`.
- The file dialog isn't part of the app's window. `shot` can't show it, and every command of `gui.py` takes the focus away from it. Open files with the argument instead, or answer the dialog with a script as above.
- The first click after the pointer enters the window can be lost. Click an empty spot first, such as the heading RECEIVER: in the spectrum and the waterfall, a click tunes.
- While a popover or a list is open, a click outside only closes it. Click again for what is there.
- If `start` fails, read `build/gui-test/app.log`.
