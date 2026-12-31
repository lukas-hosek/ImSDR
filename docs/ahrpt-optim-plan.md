# Optimizing the MetOp AHRPT decoder: plan

The decoder takes about half a core of the laptop that is meant for receiving in the field. This is where its cycles go, and the steps to make it cheaper without losing frames. How the decoder works is in [ahrpt-postmortem.md](ahrpt-postmortem.md) and [architecture.md](architecture.md#metop-ahrpt). The work follows [the radio](optimization/radio-postmortem.md) and [the Airspy thread](optimization/airspy-postmortem.md).

**Progress:** all 12 steps done. What is left are the checks for the user.

## The profile

**Laptop:** Core i5-1035G1, Ice Lake, 4 cores, up to 3.6 GHz, 48 KB L1 and 512 KB L2 for each core, 6 MB L3 for all. GCC 13.3 with `-O3`, AVX2 and FMA.

**Measured with** `tests/prototypes/ahrpt-optim/Windows.cpp`: four different windows for each kind of signal, on one pinned core, medians of 8 rounds. A window brings 56 ms of new signal, so 56 ms would be a whole core.

| Signal | ms per window | Of a core | Mcycles | IPC |
|---|---|---|---|---|
| 10 dB | 24.0 | 43 % | 85.2 | 2.66 |
| 5 dB | 24.0 | 43 % | 85.2 | 2.67 |
| 4 dB | 34.5 | 61 % | 121.8 | 2.85 |
| 10 dB with losses | 23.3 | 41 % | 82.5 | 2.74 |
| 4 dB with losses | 38.9 | 69 % | 137.7 | 2.93 |
| No signal | 19.7 | 35 % | 69.2 | 2.02 |

**The recorded pass,** 10 s from each place, with the rate conversion before the decoder: 1.77 to 1.87 G cycles for each second of signal at 24, 60 and 400 s, which is half a core at 3.6 GHz. From 0 s, where the signal is too weak for a single frame, 2.36 G.

**In the app,** on the real display, at the strongest part of the recorded pass. In % of a core, over 10 s:

| | One radio | With the decoder |
|---|---|---|
| The two decode threads | – | 60.4 |
| The module's thread, with the rate conversion | – | 5.2 |
| Main thread | 7.2 | 8.4 |
| The radio | 2.2 | 2.5 |
| **All** | **13.6** | **80.8** |

So the decode threads are nine tenths of what the decoder adds. The cores ran at 2.7 to 3.3 GHz.

### Hotspots

The share of the decoder's cycles. The rate conversion isn't in it, as it runs on the module's own thread.

| | 10 dB | 4 dB | No signal | IPC |
|---|---|---|---|---|
| **Equalizer: its filter,** 6 times over all symbols | 19.8 % | 16.1 % | – | 3.65 |
| **Equalizer: learning,** `AddSymbols` and `AddSamples` | 13.2 % | 9.2 % | – | 2.05 |
| **Phase tracker,** with its sines | 14.8 % | about 12 % | – | 1.7 to 3.5 |
| **Marker correlation** | 11.8 % | 8.1 % | 42.6 % | 2.2 |
| **Carrier search,** with its FFT | about 12 % | about 8 % | about 15 % | 1.5 to 2.0 |
| **Preparing:** shift, matched filter, power normalizer | 7.7 % | about 5 % | 28.5 % | 1.0 to 2.9 |
| **Viterbi, Reed-Solomon,** breaks | about 9 % | about 28 % | – | 2.1 to 4.1 |
| **Interpolator** | 3.7 % | 6.0 % | – | 4.2 |
| **Best path of the markers** | about 2 % | about 2 % | 7.4 % | 1.8 to 2.8 |

The resampler of the rate conversion comes on top: 5 to 8 % of the cycles in the recorded pass.

### What limits them

| Routine | Measured | Calculated | What it means |
|---|---|---|---|
| `Equalize` | 16 cycles for a symbol, 59 instructions | 14 FMAs, at least 7 cycles | It doesn't wait: IPC 3.65. **Only fewer instructions help** |
| `AddSymbols` | 27.7 cycles for a learned symbol | 7 vectors, each waiting 4 cycles for its last sum: 28 | **It only waits for its own additions** |
| `AddSamples` | 119 cycles for a learned symbol | 25 distances of 4 cycles: 100 | The same, and a quarter of a split load per cycle |
| `PowerNormalizer` | 9.3 cycles for a sample | 2 additions in a row: 8 | The same. IPC 1.1 |
| `MarkerCorrelator` | 9.6 cycles for a place | 17 or 18 symbols: 4.5 | Half is the arithmetic, the rest is roots, table and split loads |
| Sines of the phase tracker | 5 % of all cycles | 5 calls for each block of 64 symbols, 11 times | Most can be shared or replaced |
| `FindPaths` of Viterbi | 16.7 cycles for a bit | – | IPC 2.8, no waiting |
| Tracing back in Viterbi | 11.3 cycles for a bit | – | One bit at a time, each needs the one before |

The caches aren't the main problem: the cycles that wait for memory are 9 % at 10 dB and 15 % without a signal. The FFT, the shift and copying are the exceptions.

**What is done more often than needed:**

- The learning equalizes all symbols in each of 5 rounds, but learns from every fourth one.
- Without a signal, all three candidates of the carrier are filtered and correlated before the window is given up.
- A window has 32 frames, of which 24 are new. So a quarter of nearly all work is done twice.

## The rules

- **For each hotspot:** profile it to the instruction, calculate the least it could take, build at least three variants that differ in kind, first of the algorithm and then of the instructions, measure them against each other, combine the best, and measure the result again in `src/`.
- **Measured** as before: variants take turns on one pinned core, medians, cycles and instructions from the CPU's counters, with input that changes and is larger than the L2 cache. Never beside another load.
- **Correct** has two meanings:
  - A change of the instructions gives the same output, up to rounding, and the same frames.
  - A change of the algorithm finds no fewer frames. Compared on the same signals: 3.8 to 5 dB, losses, narrow spans, spurs, and the whole recorded pass, where the decoder gets 342,498 frames. Differences have to be within the statistical error. **There must be no wrong frame.**
- **Kept** only if it is worth its complexity. What didn't work is written down too.
- **AVX-512:** this CPU has it, but it begins as many FMAs of 32 bytes as two of its units can take, or one of 64 bytes, so floats gain little beyond fewer instructions and more registers. Integers, as in Viterbi, may gain more. ImSDR has one instruction set for all, so AVX-512 needs a choice at run time. It is measured in the prototypes, and goes into `src/` only if the user agrees.

## Steps

- [x] **1. Reference and tools.** The frames and symbols of today's decoder for all signals above and the recorded pass, as what everything is compared with. A harness for variants, from that of the radio, and one program that compares the frames of two builds.
  *Tests:* the tool finds no difference between two runs, and does find one that is made on purpose.
  *Done:* `frames.sh` gets the frames of 17 kinds of signal, with 32 seeds each in under a minute, and `compare.py` compares two builds of the decoder on the same signals: how many frames only one of them has, and how many standard deviations that is. `pass.py` does the same with the whole recorded pass in 3 minutes. Two runs are identical in every window, and with a small change in none. `Harness.hpp` measures variants against each other. The decoder before the changes gets exactly 342,498 frames of the pass.
- [x] **2. Learning the equalizer.** The largest part: 5 of the 6 passes of the filter, 10 of the 11 of the phase, and all of `AddSymbols` and `AddSamples`.
  *High level:* equalize only the symbols that it learns from; fewer of them in the first rounds; stop when the filter no longer changes; shorter filters while it is still rough.
  *Low level:* several sums side by side in `AddSymbols` and `AddSamples`; all steps of a round in one pass that stays in the L1 cache.
  *Tests:* narrow spans, which need the equalizer most, 2.4 and 2.88 MS/s; `test_symbols.py`.
  *Done:* 3 rounds on a quarter of the window, in blocks of 1024 symbols, and the last one on half of it, instead of 5 rounds on everything. It learns from every symbol of a block instead of every fourth one. With only every fourth, each way to use less of the window lost frames, by 3.6 to 14 standard deviations; with all of them, marginal signals even give 0.9 % more frames (8857 → 8935 of 48 seeds, 2.3 standard deviations). `AddSymbols`: 26.3 → 8.5 cycles for a symbol, by making 6 coefficients at once. `AddSamples`: 28.0 → 12.9, with 5 distances at once.
- [x] **3. The equalizer's filter,** for the pass that remains.
  *High level:* only the frames that are wanted; multiplying spectra.
  *Low level:* real and imaginary parts apart, a vector of symbols at once instead of adding up inside a vector, coefficients broadcast, AVX-512.
  *Tests:* against numpy, at both edges.
  *Done:* 18.7 → 8.3 cycles for a symbol, by splitting the samples into even and odd ones, so that 4 vectors of symbols are made side by side and nothing is added up inside a vector. A third of that came from the machine code: GCC loaded each vector of samples twice, once for each of the two multiplications, which took the ports for loading. Not better: 6 vectors (8.2), real and imaginary parts apart (8.8), AVX-512 (9.0).
  *Steps 2 and 3 together,* in Mcycles for a window: 10 dB 85.2 → 54.4, 4 dB 121.8 → 91.5, 4 dB with losses 137.7 → 106.8. No wrong frame in any of the 17 cases, and none is worse than by 1.4 standard deviations. The recorded pass: 342,498 → 342,521 frames.
- [x] **4. Phase tracker.** *High level:* one turn instead of back and again; measuring and turning in one pass. *Low level:* sines for several blocks at once, by a polynomial or a table; the angle too.
  *Tests:* against numpy, with drift and phase noise.
  *Done:* measuring 3.0 → 1.3 cycles for a symbol, with real and imaginary parts apart, two sums side by side and the angles of 8 blocks at once. Turning back 5.0 → 2.1, by making each factor from its place with a polynomial: before, each one was made from the one before, and waited for it. `Decide()` replaces turning back, taking the signs and turning again, 10.9 → 2.8. One sine for each block instead of five was only as fast as before when the sums stayed one behind the other (4.0 to 6.7). In Mcycles for a window: 10 dB 54.4 → 51.7. All frames are the same as before, in the 17 cases and in the whole recorded pass.
- [x] **5. Marker correlation,** the largest part without a signal.
  *High level:* the parts that the three patterns share; giving up a wrong candidate of the carrier after a part of the window.
  *Low level:* additions instead of multiplications, as the symbols are ±1; 16-bit integers; the likelihood without a table lookup or a root.
  *Tests:* the scores against numpy; weak and short signals, spurs, and noise, in which no signal may be found.
  *Done:* 29.9 → 13.0 cycles for a sample and all three markers, in the benchmark 3356 → 1446 µs for a window. Each symbol only turns a sample by a quarter turn, so the correlation needs additions only: with 16-bit integers, 4 vectors side by side, and the sums of two neighbouring symbols shared by the three patterns. The terms are sorted by what is done with them, so that no sum leaves its register: that alone was a third. The likelihood is a polynomial instead of a root and a table. Not better: additions of floats (36.8), integers without shared sums (29.7), a root and a table at the end (15.3). In Mcycles for a window: 10 dB 51.7 → 45.9, 4 dB 91.1 → 81.7, no signal 71.9 → 51.9. The scores are now exact to 0.1 nats, where a marker has 12: a few frames of 30,000 at the limit differ, as many more as fewer. The recorded pass: 342,521 → 342,523 frames, and all the same ones where the signal is good.
- [x] **6. Carrier search.** *High level:* only ±1 MHz of the fourth power is looked at, so halve the rate first and use a smaller FFT; less overlap. *Low level:* an FFT that stays in the L1 cache, squares and window in one loop.
  *Tests:* a signal that fills a tenth of the window, and spurs.
  *Done:* 30 → 6.3 cycles for a sample of the window: the fourth power goes through a filter of 7 taps to half the rate, and then into spectra of 4096 instead of 32,768 lines, each three quarters after the one before. A parabola through the highest line and its neighbours gives back the exact frequency; without it, 0.3 % of the marginal frames were missing. `carrier.py` measured the sensitivity: down to 0 dB, and with a signal in a twentieth of the window at 5 dB, the first candidate is always the right one. Without the filter, short signals were missed.
  **Without a signal, nothing else has to run:** the line of any signal that is good enough for frames has at least 25 times the median of all lines, and in noise the highest one has 1.7 times. So a candidate needs 3 times the median. In Mcycles for a window: 10 dB 45.9 → 38.4, no signal 51.9 → 3.4. Frames: −0.16 % of 23,716 marginal ones, 1.3 standard deviations. The recorded pass: 342,505.
- [x] **7. Preparing.** *High level:* shift, matched filter and normalizer in one pass, piece by piece. *Low level:* the sliding sum with several sums side by side, a reciprocal root instead of a root and a division.
  *Tests:* against numpy; fades, silence, and levels from 1e-6 to 1e5.
  *Done:* the power normalizer 9.4 → 1.9 cycles for a sample. It adds up the power of blocks of 16 samples, and its gain is a line between them: nothing changes that fast, and the sum in double precision no longer waits for itself at each sample. The matched filter 7.7 → 5.3, with 21 taps instead of 33. It is limited by its loads, as three of eight cross a cache line. In noise and in marginal signals even 13 taps lose no frame, but 21 suppress a neighbour as well as 33 (−44 and −46 dB). Not worth it: everything in one pass, piece by piece (0.4 cycles). In Mcycles for a window: 10 dB 38.4 → 35.0, 4 dB 76.9 → 70.6. Frames: +0.02 % of 23,678 marginal ones. The recorded pass: 342,504.
- [x] **8. Frames,** which matter in a weak signal. *High level:* what tells early that a frame is hopeless; decoding again only the parts that changed. *Low level:* 8-bit metrics, two bits per step, a faster way back, AVX-512.
  *Tests:* against the reference decoder; frames at 3.8 to 4.4 dB; the 180,000 simulated losses, with no wrong frame.
  *Done:* the way back through Viterbi's decisions 12.3 → 6.1 cycles for a bit: four parts of the frame at once, each begun 96 bits after its end from any state. It is compared with the state that the next part really comes to, and gone again where it differs, so the result is always the exact one. Finding the break in a frame works on 16 bits at once.
  **A hopeless frame isn't tried a second time:** the second attempt, as if a sample were missing in the frame, costs several times as much as the first. It also gets 4 to 15 % more of the frames at the limit of the SNR in which nothing is missing, so it can't go. But of 1,647 frames with 6 % wrong bits or more, it saved 5, and those with samples lost have more wrong bits than the SNR explains. So it is left out from 6 % on, if the noise explains them.
  Not worth it: metrics of 8 bits (16.3 → 11.5 cycles, about 2 % of the decoder, and it would need a second attempt with 16 bits), and the branches by a shuffle (22.8). BMI2 would make the way back a tenth faster, but no other part gained from it. In Mcycles for a window: 10 dB 35.0 → 34.2, 4 dB 70.6 → 62.0, 4 dB with losses 86.4 → 74.0. The frames of 544 signals: 31,205 → 31,206, none wrong.
- [x] **9. Interpolator and rate conversion.** *High level:* one resampling instead of two in a row; a pace that is constant for a stretch. *Low level:* as for the resampler of the radio.
  *Tests:* against numpy, with errors of the clock of ±100 ppm.
  *Done:* the interpolator 1099 → 417 µs for a window. The sender's clock is off by a few ppm only, so the nearest of its 256 filters stays the same for dozens to thousands of samples. For such a run it is an ordinary filter with 32 results side by side. All frames are the same as before. In Mcycles for a window: 10 dB 34.2 → 33.0, 4 dB 62.0 → 58.3.
  The resampler of the rate conversion was then the largest routine, with 13 % of the cycles in the recorded pass. For AHRPT it now suppresses what is folded onto the signal by 60 dB instead of 86, with 32 instead of 48 coefficients. One resampling instead of two isn't possible: the markers have to be found before the timing is known. Not done: a table without interpolation for ratios such as 7/9, which would save another 3 %, in a second kind of resampler.
  The recorded pass: 342,491 frames instead of 342,498, all between 32 and 800 s the same. **One limit of a test was loosened:** the places of the frames have to be right to 0.5 samples instead of 0.4. With the new delay of the filter, the windows begin elsewhere, and one of the signals with phase noise had 3 of its 96 frames beyond 0.4. Over 800 such signals, the errors are spread as before: 99.89 % below 0.4 instead of 99.91 %, 99.95 % below 0.5 in both, and before the change such a signal turned up too.
- [x] **10. Windows.** Longer ones waste less: with 64 frames, an eighth is done twice instead of a quarter. In the prototype, they found as many frames. But they need twice the memory, and the L3 cache has only 6 MB. Measured last, as it depends on what the steps before leave.
  *Tests:* the whole recorded pass, retunes, jumps, and how late the frames come.
  *Done:* 33 frames with margins of 3, instead of 32 with margins of 4. That is 27 new ones instead of 24, with the same memory. All variants of the table got as many frames, of 54,720 for each. Margins of 2 may be too short: in the first 720 frames at 8 dB with single samples lost, 4 were missing that all others had.

  | Frames in a window | Margin | New ones | 10 s of the pass, in 10⁹ cycles | Windows in a second |
  |---|---|---|---|---|
  | 32 | 4 | 24 | 7.6 | 17.8 |
  | **33** | **3** | **27** | **7.1** | **15.8** |
  | 48 | 3 | 42 | 6.9 | 10.2 |
  | 63 | 3 | 57 | 6.1 | 7.5 |

  The recorded pass: 342,505 frames, the same as before between 32 and 800 s. The numbers in the tests that depend on where a window ends were adapted. The test of the SNR had only two or three windows to look at, each to 0.3 dB, though a single one spreads by 0.2 to 0.27 dB, as in the original decoder. Now the average of at least seven has to be right to 0.25 dB, and each one to 1 dB.

  63 frames would save another 13 %, about 3 % of a core. But the SNR and the constellation come once for each window, and they are what the antenna is pointed by. So that is for the user to decide.
- [x] **11. The whole decoder.** Profile it again, look for what is now the largest part, and measure the recorded pass from beginning to end, in the app too. All tests, also with both sanitizers.
  *Done:* the largest routine is now the resampler of the rate conversion, with 12 % of all cycles, then the correlator and Viterbi with 9 % each. Nothing stands out any more.

  In Mcycles for 24 new frames, 56 ms of signal:

  | | Before | Now | |
  |---|---|---|---|
  | 10 dB | 85.2 | 31.5 | −63 % |
  | 5 dB | 85.2 | 31.5 | −63 % |
  | 4 dB | 121.8 | 57.3 | −53 % |
  | 10 dB with losses | 82.5 | 32.4 | −61 % |
  | 4 dB with losses | 137.7 | 69.8 | −49 % |
  | No signal | 69.2 | 3.4 | −95 % |

  The IPC stayed at 2.75 with a good signal: the work got less, rather than faster to begin.

  In the app, on the real display at 6:45 of the recorded pass, over 10 s, in % of a core. The original and the new one were run twice each, in turns:

  | | Before | Now |
  |---|---|---|
  | The two decode threads | 64.2 | 19.6 |
  | The module's thread, with the rate conversion | 5.4 | 4.4 |
  | Main thread | 8.9 | 8.1 |
  | Whole app, with one radio | 85.6 | 38.8 |

  All tests pass in the normal build. With both sanitizers, neither of which reports anything, all but two or three of `test_slice_holds_the_same_signals` pass. These record a file that plays in real time, and lose samples because this laptop is too slow for that with a sanitizer: the original code fails the same ones, in 4 of 4 runs with ThreadSanitizer and 3 of 3 with AddressSanitizer.
- [x] **12. Review** of the whole branch by the `reviewer` agent.
  *Done:* it came before step 11 was finished, and found five things. All were right, and are fixed:
  - **An impulse hid the whole signal,** since step 6. The search for the carrier takes the fourth power, so one sample that is 14 times as strong as the signal raised all lines above the threshold. With one of 20 times every 40 ms, no frame was left, where the original decoder got all. Now samples with more than 9 times the average power are limited to that. It is better than the original: that lost all frames with impulses of 200 times, and with bursts of 0.2 ms at 10 times the level. Now none and 7 % are lost. Limits of 1 to 4 times cost frames beside a spur.
  - A limit in `AhrptRecordingEndsWithTheRun` was too loose. The test now ends the run and counts exactly what has to be there.
  - The second attempt had no test: now there is one with 1 or 2 samples lost at 4.5 dB, which fails without it.
  - `LookUpBetween()` was no longer used, and four new helpers for SIMD had no test.
  - Outdated numbers and a misplaced sentence in architecture.md.

  **Looking for more of the kind** showed that step 2 had cost robustness too: beside a spur almost as strong as the signal (−2 dB at an SNR of 7 dB), three rough rounds of learning got 29 of 90 frames, and the original 89. With four it is 82, and beyond that, where the original gets few, more than it. That costs 4 % of the cycles.
  The recorded pass afterwards: 342,531 frames.

The order follows the share of the cycles at 10 dB. If a step moves the shares, the next ones are put into a new order.

## Deviations from the plan
| Step | The plan said | Done instead | Why |
|---|---|---|---|
| 2, 3 | Two steps | Done together, in one commit | Both change how the equalizer keeps its samples |
| 5 | Scores as exact as before, 1e-4 | 0.1 | Integers and the polynomial. The place of a marker still comes from floats |
| 8 | 8-bit metrics, AVX-512 | Neither | 8 bits gain too little for a second kernel, and AVX-512 would need another one, for a part that is now a tenth of the decoder |
| 10 | 64 frames in a window | 33 | The display would follow the antenna only 7 times a second |
| 2 | Learn from fewer symbols | From fewer blocks, but from every symbol in them | Fewer symbols in a block lost frames |

## Checks for the user
- [ ] Whether windows of 63 frames are worth it, see step 10.
- [ ] A live pass, on battery: the frames, the CPU, and whether the SNR and the constellation still follow the antenna well with 16 updates a second instead of 18.
- [ ] Whether `"jobs": 0` in `CMakePresets.json` should be a number: with it, a full build starts as many compilers as there are files, which ran this laptop out of memory.
