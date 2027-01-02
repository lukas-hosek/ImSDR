# Features

What ImSDR does, and what is planned. The [design canvas](https://claude.ai/artifact/2fVgqepxZ9UqzaCMDPEhWG) shows the UI in detail, and [architecture.md](architecture.md) and [interfaces.md](interfaces.md) describe how it works inside.

## Implemented

### HackRF One

The HackRF's window in the sidebar has its gains, LNA and VGA, the Preamp and the Bias-T, the sample rate from 2 to 20 MS/s, decimation in software, the baseband filter, chosen by the rate or by hand, and a meter of the level at its converter. Its centre tunes from 1 MHz to 6 GHz. The cog's popover has the serial number, the clock and the PPM correction. Each HackRF keeps its settings under its serial number, except the Bias-T, which is always off at first, so that it never powers an antenna that shorts DC by surprise. When it is unplugged, it stops, and Play works again once it is back.

![The HackRF's window while it receives](features/hackrf.png)

### Airspy R2

It receives from 26.7 to 1800 MHz, at 12, 10, 6 or 2.5 MS/s. Its gain is one of two presets, Sensitive or Linear, with one slider for the level, or set by hand for each stage of the tuner, where the LNA and the mixer can also set themselves. The window has the Bias-T, decimation and the converter's level too, and the cog's popover the serial number and the PPM correction. For 12 and 6 MS/s, the Airspy needs firmware 1.0.0-rc7 or newer; with an older one, the window's header says so.

What lies just below the span would appear in it as a mirror image, so the tuner's filter has to keep it out. With Auto, ImSDR picks its width by the rate and the decimation, so that little of the lower end of the span gets weaker; a very strong station just below the span can still show there. The slider sets it by hand, from a width that reaches down to the centre up to all of the span.

With decimation, the filter is much narrower, such as 3.5 MHz at 10 MS/s with 4×. For this, the Airspy is tuned lower than the dial says, and ImSDR shifts the signal back, so every frequency shown stays right. Strong stations below the span that is left, or more than about 0.5 MHz above it, then no longer overload the converter, and weak ones can be received with more gain: with a strong station 1.45 MHz above it, the noise floor was 10 dB lower at the same gain. Strong stations inside the span still limit the gain. [What was measured](airspy-investigation.md#the-filter-with-decimation).

The Airspy delivers real samples, and ImSDR makes IQ of them itself, because the conversion in libairspy leaves mirror images near the edges of the span. So it needs neither DC block nor IQ balancer.

The Airspy also adds lines of its own to the spectrum, the strongest at 12 MS/s in the centre and 2 MHz beside it. At 12, 10 and 6 MS/s, ImSDR learns them while it receives, with a Kalman filter for each line, and subtracts them before the samples reach the radios and Baseband. Signals stay as they are, also with a line inside their channel. The box in the row Spurs of the cog's popover switches it off. [How it works, and what it can't do](airspy-spurs-postmortem.md).

![The Airspy R2's window while it receives with 4× decimation](features/airspy.png)

![The popover behind the Airspy's cog, and the waterfall before and after its own lines were switched off](features/airspy-spurs.png)

### RTL-SDR

It receives from 0.5 to 1766 MHz, at nine rates from 0.96 to 3.2 MS/s. The default of 2.4 MS/s shows 2 MHz cleanly, and 2.88 MS/s shows 2.4 MHz. 3.2 MS/s shows no more than that. The window has one slider for the gain, the Bias-T, the DC block, decimation, the converter's level, and the tuner's filter: 2.8 MHz for the whole span, or 2.1 MHz against strong stations next to it. The cog's popover has the serial number and the PPM correction. Below 26.5 MHz, ImSDR goes past the tuner by itself. The gain is then automatic, the filter does nothing, and a line in the window says which stations can show up mirrored.

The RTL-SDR never says that it lost samples. ImSDR finds that out by the clock, from about 1 ms on, and shows it under Dropped like any other loss.

It was built and tested with an RTL-SDR Blog V3. Other sticks with an R820T or R820T2 tuner should work the same, and the RTL-SDR Blog V4 is supported too, but none of them was tried yet. A stick with another tuner is refused, with a message that names the tuner. [How the RTL-SDR behaves](rtl-sdr-investigation.md) has all measurements.

![The RTL-SDR's window while it receives](features/rtlsdr.png)

### Baseband player

It plays recordings in ci8, cu8, ci16 or cf32: SigMF, from ImSDR or from other programs, and raw files, such as those of SatDump. "Baseband player…" in the source picker opens one, and so does a path on the command line. A transport bar under the waterfall has keys back to the start, Play and Stop, the time, a scrub bar with the level along the file, bookmarks of places in the recording, and a key that goes back to the SDR. The player can loop and decimate, and its cog's popover corrects what a file says about its sample format, rate and centre.

![The transport bar while a recording plays, with places marked in it](features/player.png)

Raw files are `.cs8`, `.cu8`, `.cs16` and `.cf32`, or `.s8`, `.u8`, `.s16` and `.f32`, as older versions of SatDump named them. SatDump writes the sample rate, the frequency and the time into the name of a file, such as `2026-04-18_08-42-10_6000000SPS_1701300000Hz.cs8`, and ImSDR reads them from there. A `.sigmf-meta` file with the same name comes first, if it has all values. What neither of them tells is a guess, 1 MS/s and 0 MHz: the player's header then says "Values are guesses" until one of them is edited in the popover. This goes for SigMF recordings with incomplete, damaged or missing metadata too. Opening the file again forgets what was edited, but a rate and a centre in its name stay.

![The player with a raw file whose name says nothing, and its popover](features/player-raw-file.png)

A file that ImSDR can't play, such as one with real samples, or `.wav`, `.ziq` and `.cs32`, opens a dialog that says why. The source from before goes on, also if it is receiving or being recorded.

### Tuning and converters

The top bar has the Play key, the source picker and two frequency dials: the centre of the SDR, and the selected radio or slice. The wheel over a digit steps it, a right click sets it and all digits after it to zero, and a click opens a field to type a frequency into. A drag with the right button in the spectrum tunes the SDR too. The converter's key beside the first dial, which has a dot while a converter is in use, opens the presets for up- and down-converters: five that come with the app, Ham It Up, SpyVerter, Ham It Down, QO-100 LNB and Ku LNB, and the user's own, saved from an LO set by hand. Every frequency shown is RF at the antenna, and a converter whose LO lies above the RF is turned upright.

![The top bar: Play, the source picker, the SDR's dial, the converter's key, the radio's dial and the key of the offset lock](features/top-bar.png)

![The converter's popover, with the QO-100 LNB picked](features/converter.png)

### Click to tune

A left click in the spectrum or the waterfall tunes the selected radio, or the slice, to that frequency, on the grid that it has in "Snap to", such as 9 kHz for medium wave or 8.33 kHz for the air band. The SDR stays where it is, unless the band wouldn't fit into the span there: then the SDR moves just as far as it takes. With the offset lock on, it moves by as much as the band. While the source is selected, a click does nothing.

### Offset lock

The padlock key right of the radio's dial locks the radios and the recorder's slice to the centre of the SDR. While it is closed, whatever tunes the SDR moves all of them by as much, so that they keep their distance from it: with the SDR at 100 MHz and a radio at 102.8 MHz, tuning the SDR to 105 MHz takes the radio to 107.8 MHz. A drag with the right button then moves in the steps that the selected radio has in "Snap to". A click in the spectrum and a bookmark take the SDR along too, so the selected radio goes to the signal and stays at its distance. With its own dial, or by its tag in the spectrum, a radio can still be tuned by itself, and keeps its new distance from then on. With a file, whose centre can't move, the key is greyed out.

![The SDR was dragged up by 1.1 MHz with the lock on. In the waterfall the stations stay where they are, and both radios have moved on to the next ones](features/offset-lock.png)

### Spectrum and waterfall

They are calculated and drawn by the GPU, with ImSDR's own FFT in a Vulkan compute shader. The wheel zooms around the pointer, down to 50 kHz, and a drag with the middle button or the scroll bar under the frequencies moves the part that is visible. When a radio or the slice is tuned, the visible part follows as far as it takes to show it. Dragging the ends of the dB axis sets the range of the colours, for both at once. A dashed line marks the centre of the span. The Display popover sets the size, the window and the averaging of the FFT, the line rate, the waterfall's palette and speed, and a cap on the frame rate that saves power. All of it runs at full speed on a laptop's integrated GPU too, also with the largest FFT, and keeps it busy for only about a fifth of the time. [How it became that fast](gpu-optim-postmortem.md). The palettes are Classic, Turbo and Gray, and Navy, Crimson and hax0r, which match the themes of these names.

![The spectrum and the waterfall with two radios](features/spectrum.png)

![The Display popover](features/display.png)

### DC block and IQ balancer

The HackRF and the player have both, in the row Correct of their window. The RTL-SDR has only the DC block, as its samples have no mirror images. The DC block removes the spike at the centre. The IQ balancer removes the weaker mirror images of strong signals on the other side of the centre. It measures them all the time from the signals themselves, so nothing is calibrated or stored, and with the HackRF the images end up 59 to 72 dB below their signals instead of 48 to 57. The HackRF begins with the DC block on and the balancer off, the RTL-SDR with the DC block on, and a file that is opened with both off.

### Radios

Any number of radios, added with + and removed with ×, receive anywhere in the span and are mixed into one output. The modes are WFM in stereo with RDS, which shows the station's name and text, NFM, AM, USB, LSB and CW. Each mode has its filter widths as keys, and all but WFM any other width too, by dragging the edges of the band in the spectrum. Every mode has a squelch. The cog's popover has what a mode adds: de-emphasis, stereo and RDS in WFM; the tone squelch (CTCSS) and a cut below 300 Hz in NFM; an envelope or synchronous detector in AM; a noise blanker and an automatic notch in AM, USB and LSB, with noise reduction in USB and LSB; the pitch, a peak filter and a noise blanker in CW. Each mode keeps its own settings. A radio's band shows in the spectrum, where its tag drags it along a grid.

A new radio is set up like the one that was used last, or if there is none, like the one that was removed last, also after a restart: the filter, "Snap to", the AM detector, the AGC and the other options of each mode, and the folder and the name of its recordings. It begins in WFM, with the squelch off and the usual volume. A MetOp AHRPT decoder takes over its settings in the same way.

![A WFM radio with RDS, and its settings beside it](features/radio.png)

AM, USB, LSB and CW have an AGC, in the same popover. Its keys Slow and Fast set how long the gain stays down after the signal weakens (Hang, not in AM) and how fast it then rises (Decay), with values that suit the mode, and sliders set any other value. Max gain keeps the noise between signals quieter. Off is a fixed gain instead. CW starts on Fast, the others on Slow.

![A USB radio, and the AGC in its settings](features/radio-agc.png)

### MetOp AHRPT

A decoder for the live signal of the weather satellites Metop-B and Metop-C, at 1701.3 MHz. + adds it like a radio. REC writes the frames that it receives to a CADU file, from which SatDump and other programs make pictures. ImSDR makes none itself. The file has only correct frames, already derandomized, begins with the first one, and ends when REC is released. While it records, the SDR is locked, as with the baseband recorder.

The window shows the signal-to-noise ratio, large enough to point an antenna by, with a mark at the 4.5 dB that it takes, its course over 15 minutes with the lost frames below it, the constellation, the share of wrong bits, and how much Reed-Solomon had to correct. While it records, it counts the frames received and lost, and its header has the time and the size. The cog's popover has the folder and the name of the file, patterns like a radio's, the label and "Snap to".

It decodes weak signals, and goes on at once after a fade or lost samples. The signal is 3.73 MHz wide, but a narrower span does too: an RTL-SDR needs 0.2 dB more signal at 2.88 MS/s and 0.6 dB more at 2.4 MS/s. The spectrum marks where the span cuts the signal off, in the warning colour where it cuts off much. On a laptop, it takes about a quarter of a CPU core. [How it works, and how it performs](ahrpt-postmortem.md), and [how it became that fast](ahrpt-optim-postmortem.md).

![The decoder during a recorded pass of Metop-C](features/metop-ahrpt.png)

### Recording a radio

REC in a radio's header records its audio as WAV, 16-bit stereo at 48 kHz, and as RF64 beyond 4 GB. The header shows the time and the size. With "record when open", it leaves out what the squelch keeps closed. The folder and the name are set in the radio's popover. Both are patterns: the folder `~/ImSDR/Recordings/{year}-{month}` with the name `{time} {mode} {freq}` sorts the recordings by month. Their tooltips explain the macros that can be used. Why it works like this is in [the postmortem](folder-patterns-postmortem.md). REC pressed while the source is stopped arms the recording for the next Play. An existing file is never overwritten, and stopping, closing the radio or quitting always finishes the file.

![A radio's header while it records](features/radio-rec.png)

![The folder of a radio's recordings as a pattern, with the tooltip that lists its macros](features/folder-patterns.png)

### Baseband recorder

The window at the bottom of the sidebar records the SDR's whole span as SigMF: as received, which is ci8 from the HackRF, ci16 from the Airspy and cu8 from the RTL-SDR, or as ci16 or cf32. Or a slice of 500 kHz to 8 MHz, which is tuned like a radio and shows in the spectrum as "IQ". While it records, the SDR is locked: its tuning, rate, filters and converter, and the slice. It records from the player too, a slice of a wide recording, or all of it in another format or at a lower rate. A recording can be read after a crash, which loses at most the last seconds, and a full disk ends it cleanly. The folder and the name, patterns like a radio's, are set in the recorder's window.

![The baseband recorder in Slice mode](features/recorder.png)

### Bookmarks

The first bookmark key in the top bar adds one of the selected module, named after it, or after the station that RDS names. The second opens the list, where a click applies a bookmark, a double click renames it and × removes it. A bookmark keeps a radio's mode with the settings of that mode, the slice, or only the centre frequency. Bookmarks show as tags along the bottom of the spectrum, and a click on one applies it. Places in a recording have bookmarks of their own, in the transport bar.

![The bookmark list, and the bookmarks' tags along the bottom of the spectrum](features/bookmarks.png)

### Sidebar

The window of the source comes first, then the radios and decoders, and the baseband recorder at the bottom. Each window folds to its header, which shows a recording's time and size, and warnings, whether the window is folded or open. The whole sidebar folds to a rail of keys, which fly the same windows out beside it, and a red dot on a key says that its module records. The splitter sets the sidebar's width, and windows that don't fit scroll together.

![The sidebar folded to the rail, with a radio's window flown out](features/rail.png)

### Status bar

Along the bottom: what the source is, its sample rate, how full the fullest queue is (Buffer), how often samples were lost (Dropped), and how much CPU ImSDR needs. Hovering Buffer or Dropped shows a row for each module, and both turn to the warning colour once samples were lost, in the row where it happened. The key at the right end picks the theme.

![The status bar with the tooltip of Buffer](features/status-bar.png)

### Themes

Three are dark: Navy, which is the default, Crimson with red accents, and hax0r with green ones. Frost, Bone and Daylight are light. The theme doesn't change the waterfall, whose palette is picked in the Display popover.

![The theme hax0r with its own waterfall palette](features/theme-hax0r.png)

### Session and quitting

At the next start, everything is as it was left: the sources with their settings, the frequencies, the converter, the radios, the recorder, the window and the view. Only the Bias-T is never stored, and neither receiving nor recording starts by itself. Quitting first finishes the recordings. If that takes longer than 0.3 s, a dialog lists them, with a key to quit at once.

### App icon

`cmake --install` installs the binary, a launcher entry in the application menu and the icon, which the window and its button in the panel show too.

<img src="../data/imsdr.svg" alt="The app icon" width="64">

## Planned

### Crimson look

Borrowed from Tracker UI v2: its colours on imgui-bevel's bevels, Space Grotesk with Geist Mono for figures, choices as flat pills of which only the active one is raised, and a colour of its own for each radio and the slice. The canvas page "Crimson look · planned" has three variants, which can be mixed: A, slate pills and a small colour mark, closest to the tracker; B, each window in its own colour; C, crimson pills and tinted headers. Still open: which variant or mix, which fonts, whether it replaces imgui-bevel's Crimson or becomes a theme beside it, whether the pills change in every theme, as wifiscan uses them too, and the colour keys in the light themes.

### Tone squelch in the radio's window

In NFM, the Squelch row gets a list for the tone right of its slider, "CTCSS Off" or a tone such as "CTCSS 107.2", and the row leaves the popover. The list is as wide as its widest item, so imgui-bevel's `ComboBox` has to learn to tell that width. Decided; the plates aren't drawn yet. [More](https://github.com/lukas-hosek/ImSDR/blob/6ac78b4/docs/continuation-work.md#tone-squelch-in-the-radios-window).

### Start and end of a transmission

Today the squelch cuts off 3 to 21 ms of the start of a signal, and with "record when open" the transmissions follow each other without a gap. Decided: the audio is always 25 ms late, so that the squelch opens before the signal arrives, and the squelch tells where the signal began, so that the fade-in starts there and not in the hiss before it. With "record when open", the file goes on for 0.5 s after the squelch closes. The list of tones loses 150.0 Hz, which is only 1.4 Hz from 151.4 Hz, so that the tone squelch opens within 0.24 s, also for a transmitter that is slightly off. [The simulations and the plan for the code](https://github.com/lukas-hosek/ImSDR/blob/6ac78b4/docs/continuation-work.md#start-and-end-of-a-transmission).

### Time axis on the waterfall

The waterfall gets a time axis. Nothing about it is decided yet.

### Airspy HF+

Another source, with the same two streams as the other SDRs. The Airspy HF+ corrects its IQ imbalance itself, so its settings offer a choice: its own correction, which is the default, ImSDR's IQ balancer, or neither, never both. Without its library's correction there is also no fine tuning, so the source then has to tune the last kHz itself. [What is known so far](https://github.com/lukas-hosek/ImSDR/blob/6ac78b4/docs/continuation-work.md#iq-imbalance-of-the-airspy-hf).

### Decoders for weather satellites

LRPT, HRPT and LRIT/HRIT, as further kinds of demodulators with a window, a popover and a band in the spectrum. One that must not lose a sample, such as HRPT, takes the SDR lock like the baseband recorder. Still open is where their pictures are shown. Preferred: a tab of their own in the window's title bar, see below. The other options are a split pane right of the spectrum with a tab per decoder, tabs over the main area, the picture in place of the waterfall, or floating windows.

The first one, for Metop's AHRPT, is [implemented](#metop-ahrpt), without pictures.

### Title bar with tabs

The app draws its own title bar, as Firefox does: the logo, the tabs SDR and Visualizer, and the keys of the window. It is an optional part of imgui-bevel that depends on SDL3: a borderless window whose bar `SDL_SetWindowHitTest` makes draggable, with rounded top corners where the compositor allows them. It is on the canvas page "Title bar with tabs · planned", and the app is kept ready for it.

### More recording formats

Radio recordings as FLAC, which is then the default. Baseband as FLAC, 8-bit for the HackRF's whole span and 16-bit otherwise, for when disk space matters more than CPU: wideband noise shrinks by only 10 to 30 %, rates above about 1 MHz don't fit into FLAC's header, and the frames survive a crash. Baseband as WAV or RF64, for SDR# and SDR++.

### Loop between two points

The player loops between two points of a recording, set in the scrub bar.

### Heavy DSP on the GPU

The whole chain from the hardware's buffer to the DSP stream moves to the GPU, so that there is never a second conversion.

### Windows

A port to Windows. Nothing is built for it yet, but the code is kept portable.

### Recording 20 MHz on a laptop

A test, not a feature: whether a modest laptop, an Acer Swift 5, records the HackRF's whole span at 20 MHz for an hour without losing a sample. Step by step: USB alone, then the app, a recording of ten minutes, one of an hour, and one on battery. The results go into architecture.md and the README, as what a computer needs. [The steps, and what to try when samples are lost](https://github.com/lukas-hosek/ImSDR/blob/6ac78b4/docs/continuation-work.md#recording-20-mhz-on-an-old-laptop).

## Checks by hand

What no automatic test can tell, and is still to be checked:

- Listen to each mode on real signals: clicks, the stereo image, the tails of the squelch
- The AGC on real signals, Slow and Fast: in SSB the noise stays down between words, in CW between characters, AM broadcasting sounds even while it fades, and nothing pumps
- Whether 40 dB is a sensible gain for the AGC's Off, and whether the stops of Hang and Decay are the right ones
- Listen to the noise blanker, the notch and the noise reduction with real interference, and try the tone squelch with a real two-way radio
- RDS of real stations: the name and text come, also those with accents, and a station that changes its name every few seconds looks right
- Unplug the HackRF, the Airspy R2 and the RTL-SDR and plug them in again, each while it receives and while it records
- Switch on the Bias-T of the Airspy R2, with something on the antenna port that needs it
- A long run at 12 MS/s with the Airspy R2, for hours, to verify that it is stable. The tests so far took about a minute each. `tests.long_run` can't do it yet, as it uses only the HackRF
- 12 MS/s with the Airspy R2 and its cable where they normally are: no bursts of garbage in the waterfall. libairspy doesn't report them, and they probably come from interference when the cable runs close to the computer
- Whether strong stations just below the span leave visible images with the Airspy R2's automatic filter at 12 and 10 MS/s
- The Airspy R2 with decimation and a strong station below the span that is left, or more than 0.5 MHz above it: whether the higher gain that is possible helps with weak stations
- Whether the Airspy R2's automatic filter leaves the lower edge of the decimated span clean
- The spur suppression of the Airspy R2 with an antenna at 12 MS/s: whether anything looks or sounds worse than with the box off, beside stations, inside weak ones, and at their old places while the dial is dragged
- Digital signals such as DAB, DVB-T or data in the ISM bands with the Airspy R2: whether they decode at least as well as with the spur suppression off
- Switch on the Bias-T of the RTL-SDR, with something on the antenna port that needs it. It has to be off again after Stop and after quitting
- The feel of a drag with the right button with the RTL-SDR, which can be tuned only about ten times a second
- HF with the RTL-SDR and an antenna made for it: stations below 14.4 MHz, and how much the mirrored ones disturb up to 26.5 MHz
- Weak signals just above 26.5 MHz with the RTL-SDR, such as CB radio at 27 MHz. The measurements found only noise there
- The RTL-SDR on a USB hub or a slower PC: Dropped stays at 0
- The system's file dialog shows raw files too, under "Baseband recordings"
- The system's folder dialog, opened with the key behind a Folder field: it starts in the right folder also while the field has a pattern, and the picked folder shows in the field
- The synchronous detector, which is the default in AM, on real signals: whether it cuts into the beginning of short transmissions, such as on the air band
- Recordings of SatDump in `.cs16` and `.cf32`. Only one in `.cs8` was tried
- MetOp AHRPT with the HackRF at 20 MS/s for 10 minutes at 1701.3 MHz, and with an RTL-SDR at 2.4 MS/s: whether anything shows under Dropped. This needs no satellite
- MetOp AHRPT during a real pass with the HackRF, recorded as CADU and as baseband at the same time: whether SatDump makes good pictures from both
- MetOp AHRPT during a real pass with an RTL-SDR at 2.88 or 2.4 MS/s. So far, its span was only simulated, and its own noise at 1.7 GHz isn't known
- Whether the SNR and the constellation of MetOp AHRPT help with pointing the antenna: whether they follow quickly enough, and are calm enough to read
- MetOp AHRPT during a real pass on a laptop on battery: the CPU load, and whether anything shows under Dropped
- Whether windows of 63 frames instead of 33 are worth it in MetOp AHRPT: about 3 % of a core less, but the SNR and the constellation would come only 7.5 times a second instead of 16, see [the postmortem](ahrpt-optim-postmortem.md#what-else-was-tried)
- The window of MetOp AHRPT during a real pass: whether the graph, "received" and "lost" say what one wants to know
- The spectrum and the waterfall on a GeForce, beside those from before [their optimization](gpu-optim-postmortem.md), commit 9074162, also with an FFT of 1024: they should look the same. So far, the two were only compared on Intel's GPU and on `llvmpipe`
- The feel of tuning, clicking and dragging in the spectrum, zooming, panning and the wheel over the digits
- With the offset lock on, the feel of a drag with the right button: the 6 px before it begins, and the jumps of 100 kHz when zoomed in. And whether the audio sounds as expected meanwhile
- A real converter
- After `sudo cmake --install build`, ImSDR is in the application menu with its icon, and its window's button in the panel has the same one
