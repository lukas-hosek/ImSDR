# Continuation work

Work that isn't in ImSDR yet. Each chapter has what was decided and found out so far, so that the work can start from there. When a chapter is implemented, its design moves to [architecture.md](architecture.md) and [interfaces.md](interfaces.md), and the chapter is deleted.

## IQ imbalance of the Airspy HF+

Not started. It belongs to the Airspy HF+ source, which doesn't exist yet. ImSDR has an IQ balancer, see [architecture.md](architecture.md), but this device brings its own.

- The user chooses between the device's correction, ours and none. The device's own is the default. A key can only turn one on and off, so the choice needs a place of its own, such as the cog's popover.
- Only "ours" reaches `SourcePipeline::SetCorrections()`. The two must never run together: the library shifts the frequency after its correction, so the centre of the stream is no longer the point around which the images are mirrored.
- It is needed only at the zero-IF sample rates. `airspyhf_is_low_if()` tells which they are.
- The library delivers corrected samples, so with its correction a recording as received has no images either. Its description has to say so, or the player would offer to balance it.

The built-in correction has no switch of its own (`libairspyhf` 1.8.1):

- `airspyhf_set_lib_dsp(device, 0)` turns off the IQ correction, the IF shift and the fine tuning together. The hardware tunes only in steps of 1 kHz, so with our algorithm, or with none, the source has to do the rest of the tuning itself.
- The IF shift moves the LO 5 kHz away from the wanted frequency, so that the DC spike isn't on it. It is worked out when a frequency is set, so the source has to tune again after switching.

The Airspy R2 needs no balancer: one ADC samples a real IF, and I and Q are made digitally. Measured, no signal has an image on the other side of the centre that rises above the noise. The Airspy Mini and the RTL-SDR with the R820T tuner should need none either, to be confirmed when they are added.

## Start and end of a transmission

Not started. The squelch needs a moment to open, and what is sent in that moment is lost, live and in a recording.

### Today

- The start of a signal is cut off: about 3 ms if it is strong, up to 21 ms if it is just above the threshold. A fade-in of 5 ms follows.
- The squelch closes 60 to 75 ms after the signal ends in WFM, NFM and AM, and about 0.5 s after it in SSB and CW. In FM, that time is hiss.
- With "record when open", the file has exactly what can be heard. Transmissions follow each other almost without a gap, and a pause that closes the squelch is missing.

### Decisions

- The audio is always delayed by 25 ms, so that the squelch can open before the signal comes: in every mode, with the tone squelch, and also with the squelch off. So nothing has to be reconfigured when a setting changes. This is the same for listening and for recording: there is only one path.
- With "record when open", the file goes on for 0.5 s after the squelch closes, or until it opens again. By then the audio is silent, so this keeps short pauses as they were and puts a gap between transmissions.
- Simple code matters more than the exact delay. If another number of pieces turns out to be easier, take it, up to 50 ms. Longer ones would cut off the end, because the squelch closes as early as 60 ms after the signal.
- Both times are fixed. There are no new settings, so the plates stay as they are. The second point is an exception to the canvas's rule that everything is left out while the squelch is closed.

### The start has to be known

In FM there is only hiss before the signal, about 4 dB louder than speech. If the audio simply came 25 ms later, a strong signal would open the squelch so early that most of those 25 ms would be hiss. So the squelch also says when the signal began, and the fade-in starts there.

Simulated for NFM with 5.5 kHz on each side, a threshold 10 dB above the noise, and 300 random starts for each row. The values are medians, with the lowest and highest in brackets:

| Signal above the noise | Today: cut off | 25 ms delay only: hiss before the signal | Start known: hiss before the signal |
|---|---|---|---|
| 12 dB | 18 ms (16 to 21) | 7 ms (4 to 10) | 1 ms (−2 to 4) |
| 15 dB | 13 ms (10 to 15) | 12 ms (10 to 15) | 2 ms (−1 to 4) |
| 20 dB | 8 ms (5 to 10) | 17 ms (15 to 20) | 3 ms (0 to 5) |
| 40 dB | 3 ms (0 to 5) | 22 ms (20 to 25) | 3 ms (0 to 5) |
| 60 dB | 3 ms (0 to 5) | 22 ms (20 to 25) | 2 ms (0 to 5) |

A negative value is cut off. What is left falls into the fade-in. With a threshold only 4 dB above the noise the medians are the same, but single starts had up to 14 ms of hiss.

### In the code

- `RadioChain` gets a delay between the demodulator and the fader that holds five of the chain's pieces of 5 ms, 25 ms in all. It is allocated with the chain and never changes.
- The delay works in whole pieces: when a piece is finished, the squelch decides, and the oldest of the five goes to the fader. So a piece is either open or closed, never half of each. The first open piece is the fade-in and the first closed one the fade-out, as the fader also takes 5 ms.
- The source's blocks can't be the unit: they take 6.6 ms at 20 MS/s and 66 ms at 2 MS/s, and don't begin where a piece does. A block therefore gives the audio of all pieces that end in it, and `ProcessPart()` no longer has to fade parts of a piece.
- A piece has 240 samples of audio, but one more or less if the sample rate isn't a multiple of the audio's. So each piece keeps its own count.
- `dsp::Squelch` says how long ago the signal began: the first of the pieces in a row whose power, before the smoothing, was no more than 3 dB below the threshold. The fader opens with that piece when it comes out of the delay, and at once if it already has or if the squelch is off.
- The fader closes as soon as the squelch does. The squelch holds for 50 ms, longer than the delay of 25 ms, so the end isn't cut off. The hiss after an FM transmission gets 25 ms shorter.
- After a switch of the mode, the delay begins empty and is filled only once the filters have settled. The silence therefore gets 25 ms longer.
- The stretches for the recording (`AudioRuns()`) come from the fader as before, so the recording gets the start by itself. Only the 0.5 s are added where the radio writes its audio.
- Tests: a strong and a weak signal begin within 5 ms of where they should, and nothing of their end is missing. In NFM no hiss is heard before. A pause of less than 0.5 s keeps its length in the file, and a longer one becomes 0.5 s.

### The tone squelch

It works together with the normal squelch: both have to be open. With the normal squelch off, the tone alone decides.

NFM's tone squelch takes time to recognise its tone, also when the station sends exactly the chosen one: half of the tones within 0.19 s, and all within 0.24 s once 150.0 Hz is gone (see below). The delay of 25 ms covers only a little of that, so up to about 0.2 s of the start is still lost. That is accepted, as hardly anybody speaks so soon after pressing the key. The end is complete.

Longer delays while the tone squelch is on were considered and dropped: 0.2 s cuts off the end, 0.5 s needs a way to close later, and both have to change the delay while the radio runs.

### The tone list without 150.0 Hz

The list in `dsp::kCtcssTones` loses 150.0 Hz. The other 50 are those that usual two-way radios offer; 150.0 Hz is used by NATO's military radios. Who needs another tone can turn the tone squelch off.

The reason is that 150.0 and 151.4 Hz are only 1.4 Hz apart. With both in the list:

- The squelch needs about 0.45 s for each of them, even for exactly the right tone.
- **It never opens for a transmitter that is slightly off towards the other one.** For 151.4 Hz, 0.25 Hz too low is already the limit, 0.17%.

This was tried with the real code and taken out again, because the first version was being worked on. Without 150.0 Hz, every tone opened with a transmitter 0.4% off in either direction, and 151.4 Hz also opened for a station that sends 150.0 Hz. It takes:

- `src/dsp/ToneSquelch.hpp`: the list, now 50 tones. In `ToneSquelch.cpp` only comments change: the closest tones are then 67.0 and 69.3 Hz, 3.4 times apart once the filters have risen.
- `tests/reference/noise.py`: `CTCSS_TONES`, which has to be the same list.
- `tests/test_noise.py`: `test_tone_squelch_opens_only_for_its_tone` no longer allows 0.5 s for the two tones. A new test sends every tone 0.4% too low and too high, and the squelch has to open. It fails with today's list.
- The number of tones and the 0.45 s in [architecture.md](architecture.md).

## Tone squelch in the radio's window

Not started. The tone squelch moves from the popover of the radio's cog into its window, because it belongs to the squelch and is needed as often.

### Decisions

- In NFM, the Squelch row has the slider on the left and a drop-down list for the tone on the right of it. In the other modes the slider keeps the whole row.
- The list shows "CTCSS Off" by default. Its items are "CTCSS Off" and then one for each tone, such as "CTCSS 107.2", without "Hz", so that it stays narrow.
- The row "Tone squelch" in the popover (plate J2) goes away. There is only one place for the setting.

### In the code

- The list moves within `RadioPanel`. The setting stays `nfm.toneSquelch`, and the popover's Reset still turns it off.
- The list is always as wide as its widest item needs, about 110 px, so that the slider doesn't change its length with the tone. The slider gets the rest. `bevel::ComboBox` can't tell yet how wide it has to be for a text; that belongs in imgui-bevel.
- The slider gets shorter, from about 210 to 95 px in a sidebar of the default width. A pixel is then about 1.6 dB instead of 0.7 dB, so not every dB can be picked. That is fine, as the squelch closes 3 dB below its threshold anyway, and a wider sidebar makes the slider longer.
- In the narrowest sidebar, 300 px, with its scroll bar, about 50 px are left for the slider. That is accepted, and the items keep their full text. Only check in a screenshot that a value such as "-112 dB" isn't cut off there.
- The mouse wheel is no way to set the slider more finely: it scrolls the sidebar, and would change the squelch on the way.
- Test in `RadioPanelTest`: the list is there only in NFM, and picking a tone and "CTCSS Off" changes the setting.

### Plates

The NFM radio's window, and J2 without its row. The plates show the app as it is, so they change together with it.

## Time axis on the waterfall

Not started. The waterfall gets a time axis. Nothing about it is decided yet.

## Checks by hand

Not started. No automatic test can tell these, or none has:

- Listen to each mode on real signals: clicks, AGC pumping, the stereo image, the tails of the squelch.
- Listen to the noise blanker, the notch and the noise reduction with real interference, and try the tone squelch with a real two-way radio.
- RDS of real stations: the name and text come, also those with accents, and a station that changes its name every few seconds looks right.
- Unplug the HackRF and plug it in again while it receives, and while it records.
- The feel of tuning, dragging, zooming, panning and the wheel over the digits.
- A real converter.
- After `sudo cmake --install build`, ImSDR is in the application menu with its icon, and its window's button in the panel has the same one.

## Recording 20 MHz on an old laptop

Not started. The question is whether ImSDR can record the whole span of the HackRF at 20 MHz, as received, for an hour on a modest laptop without losing a sample. It is a test, not a feature: what comes out of it are numbers, and fixes if it fails.

The laptop is an Acer Swift 5 (SF514-54T-56LQ). SatDump couldn't keep up with recording baseband on it, although its SSD is fast enough. SatDump also lost the sync for a line now and then while it only decoded AHRPT, without recording. So the disk may not be the only problem, and the steps below add one part of the computer at a time.

### What it takes

| Part | Needed at 20 MHz | What ImSDR has in reserve |
|---|---|---|
| USB | 40 MB/s, close to the most that USB 2 can do | 26 ms in libhackrf's buffer |
| Disk | 40 MB/s, 144 GB for an hour | 4 s, or 160 MB of memory |
| Signal processing | A few percent of a core on the development PC | 0.25 s in each queue |
| Graphics | Vulkan 1.3 | Nothing is lost if a frame is late |

For the disk, the longest pause matters, not the average speed. On the development PC, one `write()` took up to 166 ms during a large file copy.

### Before the test

- The CPU has to have AVX2 and FMA, and the GPU Vulkan 1.3. The first command has to print both names. The second has to show the Intel GPU, not only `llvmpipe`, which draws on the CPU:

  ```sh
  grep -o -w -E 'avx2|fma' /proc/cpuinfo | sort -u
  vulkaninfo --summary | grep -E 'deviceName|apiVersion'
  ```

- Build ImSDR on the laptop as the [README](../README.md) describes. The tests have to be built too, which is the default.
- `rtkit` has to be installed and running, or the USB thread gets no realtime priority: `systemctl status rtkit-daemon`.
- Plug the HackRF directly into the laptop, without a hub. Use mains power, and turn off sleep and the screen lock.
- At least 170 GB have to be free, on ext4 or a similar file system. FAT32 ends at 4 GB, which is less than two minutes.
- Note down the CPU, the memory, the SSD's model, whether the disk is encrypted, the distribution and the kernel.

### The steps

Each step adds something to the one before. When one fails, find out why before going on.

1. **USB only**, without a window or a disk: `build/tests/imsdr_hackrf_tool 600`. It ends with exit code 0 if nothing was lost. Note down the hardware gaps, the longest of them, and how full the raw queue got.
2. **With the app:** receive at 20 MHz for ten minutes with one WFM radio playing, and the spectrum and waterfall in view. The status bar must not report a loss.
3. **A short recording:** leave everything as it is, and record the full span for ten minutes in the format "SigMF · native (ci8)". That is 24 GB.
4. **The real test:** the same for an hour.
5. **On battery:** step 3 again, as the laptop will be used outdoors. Processors are often slowed down then.

A recording passes if the status bar reported no loss and its metadata has a single capture, because every gap starts a new one:

```sh
python3 -c "import json, sys; print(len(json.load(open(sys.argv[1]))['captures']))" <recording>.sigmf-meta
```

### If samples are lost

| Lost in | Likely part | What to try |
|---|---|---|
| Step 1 | USB, or the system lets the thread wait | Another port, the CPU governor `performance`, and 16 and 10 MHz to find the limit. Other programs that use libhackrf would probably lose samples there too. |
| Step 2 only | CPU or GPU, perhaps slowed down by heat | Lower frame cap in the Display popover, then the same with the window minimised. Watch the clock and the temperature with `turbostat`. |
| Step 3 or 4 only | Disk | Measure its pauses without ImSDR, see below. If they are longer than 4 s, a larger buffer helps: another 10 s take 400 MB. |
| Step 4 only, after a while | Heat, or the SSD's fast cache is full | The time of the first loss tells: the metadata has the position of each gap. |

`fio` writes at the same speed as the recorder and reports the longest pause as the `max` of `clat`:

```sh
fio --name=pauses --filename=<folder>/pauses.bin --rw=write --bs=1M --rate=40M --size=24G
```

### Compared with SatDump

Still to be found out: the sample rate and format in which SatDump couldn't keep up. In cf32 it would have to write 160 MB/s at 20 MHz, four times as much as ImSDR in ci8.

Once the steps pass, record a satellite's AHRPT pass with ImSDR and let SatDump decode the file. If lines still lose their sync although the recording has no gap, the reason is the reception, not the computer.

### Afterwards

The results go into [architecture.md](architecture.md) beside those of the development PC, and into the [README](../README.md) as what a computer needs for 20 MHz. Then this chapter is deleted.
