# Optimizing the Airspy thread: a postmortem

What made the thread that receives from the Airspy R2 slow, what was changed, and why it helps, from the order of the steps down to single instructions. The work was done on the branch `airspy-optim` in December 2026, before that on [the radio](radio-postmortem.md). How the conversion works today is in [architecture.md](../architecture.md#real-samples).

**In short:** the thread needs 3.1 times less CPU time and 4 times fewer cycles, and the samples that come out of it are the same up to the rounding of the last bit. Two things multiply to that:

- **Fewer instructions**, 2.6 times. 16-bit integers instead of floats, and one pass over the samples instead of three before the conversion.
- **More instructions per cycle**, 1.45 times. The old code mostly waited for its own additions.

The algorithm stayed: it is the same filter with the same coefficients. That is the difference to the radio, where most of the gain came from better algorithms.

## Contents

1. [Results](#results)
2. [How it was measured](#how-it-was-measured)
3. [What the thread does](#what-the-thread-does)
4. [Why the old code was slow](#why-the-old-code-was-slow)
5. [High level: fewer passes](#high-level-fewer-passes)
6. [Low level: the filter](#low-level-the-filter)
7. [Low level: unpacking and level](#low-level-unpacking-and-level)
8. [Memory and caches](#memory-and-caches)
9. [The compiler](#the-compiler)
10. [What didn't work](#what-didnt-work)
11. [Is it still the same signal?](#is-it-still-the-same-signal)
12. [Live, and the sleeping CPU](#live-and-the-sleeping-cpu)
13. [Other receivers and CPUs](#other-receivers-and-cpus)
14. [Lessons](#lessons)

## Results

The Airspy R2 at 10 MS/s sends 20 million real samples per second. All cycles here are for each of these real samples. At 3.6 GHz a core has 180 cycles for each, so 1.8 cycles are 1 % of a core.

| | Before | After | Faster |
|---|---|---|---|
| **Live: CPU time of the thread** | 14.2 to 15.3 % of a core | 4.7 to 4.8 % | **3.1x** |
| Live, on a core that is kept awake | 11.9 to 13.4 % | 2.9 % | **4.3x** |
| In the app, with three AM radios | 12.5 to 12.8 % | 3.2 to 3.3 % | **3.9x** |
| Offline, from the bytes of USB to IQ | About 19.5 cycles | 4.4 cycles | **4.5x** |

The CPU's counters for the live thread, over 18 s:

| For each sample | Before | After | |
|---|---|---|---|
| Cycles | 22.3 | 5.8 | 3.8x fewer |
| Instructions | 35.8 | 13.6 | 2.6x fewer |
| Instructions per cycle (IPC) | 1.61 | 2.33 | 1.45x more |
| Cycles in which no new instruction could be taken in | 11.8, or 53 % | 1.6, or 28 % | |
| Cache lines fetched into the L1 cache | 0.35 | 0.24 | |
| Loads that missed the L3 cache | 128 per second | 114 per second | |

### Where the cycles went

From the profiles of the live thread, scaled to the cycles above:

| Part | Before | After | Faster |
|---|---|---|---|
| Real samples to IQ | 18.4 | 4.4 | 4.2x |
| libairspy: unpacking, and making the samples signed | 2.4 | – | |
| Level at the Airspy's converter | 0.7 | – | |
| Unpacking and level in one pass | – | 0.7 | 4.2x, against both rows above |
| Kernel, waking up, queues | 0.8 | 0.7 | |
| **All** | **22.3** | **5.8** | **3.8x** |

## How it was measured

- **PC:** Core i7-5820K of 2014, Haswell-E, 6 cores, up to 3.6 GHz. It is one of the first with AVX2 and FMA, the oldest that ImSDR supports. The governor was `performance`, the compiler GCC 13.3 with `-O3`.
- **Live:** `imsdr_airspy_tool` receives with the real device. `perf stat` read the counters of the thread `airspy usb` for 18 s, and `perf record` told where the time went. Old and new code took turns.
- **Offline:** all variants of a routine ran in one program, pinned to one core. They took turns, usually for 40 rounds, and the median counts, so that whatever else the PC does hits all of them alike. The middle half of the rounds usually differed by less than 0.5 %.
- **Input that changes:** 16 buffers of the size of a real transfer, 98,304 samples, together more than the L2 cache. A single small buffer would measure a cache that the app doesn't have.
- **Cycles, not time,** as the clock changes all the time. What this hides is in [Live, and the sleeping CPU](#live-and-the-sleeping-cpu).
- **Not counted:** the use of each port, and the loads that crossed a cache line in the old code. Where this document explains something with them, it is a calculation.

The prototypes of all variants are in the git history, in `tests/prototypes/airspy` of commit `d5d393e`. The progress board with all tables is `airspy-optimization-progress.md` in commit `9b6dc60`.

## What the thread does

The Airspy has a single converter with 12 bits, and sends real samples. ImSDR needs IQ. For each transfer, 203 times a second:

1. **Unpack:** USB carries 8 samples in 12 bytes. They become 16-bit integers with a sign.
2. **Measure the level,** for the ADC meter.
3. **Shift the spectrum by a quarter of the rate:** multiply by 1, i, −1, −i, … This makes the even samples real and the odd ones imaginary.
4. **Filter and halve the rate.** A half-band filter removes the mirror image. It has 56 different coefficients that aren't zero, each for two samples, plus the middle one. Because of step 3, Q needs only the middle one: it is just delayed. All of the arithmetic is for I.

libairspy did step 1, in the same thread, before it called ImSDR.

## Why the old code was slow

82.6 % of the thread's cycles were in the conversion to IQ, and nearly all of these in this loop:

```cpp
base::Float8 real;
for (size_t k = 0; k < coefficientCount; ++k)
{
	const base::Float8 pair = base::Float8::Load(middle - 1 - k) + base::Float8::Load(middle + k);
	real = MultiplyAdd(pair, base::Float8(_coefficients[k]), real);
}
```

It used AVX2, and even made use of the filter's symmetry, so it wasn't naive.

**1. It waited for its own additions.** Each round needs `real` from the round before, and on Haswell a multiplication with addition (FMA) takes 5 cycles. In these 5 cycles the CPU could begin 10 FMAs, but gets one.

This can be calculated: 56 rounds of 5 cycles are 280 cycles, for 8 results or 16 samples. That makes 17.5 cycles per sample. Measured were 16.8 for the whole conversion. It is a little less because the CPU already begins with the next results while the last additions are still going on.

The IPC fits, too. A round has 8 instructions, and 8 in 5 cycles are 1.6. The counters said 1.61 for the whole thread, and that no new instruction could be taken in during 53 % of the cycles: the CPU's buffers were full of instructions that waited.

**2. Nearly half of the loads crossed a cache line.** The filter slides over its samples in steps of 4 bytes and loads 32 at a time. By calculation, 7 of 16 such loads touch two cache lines, and those count twice.

**3. Floats were a waste.** The samples have 12 bits, a float has 24 for its digits. A vector holds 8 floats, but 16 integers of 16 bits.

**4. Each step went over the whole transfer.** Unpack, make signed, measure, split into even and odd, filter: five passes, each over 200 to 400 KB. The L2 cache has 256 KB, so every pass had to fetch its samples again from the L2 or L3 cache.

**5. libairspy unpacked in two passes,** the second one only to make the samples signed. Its package is built for any 64-bit CPU, so the compiler could only use SSE2, with vectors of 16 bytes and without the instruction that shuffles single bytes.

The caches were *not* the main problem. The L3 cache missed 128 loads in a second, which is nothing, and 0.35 lines per sample for the L1 cache are what a calculation from the code gives for five passes, 0.34.

## High level: fewer passes

### ImSDR unpacks the samples itself

[AirspyLibrary.cpp](../../src/modules/sources/airspy/AirspyLibrary.cpp), [AirspySession.cpp](../../src/modules/sources/airspy/AirspySession.cpp)

With the sample type `AIRSPY_SAMPLE_RAW`, libairspy hands over the bytes as they came from USB. This needs no change to libairspy, and the device gets the same commands. The samples arrive at the new `IAirspyReceiver::ReceivePacked()`. Firmware that can't pack still delivers 16-bit samples to `Receive()`, and both share all the rest in `AirspySession::TakeTransfer()`.

It was 11 % of the thread. After the filter had become four times faster, it would have been about a third.

### The level is measured on the way

Unpacking has every sample in a register anyway. To square and add it there costs 0.05 cycles. A pass of its own costs 0.50, even with the better code: most of it is loading the samples again.

### In pieces that stay in the L1 cache

A transfer is now cut into pieces of 12,288 samples, 24 KB. Each one is unpacked, measured and converted before the next one begins.

### All steps together

| From USB to IQ | Cycles | Faster |
|---|---|---|
| Before | About 19.5 | |
| With the new filter only | About 6.7 | 2.9x |
| Own unpacking, and a separate pass for the level | 5.06 | 3.9x |
| The level measured while unpacking | 4.61 | 4.2x |
| In pieces | 4.49 | 4.3x |
| One loop that does everything | 4.40 | 4.4x |
| **In `src/`, after more tuning** | **4.36** | **4.5x** |

The first two rows are corrected by calculation, see [below](#low-level-unpacking-and-level).

One loop for everything was 2 % faster than the row above it. It would have merged three routines that can be understood and tested one by one, so it wasn't used.

### Skipping costs nothing

If nobody can take a block, only the filter's memory of the last samples has to be right. The old `Skip()` split the whole transfer into even and odd samples for that. The new one copies the last 224 samples.

## Low level: the filter

[RealToIqFilter12Bit.cpp](../../src/dsp/RealToIqFilter12Bit.cpp), [RealToIqConverter12Bit.cpp](../../src/dsp/RealToIqConverter12Bit.cpp). On the branch, the two classes were called `RealToIqFilter` and `RealToIqConverter`.

Each row builds on the one above it:

| The conversion alone | Cycles | Faster | This step |
|---|---|---|---|
| Before | 16.80 | | |
| Four vectors of results side by side | 9.22 | 1.8x | 1.8x |
| Eight, in pieces that fit into the L1 cache | 8.35 | 2.0x | 1.1x |
| Samples rearranged, so that every load is aligned | 6.57 | 2.6x | 1.3x |
| 16-bit integers instead of floats | 4.36 | 3.9x | 1.5x |
| One loop instead of several, with less overhead | 3.99 | 4.2x | 1.1x |

### Several vectors of results side by side

If the CPU waits 5 cycles for a sum, it can work on other sums in the meantime. So the loop over the coefficients adds up several vectors of results at once, none of which needs another one:

| Vectors of floats | Cycles |
|---|---|
| 1 | 16.80 |
| 2 | 11.58 |
| 4 | 9.22 |
| 8 | 9.08 |
| 12 | 8.96 |

From 4 on it hardly gets better. The waiting is gone, and the next limit is loading the samples, often across cache lines.

### Rearranged samples: a lane for each part

A filter needs each sample next to its neighbours, at every distance. With 8 neighbours in one vector, the next result needs the vector one sample further, and that isn't aligned.

So a piece is cut into 8 parts of 768 pairs of samples, and each lane of a vector gets its own part:

```
            lane 0   lane 1   lane 2   …   lane 7
vector 0    p0       p768     p1536    …   p5376
vector 1    p1       p769     p1537    …   p5377
vector 2    p2       p770     p1538    …   p5378
```

One step in time is now one whole vector. Everything that the filter loads is aligned, so nothing crosses a cache line: 0.016 loads per sample still do, against about 3 by calculation before. A vector gives 8 results for 8 different places, and the results are put back in order at the end.

The price is turning 8 x 8 pairs around, before and after the filter (`TransposePairs()`), and that each part needs the 112 pairs before it again. For a part of 768 that is 15 % more to rearrange, but nothing more to filter.

### 16-bit integers

`vpmaddwd` multiplies 16 pairs of 16-bit integers and adds up two neighbouring products each. So it does the work of two FMAs with floats, for the same 8 results.

- **The symmetry still works.** Two samples that share a coefficient are added first. Each has 12 bits, so the sum has 13 and fits into 16. This is why the converter takes **12 bits at most**, which its name says now.
- **It takes two coefficients at once,** so it needs neighbouring samples side by side. The samples are stored three times: each even sample with the one after it, each with the one before it, and the pairs as they came, for Q.
- **The waiting is gone by itself.** An addition of integers takes 1 cycle instead of 5, and the slow multiplication isn't part of the chain. Several vectors at once are still better, because they share the coefficients and the counting of the loop: 4.88 cycles with 2 vectors, 4.15 with 4, 4.16 with 8.
- **The drawback:** Haswell can begin only one such multiplication per cycle, against two FMAs. The filter needs 1.9 for each sample, so it can't get faster than 1.9 cycles.

### Coefficients with different scales

A coefficient with 16 bits would be too coarse: rounding errors would fill up the filter's stopband. But most of the coefficients are small. The smaller they are, the finer their scale can be:

| Coefficients, from the middle outwards | Scale |
|---|---|
| 1 to 4 | 2^15, and once more for what is left over, at 2^30 |
| 5 to 16 | 2^18 |
| 17 to 56 | 2^20 |

At first, there was a sum for each scale. Now the sum begins with the finest one and is shifted down before each coarser group, so that **one register per result** is enough. With 16 registers in all, this matters as much as the arithmetic.

The error before rounding is 0.2871 steps of the 16-bit result rms, against 0.2870 with floats. One step of the Airspy's own converter is 16 of these.

### One loop

The first versions had a pass for each step: load and shift, turn around, build the pairs, filter, put back. The profile showed 28 % of the time in building the pairs, which mostly means storing and loading again. Now one loop does all of it for 8 steps in time, and the filter finds what was just made.

What is left is close to what the CPU can do. The finished filter executes about 670 instructions for 64 samples, or 10.5 for each. Haswell can begin 4 in each cycle, so it needs at least 2.6 cycles per sample. Rearranging, unpacking and the level make up most of the rest of the 4.36.

## Low level: unpacking and level

[SampleConversion.cpp](../../src/dsp/SampleConversion.cpp), and `Shorts16::LoadPacked12()` in [Simd.hpp](../../src/base/Simd.hpp)

The samples are a stream of bits, in 32-bit words whose bytes are the other way round. For 16 samples from 24 bytes:

1. One shuffle brings the two bytes that contain a sample into its 16 bits, for all 16 at once. The table of places is calculated when compiling.
2. Half of the samples are 4 bits too high. A shift and a blend put them right, and a mask removes the bits of the neighbours.
3. Subtract 2048, as the converter's numbers have no sign.
4. Square and add with one `vpmaddwd`, and keep the highest amount, for the level. After 2048 samples the sums move to 64 bits, before they could overflow.
5. Shift up by 4 bits, to the full scale of 16 bits.

| | Cycles | Faster |
|---|---|---|
| libairspy: unpack, then make signed | 2.0 | |
| The same in one pass with AVX2 | 0.43 | 4.7x |
| **That, with the level** | **0.48** | **4.2x** |
| The old level alone, with floats | 0.62 | |
| The level alone, with integers | 0.50 | 1.2x |

The 2.0 cycles are those of the installed package. The prototypes used a copy of libairspy's code instead, which took 3.21, and so the progress board says 20.74 cycles for the whole thread, and 4.8x. A review found that the compiler had made SSE2 code of the original, but hardly any of the copy. The live results aren't affected, as they always had the real library.

## Memory and caches

Each sample was, and is, written about five times its size, 10 bytes in all steps together. What changed is where:

| | Before | After |
|---|---|---|
| Passes over a whole transfer | 5 | 1, piece by piece |
| Largest buffer between two steps | 393 KB, more than the L2 cache | 83 KB |
| Cache lines into the L1 cache, by calculation | 0.34 per sample | 0.19 |
| The same, measured live | 0.35 | 0.24 |

- **The filter's three buffers have 83 KB,** more than the L1 cache with its 32 KB. But the filter only looks back over the last 112 vectors, at most 11 KB in all three. So every line comes into the L1 cache once, and stays as long as it is needed.
- **Smaller pieces are slower.** Pieces of 12,288, 6144, 4096 and 3072 samples took 5.30, 5.53, 5.85 and 5.88 cycles in the first version for `src/`. Each part needs its 112 pairs of history again, which is 15 % of the longest parts, but 58 % of the shortest.
- **The gain is small:** 3 % for the whole thread, and 8 % for the filter with floats. The CPU fetches samples that are read in order ahead of time, so it seldom waits for them.

## The compiler

The prototype took 4.49 cycles from USB to IQ. The same algorithm, written as readable code in `src/`, took 5.28, and 7.77 with `-O2`. The counters for both, from runs of their own:

| For each sample | `src/`, first version | Prototype |
|---|---|---|
| Cycles | 5.21 | 4.54 |
| Instructions | 15.4 | 14.7 |
| IPC | 2.96 | 3.23 |
| Cycles in which the buffer for stores was full | 0.52 | 0.07 |
| Loads that seemed to depend on a store 4 KB away | 0.16 | 0.10 |
| Cache lines into the L1 cache | 0.24 | 0.23 |
| Loads across a cache line | 0.016 | 0.017 |
| Branches guessed wrong | 0.0009 | 0.0006 |
| Micro-operations from the slow decoder | 0.03 | 0.05 |

So it was neither the caches nor the branches. The profile of the single instructions showed the reason: GCC had put the filter into the big function that calls it, and ran out of registers there. It kept addresses on the stack, and spent 25 instructions on them before each of the four groups of coefficients. These stores probably also filled the buffer.

| | Cycles | |
|---|---|---|
| First version | 5.28 | 7.77 with `-O2` |
| The filter as a function of its own, not inlined | 4.83 | |
| Its four vectors written out by a fold expression | 4.96 | |
| The four groups known when compiling, too | 5.69 | Worse at `-O3`, but best at `-O2` |
| **That, without "predictive commoning"** | **4.30** | |
| **In `src/`, in a class of its own** | **4.36** | 4.48 with `-O2` |

**Predictive commoning** is an optimization that GCC does at `-O3`. It sees that the next round of a loop loads some of the same vectors again, and keeps them in registers instead. Here that saves cheap loads and uses up the registers, so the running sums go to memory and back in every round. In one prototype it cost 6.13 instead of 4.31 cycles, and in `src/` 5.47 instead of 4.36.

`RealToIqFilter12Bit` is therefore a file of its own: it isn't inlined, and only this file is compiled with `-fno-predictive-commoning`. The option hangs on the file's name in `src/dsp/CMakeLists.txt`. If it gets lost, nothing fails, but the way from USB to IQ becomes a quarter slower.

**Four vectors, not eight.** With 8 the best prototype was 1 % faster, 3.99 instead of 4.03, but it depended on the options: 4.96 with predictive commoning and 5.15 with `-O2`, against 4.29 and 4.40 with 4 vectors.

## What didn't work

| Tried | Result |
|---|---|
| Filtering by multiplying spectra, with FFTW | 5.76 cycles: 2.9 times faster than before, but not as fast as 3.99. Half of this filter's coefficients are zero, and Q needs none of them, which an FFT can't use. |
| Writing out all loops | 5.57 to 6.25 instead of 4.36 cycles, see below |
| Placing the buffers so that no load seems to depend on a store | No difference, or slower. Tried twice. |
| Compact loops alone | About 5.0. It needed the single loop as well. |
| Floats, tuned in the same way | 5.34, exactly the same output as before. The best choice if there were more than 12 bits. |
| One loop for unpacking, level and filter | 2 % faster, and not worth it |

**Writing out all loops** was the most instructive mistake. The short loops looked expensive, as the CPU guesses their ends wrong. Without any loops there would be nothing to guess. It became slower, and the counters said why:

| Prototype with | Cycles | IPC of the filter | Micro-operations from the slow decoder |
|---|---|---|---|
| Loops, 4 vectors | 4.38 | 3.0 | 6 % |
| No loops, 4 vectors | 5.70 | 2.2 | 21 % |
| No loops, 8 vectors | 6.25 | 2.0 | 66 % |
| No loops, floats, 8 vectors | 5.34 | 2.0 | 60 % |

(The IPC and the shares come from samples of the counters, so they are rough.) A CPU keeps the instructions that it has decoded in a small cache. A loop that fits in there runs at full speed. Code that is too long has to be decoded again each time, and the decoder is slower than the rest of the CPU. The final loop is compact, and hardly anything comes from the slow decoder.

**Two more explanations that were wrong:**

- **"Loads wait for stores 4 KB away."** The CPU compares only the lowest 12 bits of addresses at first, so it can mistake two places for the same one. The counter for this was high in the slow variants. But buffers at carefully chosen distances were no faster.
- **The same again in `src/`.** The buffer for stores was full seven times as often as in the prototype, and one of the buffers in memory lay elsewhere. Eight other places took 5.27 to 5.32 cycles, all the same. The profile then showed that the innermost loop was fine, and that the time went into the code around it.

**Three mistakes in measuring:** one variant that was timed while something else was being compiled took 15 instead of 8 cycles. And the converter was first measured alone, with samples from the L3 cache, although it gets them from the L1 cache in the thread. The third is the copy of libairspy's code, which was slower than the library itself.

## Is it still the same signal?

- **The filter, against numpy:** compared with the exact result before rounding, the error stays below 0.75 steps of 65,536 in the tests, and below 0.3 rms. Samples that jump between the extremes at random reach 0.76. Rounding alone makes 0.5 and 0.29. Q is exact.
- **Old and new differ** in 801 of 147,456 numbers, for noise at a normal level, and by one step only.
- **Unpacking:** bit for bit the same as libairspy's.
- **Real reception:** ten runs, old and new in turns. The noise in each 1 MHz of the span, and the stations, agree within the changes from run to run, about 0.1 dB.
- **Every rate:** 12, 10, 6 and 2.5 MS/s, and 10 MS/s with decimation and five retunes a second. No sample was lost.
- **Tests:** the whole suite passes, and the changed parts also with the address and the thread sanitizer.

**What went wrong on the way:**

- **A write in front of a buffer.** The first vector of the history also stored its neighbour, one place before the memory began. The prototype had left that out. The tests found it at once, as the program crashed. There is room for that vector now.
- **Tests that needed 16 bits.** Their signals had more than the 12 bits that the filter takes, or a noise limit that only 16 bits can reach. Now they use 12 bits, as the device does.
- **A test that failed now and then under load,** in 9 of 36 runs, because it read the level too early. It waits for it now, and passed 96 of 96.

## Live, and the sleeping CPU

The thread needs 3.8 to 4 times fewer cycles, but only 3.1 times less time. The clock is the reason:

| | % of a core | Clock | Cycles per sample |
|---|---|---|---|
| Before | 14.2 and 15.3 | 3.2 GHz | 22.6 and 24.6 |
| Before, on a core that is kept awake | 11.9 and 13.4 | 3.5 GHz | 20.6 and 23.2 |
| After | 4.7 and 4.8 | 2.5 GHz | 5.9 and 6.0 |
| After, on a core that is kept awake | 2.9 | 3.4 GHz | 4.9 |

A transfer arrives every 4.9 ms. It took 0.70 ms, and now takes 0.24 ms. In between the core sleeps, and after each sleep it begins with a slow clock. The work is now done before the clock has gone up. For 8 % of the thread's time, the core doesn't even run yet.

To check this, a loop with the lowest priority kept the same core busy, so that it never slept. The time fell from 4.8 to 2.8 %, with the same code.

No code can change that, and it doesn't matter: samples aren't lost because of it, and the busier the computer is, the closer it gets to the better number. In the app with three radios it was 3.2 to 3.3 %.

Even awake, a live sample takes 4.9 cycles instead of the 4.4 offline. About 0.7 cycles were there before as well: the kernel, which wakes the thread 203 times a second, and the queues. A faster filter can't make them smaller. In a live sample, 75 % are now the conversion, 13 % unpacking and level, and 12 % this rest.

## Other receivers and CPUs

**A faster receiver** with real samples would gain as much. The pieces have a fixed size, so more samples only mean more pieces. This was measured later, with buffers of growing size:

| Input and output together | Cycles | One core manages |
|---|---|---|
| 0.05 MB | 4.26 | 823 MS/s |
| 6 MB, from the L3 cache | 4.33 | 797 MS/s |
| 400 MB, from the main memory | 4.53 | 785 MS/s |

**More than 12 bits** are the real limit. The filter would still run, but drop the lowest bits. A converter for 14 or 16 bits needs the version with floats, at about 5.3 cycles.

**Sampling the antenna directly,** without a tuner, needs other signs in the shift: the Airspy's tuner delivers the spectrum mirrored, and the conversion turns it upright.

**Other CPUs:** only this one was measured. On the development PC, a Ryzen 9 9950X3D, the old conversion and level took 3.4 % of a core. What to expect there:

- Fewer passes and 16-bit integers are less work everywhere.
- The old loop would wait there too, a little less: an FMA takes 4 cycles instead of 5.
- Loads across cache lines should matter less.
- The options and the number of vectors were tuned for GCC 13 as much as for Haswell. `imsdr_benchmark` shows whether another compiler does as well: "real samples to IQ" was 2.2 % of a core here, against 9.7 % before.

**What it cost:** about 450 more lines in `src/`. Most of them are vector types for integers in `base/Simd.hpp`, which other code can use too.

## Lessons

1. **Calculate first.** 56 coefficients, 5 cycles each: that explained the time of the old filter before anything was changed, and said that at least a factor of two was there.
2. **Look at the numbers' real size.** The largest single step after the waiting came from noticing that the samples have only 12 bits.
3. **Arrange the data for the filter, not the filter for the data.** Turning everything around twice costs less than loads that aren't aligned.
4. **Registers are the scarcest thing.** One sum per result, four vectors instead of eight, a function of its own, and the compiler option are all about having only 16 of them.
5. **Counters show symptoms.** The buffer for stores was full, but the reason was the stack. Test an explanation before building on it. Three of them were wrong here.
6. **Shorter code can beat code without branches.** What doesn't fit into the cache for decoded instructions is slow.
7. **Measure the finished code again,** in the place where it runs. It was 18 % slower than its prototype, and in the end 3 % faster.
8. **Compare cycles *and* time.** A thread that got faster sleeps more, and then runs with a slower clock.

**What would be next:** nothing here. With the filter this close to what the CPU can do, the thread was no longer what costs the most: on this PC, each AM radio took 7 to 8 % of a core. That led to [the radio](radio-postmortem.md).
