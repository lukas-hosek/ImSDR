# Airspy thread: optimization progress

The goal: less CPU time in the realtime thread `airspy usb`, with the same samples coming out of it.

**Now:** finished. The thread needs a third to a quarter of the CPU time that it did, and nothing gets lost. See the [summary](#summary).

## Test bed

- Core i7-5820K (Haswell-E, 6 cores at 3.1 to 3.6 GHz, AVX2 and FMA), governor `performance`, GCC 13.3, `-O3`
- Airspy R2 at 10 MS/s: 20 million real samples a second with 12 bits each, in 203 transfers of 98,304 samples a second
- **Live:** `imsdr_airspy_tool` receives with the real device. `perf stat` counts the CPU time of the thread for 18 s, and `perf record` says where it goes

## Hotspots

Live baseline: the thread needs **14.3 % of a core**, or 446 million cycles a second. For more than half of the cycles, the CPU is stalled.

| # | Hotspot | Share of the thread | Of a core | Result |
|---|---|---|---|---|
| 1 | `RealToIqConverter::Process`: real samples to IQ | 82.6 % | 11.8 % | 4.2x faster |
| 2 | libairspy: unpacks 12-bit samples, with scalar code | 7.9 % | 1.13 % | 8x faster, together with 3 and 4 |
| 3 | libairspy: makes them signed 16-bit samples, a second pass | 3.1 % | 0.44 % | see 2 |
| 4 | `MeasureLevel`: level at the device's converter, a third pass | 2.9 % | 0.42 % | see 2 |
| – | Kernel: waking up, context switches | 2.9 % | 0.41 % | can't be avoided: 203 transfers a second |
| – | Everything else: block pool, queues, timestamps | 0.6 % | 0.08 % | not worth it |

**Why hotspot 1 is slow:** the filter has 56 coefficients, and calculates 8 results at a time by adding up 56 products in one register. Each addition waits for the one before, which takes 5 cycles on Haswell: 56 × 5 = 280 cycles for 8 results, and 1.25 million times that a second is 10.3 % of a core. The CPU could start two such operations in each cycle.

## Optimizations

Measured with prototypes that are only in the git history now, in `tests/prototypes/airspy` of commit d5d393e: pinned to one core, 16 changing buffers of the real size, the variants take turns for 40 rounds, and the median counts. Runs differ by less than 1 %. "% of a core" is for the Airspy's 20 million samples a second.

### Hotspot 1: real samples to IQ, first round

| Variant | Cycles per sample | % of a core | Faster | Output |
|---|---|---|---|---|
| **A** Baseline | 16.80 | 9.37 | 1.00x | – |
| **B** 2 vectors of results side by side | 11.58 | 6.46 | 1.45x | identical |
| **B** 4 vectors | 9.22 | 5.14 | 1.82x | identical |
| **B** 8 vectors | 9.08 | 5.07 | 1.85x | identical |
| **B** 12 vectors | 8.96 | 5.01 | 1.87x | identical |
| **C** B with 8 vectors, in chunks that fit into the L1 cache | 8.35 | 4.66 | 2.01x | identical |
| **D** C, with each chunk cut into 8 lanes, so that all loads are aligned | 6.57 | 3.66 | 2.56x | identical |
| **E** 16-bit integers instead of floats, two coefficients at once | 5.33 | 2.98 | 3.15x | ±1 of 65,536 in places |
| **F** E with the lanes of D | 4.36 | 2.43 | 3.85x | ±1 of 65,536 in places |
| **G** Filtering through spectra, with FFTW | 5.76 | 3.23 | 2.92x | ±1 of 65,536 in places |

### Hotspot 1: real samples to IQ, second round

The best strategies, D and F, tuned step by step. The numbers are the best ones of several sizes.

| Variant | Cycles per sample | % of a core | Faster | What it showed |
|---|---|---|---|---|
| **D2** D without inner loops, fewer passes | 5.34 | 2.98 | 3.15x | The best with bit-identical output |
| **F2** One register per result, no inner loops | 5.57 | 3.11 | 3.07x | Slower: the code is too long for the CPU's cache of decoded instructions |
| **F3** Compact loops | 4.90 | 2.74 | 3.49x | Still slow: 28 % of the time goes into preparing the samples |
| **F4** One loop for everything, instead of a pass for each step | 4.03 | 2.25 | 4.26x | |
| **F5** Coefficients from a table | 4.31 | 2.40 | 3.97x | Found that GCC's "predictive commoning" uses up the registers: 6.13 with it |
| **F6** Four coefficients in each pass of the loop | **3.99** | **2.23** | **4.22x** | **The winner**: as fast as F4, with less code, and with 4 vectors it hardly depends on the compiler's options |

**The precision of F6:** where its output differs from the baseline, it is by one step of 65,536. Compared with the exact result before rounding, the error is 0.2871 steps rms instead of 0.2870 at normal levels, and 0.2939 instead of 0.2896 with the converter at its limit. One step of the Airspy's own converter is 16.

### Hotspots 2 to 4: unpacking and level

libairspy can also hand over the bytes as they come from USB, so that ImSDR can unpack them itself. This needs no change to libairspy.

| Variant | Cycles per sample | % of a core | Faster | Output |
|---|---|---|---|---|
| libairspy: unpacks, then converts, in two passes | 3.21 | 1.79 | 1.00x | – |
| **H** AVX2, 16 samples at once, in one pass | 0.43 | 0.24 | 7.6x | identical |
| **I** H, and measures the level on the way | 0.48 | 0.27 | 6.7x | identical |
| Level: baseline | 0.62 | 0.34 | 1.00x | – |
| **J** Level with integers, as a pass of its own | 0.50 | 0.28 | 1.23x | more exact in the 7th digit |

### The whole thread, from USB to IQ

| Variant | Cycles per sample | % of a core | Faster |
|---|---|---|---|
| Baseline | 20.74 | 11.60 | 1.00x |
| **K1** F6 | 7.92 | 4.41 | 2.62x |
| **K2** F6 + J | 7.80 | 4.35 | 2.66x |
| **K3** F6 + H + J | 5.06 | 2.82 | 4.10x |
| **K8** K3 in pieces that fit into the L1 cache | 4.91 | 2.74 | 4.22x |
| **K4** F6 + I | 4.61 | 2.57 | 4.50x |
| **K5** K4 in pieces that fit into the L1 cache | **4.49** | **2.50** | **4.62x** |
| **K7** One loop that does everything | 4.40 | 2.45 | 4.72x |

**The choice is K5.** K7 is 2 % faster, but would merge three routines that can be tested and understood on their own.

### From the prototype to `src/`

Written as readable code, K5 was 18 % slower at first. The CPU's counters showed why: the compiler had put the filter into the big function that calls it, ran out of registers there, and spent 25 instructions on addresses before each group of coefficients.

| Variant | Cycles per sample | % of a core | Faster | |
|---|---|---|---|---|
| K5 in `src/`, first version | 5.28 | 2.95 | 3.93x | 7.77 cycles at `-O2` |
| The three buffers at chosen distances, against clashes in the L1 cache | 5.27 to 5.32 | 2.95 | 3.93x | No difference, so it was removed again |
| Smaller pieces | 5.53 to 5.88 | 3.1 to 3.3 | 3.5 to 3.8x | Slower: each piece needs the samples before it again |
| The filter not inlined | 4.83 | 2.70 | 4.29x | |
| Four vectors written out instead of a loop, too | 4.96 | 2.78 | 4.18x | |
| The four groups of coefficients written out as well | 5.69 | 3.19 | 3.65x | GCC's "predictive commoning" again |
| The same without that optimization of GCC | **4.30** | **2.41** | **4.82x** | **The best** |
| **As it is in `src/` now**, in a class of its own | **4.36** | **2.44** | **4.76x** | 4.48 cycles at `-O2`, so the build type hardly matters |

`RealToIqFilter` is a class in a file of its own now, so that it isn't inlined, and only that file is compiled with `-fno-predictive-commoning`. Without the option it takes 5.47 cycles.

## Live, with the real Airspy

Old and new code took turns, with `imsdr_airspy_tool` at 10 MS/s.

| | Before | After | Faster |
|---|---|---|---|
| **CPU time of the thread** | **14.2 to 15.3 % of a core** | **4.7 to 4.8 %** | **3.1x** |
| The same on a core that is kept awake | 11.9 to 13.4 % | 2.9 % | 4.3x |
| Cycles per sample | 22.6 to 24.6 | 5.9 to 6.0 | 4.0x |
| Instructions per sample | 35.8 | 13.6 | 2.6x |
| In the app, with three AM radios | 12.5 to 12.8 % | 3.2 to 3.3 % | 3.9x |
| All threads of the app but the main one | 38.5 to 39.4 % | 30.2 to 32.6 % | |
| Lost samples | 0 | 0 | |

**Why the gain in time is smaller than in cycles:** the CPU now sleeps most of the time. After each sleep, a core begins with a slow clock, and a transfer is done in 0.23 ms, before the clock has gone up: 2.5 GHz on average, instead of 3.2 with the old code. An idle-priority loop on the same core keeps it awake, and then the thread needs 2.9 %. No code can change that, and it doesn't matter for losing samples. The busier the computer is, the closer it gets to the better number, as in the app.

Where the time goes now: 75 % conversion to IQ, 13 % unpacking and level, 12 % kernel and everything else.

## Correctness

- **The filter:** compared with the exact result in numpy, before rounding. The error is less than 0.75 steps of 65,536 at most, and less than 0.3 rms, where rounding alone makes 0.5 and 0.29. Q is exact.
- **Unpacking:** bit for bit the same as libairspy's, and the level is the same.
- **Real reception:** ten runs, old and new in turns. The noise floor in each 1 MHz of the span and the stations are the same within the changes from run to run, about 0.1 dB for the noise.
- **Tests:** the whole suite passes, 12 C++ programs and 586 Python tests. One was skipped, as it writes 4.4 GB. The changed parts also pass with the address and the thread sanitizer.
- **Every rate:** 8 s each at 12, 10, 6 and 2.5 MS/s, and 10 MS/s with decimation and five retunes a second, without a lost sample.
- One of the new tests failed now and then under load, because it looked at the level too early. It waits for it now, and passed 96 of 96 runs under load.

## Log

- Branch `airspy-optim` created. In the app, with three AM radios, the thread took 13.0 % of a core (`top`, 10 s).
- Profiled the thread with the real device.
- Hotspot 1: wrote the harness and 6 strategies. All give the right output: floats bit for bit, the others within the rounding of the last bit, where one step of the Airspy's own converter is 16.
- Hotspot 1: tuned the two best strategies with the CPU's counters. Settled on F6: 9.4 % of a core becomes 2.2 %.
- Hotspots 2 to 4: unpacking with AVX2 and measuring the level on the way makes them 8 times faster. Chose K5 for the whole thread.
- Wrote K5 into `src/`: new vector types in `base/Simd.hpp`, `dsp::UnpackRealSamples()`, a new `RealToIqConverter`, and `AirspySession` takes packed samples. The tests compare it with the exact result in numpy. They found a write before the start of a buffer, which is fixed.
- Closed the gap between `src/` and the prototype: the filter is a class of its own, with one compiler option. It is now 3 % faster than the prototype was.
- Live: 14.2 to 15.3 % of a core became 4.7 to 4.8 %. Found that the CPU's sleep hides a part of the gain.
- Brought `docs/` up to date.
- Last checks: the thread sanitizer, and the real Airspy at every rate. Nothing found.

## Summary

**The thread `airspy usb` needs 4.8 % of a core instead of 14.3 %, and in the app 3.3 % instead of 12.7 %.** What comes out of it is the same up to the rounding of the last bit, which is 16 times finer than the Airspy's own converter.

What made the difference, by its size:

1. **Never waiting for a sum.** The old filter added everything up in one register, so the CPU waited 5 cycles for each step. Working on four vectors of results side by side nearly halved the time.
2. **Integers with 16 bits instead of floats with 32.** The Airspy has 12 bits, so floats were a waste: twice as many samples fit into a register.
3. **Rearranging the samples first**, so that the filter only reads whole, aligned vectors from the L1 cache.
4. **Unpacking the samples ourselves.** libairspy did it one by one, then went over them again, and then we did for the level. Now it is one pass, and 8 times as fast.

What didn't help: writing out all loops, which overflows the CPU's cache of decoded instructions, FFT filtering, which was good but not as good, and choosing where the buffers lie.

**What it cost:** about 450 more lines in `src/`, most of them vector types that other DSP code can use too. The converter takes 12 bits now, so a future receiver with a 16-bit converter for real samples would need another filter.

**What is left in the app** on this computer: each AM radio takes 7 to 8 % of a core, most of it for cutting its channel out of the 10 MS/s. With three radios, that is now seven times as much as the Airspy thread.
