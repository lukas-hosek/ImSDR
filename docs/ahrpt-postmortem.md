# The MetOp AHRPT decoder: a postmortem

ImSDR receives the AHRPT signal of the Metop weather satellites and writes its frames to a CADU file, from which SatDump and other programs make pictures. This is what makes that hard, how the decoder works, how well it does, and what was tried on the way. The work was done on the branch `ahrpt` in December 2026. How the code works today is also in [architecture.md](architecture.md#metop-ahrpt), more briefly, and everything about the signal is in [metop-ahrpt-stream.md](metop-ahrpt-stream.md). The decoder was made three times as fast afterwards, see [that postmortem](ahrpt-optim-postmortem.md). It works the same way, but some numbers here, such as the length of a window, are those from before.

**In short:** each frame begins with a marker that is always the same. The decoder looks for these markers first, and then decodes what lies between two of them.

- **There is no lock that can be lost.** A usual receiver follows the signal with feedback loops, and a fade or a lost sample throws them off. Here, each piece of 75 ms is decoded from nothing.
- **On a recorded pass, it got 342,503 frames,** where SatDump got 341,075. Of pieces of the same pass with samples cut out, it got 95 % of the frames, and SatDump 79 %.
- **It has to refuse frames too.** Much that isn't a frame passes the error correction. Keeping that out took several tries, and the last such case was found only by the review.
- **A live pass is still to come.** All of this is from one recording and from synthetic signals.

## Contents

1. [The problem](#the-problem)
2. [The algorithm](#the-algorithm)
3. [How it performs](#how-it-performs)
4. [Other approaches](#other-approaches)
5. [What went wrong on the way](#what-went-wrong-on-the-way)
6. [Lessons](#lessons)

Some words that come up often:

| | |
|---|---|
| Symbol | One step of the signal. It has one of four phases (QPSK), which stand for two bits. There are 2.33 million in a second |
| Frame, CADU | 1024 bytes that are sent as one piece, 427 times a second. The first 4 are the marker |
| Es/N0, SNR | How strong a symbol is compared with the noise. ImSDR shows it as "SNR" |
| Codeword | 255 bytes, of which 32 are there only for the correction of errors. A frame has four, interleaved byte by byte |

## The problem

A Metop satellite passes in about 14 minutes. During that time it sends its pictures and measurements live at 1701.3 MHz, and repeats nothing. A frame that isn't received is a gap in the picture.

The signal protects itself well. Two codes are nested: an inner one, which a Viterbi decoder undoes, and Reed-Solomon around it, which corrects up to 16 wrong bytes in each codeword. With a strong signal and no lost samples, every receiver gets all frames. What is hard is the rest:

| | How much |
|---|---|
| **A weak signal** | The codes give up within half a dB: at 4.5 dB nearly every frame arrives, at 3.9 dB nearly none. In a pass, the signal crosses this limit slowly at both ends, and shortly in every fade |
| **Lost samples** | A HackRF loses up to 131,072 samples at once, 22 ms at 6 MS/s, and doesn't say how many. An RTL-SDR's loss of less than 1 ms is never reported, a longer one 0.75 s too late |
| **A carrier that is off** | By up to ±80 kHz from Doppler and the satellite, and by 170 kHz more if the SDR's crystal is off by 100 ppm |
| **A clock that is off** | By up to ±100 ppm, which is half a symbol in each frame |
| **A narrow span** | The signal is 3.73 MHz wide. An RTL-SDR at 2.4 MS/s cuts off more than a third of it |

A textbook receiver has a feedback loop that follows the timing, another one for the carrier, and then a Viterbi decoder and a search for the marker. Each has to find its lock, one after the other. A single lost sample throws off all of them, and more than a frame is gone until they are back.

## The algorithm

### Why the markers

The marker `1ACFFC1D` goes through the inner code like the data. Only its first 6 bits depend on the data before it. The other 26 always give the same symbols, for each of the three places in the code's pattern where a frame can begin. So three correlators find the markers directly in the signal, before anything is decoded or locked. One marker tells a lot:

- **Its place** is the timing.
- **Its angle** is the phase, without the usual doubt which of the four it is.
- **Which correlator found it** is the place in the code's pattern.
- **Its distance to the next marker** tells whether samples are missing between the two, and exactly how many bits.

A single marker can be mistaken in a weak signal, but not a row of them, one frame apart.

This was chosen over better loops because of the lost samples. With a weak signal alone, the markers are worth hardly anything, about 0.05 dB. With a loss every 8 frames, they bring 99 % of the frames instead of 82 %. And as each window is decoded from nothing, no state has to be reset after a retune or a jump in a file, and two threads can share the work.

### The chain

```
DSP stream -> 14/3 MS/s, 2 samples per symbol -> windows of 32 frames, 24 of them new
                                                             |
  carrier (4th power, FFT) -> matched filter -> 3 marker correlators -> best path -> stretches without a loss
                                                             |
  equalizer (learned from the window) -> phase -> per frame: Viterbi -> Reed-Solomon -> encode again and compare
```

1. **Window.** 75 ms of the signal. The outer 4 frames at each end belong to the neighbouring windows, and only help with those in between.
2. **Carrier.** The fourth power of a QPSK signal has a line at four times the carrier's frequency. It is searched within ±250 kHz, in the sum of short spectra, which also find a signal that fills only a tenth of the window. A spur makes such a line too, so the three best candidates are tried until one of them has markers.
3. **Matched filter.** A root raised cosine with a roll-off of 0.6. The power is evened out over a quarter of a frame, so that a fade doesn't change the scale.
4. **Markers.** For every half symbol, the correlators tell how much more likely a marker is there than other data.
5. **Best path.** A dynamic programme finds the most likely row of places, from frame to frame. A place can stay, move by half a symbol, as the clock drifts, or jump anywhere, if samples were lost. A jump costs 14 nats, a factor of about a million: a single noise peak never makes one, but a few clear markers do.
6. **Stretches.** Where the places no longer lie on one line, samples are missing. The window is cut there. A window counts as having a signal if the markers of a stretch together exceed the best places in noise by 28 nats. In half an hour of noise, the most was 23.
7. **Equalizer.** A filter of 25 coefficients, learned by least squares from the window itself: it brings the symbols closest to what was decided for them, in 5 rounds. It makes up for the edges that a narrow span cuts off.
8. **Phase.** What is left of the carrier's frequency is followed with the fourth power, averaged over blocks before and after each symbol.
9. **Frames.** Each is decoded from its marker to the next one. If only some of its codewords can be corrected, their bytes are now certain, and the Viterbi decoder runs again with them, up to 6 times. As the codewords are interleaved, there are certain bytes between the doubtful ones. That is worth about 0.12 dB.
10. **Frames with a break.** How many bits are missing is known, but not where. Both sides are decoded with their own timing and phase, and the break is where the left side stops to fit and the right one begins to. If that fails, places all over the frame are tried, and Reed-Solomon decides. So a frame with a short gap is often saved.

### The check

Reed-Solomon is said to make wrong frames nearly impossible. For noise that is true, but some patterns are valid codewords without being a frame. So a frame counts only if all of this holds:

- **Encoded again, it fits what was received** at most 3 % worse than the best path of the Viterbi decoder. True frames are within 1.5 % even at 3 dB, wrong ones at least 4.7 % off.
- **It fits better than the same frame, rotated.** A codeword stays valid when its bytes are rotated. If whole bytes are missing close to a marker, a frame can be taken for its rotated twin.
- **Both markers are clearly there,** the one at its beginning and the one after it.
- **At most 24 bytes are missing** in each codeword. With more, Reed-Solomon turns nearly anything into a codeword.
- **Its bits don't repeat every 96 bits,** as those from a strong carrier do.
- **Its version field is right.** Nothing else in the frame is looked at.

## How it performs

Five receivers are compared here. A frame counts only if it is right.

- **Ideal** knows the place and the phase of every symbol and which samples are missing. Only the noise limits it.
- **Textbook** has feedback loops, and nothing more.
- **Loops** is the same one with the second rounds and the checks of ImSDR's decoder. So its distance to that is what the markers are worth.
- **Markers** is ImSDR's algorithm.
- **SatDump** is version 9fee079 of 2026-10-22, run as a finished program with its default settings. Its code wasn't looked at.

The tables are from the prototype in numpy, unless they say otherwise. The C++ decoder gets the same share of frames within the statistical error, see [the recorded pass](#the-recorded-pass).

### The recorded pass

A whole pass of Metop-C, 852 s at 6 MS/s from a HackRF, from no signal to 16 dB and back:

| | Sent | Textbook | Loops | SatDump | Markers |
|---|---|---|---|---|---|
| As it is | 349,695 | 341,676 | 342,074 | 341,075 (97.5 %) | **342,525** (97.9 %) |
| 8500 losses, one every 0.1 s | 349,691 | 320,576 | 320,703 | – | **325,344** (93 %) |
| 28,000 losses, one every 0.03 s | 349,685 | 275,232 | 274,776 | – | **287,260** (82 %) |
| 2.4 dB more noise | 259,401 | 182,826 | 194,625 | – | **207,710** (80 %) |
| 2.4 dB more noise and 8500 losses | 259,369 | 169,946 | 180,805 | – | **195,988** (76 %) |

SatDump got only parts of the worse cases, 5 s out of every 20 s between 40 s and 800 s. The losses were of 1 to 131,072 samples:

| | Sent | SatDump | Markers |
|---|---|---|---|
| 8557 losses | 78,826 | 62,239 (79 %) | **74,717** (95 %) |
| 2.4 dB more noise | 77,752 | 37,001 (48 %) | **50,411** (65 %) |
| Both | 78,826 | 30,572 (39 %) | **47,525** (60 %) |

- **With a good signal there is hardly a difference.** From 32 s to 800 s, 328,150 frames, the markers miss none and SatDump 8. The lead in an ordinary pass is near the horizon, and in the fades.
- **In the picture,** that is fewer missing lines. The user compared the pictures from both decoders on this recording.
- **The C++ decoder** gets 342,498 frames from the file. In the app, played at its own pace and recorded, it was 342,503. Between the first and the last one, 7312 are counted as lost. Together that is 349,815, and the time between them has room for 349,814.5.
- **What it says about other passes is limited.** The algorithm was developed on this recording.

### Weak signals

The share of the frames that arrive, of about 1000 synthetic ones each:

| Es/N0 | Ideal | Textbook | Loops | Markers |
|---|---|---|---|---|
| 3.8 dB | 4 % | 0 % | 2 % | 2 % |
| 4.0 dB | 32 % | 8 % | 21 % | 26 % |
| 4.2 dB | 79 % | 46 % | 66 % | 76 % |
| 4.4 dB | 98 % | 84 % | 91 % | 98 % |
| 4.6 dB | 100 % | 96 % | 96 % | 100 % |
| 5.0 dB | 100 % | 99 % | 99 % | 100 % |

The decoder is about 0.02 dB from the ideal one, and 0.13 to 0.18 dB better than the textbook. SatDump, with other synthetic signals of 2136 frames each, needs about 0.3 dB more:

| Es/N0 | SatDump | Textbook | Markers |
|---|---|---|---|
| 4.0 dB | 0.4 % | 9 % | 27 % |
| 4.4 dB | 41 % | 85 % | 97 % |
| 4.8 dB | 96 % | 98 % | 100 % |
| 5.2 dB | 99 % | 99 % | 100 % |

### Lost samples

A loss every 8 frames on average, 53 in a second, which is far more than ever happens. At 6 MS/s, a frame has 14,043 samples.

| Lost at a time | Ideal, 10 dB | Loops, 10 dB | Markers, 10 dB | Ideal, 4.5 dB | Loops, 4.5 dB | Markers, 4.5 dB |
|---|---|---|---|---|---|---|
| 1 | 100 % | 99 % | 99.7 % | 99.7 % | 80 % | 93 % |
| 5 | 100 % | 85 % | 99.2 % | 99.6 % | 81 % | 96 % |
| 100 | 100 % | 82 % | 98.8 % | 99.6 % | 78 % | 97 % |
| 1000 | 98.9 % | 82 % | 98.4 % | 95 % | 78 % | 91 % |
| 1500 | 87 % | 81 % | 86 % | – | – | – |
| 5000 | 84 % | 80 % | 83 % | 84 % | 75 % | 82 % |
| 30,000 | 63 % | 59 % | 62 % | – | – | – |

A loss of 100 samples costs the loops 1.4 frames on average, and the markers 0.1. The frame after a loss is decoded, and mostly also the one that was hit. Beyond about 1300 samples, that one is gone for the ideal receiver too.

The same with fades down to 1 dB, about ten in 1000 frames:

| | Ideal | Loops | Markers |
|---|---|---|---|
| 6 dB between the fades | 74.1 % | 73.5 % | 74.1 % |
| The same, 100 samples lost every 8 frames | 74.1 % | 63.2 % | 73.2 % |
| 8 dB between the fades | 83.6 % | 82.6 % | 83.4 % |
| The same, 100 samples lost every 8 frames | 83.6 % | 70.6 % | 82.7 % |

### Narrow spans

The share of the frames, by the Es/N0 that the signal has with its full width. The RTL-SDR was only simulated:

| Span | 4.25 dB | 4.5 dB | 4.75 dB | 5.0 dB | 5.5 dB | 6.0 dB |
|---|---|---|---|---|---|---|
| Full | 84 % | 100 % | 100 % | 100 % | 100 % | 100 % |
| 3.2 MHz, cut off sharply | 80 % | 99 % | 100 % | 100 % | 100 % | 100 % |
| RTL-SDR, 2.88 MS/s | 47 % | 94 % | 100 % | 100 % | 100 % | 100 % |
| The same without the equalizer | 1 % | 27 % | 83 % | 99 % | 100 % | 100 % |
| RTL-SDR, 2.4 MS/s | 0 % | 6 % | 57 % | 93 % | 100 % | 100 % |
| The same without the equalizer | 0 % | 0 % | 0 % | 1 % | 52 % | 99 % |

So 2.88 MS/s costs 0.2 dB and 2.4 MS/s 0.6 dB, and the equalizer is worth 0.35 and 0.8 dB there. What a cut costs grows quickly once the span ends less than about 1.1 MHz from the middle of the signal. The frames that arrive, and the SNR that the decoder reads, from only 130 frames each:

| Span | 5.5 dB | 7 dB | 10 dB | 16.5 dB |
|---|---|---|---|---|
| RTL-SDR, 2.88 MS/s, centred | 100 %, 5.3 | 100 %, 6.8 | 100 %, 9.7 | 100 %, 16.0 |
| The same, 400 kHz beside the signal | 100 %, 4.9 | 100 %, 6.3 | 100 %, 9.3 | 100 %, 15.5 |
| The same, 800 kHz | 0 % | 87 %, 4.4 | 100 %, 6.8 | 100 %, 11.4 |
| RTL-SDR, 2.4 MS/s, centred | 100 %, 4.8 | 100 %, 6.3 | 100 %, 9.1 | 100 %, 14.6 |
| The same, 100 kHz beside the signal | 100 %, 4.7 | 100 %, 6.1 | 100 %, 8.8 | 100 %, 14.0 |
| The same, 200 kHz | 67 %, 4.2 | 100 %, 5.5 | 100 %, 8.0 | 100 %, 11.9 |
| The same, 400 kHz | 0 % | 26 %, 4.2 | 100 %, 6.0 | 100 %, 8.3 |
| The same, 600 kHz | 0 % | 0 % | 0 % | 0 % |
| 2.2 MHz, cut off sharply, centred | 22 %, 4.1 | 100 %, 5.2 | 100 %, 7.4 | 100 %, 10.5 |
| 2.0 MHz | 0 % | 0 % | 100 %, 5.3 | 100 %, 7.1 |
| 1.8 MHz | 0 % | 0 % | 0 % | 78 %, 4.9 |

This is why the app keeps the inner ±1.1 MHz of the band inside the span, and marks what is cut off.

### Wrong frames, and other trouble

| | Result |
|---|---|
| 180,000 simulated losses, 100,000 of them close to a marker, 4.5 to 12 dB (C++) | No wrong frame. Before the review, one in about 6000 losses gave one |
| Only noise, a carrier alone, silence, impulses in noise | No frame |
| Clock and carrier wrong by up to ±100 ppm | No loss |
| A steady carrier inside the signal | No loss up to half of the signal's power. One that is as strong as the signal hides it |
| Phase noise of the SDR | No noticeable loss up to a linewidth of 30 Hz |

### What it costs

The C++ decoder, on a Ryzen 9 9950X3D, before [its optimization](ahrpt-optim-postmortem.md):

| | Of a core |
|---|---|
| A good signal | 23 % |
| 4 dB, where many frames are tried again and again | 32 % |
| The same with 100 samples lost every 8 frames | 37 % |
| No signal | 18 % |

The front-end comes on top, 2 % at 6 MS/s. More than half of the work with a good signal is reading the symbols, the equalizer and the phase, 7 ms for each window of 56 ms new signal. The Viterbi decoder takes 34 µs for a frame. The frames come about 0.2 s late, which doesn't matter for a file.

### What it can't do

- **It counts long losses wrongly if the SDR doesn't measure them,** as with the HackRF. The place in the code's pattern repeats after three frames, so a longer loss counts as up to three. Only the number under "lost" suffers, not the file.
- **It doesn't look into the frames.** So it doesn't say which satellite it is, and makes no pictures.
- **It wasn't tried on a live pass yet,** and not with a real RTL-SDR, whose own noise at 1.7 GHz isn't known.

## Other approaches

### Whole receivers

| Approach | How it did | |
|---|---|---|
| **Blocks of 0.1 s,** the first prototype. The timing comes from the line that the signal's power has at the symbol rate, and the Viterbi decoder runs over the whole block | As sensitive as the loops. A lost sample costs the rest of the block, and below a span of 2.33 MHz the line is gone | Only used to examine the signal |
| **Loops,** as in textbooks | With the second rounds only about 0.05 dB worse than the markers, but 1.4 frames for each loss of samples | The simpler alternative. It would do for a strong signal from an SDR that never loses samples |
| **Markers** | See above | Chosen |

### Single parts

| Idea | Result |
|---|---|
| Keeping the carrier, the clock and the equalizer from window to window | No difference that could be measured, once the equalizer had 5 rounds instead of 3. So the windows stayed independent |
| Predicting the clock's error from the carrier's | No difference, and wrong if the user has set PPM |
| One long FFT for the carrier | Misses a signal that fills only a tenth of the window in a fifth of the cases |
| Measuring the timing with all symbols | Ten times as precise with a full span, but useless at 2.4 MS/s. Each frame's own markers do the same job |
| A trellis that finds the place of a break by allowing for lost samples | At most 0.5 % more frames than trying places |
| Erasing the bytes that the Viterbi decoder is least sure of | Hardly more frames, and hundreds of invented ones |
| Erasing the gap between two breaks in one frame | At most 0.3 % more |
| Decoding frames in a row, not one by one | No difference, as the marker already gives the code's state at both ends |
| Windows of 24, 40, 64 or 128 frames | As many frames as with everything at once |

### In the program

- **Everything on the module's own thread,** like a radio: simpler, but it works in bursts, needs 160 MB for its queue at 20 MS/s, and on a slow PC a weak signal could take more than a core. So that thread only prepares the windows, and two more decode them.
- **A graphics pipeline for the constellation:** it would have been the first one in `gpu/`, and hard to test. Compute shaders draw it, as they do the waterfall.

## What went wrong on the way

| What | Found by | What solved it |
|---|---|---|
| Frames that were shifted, or turned by 180° | The recorded pass with 8500 losses. No synthetic signal had shown them | Both markers have to be there |
| Frames out of nothing, whose bits repeat, or with too many missing bytes | Tests of the prototype | The other [checks](#the-check) |
| Frames beside a gap of exactly whole frames were thrown away, as all markers lie on one line then | The test of a jump in a file | Another place in the code's pattern counts as another line |
| Rotated frames, one for about 6000 losses | The review | Comparing a frame with its rotated forms, only in the bits in which they differ. The first try compared how well the whole frames fit, and still let some through |
| Removing the decoder with its window open crashed the app | The review | A module is removed at the start of the next frame |
| Losses of an RTL-SDR counted twice, as it reports them 0.75 s after the markers have shown them | The review | A report counts only for what the markers haven't shown |
| Nothing was decoded at levels above about 20,000, as a file with another scale can have | The review | The search for the carrier scales the signal first |
| Impulses in noise passed for a signal | The review | At least three markers are needed |
| Windows were thrown away while all cores were busy | All tests running beside the app | The decode threads have raised priority |
| Pressing Play nine times in 20 s used up the raised priorities that the system grants, for the USB thread too | A trial of the long run, after the review | The decode threads stay from run to run |

## Lessons

- **Ask what is certain, and begin there.** The markers are known before anything is decoded. Following the signal first, and looking for them last, throws that away.
- **Compare with an ideal receiver.** It showed when a part was as good as it gets, and that weak signals were no place to look for more.
- **A code that corrects errors isn't a check.** What passes Reed-Solomon still has to be compared with what was received. And the tests have to count wrong frames, not only missing ones.
- **Damage real recordings.** Cutting samples out of the recorded pass found wrong frames that no synthetic signal had shown.
- **"Never a wrong one" needs somebody who looks for the exception.** All tests passed when the review found the rotated frames: they need a gap of whole bytes, close to a marker.
- **A prototype that becomes the reference pays twice.** The numpy decoder settled the algorithm, and then checked each part of the C++ code.
