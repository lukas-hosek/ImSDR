# Implementation plan

How ImSDR v1 gets built, on the branch `impl`. The design is in [architecture.md](architecture.md), [interfaces.md](interfaces.md) and on the [canvas](https://claude.ai/artifact/2fVgqepxZ9UqzaCMDPEhWG). This file only has the order of the work, the checks and the progress. It is deleted when v1 is done.

**Progress:** 34 of 36 steps done. Next step: 8.1.

## Rules for the work

1. Take the steps in order. Before a step, read the documents' sections and the canvas plates it names.
2. A step is done when
   - it builds without warnings,
   - its own check and all earlier tests pass,
   - the app runs with `--vulkan-validation` and prints nothing (if Vulkan code or drawing changed),
   - its UI was compared with the plates in `gui-test` screenshots, in Navy and Daylight,
   - `architecture.md`, `interfaces.md`, `README.md`, `CLAUDE.md` and the `gui-test` skill match the code.
3. Then tick the step here, update **Progress**, and make one local commit: a single line in the past tense, no attribution. Never push.
4. If the design has a gap or turns out wrong, take the simplest option that keeps its intent, update the documents and add a line to the [decision log](#decision-log). The canvas isn't changed.
5. Stop and ask only if something is expensive to undo, needs new hardware or packages, or contradicts a decision on the canvas.
6. A check that can't be run is never ticked. It goes to [Checks for the user](#checks-for-the-user), and the step says so.
7. The HackRF only ever receives. No code path transmits. Bias-T stays off in automatic tests, because it puts voltage on the antenna port.
8. After parts 1, 2, 4 and 6, an agent that hasn't seen the work reviews the part's code. Real problems are fixed before the next part.

## Before the start

| Needed | Why | State on 17 December 2026 |
|---|---|---|
| `glslc` | Compiles the compute and waterfall shaders to SPIR-V during the build | Installed, works |
| `libdbus-1-dev` | `platform/` asks `rtkit` over D-Bus for raised and realtime threads, because the system refuses them otherwise. SDL needs it for the system's file dialogs | Installed; `rtkit` grants both, up to nice −15 and realtime 20 |
| HackRF with an antenna | Part 3, and real signals in part 4 | Connected: HackRF One, firmware 2023.01.1, USB API 1.07. Receives; the clearest FM station in a short test was at 96.6 MHz |
| Vulkan validation layer, PulseAudio headers, libhackrf 2023.01.1 | | Installed |

ThreadSanitizer crashes at startup on this kernel unless address randomisation is off, so its tests run through `setarch -R`.

## How it is tested

- **C++ tests** for threads, queues, files and module logic: plain executables run by CTest.
- **DSP tests**: a small command-line tool runs one DSP block over a file. pytest feeds it and compares the output with the numpy reference in `tests/`.
- **Signal generator** in Python: writes SigMF files with known content. One file holds a whole band: WFM stereo with RDS, NFM with a CTCSS tone, AM, USB, LSB and CW at known frequencies and levels. Most later checks play it, so they need no HackRF.
- **Sanitizers**: build options for thread, address and undefined behaviour. The stress tests of part 1, and everything that runs threads later, also run under ThreadSanitizer.
- **GUI**: the `gui-test` skill.

## Part 1: Foundation

No window needed. Everything after this depends on it.

- [x] **1.1 Test setup.** CTest, pytest (pinned in `requirements.txt`), sanitizer build options, the signal generator.
  *Check:* one trivial test of each kind passes, also with the sanitizers; the generated file has its signals where numpy expects them.
- [x] **1.2 `base/`.** `RefCounted`, `Ref`, `FixedString`, `TripleBuffer`, a lock-free single-producer queue, SIMD wrapper (AVX2 + FMA), aligned buffers, dB and unit helpers.
  *Check:* unit tests; threads hammer `TripleBuffer` and the queue under ThreadSanitizer.
- [x] **1.3 Blocks and streams.** `Converter`, `StreamInfo`, `BlockInfo`, `Block`, the pool, `StreamReader`, `BlockStream`.
  *Check:* a stress test with a slow, a stuck and a coming-and-going consumer while runs restart. Nobody else loses a block, sample counts add up, every block returns to the pool, every run ends with `Ended`.
- [x] **1.4 Processing thread.** `IBlockProcessor`, `ProcessingThread`, gap detection, thread names, and a hook through which `platform/` sets priorities, with its implementation: a direct call to `rtkit`.
  *Check:* a test processor sees the documented order of calls in all cases: restart, input change, close in the middle of a run.

## Part 2: Player and spectrum

At the end, a file plays with a live spectrum and waterfall.

- [x] **2.1 SigMF reading.** Glaze as a pinned submodule; `io/` reads the metadata and data of `ci8`, `cu8`, `ci16_le` and `cf32_le`.
  *Check:* generated files, missing fields, broken JSON, several capture segments, files over 4 GB (sparse).
- [x] **2.2 Front-end.** Conversion, I/Q swap, DC block, half-band cascade.
  *Check:* equal to numpy within float tolerance; stopband of 70 dB or more; the state carries over between blocks; speed at 20 MS/s.
- [x] **2.3 Player source.** `IIqSource`, `ITransport`, `SourcePipeline`, real-time pacing, jump, loop, end of file, decimation.
  *Check:* sample counts, flags and times over loops and jumps; Stop keeps the position.
- [x] **2.4 GPU FFT.** Shader build and embedding, compute pipelines, Stockham FFT, windows, power averaging with 75% overlap, read-back.
  *Check:* equal to numpy for every size on the GPU, and on `llvmpipe` as a second driver; validation stays silent.
- [x] **2.5 Spectrum and waterfall view.** Plates L, M. Trace, dB axis, frequency axis, waterfall history with the range of each row, palettes, zoom, level dragging.
  *Check:* tones appear at the right frequency and level; after a retune the old rows move with the axis; a level change recolours the history.
- [x] **2.6 Minimal engine and app.** `Receiver` with a source, `ModuleRegistry`, the Play key, source picker, file dialog. The status bar shows real values.
  *Check:* the generated file plays from the GUI; start, stop and quit at any moment, also under AddressSanitizer.

## Part 3: HackRF

- [x] **3.1 Source and control thread.** Provider, hotplug polling, start and stop, rate, filter, gains, Preamp, Bias-T, clock, PPM, loss counter. libhackrf sits behind a thin interface, so a fake device can stand in for it.
  *Check:* with the fake: unplugging, failing calls, retune marks, settings during a run. With the hardware: 20 MS/s for ten minutes without loss.
- [x] **3.2 Tuning.** FrequencyDial in imgui-bevel (27 px high in the top bar, wheel with carry, typed input, locked look), RMB drag, tunable range, converter with its popover (plate O).
  *Check:* all four kinds of converter in tests; a mirrored signal comes out upright; plates A, O, R.
- [x] **3.3 SDR window.** Popover placement by area, edge, anchor and hint; LevelMeter and the `warn` colour; the window's controls and cog popover (plates A, I).
  *Check:* plates, in all five themes for the new colour. wifiscan's use of the old popover call still compiles.

## Part 4: Radio

- [x] **4.1 Audio.** `IAudioOut`, `SdlAudioOut`, `Mixer`, resampler that follows the ring's level.
  *Check:* with a fake output whose clock is off by ±200 ppm for an hour of simulated time: no gaps, steady level.
- [x] **4.2 Channel and WFM mono.** Double-precision oscillator, decimating channel filters, FM demodulation, de-emphasis, `RadioModule`, `RadioPanel`.
  *Check:* tone distortion and noise against the numpy reference; no allocation while processing, checked by a test hook. The first audible station.
- [x] **4.3 NFM, AM, USB, LSB, CW.** Filters with movable edges, AGC, squelch, sub-audio cut, sync AM.
  *Check:* each signal of the generated band gives its known audio; wrong sideband suppressed by 60 dB or more; switching modes doesn't click loudly or allocate.
- [x] **4.4 WFM stereo and RDS.** Pilot PLL, stereo decoding, RDS station name and radio text.
  *Check:* channel separation of 35 dB or more on the generated signal; exact RDS text, also with noise.
- [x] **4.5 The smaller options.** Tone squelch, noise blanker, auto notch, noise reduction, CW peak filter (plates J to J5).
  *Check:* a before-and-after measurement for each.
- [x] **4.6 Radio on the spectrum.** Bands, tags, centre lines, passband grips, snapping, the second dial, selection (plates G, L, M).
  *Check:* plates; mouse tests for dragging, edges and limits.

## Part 5: Main window

- [x] **5.1 Sidebar.** SidePanel, Section and Rail in imgui-bevel, and the existing Splitter; adding and removing radios, collapsed mode, overfull column (plates A, B, H). `DockWindow` is the window of one module since step 3.3.
- [x] **5.2 Engine rules.** Span rules, tunable range, numbering, closing modules in the background.
  *Check:* engine tests without a window for every case in `interfaces.md`.
- [x] **5.3 Transport bar.** ScrubBar, Play, Stop, loop, time readout; the player's popover with the file's samples, rate and centre (plate C).
- [x] **5.4 Display popover.** FFT bins, window, averaging, line rate, palette, waterfall speed, frame cap (plate K).
- [x] **5.5 Status bar.** Buffer, Dropped, tooltip per module, amber warnings, theme key (plate P).
- [x] **5.6 App icon** and `.desktop` entry (plate W3).

*Check for all of part 5:* plates side by side; three window sizes and 1x and 2x scale. Done: 1024 × 640, 1440 × 900 and 2560 × 1600 at 1x, 2880 × 1800 at 2x, in Navy and Daylight.

## Part 6: Recording

- [x] **6.1 `RecordingWriter`.** Disk thread, 4 s buffer, unique file names, name patterns, SigMF and WAV/RF64 writing.
  *Check:* a slow disk, a full disk (small `tmpfs`), a missing folder, a kill in the middle; files stay readable; RF64 beyond 4 GB.
- [x] **6.2 Radio recording.** REC key in all its states, recording only while the squelch is open (plates J, R).
  *Check:* every row of the event table in `interfaces.md`.
- [x] **6.3 Baseband recorder, Full.** Native bytes or ci16, mirrored sources, capture segments.
  *Check:* a file copied through player and recorder is byte-identical; the metadata validates against the SigMF schema.
- [x] **6.4 Baseband recorder, Slice.** Slice extraction, tuning, drawing (plate E).
  *Check:* a slice of the generated band plays back in ImSDR with the same signals at the same RF.
- [x] **6.5 SDR lock** (plates F, R). The panels grey out what is locked, the player's FILE popover too.
  *Check:* nothing in the UI or the engine can retune or restart while it is held.
- [x] **6.6 Quitting** with open recordings (plate Q).

## Part 7: Saved state

- [x] **7.1 Session.** All module states, frequencies, window size, sidebar, display settings, settings per device.
  *Check:* a restart looks the same; broken, older and newer files never stop the app.
- [x] **7.2 Bookmarks.** Spectrum bookmarks, tags and list, proposed names, greyed out rows; the player's bookmarks (plates C, N).
  *Check:* the rules of the canvas's bookmarks note, each in a test.
- [x] **7.3 Converter presets.** The user's own: saved with "Save as preset…", named, deleted, and kept with the session.

## Part 8: Finish

- [ ] **8.1 Long run.** Eight hours of reception or looped playback with three radios: no growth in memory, no loss.
- [ ] **8.2 Cleanup.** `README.md` for users, new screenshots in the README of imgui-bevel, documents checked against the code line by line, this plan deleted. Everything but the last is done: the plan goes once 8.1 has passed.

## Not in v1

FLAC, WAV for baseband, LRPT, HRPT, LRIT/HRIT, RTL-SDR, Airspy, the custom title bar with tabs, Windows.

## Decision log

Made while planning, where the canvas leaves something open:

| Decision | Reason |
|---|---|
| Shaders are GLSL, compiled by `glslc` in the build and embedded in the binary | No generated files in git, nothing to install next to the binary |
| A radio's format list shows only WAV | The plates show FLAC, which comes after v1 |
| ScrubBar has no A–B loop | Only the control's proposal has it, with Shift+drag. The app is mouse only, and no plate uses it |
| The dial is 27 px high | The decisions note says so; the 40 px on the controls page is older |
| Thread priorities don't use `SDL_SetCurrentThreadPriority()` | SDL asks the desktop portal, which fails here ("pidns required but no pidfd provided"), and SDL then doesn't try `rtkit` itself. Asking `rtkit` directly works |
| libhackrf gets a thin interface | Unplugging and errors can't be tested repeatably with the real device |
| The steps of the frequency axis follow the space: labels are at least 80 px apart | The plate has fixed steps for its one width. They would overlap in a narrow window or with a wide span |
| The status bar's CPU is in percent of one core | The canvas doesn't define it. `top` shows it the same way |
| `imsdr <recording>` opens a file in the player | Tests and file managers can't use the file dialog |
| The status bar shows why a source can't start | The plates show it only in the player's window, which the sidebar can hide |
| Switching the source or file doesn't start the new one | Plugging a device back in doesn't either |
| The HackRF's clock is shown, not chosen | Plate I has the keys Internal and CLKIN. The firmware switches to an external clock by itself, and libhackrf has no call to change that |
| The HackRF is open only while it receives | The canvas doesn't say. This way other programs can use it while ImSDR is stopped |
| ImSDR starts with the source of the last session. If that SDR isn't plugged in, or at the first start, with the first HackRF that is | The canvas says only what happens without one: it starts with the player |
| The pointer over the spectrum is the normal arrow, not a crosshair | ImGui has no crosshair |
| Another source starts with an empty spectrum and waterfall | The canvas doesn't say. Its levels and its time have nothing to do with those of the source before |
| The same happens when a converter begins or stops to mirror | The picture can't stay as it is then, because left and right are swapped |
| The converter's "Manual" row is there whenever no preset matches | The mock-up keeps it after an edit by hand, even if the result is the same as a preset |
| The user's converter presets are renamed and deleted like bookmarks, with a double click and a small × | Plate O only shows how they are saved |
| "Save as preset…" adds the preset at once, as "LO 1278.5 MHz", ready to be named in the list, and is greyed out while the list already has the converter in use | As Bookmark+ does, so no dialog is needed |
| "Reset" in the HackRF's popover resets all its settings, not only PPM | Plate I doesn't say which. A tooltip tells what it does |
| The ADC meter holds the highest peak for 1.5 s, and takes the warning colour while that is at full scale | The canvas shows both looks, but no times. Clipping lasts for moments too short to see |
| The radio's Volume at its left end is "muted"; there is no other mute setting | That is how plate H shows it |
| A new radio begins in the middle of the span | The canvas doesn't say |
| The AGC keys are greyed out in WFM and NFM, and show the setting kept for the mode | Plate H shows AGC on Slow in WFM. The audio of FM is as loud as the deviation, whatever the signal's strength, so AGC would do nothing there |
| AGC Off keeps the gain that it has | The canvas doesn't say. A fixed gain would make weak signals silent and strong ones clip |
| The Filter keys of NFM are 8, 12.5, 16 and 25 kHz, those of CW 100, 250, 500 Hz and 1 kHz | The plates show keys only for WFM, AM and SSB. These are the usual channel widths |
| The keys of SSB put the lower edge at 300 Hz and change only the upper one | The plate shows 300–2700 Hz, and voice has nothing below 300 Hz |
| The squelch is the power in the filter in dB of the full scale, from −130 to 0 dB | The plates show values such as −112 dB without saying of what |
| The second dial tunes the radio since step 4.2, and not only since 4.6 | Without it no station can be tuned in |
| The app opens with one radio until step 5.1 | That step brings the keys to add and remove them |
| The sidebar has a fixed width, and only the windows of the source and of the one radio, until step 5.1 | That step brings the splitter, the keys for the radios and the collapsed mode |
| The radio's window has no stereo indicator | No plate shows one. The radio's status says whether it is stereo, for later use |
| The Stereo and RDS boxes read "off" when they aren't ticked | Plate J shows "on" ticked, and the side panel on the controls page "off" unticked |
| The RDS caption breaks into lines where it doesn't fit | Plate A shows one short line, but a radio text has up to 64 characters |
| Each part of the station's name and radio text shows only once it has come twice the same | The check bits miss a few errors. A wrong character, even for a moment, looks broken |
| The old radio text stays until the new one is complete | The canvas doesn't say. Half of each would be nonsense |
| Any retuning forgets what came by RDS, but not stereo | The name must belong to the station heard. Stereo follows another station's pilot tone by itself, without a step in the audio |
| Notch and noise reduction in one short-time spectrum of 1024 samples, not an LMS filter | The canvas has no notes on the algorithms. A prototyped LMS notch also took away 5 to 22 dB of the voice |
| The noise blanker before the band filter, at 48 kHz, and not in NFM | The filter would spread each pulse. FM ignores the amplitude, and plate J2 has no blanker |
| AM's notch works on the audio, after the automatic gain | On the channel it would take away the carrier. Before the gain, the carrier's levels would come 21 ms ahead of the audio |
| The tone squelch has all 51 CTCSS tones, in a list | The plate shows only the combo with Off |
| The tone squelch opens only when its tone is 1.5 times stronger than any other | Otherwise a neighbour 3 Hz away opens for a moment while the filters rise. It costs about 0.1 s |
| The checkbox of the peak filter reads "on" and "off" | Like Stereo and RDS |
| "Snap to" offers 10 Hz, 100 Hz, 1, 5, 6.25, 9, 10, 12.5, 25, 50, 100 and 200 kHz | The plates show only each mode's default. These are the usual channel steps |
| The grid applies to dragging a band's centre, not its edges, which round like the dragged picture | An edge on a 12.5 kHz grid would jump past every useful width |
| The tag beside a dragged edge says its distance from the centre, "low 300 Hz", also where both edges move | Plate G shows only "high 2700 Hz" for USB |
| Where the centre line and an edge are closer than their grab zones, the centre wins | At a wide zoom a CW band is a few pixels wide; zooming in reaches its edges |
| Only the header selects a window, not its keys, chevron or body | The decisions say "clicking a window header" |
| The bands lie over the spectrum's level labels, but the labels take the mouse first | Only a band at the far left edge meets them |
| A band moves only once the mouse has gone ImGui's drag threshold, 6 px | A click must only select, also a band off its grid, which the grid would move |
| FrequencyDial got a state Empty, with dashes for the digits | The decisions want DEMOD and dashes while no band is selected |
| The + key's list shows only the kinds of demodulator that exist, Radio for now | Plate A also shows LRPT, HRPT and LRIT greyed out as "later", which a user can do nothing with |
| The sidebar is 300 to 600 px wide, 330 by default | The radio's mode keys need 300; the plates give 330 |
| A window flown out of the rail has the keys of its header but not ×, and is 310 px wide | As plate B; the rail can't remove a module |
| A rail key selects its module, and shows the title as a tooltip | The canvas's own prototype selects it; the rail's icons alone don't tell the radios apart well |
| A click on the sidebar's scrollbar beside the thumb brings the thumb's middle there | As ImGui's own scrollbars do |
| A radio added to a full column is scrolled into view | It would otherwise appear out of sight at the end |
| The source's rail key is the antenna also for the player | The canvas has only the live source's; it stands for the source's window |
| The player's popover has Rate in MS/s and Centre in MHz, with the unit in the field | Plate C shows "8 000 000 S/s" and "98.000 000 MHz"; a field the user types into reads better in the units used everywhere else |
| The scrub bar's envelope is the power of short pieces spread over the file, scaled from a little below the quietest to a little above the loudest | A whole band changes by a few dB at most, so a fixed scale showed a flat, full bar; pieces keep a file of gigabytes quick |
| Eject goes back to the first SDR in the source picker, and is greyed out without one | The canvas doesn't say which; the player is the only other source |
| Corrections in the player's popover are forgotten when a file is opened, and its note then says "Read from .sigmf-meta", otherwise "Changed here" | They belong to one reading of one file; the note tells where the values come from |
| Play in the transport bar only starts; Stop stops | The top bar's Play toggles; two keys that toggle would be one key too many |
| The transport bar shows whenever the player is the source, greyed out until it has a file | The view shouldn't jump when a file is opened |
| The position takes the width of the length | So that the scrub bar doesn't move with the digits |
| The Bins list offers 1024 to 262144, each with its bin width as a note; the field reads "16384 · 488 Hz/bin" | The plate shows only the field; the analyzer takes these sizes, and the width tells what a size is good for |
| The Window list says what each window is good for: narrowest peaks, skirts below −92 dB, exact levels | The plate shows only the name, which says little to most users |
| The palette's colour strip has square corners | ImGui can't round a gradient; at 10 px high the plate's 2 px radius hardly shows |
| The waterfall's time on screen is measured from its real height, not 500 rows | The plate's script assumes the default split; the real one changes with the window and the splitter |
| A display that doesn't tell its refresh rate counts as 60 Hz | The frame cap's keys need a rate to divide |
| Between frames the loop turns once per refresh, and a frame is drawn up to half a refresh early | The spectrum and the modules keep their pace, and each frame still waits whole refreshes |
| The status bar's tooltip shows at once while Buffer or Dropped is hovered, with its notch at the hovered one | Like the app's other tooltips. The plate shows it only open |
| Buffer and Dropped stay amber from the first gap until the source starts again | Plate P turns both amber when samples were lost; the counts start again with each run |
| Every row writes its gaps as "1 gap, 210 ms" or "2 gaps, longest 1.6 ms", and the spectrum's "0 skipped" too | One form for all rows: the HackRF tells only the longest of its gaps |
| The window's icon is drawn by the app from the SVG's strokes, at 64 px for X11 and 16 to 128 px for Wayland | SDL needs pixels, and this needs no image library or build step; a test keeps the code and the SVG the same |
| The files that are installed beside the binary live in `data/`, and `cmake --install` installs only them and the binary | The plan had no place for them; the dependencies are linked in, so nothing of theirs is needed |
| The launcher entry is in AudioVideo, Audio and HamRadio, and passes a file it is given to the app | The app opens a recording given as its argument |
| The waterfall's slower speeds read 1/2, 1/4 and 1/8 | The embedded font has ½ and ¼ but no ⅛; three keys in the same form read better than a mix |
| `{freq}` in a name is kHz with a "k" and `{rate}` has its "k" or "M", `{date}` is YYYYMMDD and `{time}` HHMM, in local time | Plate Q's names, "20261213_Radio 2_96600k" and "0930_98000k_8M". So the recorder's pattern will be "{time}_{freq}_{rate}", without the "k" after `{freq}` that the Hybrid sidebar shows |
| A taken name gets "_2", "_3" and so on | The canvas says only "a number at the end of its name" |
| A missing recording folder is made | The default `~/ImSDR/Recordings` doesn't exist before the first recording |
| A failed write says "Disk full" when less than 1 MB is left on the disk, and "Can't write the file" otherwise; ", stopped" follows | The standard library has no portable way to tell why a write failed |
| A refused block counts as one gap, and refused blocks in a row as one | As the queues count theirs, so that the status bar's tooltip can show a writer like any other queue |
| A radio's folded header puts the recording's time before its summary, "03:41 · 100.000 WFM" | Plate R puts it first, the Hybrid plate after the summary; plate R is the one about REC, and so every module reads the same |
| The radio's Folder list has the folder in use, the default one when another is in use, and "Other folder…", which opens the system's folder dialog | Plate J shows only a combo box with the folder |
| The Name field tells its fields in a tooltip | Plate J has no "i" on that row, and the field leaves no room for one |
| A radio's file begins with the press of REC, also while its squelch is closed | It shows as recording at once, and there is one file per press, as the canvas says |
| REC's red, #e5484d, is the same in every theme | The plates hard-code it, as they do for the rail's dot |
| An open radio's header shows "armed", the time or the error, where a folded one has its summary | The plates show the recording only in a folded header, so an open radio said nothing about it but REC's look. A row in the body, as the recorder has, would take room in every radio. |
| The Baseband window's first row also says "armed" or the error, where the plate has the size, and its open header says neither | The row shows the recording already; the time would stand there twice |
| The row keeps the time and size of the last recording until the next press | It tells what was just recorded |
| The recorder's Format list leaves out what would be the same: native for a decimated stream, and ci16 or cf32 where that is native | Plate and notes only show "native (ci8)" |
| The recorder's default name is `{time}_{freq}_{rate}`, as "0930_98000k_8M" | As the canvas's example; the date is in the metadata |
| The Disk meter turns amber when less than 5 minutes are left | The canvas doesn't say when it gets short |
| A retuned block begins a new capture segment | The SDR lock allows no retune, but one from just before the press of REC can still be on its way |
| A slice snaps to 25 kHz when it is dragged, and is 1 MHz wide at first | The canvas names the widths only; most VHF and UHF channels fit into that raster |
| The slice's Centre is a number field in MHz, so "100.7" where the plate has "100.700 000" | As the frequency in the player's FILE popover; the dial sets single Hz |
| Typing a Centre outside the span puts the slice at its edge, and doesn't move the SDR | The field follows every key, so the SDR would jump to 1 and 10 MHz on the way to 101 |
| A slice that is too wide stays selectable, and the small print says why it can't be recorded | The rate may be raised next; a radio says it in its summary too |
| A new run always ends the recorder's file, also when only the sample rate changed | A SigMF file has one sample rate |
| Opening another file ends a recording of the last one | As switching the source does. The SDR picker stays usable during a recording, and so does Open… |
| The player's Samples list is locked too | The note names only decimation, rate and centre, but another sample format also restarts the run |
| A locked slice can still be selected in the spectrum, but has the normal cursor and doesn't move | Selecting changes no recording, and the second dial then shows the padlock too |
| The dialog for quitting comes after 0.3 s, and closes with the app | The note says "noticeable time", and the window closes by itself |
| If a recording fails while the app quits, the dialog shows the error, but doesn't hold up the app for it | The note closes the window once the files are written. The file stays usable, as after "Quit now" |
| The session is saved once, when the user quits | The canvas only says that it is restored. After a crash, ImSDR starts as it was before the last start |
| Zoom, scroll positions and the place in a file aren't kept, and Play and REC are never on after a start | They belong to what was being looked at. The canvas doesn't let receiving restart by itself either |
| What can't be read from the session is told on stderr, and a copy is kept beside it | A message in the window would stand in the way of something the user can't change |
| Bookmarks have a file of their own, written with every change | The canvas doesn't say where they are kept. They are the user's work over months, the session is only a convenience |
| The player's bookmarks are kept by the recording's path, and not as annotations in its metadata | A recording may be read-only, and annotations mean signals, not places. If it is moved or renamed, they stay behind |
| A place is stored as a fraction of the length, and the list shows it as minutes and seconds | It stays at the same sample when the sample rate is corrected |
| A greyed-out bookmark says in its tooltip what is in its way | As all that is locked does |
| If the bookmarks can't be saved, the status bar says so | Unlike a session that can't be saved, the user can do something about it at once |
| The middle button and a scroll bar under the frequency axis move the visible part of the span | Nothing did after zooming in. The user decided it after the plates; L still needs the scroll bar, and M the middle button |

## Checks for the user

Things that can't be verified by a test or a screenshot. The list grows during the work.

- [ ] Listen to each mode on real signals: clicks, AGC pumping, stereo image, squelch tails.
- [ ] Listen to the noise blanker, notch and noise reduction on real interference, and the tone squelch with a real two-way radio.
- [ ] RDS of real stations: the name and text come, also those with accents, and a station that changes its name every few seconds looks right.
- [ ] Unplug and replug the HackRF while it receives and while it records.
- [ ] Feel of tuning, dragging, zooming, panning and the wheel over the digits.
- [ ] A real converter, if there is one.
- [ ] After `sudo cmake --install build`, ImSDR is in the application menu with the Peak icon, and its window's button in the panel has the same icon. The window's icon was checked through X11 only, as screenshots show only the app's window.
