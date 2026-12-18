# Continuation work

Work that goes beyond [plan.md](plan.md). Each chapter has what was decided and found out so far, so that the work can start from there. When a chapter is implemented, its design moves to [architecture.md](architecture.md) and [interfaces.md](interfaces.md), and the chapter is deleted.

## IQ imbalance correction

Not started. ImSDR has only a DC block, which doesn't help against this.

### The problem

A zero-IF tuner has separate analog paths for I and Q. Their gains differ slightly, and their phases aren't exactly 90° apart. Every signal then appears a second time, weaker, mirrored around the centre: a station at +300 kHz leaves an image at −300 kHz.

| Gain error | Phase error | Image, relative to the signal |
|---|---|---|
| 1 dB | 0° | −25 dB |
| 0.1 dB | 1° | −40 dB |
| 0.03 dB | 0.2° | −52 dB |

- The imbalance changes with the LO frequency, the gain and the temperature.
- It also changes across the band, because the analog filters of I and Q differ. A delay of τ between them adds an image of about π·f·τ at the offset f: 1 ns at ±10 MHz is −30 dB.
- To tell an image from a signal, retune the hardware by Δ. A signal keeps its RF frequency, an image moves by 2Δ.

### Decisions

- We use our own algorithm, and it compares mirrored FFT bins. The HackRF needs it, because neither the device nor libhackrf has a correction.
- The correction is on by default. Its setting is out of the way, in the popover of the cog on the source's window (plate I).
- Where a device brings its own algorithm, as the Airspy HF+ does, the setting chooses between that one, ours and none. The device's own is the default.
- The player corrects recordings too, also by default. It leaves files alone that were corrected before they were written.

### Devices

| Source | Needs it | Built-in correction | Choices, the default first |
|---|---|---|---|
| HackRF | Yes, its last stage is zero-IF | None | ImSDR, off |
| Airspy HF+ | At its zero-IF sample rates. `airspyhf_is_low_if()` tells which | In `libairspyhf`, also with mirrored bins | Airspy, ImSDR, off |
| Player | If the file has the images of the receiver it came from | None | ImSDR, off |
| Airspy R2 and Mini, RTL-SDR with the R820T tuner | No: one ADC samples a real IF, and I and Q are made digitally. To be confirmed when they are added | None needed | No setting |

The built-in correction of the Airspy HF+ has no switch of its own (`libairspyhf` 1.8.1):

- `airspyhf_set_lib_dsp(device, 0)` turns off the IQ correction, the IF shift and the fine tuning together. The hardware tunes only in steps of 1 kHz, so with our algorithm, or with none, the source has to do the rest of the tuning itself.
- The IF shift moves the LO 5 kHz away from the wanted frequency, so that the DC spike isn't on it. It is worked out when a frequency is set, so the source has to tune again after switching.
- The two algorithms must never run together. The library shifts the frequency after its correction, so the centre of the stream is no longer the point around which the images are mirrored.

### The setting

Plate I (`PopSdr.dc.html`) is the cog's popover for both kinds of source: DEVICE with Serial, Clock and PPM for the HackRF, and FILE with Samples, Rate and Centre for the player. The code is in `HackRfPanel::DrawSettings()` and `PlayerPanel::DrawSettings()`. Proposal, as the plate doesn't have it yet:

- A row "IQ correction" below PPM or Centre, with a key for each choice, like the Clock row.
- It belongs to the source's settings, so every device keeps its own, and the HackRF's Reset turns it back on.
- In the player it isn't one of the corrections of the metadata, so opening another file doesn't change it.
- It stays usable while the SDR is locked, like the DC block.

### Recordings

| Recording | Has the images |
|---|---|
| Full span, decimation off | Yes: it has the hardware's bytes as received. The exception is the Airspy HF+ with its built-in correction, whose library delivers corrected samples |
| Full span, decimation on | Not if the correction was on: it is the DSP stream |
| Slice | Not if the correction was on. If it was off, the player can't correct it either, because the images are mirrored around the SDR's centre and not around the slice's |

So the player has to know of a file whether it was corrected, and whether it is a slice. Our files have only standard SigMF fields, with the processing as readable text in `core:description`. Proposal: the recorder writes "IQ-corrected" and "slice" there, and the player looks for these words. It corrects all other files, also those of other programs.

This changes the rule in [interfaces.md](interfaces.md) that a file shows what was recorded, which is why the player has no DC block.

### The algorithm

The received samples are y = α·x + β·x\*, where x is the true signal. The correction subtracts the image:

```
z = y − c·y*                        c is one complex number
Z(f) = Y(f) − c(f)·conj(Y(−f))      the same with a c for each frequency
```

Two different signals at +f and −f are uncorrelated. What correlation there is comes from the imbalance, so c follows from averages over many FFTs:

```
P(f) = average of |Y(f)|²
C(f) = average of Y(f)·Y(−f)  ≈  c(−f)·P(f) + c(f)·P(−f)
```

- **One c for the whole band:** c = Σ r·C(f) / Σ r·(P(f) + P(−f)), where r is the stronger power of the pair divided by the weaker one. A strong signal with nothing at its mirror frequency tells the most.
- **A line over frequency:** c(f) = c0 + c1·f, by weighted least squares over all pairs. This covers a delay between I and Q. It is applied with a short filter on the conjugated samples instead of one multiplication.
- **A cautious line:** the same fit with three changes. Each pair has the weight 1/(P(f)·P(−f)), which is its certainty. Pairs less than 10 dB above the noise floor are left out. c0 and c1 are expected to be near zero, ±0.05, until the signals say otherwise.

In all of them the bins around the centre are left out, ±9 kHz in the simulation. A signal at the centre is its own mirror image, so an AM carrier there looks like imbalance. A DC offset falls into the same bins, so the DC block can be off: in the simulation, an offset 8 dB below the signals made no difference.

### Simulation

One second at 2.4 MS/s, rounded to 8 bits like the HackRF's samples, with 0.3 dB of gain error and 1.5° of phase error. 2048 bins with a Hann window, no overlap. Five runs with different random signals. "Filter mismatch" adds a delay of 20 ns to Q. These errors are guesses, not measurements of a HackRF.

The values say how far the image is below its signal, in dB, so higher is better. Each is the median of the five runs at the worst of five frequencies: −700, −300, 200, 500 and 1100 kHz.

| Band | Uncorrected | Statistics | Bins, one c | Bins, line | Bins, cautious line |
|---|---|---|---|---|---|
| Four FM stations | 33 | 91 | 95 | 82 | 83 |
| One strong FM station | 33 | 96 | 95 | 64 | 67 |
| Two FM stations at mirrored frequencies | 33 | 60 | 61 | **24** | 35 |
| Noise only | 33 | 69 | 68 | 36 | 33 |
| AM carrier exactly at the centre | 33 | 54 | 85 | 52 | 57 |
| AM carrier 200 Hz from the centre | 33 | 79 | 83 | 60 | 51 |
| FM station at the centre | 33 | 69 | 84 | 61 | 56 |
| Four FM stations, filter mismatch | 24 | **23** | **23** | 77 | 77 |
| One strong FM station, filter mismatch | 24 | **22** | **22** | 63 | 60 |
| AM carrier at the centre, filter mismatch | 24 | **22** | **22** | 55 | 53 |
| Two mirrored FM stations, filter mismatch | 24 | not run | 25 | **23** | 32 |

Bold: worse than no correction. "Statistics" is the other blind method, c = E[y²] / (2·E[|y|²]), as in SDRangel, here with the centre ±10 kHz left out of the estimate. With the centre left in, an AM carrier there brought the image up to 12 dB below its signal.

What follows from it:

- **One c isn't enough if the filters differ.** It fits the strongest station, which got 56 dB in the four-station band, and leaves the others slightly worse than before. Only a fit over frequency corrects the whole band, and that needs mirrored bins.
- **The line needs signals on uneven pairs.** When mirrored signals are about equally strong, nothing tells c0 and c1 apart. The cautious line avoids most of the damage, but not all: in one of the five runs the two mirrored stations ended at 27 dB, against 33 dB uncorrected.
- **The weights matter.** The ADC's rounding noise comes after the imbalance and has no image. An early version, with the cautious line's weights but without leaving out the noise, trusted those bins and got 39 dB with one c for the two mirrored stations, instead of 61.
- **The mismatch was the ideal case for a line,** a pure delay. Real filters also differ in shape, most of all near the band's edges.

### In the code

- The place is the front-end (`FrontEndProcessor`), after the DC block and the decimation, where the canvas's note on the sample pipeline has it as a later step. The decimated band is still symmetric around the centre, so a signal and its image are kept or dropped together, and the correction runs at the lower rate.
- The estimator and the correction are separate classes in `dsp/`. The estimator can use `dsp::Fft`. It needs only some of the blocks, so it can skip most of them at high rates. It allocates nothing while it runs.
- The estimate starts again after a change of the LO, the gains, the sample rate, the baseband filter or the converter's mirroring. Until there is a new one, the last is a better start than none.
- A new c is faded in over a block, so that it doesn't click. The estimate is held while the signals are weak.
- `BlockInfo` gets a flag like `dcBlocked`, from which the recorder knows what to write into the file's description.
- The reference in `tests/reference/` is a numpy version, as for the other DSP routines. The benchmark gets both classes.

### Next steps

1. **Measure a HackRF.** Receive a strong FM station at several offsets on both sides of the centre, and measure the image at each. Repeat it with other gains, baseband filters, RF frequencies and at 20 MS/s. This tells how strong the images are, whether c changes across the band, and whether a line describes it.
2. **Choose the fit** by the result: one c, the cautious line, or a curve. Since the correction is on by default and hidden, it must never leave an image stronger than it was. Try longer averages, and falling back to one c or to the last estimate when the pairs say too little about c1.
3. **Implement it** for the HackRF and the player, with tests for all bands in the table above.
4. **Add the choice** of the algorithm together with the Airspy HF+ source.

### Open questions

- The row in plate I, as proposed under [The setting](#the-setting). The user adds it to the canvas after v1, because v1 is still being checked against the plates. Until then, leave the plate as it is.
- The words in a file's description, as proposed under [Recordings](#recordings). They can be added to the baseband recorder before the correction exists, so that the player can tell early files apart, too.

### How others do it

| | Approach |
|---|---|
| [Airspy HF+ library](https://github.com/airspy/airspyhf/blob/master/libairspyhf/src/iqbalancer.c) | Mirrored bins, one c. Prefers strong bins with weak mirrors, leaves out the centre and the edges, adjusts c in small steps, averages the last four and fades them in |
| SDR# | Mirrored bins, according to [osmocom's libosmo-dsp](https://gitea.osmocom.org/osmith/libosmo-dsp/src/tag/0.3.0/src/iqbal.c), which was inspired by it |
| Gqrx | [gr-iqbal](https://lists.gnu.org/archive/html/discuss-gnuradio/2013-03/msg00245.html) through [gr-osmosdr](https://github.com/osmocom/gr-osmosdr/blob/master/lib/source_impl.cc): mirrored bins, one c |
| [SDRangel](https://github.com/f4exb/sdrangel/blob/master/sdrbase/dsp/dspdevicesourceengine.cpp) | Statistics, with running averages; off by default |
| [SDR++](https://github.com/AlexandreRouma/SDRPlusPlus/blob/master/core/src/gui/menus/source.cpp) | None. Its "IQ Correction" turns on only the DC block |
| [USRP (UHD)](https://uhd.readthedocs.io/en/latest/page_calibration.html) | Calibration over the LO frequencies with its own transmitter. Not possible with the HackRF, which can't transmit while it receives |

SDRangel is under the GPL, so none of its code may be copied into ImSDR, which is under the MIT license. The Airspy HF+ library has a BSD license that requires its copyright notice to be kept. Check the license of any other project before using its code.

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

This was tried with the real code and taken out again, because v1 was being worked on. Without 150.0 Hz, every tone opened with a transmitter 0.4% off in either direction, and 151.4 Hz also opened for a station that sends 150.0 Hz. It takes:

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

The NFM radio's window, and J2 without its row. The user changes them after v1. Until then, the plates are right.

## Panning the spectrum

Not started. After zooming in with the wheel, nothing moves the visible part. A drag with the right button does, but it retunes the SDR, and it does nothing for a file or while the SDR is locked. The only other way is to zoom out and in again at another place.

### Decisions

- **A drag with the middle button pans**, anywhere in the spectrum, the axis and the waterfall. The frequency under the mouse stays under it. The SDR isn't retuned, so it also works for a file and while the SDR is locked.
- **A scroll bar lies below the labels of the frequency axis**, above the splitter. It stands for the whole span, its thumb for the visible part, and dragging the thumb pans.
- **The scroll bar is always there.** When everything is visible, the thumb fills it. So the layout never jumps, and it shows at a glance whether the picture is zoomed in.

### Behaviour

Proposals, where nothing was said:

- Both ways stop at the ends of the span. If the mouse goes on and comes back, the picture only moves again once the frequency that was grabbed is under it.
- A click beside the thumb brings the middle of the thumb there, as in the sidebar's scroll bar.
- The thumb is at least 20 px long, also as in the sidebar. 50 kHz of 20 MHz would otherwise be about 3 px.
- The wheel zooms over the scroll bar, too, as everywhere else in the view. It is ignored while the middle button is down, because pressing the wheel easily turns it a little.
- While one button drags, the others don't begin another drag.
- Retuning the SDR keeps the visible part at the same place in the span, as it does today.
- The picture doesn't follow a radio that is tuned out of the visible part with its dial. That was considered and left out for now.

### In the code

- `ui::FrequencyZoom` has all that is needed except a method that moves the visible part, with the limits that `Magnify()` has. The middle button and the scroll bar both call it.
- `SpectrumView` handles the middle button beside `HandleDrag()`, and takes the scroll bar's height, about 12 px, from the spectrum and the waterfall.
- The scroll bar belongs in imgui-bevel. `SidePanel::RenderScrollbar()` already draws and handles a vertical one for itself. It becomes a control of its own that lies either way, and the side panel uses it, so that there is only one.
- The waterfall needs nothing: it draws its history for any range.
- Tests: `FrequencyZoom` stops at both ends and keeps its width. In the view, the grabbed frequency stays under the mouse, the thumb fills the bar without a zoom, and panning never retunes the SDR.

### Plates

Plate L, the shared spectrum, gets the scroll bar, and plate M's list of mouse actions the middle button. The user changes them after v1. Until then, leave them as they are.
