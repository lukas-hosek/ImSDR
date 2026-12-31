# Optimizing the MetOp AHRPT decoder: a postmortem

ImSDR's decoder for the weather satellites Metop-B and Metop-C took about two thirds of a CPU core on the laptop that is meant for receiving in the field, on battery. This is where that time went, what was changed and why, what it gained, and what was tried and dropped. The work was done on the branch `ahrpt-optim` in December 2026. How the decoder came to be, and how well it receives, is in [its own postmortem](ahrpt-postmortem.md). How it works today is in [architecture.md](architecture.md#metop-ahrpt).

**In short:**

- **The decoder takes 3.3 times less CPU:** its two threads need 20 % of a core instead of 64 %, and the whole app with one radio 39 % instead of 86 %. While it waits for a satellite, it takes 2 % instead of 35 %.
- **It receives as well as before.** In the recorded pass, every frame is the same where the signal is good. No wrong frame turned up.
- **Most of it came from doing less,** not from faster instructions: learning from a part of the signal, halving a rate, giving up early. The CPU does about as many instructions per cycle as before.
- **The most important find was a mistake of the optimization itself.** A single strong impulse could hide the whole signal. All tests passed. Only the independent review found it.

## Contents

1. [The problem](#the-problem)
2. [How it was measured](#how-it-was-measured)
3. [Where the time went](#where-the-time-went)
4. [What was chosen, and why](#what-was-chosen-and-why)
5. [Results](#results)
6. [Does it still receive as well?](#does-it-still-receive-as-well)
7. [What the review found](#what-the-review-found)
8. [What it can't do, and what wasn't tested](#what-it-cant-do-and-what-wasnt-tested)
9. [What else was tried](#what-else-was-tried)
10. [Lessons](#lessons)

## The problem

A Metop satellite sends 2.33 million symbols in a second, each of which carries two bits. They come in frames of 1024 bytes, and every frame begins with the same marker. The signal is weak and noisy, so the decoder has to do a lot of arithmetic for each symbol.

It takes the signal in **windows** of about 75 ms and decodes each one from nothing. So there is nothing to lose when the signal fades or the SDR drops samples. For each window, it does this:

1. **Carrier:** find the exact frequency of the signal.
2. **Prepare:** move the signal to 0 Hz, filter it, and even out its power.
3. **Markers:** compare every place with the marker, and find the most likely row of them.
4. **Equalizer:** read the samples at the times of the symbols, and learn a filter from the signal itself that makes the symbols as clear as possible.
5. **Phase:** follow what is left of the carrier's rotation.
6. **Frames:** correct the errors with the Viterbi algorithm and with Reed-Solomon.

Neighbouring windows overlap, as a frame at the edge of one needs its neighbours. What lies in the overlap is calculated twice.

That robustness costs CPU time. On a desktop it doesn't matter. On a laptop on battery, it does.

## How it was measured

- **Laptop:** Core i5-1035G1, Ice Lake, 4 cores, up to 3.6 GHz, 48 KB L1 and 512 KB L2 for each core, 6 MB L3 for all. GCC 13.3 with `-O3`. The code uses AVX2 and FMA, as everywhere in ImSDR.
- **Windows:** `Windows.cpp` decodes synthetic windows of six kinds on one core and reads the CPU's counters. The results are in millions of cycles (Mcycles) for 24 new frames, 56 ms of signal. A whole core has about 200 Mcycles in that time at 3.6 GHz.
- **Variants of a routine** ran in one program, in turns, with input larger than the L2 cache. Nothing else ran beside them.
- **Frames:** `frames.sh` and `compare.py` give the old and the new decoder the same synthetic signals: at the limit of the SNR, with lost samples, narrow spans, a spur, and noise. They count the frames that only one of the two has, and tell whether that can be chance.
- **The recorded pass:** 852 s of Metop-C at 6 MS/s, from a HackRF. The original decoder gets 342,498 frames from it.
- **In the app:** the CPU time of each thread over 10 s, at 6:45 of that pass, on the real display. The original app and the new one took turns.

All these programs are in `tests/prototypes/ahrpt-optim/`.

**SNR** is given as Es/N0. 4 dB is about the least at which frames still arrive, at 5 dB nearly all do, and 10 dB is a good signal.

## Where the time went

The shares of the original decoder's cycles:

| | 10 dB | 4 dB | No signal |
|---|---|---|---|
| Equalizer, learning and filtering | 33 % | 25 % | – |
| Phase | 15 % | 12 % | – |
| Markers, with their best row | 14 % | 10 % | 50 % |
| Carrier | 12 % | 8 % | 15 % |
| Preparing | 8 % | 5 % | 29 % |
| Viterbi, Reed-Solomon, and frames with lost samples | 9 % | 28 % | – |
| Reading between the samples | 4 % | 6 % | – |

There was no single culprit, so each part had to be made faster on its own. Two kinds of waste showed up:

**Work that wasn't needed:**

- The equalizer filtered all symbols of a window in each of 5 rounds of learning, but learned from only every fourth one.
- Without a signal, three candidates for the carrier were filtered and searched for markers before the window was given up. So waiting for a satellite cost nearly as much as receiving it.
- A window had 32 frames, of which 24 were new. A quarter of the work was done twice.

**Waiting:** a CPU can begin two additions in each cycle, but has the result of one only 4 cycles later. A loop that adds everything to one sum waits most of the time. The learning, the power and the way back in Viterbi were such loops.

## What was chosen, and why

### The equalizer

**Learning from less.** It now learns in four rough rounds from a quarter of the window, and in a last one from half of it. The rough rounds only have to get the decisions right. Only in the last one does the noise in the filter count.

What it leaves out matters more than how much. Taking every fourth symbol lost frames, however it was done. Taking whole blocks of 1024 neighbouring symbols, and every symbol in them, lost none. It is also cheap, as neighbours share nearly all of their samples.

**Several results side by side.** The samples are split into even and odd ones. Then 32 values are made at once, each in its own sum, and none has to be added up inside a vector. The filter went from 18.7 to 8.3 cycles for a symbol, and the two halves of the learning from 26.3 to 8.5 and from 28.0 to 12.9.

A third of the filter's gain came from the machine code: GCC loaded each vector twice, once for each of two multiplications, and the loads were the bottleneck.

### The phase

Each factor that turns a symbol back used to be made from the one before, and waited for it. Now each is made from its place in the block, with a polynomial. While learning, the decoder only needs to know which of the four symbols was sent. It finds that in one step now, instead of turning the symbol back, deciding, and turning it forth again: 10.9 → 2.8 cycles.

### The markers

A symbol of the marker only turns a sample by a multiple of 90°. So the comparison needs no multiplications, just additions and subtractions. With 16-bit integers instead of floats, twice as many fit into a vector, and the three forms that the marker can have share some of their sums. That made it 2.3 times as fast. The scores are now exact to 0.1, where a marker has about 12.

### The carrier

The fourth power of the signal has a line in its spectrum at four times the carrier's frequency. Less than half of that spectrum is ever looked at. So the rate is halved after the fourth power, through a short filter, and the spectra have 4096 lines instead of 32,768. The exact frequency is then read between the lines, from the highest one and its neighbours. That is 4.8 times as fast.

**Giving up early.** In noise, the highest line has 1.7 times the power of the median. A signal that is good enough for frames has at least 25 times. So if no line has more than 3 times the median, there is no signal, and nothing else has to run. This is what makes waiting for a satellite nearly free.

### Preparing

The power is added up in blocks of 16 samples, and the gain is a straight line in between, as nothing changes that fast: 9.4 → 1.9 cycles for a sample. The filter before the markers got shorter, 21 coefficients instead of 33. It suppresses a neighbouring signal just as well.

### Frames

Viterbi's algorithm ends with a walk back through its decisions, one bit at a time, in which each step waits for the one before. Now it walks through four parts of the frame at once. Each part begins a little further on, from a guess, and is repeated if it didn't meet the next one. So the result is always the exact one: 12.3 → 6.1 cycles for a bit.

A frame that can't be corrected is tried again as if a sample were missing in it, which costs several times as much as the first attempt. That is now left out if the frame has 6 % wrong bits or more and the noise explains them. Of 1,647 such frames, the second attempt had saved 5.

### Reading between the samples

The satellite's clock differs from the receiver's by only a few millionths. So the symbols lie at nearly the same place between two samples for a long time, and one filter serves dozens to thousands of them in a row: 2.6 times as fast.

The change of the sample rate before the decoder now suppresses what lies outside the signal by 60 dB instead of 86, with a third fewer coefficients. A signal that is good enough at 5 dB doesn't notice.

### Longer windows

A window now has 33 frames, of which 27 are new, instead of 32 with 24. That saves 7 %, and needs hardly any more memory.

## Results

In Mcycles for 24 new frames:

| Signal | Before | After | |
|---|---|---|---|
| 10 dB | 85.2 | 31.5 | −63 % |
| 5 dB | 85.2 | 31.5 | −63 % |
| 4 dB | 121.8 | 57.3 | −53 % |
| 10 dB, 100 samples lost now and then | 82.5 | 32.4 | −61 % |
| 4 dB, the same | 137.7 | 69.8 | −49 % |
| No signal | 69.2 | 3.4 | −95 % |

A weak signal gains less, as more of its time goes into second attempts at frames, which can't be left out.

What each step brought:

| After | 10 dB | 4 dB | No signal |
|---|---|---|---|
| The original | 85.2 | 121.8 | 69.2 |
| Equalizer | 54.4 | 91.5 | 68.6 |
| Phase | 51.7 | 91.1 | 71.9 |
| Markers | 45.9 | 81.7 | 51.9 |
| Carrier | 38.4 | 76.9 | 3.4 |
| Preparing | 35.0 | 70.6 | 3.3 |
| Frames | 34.2 | 62.0 | 3.4 |
| Reading between the samples | 33.0 | 58.3 | 3.4 |
| Longer windows | 30.3 | 56.2 | 3.1 |
| Fixes after the review | 31.5 | 57.3 | 3.4 |

The instructions per cycle hardly changed with a good signal, 2.66 before and 2.75 after. The loops that waited got faster, and those that were already fast got shorter.

**In the app,** in % of a core, the average of two runs each:

| | Before | After |
|---|---|---|
| The two decode threads | 64.2 | 19.6 |
| The decoder's own thread, which changes the sample rate | 5.4 | 4.4 |
| Main thread, with the display | 8.9 | 8.1 |
| **Whole app, with one radio** | **85.6** | **38.8** |

These shares depend on the clock. In a later run without the radio, the CPU ran at only 2.7 GHz, and the whole app took 44 %.

**Beside SatDump:** in that run, the user read 93 % for SatDump, playing the same recording at the same speed, and about the same for a newer version. This wasn't measured under the same conditions: SatDump's figure was read by the user, and ImSDR's spectrum is calculated on the GPU, which isn't in its 44 %.

## Does it still receive as well?

**The recorded pass:** 342,531 frames instead of 342,498. 95 are only in the old result and 128 only in the new one, all before 32 s or after 800 s, where the signal is so weak that chance decides. In between, both have exactly the same frames.

**Synthetic signals,** 2,880 frames of each of 19 kinds, at the limit of the SNR, with lost samples, narrow spans and a spur: 808 frames came only from the new decoder, and 706 only from the original. No kind was worse than chance explains, and no wrong frame was accepted. Some examples:

| | Before | After | Only before | Only after |
|---|---|---|---|---|
| 4.0 dB | 844 | 857 | 135 | 148 |
| 4.2 dB | 2220 | 2253 | 99 | 132 |
| 4.4 dB | 2823 | 2825 | 18 | 20 |
| 5 dB | 2880 | 2880 | 0 | 0 |
| 4.2 dB, 1 or 2 samples lost now and then | 2062 | 2090 | 134 | 162 |
| RTL-SDR at 2.4 MS/s, 4.8 dB | 1899 | 1915 | 118 | 134 |
| RTL-SDR at 2.88 MS/s, 4.4 dB | 2267 | 2251 | 113 | 97 |

That may be a small gain, but it is too close to chance to count on.

**Interference** is where the two really differ. Good frames out of 90, one signal for each case:

| | Before | After |
|---|---|---|
| Single samples 20 times as strong as the signal, every 40 ms, at 5 dB | 90 | 90 |
| 50 times | 24 | 90 |
| 200 times | 0 | 90 |
| Bursts of noise of 0.2 ms, 3 times as strong, every 40 ms, at 8 dB | 62 | 84 |
| 10 times | 0 | 84 |
| A steady carrier 3 dB below the signal, at 7 dB | 90 | 90 |
| 2 dB below, at 7 dB | 89 | 82 |
| 1.5 dB below, at 8 dB | 20 | 30 |
| 3 dB below, at 6 dB | 89 | 82 |

So impulses and bursts do less harm than before. Beside a steady carrier that is almost as strong as the signal, the new decoder is a little worse in some cases and a little better in others.

## What the review found

An independent review of the whole branch found five things, and one of them was serious.

**An impulse hid the signal.** The carrier search takes the fourth power of the samples and then the power of the spectrum, so a level counts with its eighth power. One sample 14 times as strong as the signal raised all lines of a spectrum so much that the signal's own line no longer reached 3 times the median. The window was given up as empty. With an impulse of 20 times every 40 ms, no frame was left, where the original decoder got all of them. The threshold had been checked with noise, weak signals and short signals, but not with impulses.

**The fix** limits every sample to 9 times the average power before it is raised. Lower limits, 1 to 4 times, cost frames beside a steady carrier. With this limit the decoder stands more than the original did.

**Looking for more of the kind** showed that the equalizer had lost some robustness too: with three rough rounds, only 29 of 90 frames were left beside a steady carrier 2 dB below the signal, instead of 89. A fourth round brought back most of them, for 4 % more cycles.

Impulses have tests now. The limit beside a steady carrier has none, it is only in the table above. The other findings were a test that had become too loose, a missing test, unused code and outdated documents.

## What it can't do, and what wasn't tested

- **A live pass.** Everything here is from one recording and from synthetic signals.
- **On battery.** The laptop was on mains power. How much longer the battery lasts wasn't measured.
- **Other CPUs.** Only this laptop was measured. The desktop figures in [the decoder's postmortem](ahrpt-postmortem.md#what-it-costs) are from before.
- **The SNR and the constellation** now come 16 times a second instead of 18.
- **`ThreadSanitizer` and `AddressSanitizer`** report nothing. Two or three tests that record a slice in real time fail with them on this laptop, as it is too slow for that. The original code fails the same ones.

## What else was tried

| Approach | Result | Why not |
|---|---|---|
| Windows of 63 frames | 20 % fewer cycles than with 32, and no frames lost | The SNR and the constellation come once for each window, so only 7.5 times a second. The antenna is pointed by them |
| Windows with margins of 2 frames instead of 3 | Another 6 % fewer cycles | 4 of 720 frames were missing with single samples lost, where all other variants had them |
| AVX-512 | The equalizer's filter took 9.0 cycles instead of 8.3 | This CPU can begin two operations of 32 bytes in a cycle, or one of 64. It would also need a second version of the code |
| Viterbi with 8-bit numbers | 16.3 → 11.5 cycles for a bit | Only 2 % of the decoder, and it would need the 16-bit version as well |
| BMI2 for the way back in Viterbi | A tenth faster | Nothing else gained from it, and it isn't in the minimum CPU |
| Shift, filter and power in one pass | 0.4 cycles for a sample | Too little for the more complicated code |
| No filter before the rate of the carrier search is halved | Faster | Short signals were missed |
| Shorter matched filter, 13 coefficients | No frames lost | A neighbouring signal would be suppressed less |
| Leaving out every second attempt at a frame | Much cheaper with a weak signal | It gets 4 to 15 % more of the frames at the limit |
| Changing the rate only once, right to the symbols' times | – | Impossible: the markers have to be found first |
| A resampler for exact ratios, such as 7/9 | About 3 % of the cycles, calculated | A second kind of resampler for a small gain |

**What would be next:** nothing big. The largest routine is the change of the sample rate, with 12 % of the cycles, then the markers and Viterbi with 9 % each.

## Lessons

- **Ask first whether the work is needed.** The equalizer's rounds, the empty windows and the overlap were found by reading what the decoder does, not in a profile of instructions.
- **A shortcut needs tests of its own.** Every "give up here" was measured with the signals that were thought of. The one that wasn't, an impulse, broke it completely.
- **Compare with the original in hard cases too.** The average cases said that everything was fine. The limits of the interference showed two losses.
- **Judge frames by statistics.** At the limit, hundreds of frames differ between any two versions. Only the count of those that one side has alone tells whether that is more than chance.
