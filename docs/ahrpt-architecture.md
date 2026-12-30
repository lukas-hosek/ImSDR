# MetOp AHRPT decoder: architecture

How ImSDR is to receive the AHRPT signal of the Metop satellites and write its frames to a CADU file. The design is decided. What is built of it so far is in [ahrpt-plan.md](ahrpt-plan.md).

- The signal itself is described in [metop-ahrpt-stream.md](metop-ahrpt-stream.md), and the UI on the canvas page "MetOp AHRPT · planned".
- The name is "MetOp AHRPT", as the AHRPT of the Chinese Fengyun satellites is another signal.
- The algorithm is our own. It was developed as numpy prototypes, in [tests/prototypes/ahrpt](../tests/prototypes/ahrpt/README.md), on the recorded pass and on synthetic signals with known frames.

**In short:**
- **There is no lock that can be lost.** The signal is cut into windows of 32 frames, 75 ms, that overlap. Each is decoded from nothing, so whatever happened before, a fade or lost samples, can't spoil it.
- **The markers come first.** The sync marker of each frame gives the same 17 symbols every time, even before any decoding. Finding them tells where each frame is, its phase, and whether samples are missing before the next one.
- **Lost samples cost only the frames that they hit,** and up to about 1300 of them at 6 MS/s, 0.2 ms, usually not even that one.
- **On the recorded pass** it decodes 342,525 frames. From 32 s to 800 s, all 328,150 arrive, without a single gap.
- **The lead over a good receiver with loops** is small in an ordinary pass, about 0.1 % of the frames. It is 7 to 8 % along the limit of the code, and with a loss every 8 frames, 99 % of the frames arrive instead of 82 %.
- **No wrong frames:** each frame is encoded again and compared with what was received, and one with missing bytes also with the frames that it could be mistaken for. Tested with 180,000 simulated losses, more than half of them close to a marker, where this is hardest: no frame was wrong.

## Contents

1. [What it has to cope with](#what-it-has-to-cope-with)
2. [The approach](#the-approach)
3. [The chain](#the-chain)
4. [Results](#results)
5. [What was tried and left out](#what-was-tried-and-left-out)
6. [Threads and data flow](#threads-and-data-flow)
7. [Classes and interfaces](#classes-and-interfaces)
8. [Recording and counting](#recording-and-counting)
9. [The window's readings](#the-windows-readings)
10. [Tests](#tests)
11. [Decisions](#decisions)

## What it has to cope with

| | How much |
|---|---|
| Weak signal | The code gives up within half a dB: at 4.5 dB nearly every frame arrives, at 3.9 dB nearly none. In a pass, the signal crosses this limit slowly at both ends, and shortly in every fade |
| Lost samples, whole transfers | HackRF: up to 131,072 samples at once, 22 ms at 6 MS/s. The source knows only that something was lost, not how much |
| Lost samples, few | An RTL-SDR's loss of less than 1 ms is never reported, a longer one 0.75 s too late |
| Carrier | Up to ±80 kHz off from Doppler and the satellite, changing by up to 341 Hz/s. The error of the SDR's crystal comes on top: 170 kHz with ±100 ppm |
| Clock | Up to ±100 ppm off as well, which is half a symbol in each frame. It doesn't follow from the carrier's error: the satellite's two clocks differ, and the user may have corrected only the frequency with PPM |
| Narrow span | An RTL-SDR at 2.4 MS/s cuts off nearly half of the signal's width |

So the decoder never relies on what a source says about lost samples. It has to find them itself, by the bit. Only the count of lost frames uses it, for losses of more than three frames.

## The approach

The textbook receiver follows the signal with feedback loops, one for the timing and one for the carrier. A Viterbi decoder and a search for the marker come after them. Each stage has to find its lock, one after the other, and a lost sample throws off all of them.

**The proposal turns the order around: the markers first, and then everything between two of them.** This is possible because of one property of the signal. The marker `1ACFFC1D` is coded along with the data, but only its first 6 bits depend on the data before it. The other 26 always give the same 34 or 35 bits on the channel, for each of the three places in the puncturing pattern where a frame can begin. Three correlators, one for each place, therefore find the markers directly in the signal:

- At the weakest usable signal, a marker's correlation is about 4.2, against 1.2 on average elsewhere. A single one can be mistaken, but not a row of them, one frame apart.
- The position tells the timing, the angle the phase without the usual fourfold ambiguity, and the correlator that found it the place in the puncturing.
- **Two neighbours tell what lies between them.** If they are not a whole frame apart, samples are missing, and the distance and the puncturing say exactly how many bits, up to three frames.

**Each window is decoded on its own.** Nothing is carried over, not even the carrier or the clock. This costs nothing in sensitivity: windows of 24, 40, 64 or 128 frames decode as many frames as processing everything at once. And it has three advantages:

- Every decision can look at what comes after it as well as before, which a loop can't.
- There is nothing to reset after a retune, a jump in a file, or a pause.
- Windows can be decoded on several threads, in any order.

The price is a delay of about 0.2 s, which doesn't matter for a file.

## The chain

```
DSP stream -> DownConverter -> 2 samples per symbol -> windows of 32 frames, 24 of them new
                                                             |
  carrier (4th power, FFT) -> matched filter -> 3 marker correlators -> best path -> stretches without a loss
                                                             |
  equalizer (learned from the window) -> phase -> per frame: Viterbi -> Reed-Solomon -> encode again and compare
```

**1. Rate.** `dsp::DownConverter` moves the tuned frequency to 0 Hz and brings any sample rate to 14/3 MS/s, exactly two samples for each symbol. It keeps ±1.95 MHz, or what the span has. From here on, places are counted in half symbols, and a frame is 10922⅔ of them.

**2. Window.** 32 frames are 349,525 samples, 75 ms. The outer 4 frames at each end belong to the neighbouring windows. They only help with those in between.

**3. Carrier.** The fourth power of a QPSK signal has a line at four times the carrier's frequency. It is searched within ±250 kHz of the tuned frequency, in the sum of short spectra of 32,768 samples. They also find a signal that fills only a tenth of the window, as after a dropout, which one long FFT misses in a fifth of the cases. A spur makes such a line too, so the three best candidates are tried until one of them has markers.

A window has a signal if some stretch of step 7 is better than what noise has. The best places in noise have a score of about 3, so its markers together have to exceed that by 28. In half an hour of noise, the most was 23, while three or four markers in a row of a strong signal are enough, and about ten at 0 dB. No marker counts for more than half of the 28, whatever its score: an impulse in the noise, as from a switch, can look like a very clear one. A spur inside the signal costs nothing up to half of the signal's power, which is about 30 dB above it in a spectrum with lines of 1 kHz. One as strong as the whole signal hides it.

**4. Matched filter.** A root raised cosine with a roll-off of 0.6, 33 coefficients. The power is evened out over a quarter of a frame, so that a fade doesn't change the scale.

**5. Markers.** The three correlators run at every half symbol. Their results become log likelihoods: how much more likely is a marker at this place than other data?

**6. Best path.** A dynamic programme finds the most likely row of places, from frame to frame. For each frame the place can stay, move by one half symbol, as the clock drifts, or jump anywhere, if samples were lost. A jump costs 14 nats, which is about the chance of a loss times the 32,768 places where the next marker can be. So a single noise peak never makes one, but a few clear markers do. It works on all places at once, so it needs no lock and no search.

**7. Stretches.** The places are measured more finely, to about 0.2 half symbols. They have to lie on a line, whose slope is the error of the clock, and their places in the puncturing have to follow each other. Where the line breaks, samples are missing. The window becomes stretches without a loss, and each has one line for the timing. Markers that are clearly off are ignored. A stretch ends where 14 nats speak against a signal, as the row of the best places goes on through noise and silence.

**8. Equalizer.** A filter of 25 complex coefficients at half symbols. It is learned by least squares from the window itself, as the one that brings the symbols closest to their own decisions, in 5 rounds. It makes up for the edges that a narrow span cuts off, and for the analog filters. With a full span it changes nothing.

**9. Phase.** What the carrier's frequency leaves over is followed with the fourth power, averaged over 9 blocks of 64 symbols, both before and after. That is short enough for oscillators with a linewidth of 30 Hz, and long enough to lose less than 0.05 dB. The markers then tell which of the four phases it is. At a break, only the blocks on the right side of it count.

**10. Frames.** Each is decoded separately, from its marker to the next one. As the marker's bits are known, so is the state of the encoder at both ends.

- A Viterbi decoder with soft decisions gives the bits, and Reed-Solomon corrects the four codewords.
- **If only some codewords can be corrected, their bits are now certain,** and the Viterbi decoder runs again with them, up to 6 times. As the codewords are interleaved byte by byte, certain bytes lie between the doubtful ones. This is worth about 0.12 dB.
- **If a frame still fails,** it is decoded once more as if a sample were missing in it, with the timing of each side taken from its own marker alone. A single lost sample shifts the timing by only 0.4 symbols, which can go unnoticed in a weak signal.

**11. Frames with a break.** The number of missing bits is known, but not their place. Both sides are decoded with their own timing and phase, each beyond the break. The change is where the left side stops to fit and the right one begins to. In frames that are tried, bits that contradict what was received count, while those that lie in a gap or in another frame don't. If that fails, every 32nd byte is tried as the place, and Reed-Solomon decides: it corrects 64 wrong bytes in a row, so one of them is close enough. The missing bytes count as erasures, at most 24 in each codeword, which is 9 % of a frame. If there are two breaks close to each other, the best marker in between is tried as well, but only if no more frames seem to be lost with it than without it. A false one nearly always fails that.

**12. The check.** A frame counts only if it passes all of this:

- **Encoded again,** it fits the received signal at most 3 % worse than the best path of the Viterbi decoder. True frames are within 1.5 % even at 3 dB, and those that come from noise or from a wrong place at least 4.7 % off.
- **It is better than the same frame, rotated.** If whole bytes are missing, and as many bits as whole periods of the puncturing have, which is any multiple of 24, a frame can be taken for a wrong one: with the gap at its other end, and all bytes between the two ends out of place by as many. Codewords stay valid when they are rotated, and so does the sequence of the randomizer. Such a frame contradicts what was received only between the gap and the marker, which can be a few bits, and Reed-Solomon corrects them. So each frame with such a gap is compared with its rotated forms, also upside down. Only the bits count in which they differ, and the better one is taken. If there are fewer than 4 bits between them, it is none: that happens when the gap is within about 10 bits of a marker.
- **Both markers are clearly there,** the one at its beginning and the one after it: their known bits agree with what was received by 75 % or more. True ones reach 97 % at 4 dB, while noise that looks like a marker gets to about 70 %. This keeps out frames that are shifted or turned by 180°, which are valid codewords too. A marker that fell into a gap doesn't count, but then the other has to be complete.
- **Its version field is right.** It has the same two bits in every frame of this format. Nothing else in the frame is looked at.
- **At most 24 erasures** in each codeword. With more, Reed-Solomon turns nearly anything into a codeword.
- **Its bits don't repeat every 96 bits.** Such patterns are valid codewords. They come from a strong carrier, or from nothing at all.

All of this was added because such wrong frames turned up, see [Reed-Solomon](metop-ahrpt-stream.md#reed-solomon). The rotated ones were found only by the review: with random losses, one of about 6000 gave one. The shifted and the turned frames appeared only on the recorded pass, with 8500 losses in it: they came from a false marker beside a break.

## Results

The tables compare four receivers. Each value is the share of about 1000 synthetic frames.

- **Ideal** knows the place and the phase of every symbol and which samples are missing, so only the noise limits it. It decodes with the second rounds of step 10.
- **Textbook** is a receiver with feedback loops, as described under [The approach](#the-approach), and nothing more.
- **Loops** is the same one, but each frame that it finds gets the second rounds and the checks of the proposal. So the difference to the proposal is only what the markers are worth.
- **Proposal** is the chain above.

### Weak signals

| Es/N0 | Ideal | Textbook | Loops | Proposal |
|---|---|---|---|---|
| 3.8 dB | 4 % | 0 % | 2 % | 2 % |
| 4.0 dB | 32 % | 8 % | 21 % | 26 % |
| 4.2 dB | 79 % | 46 % | 66 % | 76 % |
| 4.4 dB | 98 % | 84 % | 91 % | 98 % |
| 4.6 dB | 100 % | 96 % | 96 % | 100 % |
| 5.0 dB | 100 % | 99 % | 99 % | 100 % |

The proposal is about 0.02 dB from the ideal, and 0.13 to 0.18 dB better than the textbook. Most of that comes from the second rounds. The markers alone are worth only about 0.05 dB.

### Lost samples

A loss every 8 frames on average, 53 in a second, far more than ever happens. At 6 MS/s, a frame has 14,043 samples.

| Lost at a time | Ideal, 10 dB | Loops, 10 dB | Proposal, 10 dB | Ideal, 4.5 dB | Loops, 4.5 dB | Proposal, 4.5 dB |
|---|---|---|---|---|---|---|
| 1 | 100 % | 99 % | 99.7 % | 99.7 % | 80 % | 93 % |
| 5 | 100 % | 85 % | 99.2 % | 99.6 % | 81 % | 96 % |
| 100 | 100 % | 82 % | 98.8 % | 99.6 % | 78 % | 97 % |
| 1000 | 98.9 % | 82 % | 98.4 % | 95 % | 78 % | 91 % |
| 1500 | 87 % | 81 % | 86 % | – | – | – |
| 5000 | 84 % | 80 % | 83 % | 84 % | 75 % | 82 % |
| 30,000 | 63 % | 59 % | 62 % | – | – | – |

- **This is where the markers matter:** a loss of 100 samples costs the loops 1.4 frames on average, and the proposal 0.1.
- **It recovers at once:** the frame after a loss is decoded, and mostly also the one that was hit. Beyond about 1300 samples, that one is gone for the ideal receiver too.
- **What is still missing** at 10 dB are mostly frames with two losses in them. With realistic losses, a few in a second at most, that hardly ever happens.

### Fades, and losses on top

The signal fades down to 1 dB about ten times in 1000 frames.

| | Ideal | Loops | Proposal |
|---|---|---|---|
| 6 dB between the fades | 74.1 % | 73.5 % | 74.1 % |
| The same, 100 samples lost every 8 frames | 74.1 % | 63.2 % | 73.2 % |
| 8 dB between the fades | 83.6 % | 82.6 % | 83.4 % |
| The same, 100 samples lost every 8 frames | 83.6 % | 70.6 % | 82.7 % |

### The recorded pass

The whole recording of Metop-C, 852 s at 6 MS/s, from no signal to 16 dB and back. The counters in the frames tell how many were sent between the first and the last one that was decoded.

| | Sent | Textbook | Loops | Proposal |
|---|---|---|---|---|
| As it is | 349,695 | 341,676 | 342,074 | **342,525** (98 %) |
| 8500 losses, one every 0.1 s | 349,691 | 320,576 | 320,703 | **325,344** (93 %) |
| 28,000 losses, one every 0.03 s | 349,685 | 275,232 | 274,776 | **287,260** (82 %) |
| 2.4 dB more noise | 259,401 | 182,826 | 194,625 | **207,710** (80 %) |
| 2.4 dB more noise and 8500 losses | 259,369 | 169,946 | 180,805 | **195,988** (76 %) |

- **As it is,** the proposal misses nothing from 32 s to 800 s: 328,150 frames in a row. All of what is missing is near the horizon, where the signal is around or below the limit.
- **The losses** were cut out of the recording: 1, 20, 1000, 8192 or 131,072 samples at a time. The last two sizes take whole frames with them, which no receiver can bring back.
- **With more noise,** most of the pass runs along the limit of the code. There, a few hundredths of a dB decide about many frames, and the lead is 7 to 8 %.
- **In an ordinary pass** the lead is small: 451 frames, about 0.1 %, nearly all of them at the ends.
- The recording was decoded in pieces of 5 s. The loops have to find the signal again in each, but the pieces overlap by 0.1 s, which makes up for most of it.
- **No wrong frames:** all five runs together gave the proposal 1.36 million frames. Wherever two runs have a frame with the same channel and counter, its content is the same too, and all frames have Metop-C's number and a channel that it uses.

### Compared with SatDump

SatDump was run as a finished program, built from its `master` of 2026-10-22 (9fee079), with the default settings of its pipeline `metop_ahrpt`. Its code wasn't looked at. Both decoders got the same files. A frame of SatDump counts if all its codewords are right, also if errors are left in the check symbols. It also writes the frames that it can't correct, which don't count here.

| Recorded pass | Sent | SatDump | Proposal |
|---|---|---|---|
| As it is, the whole pass | 349,695 | 341,075 (97.5 %) | **342,525** (97.9 %) |
| 8557 losses of 1 to 131,072 samples | 78,826 | 62,239 (79 %) | **74,717** (95 %) |
| 2.4 dB more noise | 77,752 | 37,001 (48 %) | **50,411** (65 %) |
| Both | 78,826 | 30,572 (39 %) | **47,525** (60 %) |

The last three are 5 s out of every 20 s, between 40 s and 800 s.

| Synthetic, 2136 frames each | SatDump | Textbook | Proposal |
|---|---|---|---|
| 4.0 dB | 0.4 % | 9 % | 27 % |
| 4.4 dB | 41 % | 85 % | 97 % |
| 4.8 dB | 96 % | 98 % | 100 % |
| 5.2 dB | 99 % | 99 % | 100 % |

- **With a strong signal and no losses** there is no difference: in the 328,150 frames from 32 s to 800 s, SatDump misses 8.
- **With a weak one,** the proposal gets by with about 0.3 dB less.
- **Checked:** a second run on 90 s gave SatDump about as many frames, and its DC filter changes nothing.

### Narrow spans

The share of the frames that arrive, by the Es/N0 that the signal has with its full width:

| Span | 4.25 dB | 4.5 dB | 4.75 dB | 5.0 dB | 5.5 dB | 6.0 dB |
|---|---|---|---|---|---|---|
| Full | 84 % | 100 % | 100 % | 100 % | 100 % | 100 % |
| 3.2 MHz, cut off sharply | 80 % | 99 % | 100 % | 100 % | 100 % | 100 % |
| RTL-SDR, 2.88 MS/s | 47 % | 94 % | 100 % | 100 % | 100 % | 100 % |
| The same without the equalizer | 1 % | 27 % | 83 % | 99 % | 100 % | 100 % |
| RTL-SDR, 2.4 MS/s | 0 % | 6 % | 57 % | 93 % | 100 % | 100 % |
| The same without the equalizer | 0 % | 0 % | 0 % | 1 % | 52 % | 99 % |

So 2.88 MS/s costs 0.2 dB and 2.4 MS/s 0.6 dB. The equalizer is worth 0.35 and 0.8 dB there.

What a cut costs grows quickly once the span ends less than about 1.1 MHz from the middle of the signal, on either side. The frames that arrive, and the SNR that the decoder reads, by the Es/N0 with the full width:

| Span | 5.5 dB | 7 dB | 10 dB | 16.5 dB |
|---|---|---|---|---|
| RTL-SDR, 2.88 MS/s, centred | 100 %, 5.3 | 100 %, 6.8 | 100 %, 9.7 | 100 %, 16.0 |
| The same, 400 kHz beside the signal | 100 %, 4.9 | 100 %, 6.3 | 100 %, 9.3 | 100 %, 15.5 |
| The same, 800 kHz | 0 % | 87 %, 4.4 | 100 %, 6.8 | 100 %, 11.4 |
| RTL-SDR, 2.4 MS/s, centred | 100 %, 4.8 | 100 %, 6.3 | 100 %, 9.1 | 100 %, 14.6 |
| The same, 100 kHz beside the signal | 100 %, 4.7 | 100 %, 6.1 | 100 %, 8.8 | 100 %, 14.0 |
| The same, 200 kHz | 67 %, 4.2 | 100 %, 5.5 | 100 %, 8.0 | 100 %, 11.9 |
| The same, 300 kHz | 0 % | 100 %, 4.8 | 100 %, 6.9 | 100 %, 9.9 |
| The same, 400 kHz | 0 % | 26 %, 4.2 | 100 %, 6.0 | 100 %, 8.3 |
| The same, 600 kHz | 0 % | 0 % | 0 % | 0 % |
| 2.33 MHz, cut off sharply, centred | 100 %, 4.8 | 100 %, 6.3 | 100 %, 9.3 | 100 %, 15.4 |
| 2.2 MHz | 22 %, 4.1 | 100 %, 5.2 | 100 %, 7.4 | 100 %, 10.5 |
| 2.0 MHz | 0 % | 0 % | 100 %, 5.3 | 100 %, 7.1 |
| 1.8 MHz | 0 % | 0 % | 0 % | 78 %, 4.9 |

- These are from only 130 frames each, by `off_center.py`, so a share is rough. No frame was wrong.
- So there is no span below which nothing works: a strong signal still arrives through less than its symbol rate of 2.33 MHz.
- So the app keeps the inner ±1.1 MHz of the band inside the span, see [the module](#in-modulesdemodsmetop_ahrpt).

### Other trouble

| | Result |
|---|---|
| Clock and carrier wrong by up to ±100 ppm | No loss, also with lost samples on top |
| A steady carrier inside the signal, with 12 dB | No loss if it is 3 dB weaker than all the rest. If it is as strong, nothing is decoded, but nothing wrong either |
| A signal in only a tenth of a window | Found in every case at 4 dB |
| Only noise, 60 s of it; a carrier alone; silence | No frame |
| Phase noise of the SDR | Up to a linewidth of 30 Hz without a noticeable loss. The recording from the HackRF has far less |

## What was tried and left out

| Idea | Result | |
|---|---|---|
| Loops for timing and carrier, as in textbooks | See above: with the second rounds hardly less sensitive, about 0.05 dB, but each loss of samples costs 1.4 frames instead of 0.1 | Replaced by the markers. They would be the simpler alternative, but the markers were chosen for what they do when samples are lost |
| The first prototype: blocks of 0.1 s, Viterbi over the whole block | As sensitive as the loops, but a lost sample costs the rest of the block | Replaced |
| Keeping the carrier, the clock and the equalizer from window to window | No difference that could be measured, once the equalizer has 5 rounds instead of 3 | Left out: the windows stay independent |
| Predicting the clock's error from the carrier's | No difference, and wrong if the user has set PPM | Left out |
| One long FFT for the carrier | Misses signals that fill only a part of the window | Short ones |
| Measuring the timing with all symbols, by the line at the symbol rate | Ten times as precise with a full span, but the line is nearly gone at 2.4 MS/s | Left out: each frame's own markers do the same job |
| A trellis that finds the place of a break by allowing for lost samples | At most 0.5 % more frames than trying places | Left out |
| Erasing the bytes that the Viterbi decoder is least sure of | Hardly more frames, and hundreds of invented ones | Left out |
| Erasing the gap between two breaks in one frame | At most 0.3 % more | Left out |
| Decoding frames in a row, not one by one | No difference, as the marker already gives the state at both ends | One by one |

## Threads and data flow

What the parts cost for a window, which has 56 ms of new signal, on a Ryzen 9 9950X3D:

| | ms | Of a core |
|---|---|---|
| Front-end: 6 MS/s to 14/3 MS/s | 1.1 | 2 % |
| Carrier, matched filter, power | 1.8 | 3 % |
| Marker correlators | 2.0 | 3.6 % |
| Best path and stretches | 0.2 | 0.3 % |
| Reading the symbols, the equalizer with 5 rounds of learning, and the phase | 7 | 12 % |
| Frames | 1.5 | 3 % |
| **A good signal, without the front-end** | **12.7** | **23 %** |
| The same with 100 samples lost every 8 frames | 12.2 | 22 % |
| At 4 dB, where many frames are tried again and again; the same with losses | 18; 21 | 32 %; 37 % |
| No signal, with all three candidates for the carrier | 10 | 18 % |

On a much slower PC, such as the Core i7-5820K that ImSDR's other numbers are from, it may be 2 to 2.5 times as much: close to a whole core with a weak signal.

**Considered: everything on the module's own thread,** like a radio. Simple, no queues of its own. It works in bursts of about 15 ms for each window. The input queue has to be 1 s deep, which is 160 MB at 20 MS/s. On a slow PC, a weak signal could take more than the core has.

**Decided: the module's thread only prepares the windows, and two more threads decode them.**

```
DSP stream -> [queue 0.25 s] -> module's thread: DownConverter, fills windows
                                    |  window 0, 2, 4, ...  -> [queue] -> decode thread 1 --+
                                    |  window 1, 3, 5, ...  -> [queue] -> decode thread 2 --+
                                    +<-- the windows, in their order, with frames ----------+
                                    |
                                    +--> RecordingWriter -> disk thread
                                    +--> status -> main thread
```

- The module's thread does a few percent of a core at a steady pace, so it never falls behind.
- The reserve comes after the front-end, where a second of signal takes only 37 MB, whatever the span is.
- Windows are handed out in turns, and the results are collected in turns. So the frames stay in order without any sorting. Each queue is a `base::SpscQueue`, and the decode threads wait on a semaphore as the disk threads do. A flag in each window says when it is done, so the results need no queues. There is no lock.
- Each decode thread has 112 ms for a window and needs about 15 to 30 ms. If 10 windows are waiting or being decoded, the next one is thrown away. Its frames count as lost, and nothing else suffers.
- The memory: 11 windows of 2.8 MB, and about 12 MB for each decoder. All of it is allocated in `StreamStarted()`.
- The decode threads stay from the first run on until the module is closed. `rtkit` raises the priority of at most 25 threads in 20 seconds. With new ones for each run, pressing Play nine times in that time would use it up, and then the USB thread wouldn't get its priority either.
- The decode threads have raised priority, like the radios. With the normal one, windows were thrown away in four places while all of ImSDR's tests ran beside it, as the threads then waited 13 % of the time instead of 1.5 %. The radios don't suffer: two of them beside the decoder, on only two cores, lose nothing, and their queues stay nearly empty.

A pool with more threads isn't needed: two have at least a fourfold reserve on a fast PC, and a twofold one on the slow one.

## Classes and interfaces

### Where the code goes

| Folder | What it does | Uses |
|---|---|---|
| `dsp/` | Symbols: filters, carrier, markers, equalizer, phase | `base/` |
| `bitstream/`, new | Bits and bytes: Viterbi, Reed-Solomon, randomizer | `base/` |
| `gpu/` | Draws the constellation | `dsp/`, as today |
| `modules/demods/metop_ahrpt/` | Connects them, and has all that only this signal needs | `dsp/`, `bitstream/` |

- **`dsp/` and the new `bitstream/` know nothing of Metop.** Both depend only on `base/`, and not on each other: `dsp/` ends with symbols, `bitstream/` begins with soft bits.
- **Reuse is built in** by the same few rules for every block:
  - What differs from signal to signal is a parameter of the constructor: samples per symbol, roll-off, marker, frame length, polynomials.
  - Spans go in and out. No streams, threads, settings or files.
  - Only the constructor allocates.
  - A test runs it with the numbers of another signal too, mostly those of LRPT. So it's proven to be general, and not only meant to be.
- **What nothing uses yet isn't built:** the equalizer decides only for QPSK, and the Viterbi decoder has only K = 7.

### In `dsp/`

| Class | Parameters | |
|---|---|---|
| `DesignRootRaisedCosine()` in `FilterDesign` | Roll-off, samples per symbol, length | For `FirFilter` |
| `CarrierSearch` | Power (2 for BPSK, 4 for QPSK), range, FFT size | The strongest lines of the signal's power |
| `MarkerCorrelator` | One or several known rows of symbols | How much more likely is a marker at each place than other data? |
| `MarkerPath` | Frame length, which marker can follow which | The best path through the markers, and the stretches without a loss. Works for every signal with a marker at fixed distances |
| `PowerNormalizer` | Reach | Takes the fades out, with the average power around each sample |
| `Interpolator` | Length | The signal at the places of its symbols, between its samples |
| `SymbolEqualizer` | Length, rounds | Learns from the decisions and filters. Two samples for each symbol in, one out |
| `PhaseTracker` | Power, block size, reach | The phase from the blocks before and after |

### In `bitstream/`

A new library, `imsdr_bitstream` with `namespace bitstream`, for what comes after the symbols: error correction now, and later also checksums, differential decoding, framing and packets.

| Class | Parameters | |
|---|---|---|
| `ConvolutionalCode` | Two polynomials, puncturing pattern | Encodes, and puts the soft bits in their places, with zeros for those that weren't sent |
| `ViterbiDecoder` | The code | K = 7, soft decisions of 16 bits, known or unknown states at both ends, bits that are known already. Stretches of any length, so the path metrics must not grow with it |
| `ReedSolomon` | Field, first root and step, check symbols, basis | Corrects errors and erasures |
| `Randomizer` | Polynomial | The sequence that repeats, and applying it |
| `CcsdsFrameDecoder` | Frame length, interleaving, the code | From the soft bits between two markers to a checked frame: steps 10 and 12 of [the chain](#the-chain), except for the version field. The same scheme is used by LRPT and HRIT |
| `BrokenFrameDecoder` | The code, interleaving, most frames in a row | Step 11: one or several frames with bits missing at one place, which is found by decoding |

### In `modules/demods/metop_ahrpt/`

The same pattern as the radio, and all that is special about this signal:

| Class | |
|---|---|
| `MetopAhrptDecoder` | One window: connects the blocks of `dsp/` and `bitstream/`, with the numbers of AHRPT, and checks the version field |
| `MetopAhrptFrameRow` | Frames in the order of their places, each of them once: those that a decoder tried several times, and later those that two windows have |
| `MetopAhrptDecodeThreads` | Two threads with a `MetopAhrptDecoder` each, for one chain after the other |
| `MetopAhrptChain` | From the DSP stream to frames in order: front-end, windows, frames that two windows both have, counting |
| `MetopAhrptMeter` | The readings of the window: averages, the history and the latest symbols |
| `MetopAhrptProcessor` | `IBlockProcessor`: connects the chain to settings, recording and status |
| `MetopAhrptModule` | `IDemodulator`, `ITunable`, `IRecordable` |
| `MetopAhrptDisplay` | Draws a status: the SNR, the graph, the constellation, the errors and the count of frames. It doesn't know the module, so that tests can show it any state |
| `MetopAhrptPanel` | The window with its header and its popover, in a library of its own |

```cpp
// Decodes windows of Metop's AHRPT. They have nothing in common, so any number of decoders can share the work.
class MetopAhrptDecoder final
{
public:
	static constexpr double kSampleRate = 14e6 / 3; // two samples for each symbol
	static constexpr size_t kWindowSamples = 349'525; // 32 frames
	static constexpr double kMarginSamples = 4 * kFrameSamples; // at each end: they belong to the neighbouring windows
	static constexpr size_t kWindowStep = 262'144; // from one window to the next: 24 frames

	struct Result
	{
		// Good or not: the place in samples, the bytes, the corrected ones in each codeword, and the wrong bits. Up to
		// half a frame of the margins is there too, so that none is missing in both of two windows
		MetopAhrptFrameRow frames;
		bool hasSignal = false; // there are markers in a row
		float snr = 0; // Es/N0 in dB, from the markers
		double pace = 0; // samples from one frame to the next
		std::array<std::complex<int16_t>, 512> symbols; // for the constellation
	};

	MetopAhrptDecoder(); // the only place that allocates
	void Decode(std::span<const std::complex<float>> window, Result& result);
};

struct MetopAhrptSettings
{
	int version = 1;
	double snapHz = 100'000;
	std::string label; // empty: "MetOp AHRPT", with its number if there are several
	std::filesystem::path recordingFolder; // empty: the default
	std::string recordingName = "{date} {time} MetOp AHRPT {freq}";
};
```

- **Type:** `metop-ahrpt` in files, "MetOp AHRPT" in the menu.
- **Band:** ±1.87 MHz around its frequency, without edges to drag. The span rules of `engine::Receiver` apply as for a radio, but only the inner ±1.1 MHz have to stay inside the span:
  - At 2.4 MS/s, the decoder can be up to 100 kHz beside the SDR's centre. Tuned further, it takes the SDR along, just as far as it takes. Turning the SDR's dial further pushes the decoder along, as does a new rate or decimation.
  - Below 2.2 MHz, only the centre is kept inside, as with every band that is too wide.
  - The decoder runs with any span, unlike a radio, which is silent when its band isn't entirely inside.
- **The spectrum** marks each end of the span that cuts the band, with the kHz that are missing. The mark is amber when that end is less than 1.1 MHz from the centre of the band. If no frames arrive then, the header says "narrow span".
- **Tuning** is off while it records, as for the recorder's slice, and `NeedsSdrLock()` is true: from REC on, or from Play if REC was pressed before. A bookmark can't be applied to it then either.

### The constellation, on the GPU

The CPU never touches a single dot. It copies each new batch of symbols to the GPU as it is, and ImGui draws the finished picture as one image, like the waterfall.

```
decode thread: 512 symbols, 16-bit I and Q -> status -> panel -> gpu::Constellation -> image -> one ImGui call
                                                                   |
                                    AddDots.comp: one run per symbol, adds its dot to the pixels
                                    DrawDots.comp: one run per pixel, sum -> opacity
```

| | |
|---|---|
| `gpu::Constellation` | Keeps the last 4 batches in the GPU's memory, up to 4096 symbols each, and draws them: `AddBatch()`, `Clear()`, `Draw(view, image)`. The view has the size, the size of a dot, the scale, the opacity of each batch and the colour. The picture is transparent where no dots are, so that the cross behind it shows. It works for any modulation |
| `ui::ConstellationView` | Shows it with `ImGuiImage`. Only new symbols, another size or another theme draw the picture again: 18 times a second, not with each frame |
| `modules::IConstellationView` | What the panel sees of it. The panel gets one from `IPanelHost::CreateConstellationView()` |

- **Compute shaders, as for the waterfall.** They add up how much the dots hide in a buffer, with atomic additions, and need no descriptors and no new kind of pipeline. The alternative is a graphics pipeline that draws points, called from within ImGui's frame. It would be the first one in `gpu/`, would have to match ImGui's render pass, and couldn't be tested through `imsdr_gpu_tool`.
- **All batches are drawn again each time,** rather than fading the old picture. So a new size, scale or theme loses nothing, as with the waterfall's history. It's little work: 2048 dots of about 9 pixels each.
- **The panel stays free of Vulkan,** because it knows only the interface. `test_panels` goes on without a GPU, with a fake that remembers the batches.
- **ImGui still draws** the frame of the well and the two lines of the cross. The SNR graph is one line of at most 900 points and its area, as the spectrum's trace is.

### Changes to what is there

| | |
|---|---|
| `src/CMakeLists.txt`, `CLAUDE.md` | The library `bitstream`, beside `dsp`: it never includes ImGui, SDL or Vulkan either |
| `modules::IPanelHost` | Gets `CreateConstellationView()` |
| `io::FileFormat` | Gets `Cadu`, with a `CaduWriter`: the frames one after the other, no header, `.cadu`. It shares `FrameFileWriter` with `WavWriter` |
| `RecordingStart`, `RecordingFileSpec` | Get `frameBytes`. A file of frames counts them as samples, here of 1024 bytes and 427.25 times a second |
| `RecordingWriter`, `RecordingSwitch`, `RecordingFollower` | Used as they are |
| `modules::ModuleRegistry` | One more type. The + menu and the sidebar get it from there |
| `modules::Band` | Can say which part of it has to stay inside the span, here ±1.1 MHz: `Needed()`. Otherwise it is the whole band. The tuning rules in `engine::Receiver` stay as they are, but place that part, and so does `ObstacleTo()` for bookmarks. The view of the spectrum still follows the whole band |
| `dsp::BlockStream` | `IsRunning()`: the module holds the SDR lock only while something can be received |
| The spectrum and the waterfall | Mark where the span cuts such a band. A drag stops at the same limit |
| The icons, and the bookmarks | A satellite for the folded sidebar, and bookmarks of this type |

## Recording and counting

- **The file begins with the first good frame after REC,** so a pass that never comes leaves no empty file, and the time in its name is that of the first frame. Until then the header says "waiting", and the SDR is locked already.
- **The frames** come from the chain in order. The one that two windows both have is written once, told by its place.
- **REC released** ends the file with the last frame that is decoded by then, about 0.2 s behind the signal. **The source stopping** first decodes what is still in the windows.
- **Received** counts the good frames in the file. **Lost** counts the places between two good frames where one should be: the distance of their places, divided by the length of a frame, both as measured. So a dropout counts once the signal is back, and nothing is added after the satellite has set.
- **Lost samples** that the source reports go into the places. If it doesn't know how many, as with the HackRF, the markers tell, but only up to three frames, 7 ms: the place in the puncturing repeats after three. A longer loss then counts as up to three frames.
- **An RTL-SDR reports a loss 0.75 s too late,** when the markers have counted it already. So where nothing seems to be missing, a report counts only for what goes beyond the losses that the markers showed in the last 1.5 s and nobody reported, and in steps of three frames. Then longer losses are right too.

| Event | What happens |
|---|---|
| A few samples lost | Nothing is reset. The window finds the break |
| A long gap, or a retune | The window goes on across it, with stretches on both sides |
| The user tunes the decoder | The same. Windows with both frequencies decode the stronger part |
| The user jumps in a file | The same, but the distance across the jump isn't counted |
| New sample rate, `Restarting` | The last window is decoded as it is, then a new front-end. It can't happen in a recording, as the SDR is locked |

## The window's readings

All of them come from the decoder's results, 18 times a second, and work without a recording:

| | From |
|---|---|
| SNR | Es/N0 from the markers' known symbols: how far they are from where they should be. It is right to 0.2 dB from 0 to 16 dB, also where nothing can be decoded. The average of 0.5 s is shown |
| SNR over 15 minutes | One value for each second, kept by the module, so that it survives folding the window |
| Constellation | 512 symbols of each window, the last 4 batches getting darker with age, after the equalizer and the phase. Without markers, those of the best candidate for the carrier: a round cloud |
| BER | Bits of the channel that differ from the frame encoded again, over the last second. For a frame that failed, from the best path, which is a little too good |
| Reed-Sol. | Corrected symbols for each codeword, on average over the last second. A codeword that failed counts as 16 |
| "searching" | No markers in the newest windows |

## Tests

- **Reference:** the prototype `anchors.py` becomes `tests/reference/metop_ahrpt.py` and `codec.py` becomes `tests/reference/bitstream.py`. The test signals of `channel.py` go to `tests/signals/`.
- **Each part against numpy** through `imsdr_dsp_tool`: Viterbi, Reed-Solomon and the randomizer bit by bit; correlators, best path, equalizer and phase within a tolerance. Each also with the numbers of a second signal.
- **`test_bitstream`** for what needs no numpy: more errors than the code can correct, erasures, and a stretch of millions of bits.
- **The constellation** against numpy through `imsdr_gpu_tool`, on the real GPU and on `llvmpipe`, with Vulkan's validation: dots at the edge and outside, the ages, the colours.
- **The whole decoder:** the frames of synthetic signals. Weak ones, single lost samples, chunks, both together, fades, narrow spans, a wrong clock, a spur. Each has a least share of frames that must arrive, a little below that of the prototype, and **never a wrong one**. Noise alone, with impulses, a carrier alone and silence must give no frame. Gaps of whole bytes are tried in many places around the markers.
- **The recorded pass,** if the file is there, as it isn't in the repository: the same frames as the prototype.
- **The module:** lost blocks, a full queue, `Restarting`, REC before and during a signal, a full disk, and closing while windows are being decoded. No allocation on its threads after `StreamStarted()`, and all of it with the thread sanitizer.
- **`imsdr_benchmark`** gets every new routine and the whole decoder, with a good and with a weak signal.
- **By hand:** SatDump makes pictures from the file, and a real pass.

## Decisions

| | Decided | Why |
|---|---|---|
| **Threads** | The module's thread prepares the windows, and two more decode them | It has reserves on slow PCs, and needs less memory |
| **The mark for the least SNR** | 4.5 dB | At that level, 99 % of the frames arrive |
| **The file begins** | With the first good frame, not with REC | No empty files |
| **Losses of more than three frames that the SDR doesn't measure** (HackRF) | The count of lost frames is too low then | The counters in the frames would tell, but their contents aren't interpreted. Only the number suffers, not the file |
| **A window that no thread could take in time** | Shows in the status bar and its tooltip, through `Health()` | That is where the radio's lost blocks are |
| **The new library** for Viterbi, Reed-Solomon and the like | `bitstream/`, see [there](#in-bitstream) | It is to hold everything that handles bits and frames, not only error correction |
| **Dots of the constellation** | 2048, 512 from each of the last 4 windows, in the look of the plate | The number and the brightness are parameters of the GPU code, so more can be tried in the app |
