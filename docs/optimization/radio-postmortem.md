# Optimizing the radio: a postmortem

What made ImSDR's radio threads slow, what was changed, and why it helps, from the algorithms down to single instructions. The work was done on the branch `radio-optim` in December 2026. How the blocks work today is in [architecture.md](../architecture.md#filters-and-rates).

**In short:** a radio needs 3.9 times less CPU time in WFM and 5 to 9 times less in the other modes, at 10 MS/s and with the same audio. Two things multiply to that:

- **Fewer instructions**, 2.8 to 5.4 times. Better algorithms, and nothing calculated that is thrown away later.
- **More instructions per cycle**, 1.4 to 1.7 times. The old code mostly waited for its own results.

## Contents

1. [Results](#results)
2. [How it was measured](#how-it-was-measured)
3. [What the CPU can do](#what-the-cpu-can-do)
4. [Why the old code was slow](#why-the-old-code-was-slow)
5. [High level: less to calculate](#high-level-less-to-calculate)
6. [Low level: more per cycle](#low-level-more-per-cycle)
7. [Memory and caches](#memory-and-caches)
8. [The compiler and the library](#the-compiler-and-the-library)
9. [What didn't work](#what-didnt-work)
10. [Is it still the same radio?](#is-it-still-the-same-radio)
11. [Live](#live)
12. [Other CPUs](#other-cpus)
13. [Lessons](#lessons)

## Results

One radio, alone on a core. All cycles are for each sample of the DSP stream that the radio gets. At 10 MS/s and 3.6 GHz, a core has 360 cycles for each sample, so 3.6 cycles are 1 % of a core.

| Mode, 10 MS/s | Cycles | Faster | Instructions | Fewer | IPC | Higher |
|---|---|---|---|---|---|---|
| WFM, stereo with RDS | 27.5 → 7.1 | **3.9x** | 46.1 → 16.3 | 2.8x | 1.67 → 2.30 | 1.4x |
| NFM | 36.9 → 4.0 | **9.3x** | 52.4 → 9.7 | 5.4x | 1.42 → 2.44 | 1.7x |
| AM | 20.8 → 3.8 | **5.4x** | 34.4 → 9.6 | 3.6x | 1.66 → 2.51 | 1.5x |
| USB, LSB | 20.7 → 3.9 | **5.3x** | 34.3 → 9.7 | 3.5x | 1.66 → 2.50 | 1.5x |
| CW | 30.1 → 3.7 | **8.1x** | 44.2 → 9.2 | 4.8x | 1.47 → 2.48 | 1.7x |

IPC is the number of instructions finished in each cycle. "Faster" is "fewer" times "higher".

| Mode | 2.4 MS/s: cycles | IPC | 20 MS/s: cycles | IPC |
|---|---|---|---|---|
| WFM | 70.6 → 21.3 (**3.3x**) | 1.73 → 2.33 | 19.9 → 5.5 (**3.7x**) | 1.69 → 2.34 |
| NFM | 111.4 → 8.4 (**13.2x**) | 1.35 → 2.23 | 24.6 → 3.4 (**7.3x**) | 1.49 → 2.11 |
| AM | 48.9 → 7.9 (**6.2x**) | 1.56 → 2.33 | 16.8 → 3.3 (**5.1x**) | 1.65 → 2.16 |
| USB | 48.2 → 8.2 (**5.9x**) | 1.57 → 2.29 | 16.8 → 3.3 (**5.1x**) | 1.66 → 2.17 |
| CW | 82.7 → 7.5 (**11.0x**) | 1.41 → 2.27 | 20.8 → 3.2 (**6.5x**) | 1.58 → 2.17 |

At a low rate, most of the work is on the channel, whose rate is always the same. So its filters count more there, and those became faster than anything else. At 20 MS/s the IPC of the narrow modes is lower, probably because most of what is left is the first filter, which reads samples that aren't in the fast caches.

Four and six radios at once, each on a core of its own, need the same cycles as one alone. They don't compete for the L3 cache or the memory.

### Where the cycles of WFM went

Calculated from the measurements of the single blocks, for each sample at 10 MS/s. The channel has 384,000 samples per second, so one cycle there counts as 0.038 here. The old filter of the audio wasn't measured alone: its cycles come from its share in the profile. "The rest" is what is left to the total.

| Part | Before | After | |
|---|---|---|---|
| Shift and decimation by 16 | 12.0 | 3.3 | One pass at the full rate instead of three |
| Resampler, to 384 kHz | 4.2 | 1.2 | 110 → 30 cycles per result |
| The filter of the audio | 3.8 | 0.5 | Decimates by 4 first |
| The filter of the channel, 69 coefficients | 3.5 | 0.6 | 90 → 14.8 cycles per sample |
| Stereo decoder | 0.6 | 0.2 | 16.9 → 6.2 cycles per sample |
| The rest: FM demodulator, RDS, pilot loop, de-emphasis | 3.4 | 1.3 | |
| **All** | **27.5** | **7.1** | |

## How it was measured

- **PC:** Core i7-5820K of 2014, Haswell-E, 6 cores, up to 3.6 GHz. It is one of the first with AVX2 and FMA, the oldest that ImSDR supports. The governor was `performance`.
- **Cycles and instructions** come from the CPU's own counters through `perf_event_open`, without the kernel's part. Unlike time, cycles hardly depend on the clock, which changes all the time.
- **Variants take turns** for 30 to 200 rounds on one pinned core, and the median counts. So whatever else the PC does hits all of them alike.
- **Input that changes:** the blocks lie in a buffer larger than the L2 cache, as those of the real pool do. A benchmark that uses one small block again and again would measure a cache that the app doesn't have.
- **Whole radios** ran over a synthetic band with nine FM stations in stereo with RDS, an AM carrier and noise. Then four real radios ran behind the Airspy R2.
- **Not counted:** the misses of each cache level, split loads and the use of each port, for the old and the new code. Where this document explains something with them, it says how it was concluded.

The prototypes of all variants are in the git history, in `tests/prototypes/radio` of commit `d3c8773`.

## What the CPU can do

A vector has 32 bytes: 8 floats, or 4 complex samples. An FMA is one instruction that multiplies and adds, `a * b + c`.

**Measured** on this CPU:

| | Cycles |
|---|---|
| One FMA, with 10 of them on their way at once | 0.5 |
| The same, with one of the numbers from the L1 cache | 0.64 |
| The same, if every other load crosses a cache line | 1.28 |
| One FMA that needs the result of the one before | 5 |
| Load and store one vector within the L1 cache | 1.6 to 2 |
| A load that crosses a page of 4 KB | About 36 |
| Only reading a block from the L3 cache, for each sample | 0.77 |

**Known of the architecture**, not measured here:

| | Haswell |
|---|---|
| Instructions started in each cycle | 4 at most |
| FMAs and multiplications | 2 per cycle, on ports 0 and 1 |
| Additions of floats | 1 per cycle, on port 1 |
| Shuffles, which move numbers within a vector | 1 per cycle, on port 5 |
| Loads and stores | 2 loads and 1 store per cycle |
| Vector registers | 16 |
| Caches | 32 KB L1 and 256 KB L2 for each core, 15 MB L3 for all |

The most important line is the one with 5 cycles. Two FMAs can begin in each cycle and each takes 5, so **10 must be on their way at once** to keep the CPU busy, and none of them may need the result of another one.

## Why the old code was slow

It used SIMD everywhere, so it wasn't naive. But it left most of the CPU unused.

**1. It waited for its own additions.** This was the filter:

```cpp
for (size_t i = 0; i < length; ++i)
{
	const base::Float8 values = base::Float8::Load(&_samples[position + i]);
	real = MultiplyAdd(values, base::Float8(_real[i]), real);
	imaginary = MultiplyAdd(values, base::Float8(_imaginary[i]), imaginary);
}
```

Each round needs `real` and `imaginary` from the round before, so a round takes 5 cycles, however fast everything else is. In these 5 cycles the CPU could do 10 FMAs, but gets 2: a fifth of what it can do. A round makes a part of 4 results, so the time can be calculated:

| Coefficients | 5 cycles x coefficients / 4 | Measured |
|---|---|---|
| 69 | 86 | 90 |
| 827 | 1034 | 1131 |
| 2477 | 3096 | 3353 |

So the waiting explains nearly all of it. The caches had little to do with it. The resampler and the half-band filters had the same problem.

**2. It touched every sample too often.** At the full rate there were three passes: shift, sort into even and odd samples, filter. Each one loaded and stored everything again. The filters were so short that sorting cost as much as filtering.

**3. It calculated what wasn't needed.** Every filter was complex, although most of them have real coefficients. The filter of WFM's audio ran at 384 kHz to give 48 kHz. The decimation suppressed frequencies that a later filter removes anyway.

**4. Some of it worked on one number at a time:** the FFT, the stereo decoder, the tone squelch and all magnitudes.

The share of each block in a radio's cycles, before:

| Block | WFM | NFM | AM | USB | CW |
|---|---|---|---|---|---|
| `FirFilter` | 13 % | 59 % | 26 % | 26 % | 56 % |
| `HalfbandDecimator` | 40 % | 27 % | 46 % | 46 % | 32 % |
| `Resampler` | 29 % | 2 % | 3 % | 3 % | 2 % |
| `FrequencyShifter` | 8 % | 6 % | 9 % | 11 % | 7 % |
| `StereoDecoder` with its loop | 6 % | – | – | – | – |
| `Fft` and `SlidingMinimum` | – | – | 10 % | 10 % | – |
| `ToneSquelch` | – | 5 % | – | – | – |

## High level: less to calculate

### Long filters multiply spectra

[FastConvolver.cpp](../../src/dsp/FastConvolver.cpp)

The filters for CW, and for NFM's audio, have about 2500 coefficients. Done directly, each sample costs 2500 complex multiplications. In the spectrum, a filter is a single multiplication for each bin.

The usual way, overlap-save, collects a block of samples first, and that delays the signal. Here the filter is cut into at most 12 parts:

- The older parts work on blocks that are complete. Their spectra are kept, multiplied by those of the coefficients, and added up once for each block.
- The newest block isn't full yet. It is filled up with zeros and transformed again whenever samples come. That is some work done twice, but **nothing has to wait**, so the signal isn't delayed.

| Coefficients | Before | After | Faster |
|---|---|---|---|
| 827, for AM and SSB | 1131 | 45 | **25x** |
| 2477, for CW | 3353 | 67 | **50x** |

It is also more exact, −135 instead of −121 dB, as fewer rounding errors add up. From about 100 coefficients on it is faster than the direct form, so `FirFilter` chooses by length.

This is the main reason why NFM and CW gain the most.

### The first filter divides by 8 at once

[DecimationFilter.cpp](../../src/dsp/DecimationFilter.cpp), [Decimator.cpp](../../src/dsp/Decimator.cpp)

A chain of half-band filters, each of which halves the rate, looks cheap: half of the coefficients are zero. But the first stages see every sample, and each needs its own pass. One filter that divides by 8 makes a single pass, and calculates only every eighth result.

The steps for WFM at 10 MS/s: by 8 with 36 coefficients, then a half-band filter by 2. The narrow modes: by 8 with 24 coefficients, by 4 with 16, then two half-band filters.

### Free gaps

[FilterDesign.cpp](../../src/dsp/FilterDesign.cpp)

If the rate is divided by 8, only certain frequencies end up on the channel: narrow bands around 1/8, 2/8, 3/8 and 4/8 of the input's rate. Only these have to be suppressed. What lies between them lands beside the channel, and a later filter takes it away.

A normal low-pass suppresses all of it and needs 60 coefficients. `DesignDecimation()` finds the shortest filter that suppresses just those bands by 84 dB, by least squares: 36 coefficients. The gaps have a tiny weight, so that the filter never amplifies there.

### The shift is inside the filter

Moving a radio to 0 Hz means multiplying each sample by a turning complex number. That was a pass of its own at 10 MS/s.

Turning the samples and then filtering gives the same as filtering with turned coefficients, and turning the results. So the coefficients are turned once, when the frequency changes, and `FrequencyShifter` works on an eighth of the samples. The filter becomes complex, which costs twice the FMAs, but a whole pass with its loads and stores is gone.

Shift and decimation, from the L3 cache, in cycles per sample of the prototypes:

| Variant | Cycles | Faster |
|---|---|---|
| Before: shift, then half-band filters | 12.0 | |
| The same with more sums side by side, and without the last half-band stage | 8.3 | 1.4x |
| Shift, one filter by 8 with 60 coefficients, a half-band filter | 5.2 | 2.3x |
| With free gaps, 36 coefficients | 4.5 | 2.7x |
| **With the shift inside** | **3.0** | **4.0x** |

Better instructions alone would have brought 1.4x. The rest is the algorithm.

### The channel's rate stays higher before the resampler

WFM used to decimate by 32 and now stops at 16. The last half-band stage was the steepest and so the most expensive one. Without it, the resampler's filter may fall off more slowly, and has 40 coefficients instead of 56. Two blocks became cheaper by leaving something out.

### WFM's audio

[WfmDemodulator.cpp](../../src/dsp/WfmDemodulator.cpp)

The audio ends at 15 kHz, and the pilot tone at 19 kHz must go. The length of a filter depends on how narrow the step between the two is, compared with the sample rate. At 384 kHz that takes about 520 coefficients, at 96 kHz only about 130. So a cheap decimation by 4 comes first: 12.1 instead of 23.8 cycles per sample, on top of the faster resampler.

### The FFT

[Fft.cpp](../../src/dsp/Fft.cpp)

The old one was the textbook form: radix 2, one value at a time, and at first every value moves to its bit-reversed place. The new one:

- **Radix 4:** a step does the work of two, so there are half as many passes over the memory: 5 instead of 10 for 1024 values.
- **Stockham:** each step reads one buffer and writes another, and the values end up in the right order by themselves. No sorting, and all steps but the first handle neighbours, which suits SIMD.
- **4 complex values at once.** Only in the first step do values have to change places between vectors.
- **No division by the size.** Whoever needs it puts it into a factor that is multiplied anyway.

162 → 4.7 cycles for each value of a transform of 1024: **34 times faster**. FFTW took 5.0 in the comparison. Why the old one was quite so slow wasn't examined, as it was replaced and not tuned.

The notch, the noise reduction and the IQ balancer's estimate use the same FFT and got this for free.

### The tone squelch without sines

[ToneSquelch.cpp](../../src/dsp/ToneSquelch.cpp)

It compares the signal with 51 tones, 1200 times a second. For each tone it calculated a sine and a cosine, a remainder and a magnitude in double precision: 11,775 cycles for all tones, about 230 for each.

Now an oscillator turns by one complex multiplication, for 8 tones at once. Rounding would change its length over time, so each step ends with one step of Newton's method for `1 / sqrt(x)`, which brings the length back to 1. The powers are compared, not the magnitudes, which saves the square roots. 158 cycles for all 51 tones: **75 times faster**.

## Low level: more per cycle

### Several sums side by side

This is what the instructions "in flight" are about. With one vector of results, the CPU waits. With four, it has 8 sums, for the real and the imaginary coefficients, none of which needs another one:

```cpp
realA = MultiplyAdd(a, real, realA);
realB = MultiplyAdd(b, real, realB);
realC = MultiplyAdd(c, real, realC);
realD = MultiplyAdd(d, real, realD);
imaginaryA = MultiplyAdd(a, imaginary, imaginaryA);
...
```

The filter of WFM's channel, 69 complex coefficients:

| Vectors of results at once | Cycles per sample |
|---|---|
| 1 | 90 |
| 2 | 52 |
| 4 | 40 |
| 6 | 39 |

Ten would keep both FMA units busy in theory. In practice the loads are the limit before that, and with only 16 registers, more sums would have to be stored and loaded again. Four is the choice in all of these filters.

### Real and folded filters

Most filters here have real, symmetric coefficients: the first is the same as the last. That saves twice:

- **Real:** no imaginary sums, so half of the FMAs.
- **Folded:** the two samples that share a coefficient are added first, then multiplied once.

With both, and the page-sized buffer from below, the filter of WFM's channel needs 14.8 cycles instead of 90.

What limits it now can be calculated. For each coefficient there are 8 loads of samples and one of the coefficient. The samples begin at any multiple of 8 bytes, so 3 of 8 loads cross a cache line and count twice. That makes 12 loads, or 6 cycles, for each of 35 coefficients and 16 results: 13.1 cycles per sample, close to the 14.8 measured. The loads are the limit, not the arithmetic.

### Fewer shuffles

Multiplying complex numbers that are stored as real, imaginary, real, imaginary needs three shuffles, and only one of the CPU's units can do them. Two ways around it:

- **Factors with each part twice in a row.** Where the same factors are used again and again, as in the shifter and the FFT, the tables already have them in the form that the multiplication needs. One shuffle is left instead of three.
- **Real and imaginary parts in separate buffers.** The [resampler](../../src/dsp/Resampler.cpp) splits the samples once as they come in. After that, its filter is only loads and FMAs.

### Interpolating coefficients, not results

The resampler has filters for 128 positions between two samples. For each result it used the two closest ones, and mixed their results: two complete filters. Now it mixes the coefficients and filters once. The table holds each coefficient together with the difference to the next one, so mixing is a single FMA.

### Adding up four results together

At the end of a filter, the 8 floats of a vector have to become one number. That takes several shuffles and additions, each waiting for the last, and for a short filter it was a large part of the time. Four results can share these steps, and then take hardly longer than one.

All steps of the resampler, in cycles per result. Each row builds on the one above it:

| | WFM, 56 coefficients | Slice, 72 |
|---|---|---|
| Before | 110 | 130 |
| Twice as many sums | 98 | 92 |
| Coefficients interpolated first | 61 | 67 |
| Real and imaginary parts apart | 59 | 65 |
| The table without differences, half as large | 57 | 69 |
| The position as an integer | 43 | 54 |
| Four added up together, and the differences in the table again | 36 | 42 |
| In `src/`, with its samples in one page, and only 40 coefficients for WFM | 30 | 36 |

**The position as an integer** has 44 bits for the part between two samples. Its upper bits are the sample, the next 7 the filter, and the rest the weight. Shifts and masks replace the conversions between double and integer. It also never drifts.

### Eight samples at once instead of one after the other

- **Stereo decoder:** its oscillator was multiplied by a rotation for each sample, in double precision, and each multiplication waited for the one before. Now the first eight powers of the rotation are calculated in advance, and a vector moves on by eight samples at once. 16.9 → 6.2 cycles.
- **The minimum of the notch and the noise reduction:** 8 bins at once. With the new FFT, both together became 5.5 times faster.

## Memory and caches

### Fewer passes and fewer stores

The biggest change for the memory comes from the algorithm. Estimated from the code, for each sample of 8 bytes at the full rate:

| | Before | After |
|---|---|---|
| Passes over all samples | 3: shift, sort, filter | 1 |
| Written, in all stages | About 31 bytes | About 3.5 bytes |

The first filter reads the block where it lies, without a copy, and writes only an eighth of the samples.

The old code also worked on pieces of 4096 samples. That is 32 KB, exactly the size of the L1 cache, so a piece never fitted into it together with the buffers of the filters. After the first filter, a piece now has 512 samples, or 4 KB.

### The L3 cache sets a floor

A block has about 500 KB, twice the L2 cache, so the radio always finds its samples in the L3 cache or further away. Reading them takes 0.77 cycles per sample, before anything is calculated.

The first filter of WFM needs 2.25 FMAs for each sample, or 1.1 cycles at best. With the 0.77 for reading, that makes about 1.9. It takes 2.55. So there isn't much left to gain, and this filter is now about half of a narrow radio.

### Loads across a page: the surprise

Some finished blocks were slower than their prototypes, and one of them took 28 cycles per result in one run and 38 in the next, with the same program and the same input.

Memory is divided into pages of 4 KB, and each has its own translation from virtual to physical addresses. A vector that lies half in one page and half in the next needs two of them. On Haswell, such a load takes about 36 cycles, against half a cycle for a normal one.

A filter slides over its samples one by one, so each place in the buffer is read many times. If a page ends there, every one of these reads is slow. Whether one does depends on where the buffer happens to lie, which changes from run to run. Moving the buffer through all places within a page, 64 bytes at a time, showed it.

The solution: these buffers are aligned to a page and exactly one page large (`base::kPageSize`), and the filters work in pieces of a few hundred samples. No load can cross then.

| | Before | After |
|---|---|---|
| The filter of WFM's channel | 20.3 | 14.8 |
| The resampler for a slice | 42 | 36 |

### L1 misses that don't matter

The resampler's table has 40 KB for WFM and 72 KB for a slice, more than the L1 cache. That looked like a problem, so smaller tables with better interpolation were tried:

| Table, WFM | Cycles per result |
|---|---|
| **128 positions, linear** | **33** |
| 32, quadratic | 40 |
| 16, quadratic | 36 |
| 8, cubic | 39 |
| 4, cubic | 43 |

All were slower. A single result reads only 320 bytes of the table, 5 cache lines, and these come from the L2 cache in a dozen cycles or so. Meanwhile the CPU goes on with the results before, as it executes instructions out of order. The better interpolation costs real work in every result, but the miss is hidden. **A cache miss only costs something if the CPU has nothing else to do.**

### Misses of the L3 cache

They were counted only once, for the whole app with one live NFM radio: 274,000 loads in 8 seconds had to go to the main memory. In that time about 10 million cache lines of samples arrived. So the samples are nearly always still in a cache when a radio reads them. The counter leaves out what the CPU fetches ahead by itself, so this is a rough picture.

## The compiler and the library

Things that look harmless in the source:

| Found | Cost | Instead |
|---|---|---|
| `std::ranges::copy` from a `std::span<const std::complex<float>>`. GCC 13's library moves each number as two single floats. | 62 % of the time of one variant | `std::copy_n` |
| `std::abs` of a complex number. It calls `hypotf`, which looks out for squares that don't fit into a float. | 14.1 cycles | `dsp::Magnitude()`: 1.8 |
| `std::remainder` for the phase of a loop. It is a slow library call. | More than half of `PhaseLockedLoop::Advance()`, by the profiles | `std::nearbyint`, which is one instruction |
| The distance between two results as a variable. The filter by 8 needs other ways to calculate addresses then. | 3.66 instead of 2.55 cycles per sample | A template parameter |
| A small function that is called at several places. GCC didn't inline it. | 47.8 instead of 39.7 cycles per result | `inline`, which raises GCC's limit |
| Loops over floats that could work on 8 at once. The app is built with `-O2`, where GCC 13 does this only in the simplest cases. | About 4x for the minimum of the notch, by the profiles | `base::Float8` by hand |

## What didn't work

| Tried | Result |
|---|---|
| Smaller tables for the resampler | Slower, see above |
| Fetching the next coefficients ahead | 49 instead of 43 cycles: the CPU does it well enough by itself |
| One decimation filter by 16 | 5.2 instead of 3.0 cycles: even with free gaps it needs 132 coefficients |
| Four copies of the samples, shifted against each other, so that every load is aligned | 18.0 instead of 20.6 cycles, only 0.4 % of a radio, and much more complicated |
| Turning each result of the first filter by itself | 8.9 instead of 4.3 cycles. It has to be done for all results at once. |
| Spectra of 512 instead of 256 for medium filters | 66 instead of 56 cycles. The size has to follow the length. |
| The stereo decoder in single precision, but still one sample at a time | Only 1.15x: the waiting was the problem, not the precision |

## Is it still the same radio?

- **Against numpy:** 573 comparisons with reference code in double precision, 161 of them with whole radios. All pass, also with the address sanitizer.
- **C++ tests** pass with the address and the thread sanitizer. The processing threads still never allocate memory.
- **A real recording:** one second from the Airspy went through the old and the new code. Both switch between stereo and mono at nearly the same moments. The audio comes 63 µs earlier. What differs besides that is the noise of weak stations: the old code differs *more* from itself, by 2 dB, if the recording begins 13 samples later.

| | Before | After |
|---|---|---|
| What the first step folds onto the channel | At least 78 dB down | At least 84 dB down |
| Rounding errors of the longest filter | −121 dB | −135 dB |
| Making a radio, with the design of its filters | 34 ms | 25 ms |

**What went wrong on the way:**

- **The noise blanker heard signals from beside the channel.** With free gaps, a tone next to the channel may land beside it, where the band filter removes it. But the noise blanker works before that filter. In the narrow modes, all of the 48 kHz are now kept clean. It cost one more half-band stage.
- **A test that passed by luck.** The one for synchronous AM also measured the moment in which its loop finds the carrier, and that depends on the noise. The old code failed there too with other noise. It now measures after that moment.
- **Two tests ran out of time** with the sanitizers, because this PC is slow. Their limits were raised.

## Live

Four radios on their own threads behind the Airspy R2 at 10 MS/s, with the kernel's part:

| Mode | % of a core, each | Cycles | Faster |
|---|---|---|---|
| WFM | 9.3 → 3.7 | 30.9 → 12.0 | **2.6x** |
| NFM | 11.8 → 2.7 | 39.5 → 8.4 | **4.7x** |
| AM | 7.4 → 2.6 | 24.7 → 8.1 | **3.0x** |
| USB | 7.2 → 2.6 | 23.5 → 8.3 | **2.8x** |
| CW | 9.7 → 2.5 | 32.4 → 7.9 | **4.1x** |

No samples were lost. The gain is smaller than offline, because a live radio needs 3 to 5 cycles more for each sample, before and after. For NFM, 8.4 cycles instead of 4.0:

- **1.1 for the kernel**, which puts the thread to sleep and wakes it up for each block.
- **1.0 more in the first filter**, 2.8 instead of 1.8. The front-end's thread has just written the samples, so they are still in the caches of another core.
- **The rest, about 2.3**, is spread over all routines. The likely reason is that after each sleep the L1 and L2 caches hold something else. This wasn't measured.

This part is now as large as the DSP itself. A faster filter can't make it smaller.

**The rest of the app** gained as well, as nearly everything went into shared blocks. At 20 MS/s, in % of a core:

| | Before | After | Faster |
|---|---|---|---|
| Decimation by 2 | 10.2 | 4.0 | 2.6x |
| Decimation by 16 | 6.5 | 2.0 | 3.2x |
| IQ balancer | 15.6 | 5.6 | 2.8x |
| Recording a slice of 500 kHz | 8.9 | 2.2 | 4.0x |
| Recording a slice of 8 MHz | 41.9 | 10.8 | 3.9x |
| RDS | 0.31 | 0.15 | 2.1x |
| Fitting the audio to the clock of the sound card | 0.11 | 0.03 | 3.3x |

## Other CPUs

Everything was measured on Haswell. What follows for a newer CPU, such as a Ryzen 9 9950X3D, is an expectation, not a result.

- **Less work is less work everywhere:** spectra, radix 4, free gaps, the shift inside the filter.
- **Sums side by side** should fit as well: an FMA takes 4 cycles there instead of 5, so fewer of them have to be on their way.
- **Pages and shuffles** should matter less. Avoiding them does no harm.
- **AVX-512** isn't used. It could make the filters up to twice as fast on CPUs that have it, but ImSDR has one instruction set for all.
- **Numbers that were tuned here** may have better values there: 100 coefficients as the limit for spectra, 12 parts of a long filter, 128 positions of the resampler.

`imsdr_benchmark` on `main` before this work (`9323319`) and after it tells how much is gained there.

## Lessons

1. **Look at the IPC first.** 1.4 for code made of FMAs meant that it was waiting. A calculation on paper, 5 cycles for each coefficient, then explained nearly all of the time.
2. **The algorithm first, then the instructions.** For the decimation, more sums side by side brought 1.4x, and with the better algorithm it became 4x.
3. **Do less at the full rate.** One pass, no copies, and store only what is left after the decimation.
4. **Measure the finished block again.** Several were slower than their prototypes, for reasons that nobody would see in the source.
5. **If a time changes from run to run, suspect the addresses.** This was how the page problem was found.
6. **Not every cache miss costs something.** Try it before making a table smaller.
7. **Measure in the app, too.** Offline NFM became 9.3 times faster, live 4.7 times.

**What would be next:** the first filter is about half of a radio's DSP, and each radio reads all samples for itself. One pass that cuts out the channels of all radios, or one large FFT for all of them, would share that. It pays off only with many radios at once.
