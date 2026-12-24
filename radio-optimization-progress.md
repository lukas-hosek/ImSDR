# Radio threads: optimization progress

The goal: less CPU time in the threads `radio 1`, `radio 2`, … in every mode, with the same audio. What helps a radio should help the recorder's slice, the front-end's decimation and the RDS decoder too, so the work goes into the shared blocks of `dsp/`.

**Now:** done. See the [summary](#summary).

## Result

One radio at 10 MS/s, alone on a core, in cycles per sample of the DSP stream:

| Mode | Before | After | Faster | % of a core |
|---|---|---|---|---|
| WFM, in stereo with RDS | 27.5 | 7.1 | **3.9x** | 7.7 → 2.0 |
| NFM | 36.9 | 4.0 | **9.3x** | 10.3 → 1.1 |
| AM | 20.8 | 3.8 | **5.4x** | 5.8 → 1.1 |
| USB, LSB | 20.6 | 3.9 | **5.3x** | 5.7 → 1.1 |
| CW | 30.1 | 3.7 | **8.1x** | 8.4 → 1.0 |

At the other rates:

| Mode | 2.4 MS/s | Faster | 20 MS/s | Faster |
|---|---|---|---|---|
| WFM | 70.6 → 21.3 | **3.3x** | 19.9 → 5.5 | **3.7x** |
| NFM | 111.4 → 8.4 | **13.2x** | 24.6 → 3.4 | **7.3x** |
| AM | 48.9 → 7.9 | **6.2x** | 16.8 → 3.3 | **5.1x** |
| USB, LSB | 48.3 → 8.2 | **5.9x** | 16.7 → 3.3 | **5.1x** |
| CW | 82.7 → 7.5 | **11.0x** | 20.8 → 3.2 | **6.5x** |

Several at once at 10 MS/s, each on a core of its own, stay as fast as one alone:

| Mode | 1 radio | 4 radios | 6 radios |
|---|---|---|---|
| WFM | 27.5 → 7.1 | 25.7 → 7.2 | 25.9 → 7.1 |
| NFM | 36.9 → 4.0 | 35.6 → 4.0 | 36.1 → 4.0 |
| AM | 20.8 → 3.8 | 20.8 → 3.8 | 20.8 → 3.8 |
| USB, LSB | 20.6 → 3.9 | 20.7 → 3.9 | 20.7 → 3.9 |
| CW | 30.1 → 3.7 | 29.1 → 3.7 | 29.4 → 3.7 |

**Live**, four radios on their own threads behind the Airspy R2 at 10 MS/s, 10 s each, in % of a core and in cycles per sample with the kernel's part:

| Mode | Before | After | Faster |
|---|---|---|---|
| WFM, the average of four radios, two runs each | 9.3 %, 30.9 cycles | 3.7 %, 12.0 cycles | **2.6x** |
| NFM | 11.8 %, 39.5 cycles | 2.7 %, 8.4 cycles | **4.7x** |
| AM | 7.4 %, 24.7 cycles | 2.6 %, 8.1 cycles | **3.0x** |
| USB | 7.2 %, 23.5 cycles | 2.6 %, 8.3 cycles | **2.8x** |
| CW | 9.7 %, 32.4 cycles | 2.5 %, 7.9 cycles | **4.1x** |

No gaps in any of them. A live radio needs 3 to 5 cycles per sample more than offline, before and after, and that is now half of a narrow radio. A profile of NFM shows where they go: 1.1 are the kernel's, which wakes the thread up for each block. The first filter takes 2.8 cycles instead of 1.8, as the front-end's core has just written its samples. The other routines are slower than offline too, probably because they begin each block with cold caches.

**The rest of the app**, from `imsdr_benchmark` at 20 MS/s, in % of a core:

| | Before | After | Faster |
|---|---|---|---|
| Front-end: decimation by 2 | 10.2 | 4.0 | **2.6x** |
| Front-end: decimation by 16 | 6.5 | 2.0 | **3.2x** |
| Front-end: decimation by 16 and a shift, as with the Airspy | 7.6 | 2.9 | **2.6x** |
| IQ balancer | 15.6 | 5.6 | **2.8x** |
| Recorder: a slice of 500 kHz | 8.9 | 2.2 | **4.0x** |
| Recorder: a slice of 8 MHz | 41.9 | 10.8 | **3.9x** |
| RDS | 0.31 | 0.15 | **2.1x** |
| Fitting the audio to the clock of the sound card | 0.11 | 0.03 | **3.3x** |

Making a radio, with the design of all of its filters, takes 25 ms instead of 34.

## Test bed

- Core i7-5820K (Haswell-E, 6 cores at 3.1 to 3.6 GHz, AVX2 and FMA), governor `performance`, GCC 13.3, `-O3`
- **Offline:** `tests/prototypes/radio`, in the git history until d3c8773, runs whole `RadioChain`s over a synthetic band of 0.1 s with nine FM stations in stereo with RDS, an AM carrier and noise, each radio pinned to a core of its own
- **Live:** four real `RadioModule`s on their own threads behind the real Airspy R2 at 10 MS/s
- "Cycles per sample" always counts the samples of the DSP stream, unless it says otherwise. "% of a core" is at 3.6 GHz

## Baseline

| Mode, one radio | 2.4 MS/s | 10 MS/s | 20 MS/s |
|---|---|---|---|
| WFM | 68.1 cycles, 4.5 % | 26.1 cycles, 7.2 % | 18.8 cycles, 10.5 % |
| NFM | 111.6 cycles, 7.4 % | 36.6 cycles, 10.2 % | 24.0 cycles, 13.4 % |
| AM | 49.1 cycles, 3.3 % | 20.9 cycles, 5.8 % | 16.2 cycles, 9.0 % |
| USB, LSB | 48.2 cycles, 3.2 % | 20.8 cycles, 5.8 % | 16.3 cycles, 9.0 % |
| CW | 82.7 cycles, 5.5 % | 29.2 cycles, 8.1 % | 20.6 cycles, 11.4 % |

Several at once, WFM at 10 MS/s: four radios on four cores take 25.8 cycles each, six on six cores 25.6. So they don't get in each other's way, and what makes one faster makes all of them faster.

Live, four WFM radios behind the Airspy: **9.2 % of a core each**, 30 to 31 cycles per sample with the kernel's part.

## Hotspots

Share of a radio's cycles at 10 MS/s:

| # | Hotspot | WFM | NFM | AM | USB | CW |
|---|---|---|---|---|---|---|
| 1 | `FirFilter`: the channel's filter, and NFM's audio filter | 13 % | 59 % | 26 % | 26 % | 56 % |
| 2 | `HalfbandDecimator`: splits even and odd samples, then filters | 40 % | 27 % | 46 % | 46 % | 32 % |
| 3 | `Resampler`: to the exact rate of the channel | 29 % | 2 % | 3 % | 3 % | 2 % |
| 4 | `FrequencyShifter`: the radio's frequency to 0 Hz | 8 % | 6 % | 9 % | 11 % | 7 % |
| 5 | `StereoDecoder` and the PLL's sines, sample by sample with doubles | 6 % | – | – | – | – |
| 6 | `Fft` and `SlidingMinimum` of the notch and the noise reduction | – | – | 10 % | 10 % | – |
| 7 | `ToneSquelch`: 51 oscillators with a sine for each, also while it is off | – | 5 % | – | – | – |

**Why they are slow:**

- **1 and 3** add up all products in one register, or in two. Each addition waits 5 cycles for the one before, while the CPU could start two in each cycle. The filter of CW has 2476 coefficients, and NFM's audio filter just as many. It is complex although the audio is real, so it calculates four times what is needed.
- **2** is a pass that sorts the samples and another one that filters them, for each halving. The filters are so short that sorting costs as much as filtering. The pieces of 4096 samples take 32 KB, and that alone fills the L1 cache.
- **4** multiplies each sample twice with complex numbers, and shuffles both times. The CPU has only one unit that shuffles.

## What the CPU can do

Measured, as the limits that every variant runs into:

| | Cycles |
|---|---|
| One FMA of 8 floats, with 10 of them on their way at once | 0.5, or 0.64 with a number from memory |
| The same, if every other load crosses a cache line | 1.28 |
| One FMA that has to wait for the one before | 5 |
| Load and store 32 bytes within the L1 cache | 1.6 to 2 |
| Only reading a block from the L3 cache | 0.77 for each sample |

So: at least 8 results or sums side by side, few passes over the samples, and as few stores as possible at the full rate.

## Optimizations

Measured with `tests/prototypes/radio`, pinned to one core. The variants take turns for 30 to 200 rounds, and the median counts. All errors are against the exact result in double precision.

### Hotspot 1: FIR filters

Cycles per sample of the channel. The pieces are as long as in the radio.

| Variant | WFM, 69 coefficients | AM, 827 | USB, 827 | CW, 2477 | Error at 2477 |
|---|---|---|---|---|---|
| **A** Baseline | 90 | 1131 | 1129 | 3353 | −121 dB |
| **B** 2 vectors of results at once | 52 | 627 | 594 | 1819 | −121 dB |
| **B** 4 vectors | 40 | 418 | 418 | 1295 | −121 dB |
| **B** 6 vectors | 39 | 400 | 405 | 1227 | −121 dB |
| **C** Only real coefficients, 10 vectors | 21.5 | 197 | – | 591 | −121 dB |
| **D** C folded: adds up the two samples of each coefficient first, 6 vectors | 18.9 | 188 | – | 590 | −134 dB |
| **F** D with 4 vectors, written out | 20.6 | 206 | – | – | |
| **G** C with four shifted copies of the samples, so that all loads are aligned, 8 vectors | **18.0** | 164 | – | – | |
| **E** Multiplies spectra of 256 | 26.7 | **56** | **55** | 95 | −135 dB |
| **E** Multiplies spectra of 512 | 32.4 | 66 | 66 | **84** | −135 dB |

**The choice:** E for the long filters, **20 to 40 times faster** and 14 dB more exact. It delays nothing: the block that isn't full yet is calculated anew whenever samples come. F for the short one, 4.3 times faster; G is only 0.4 % of a radio better and much more complicated.

### Hotspot 6: FFT

Cycles for each value of a transform of 512 / 1024 / 4096:

| Variant | 512 | 1024 | 4096 | Error |
|---|---|---|---|---|
| Baseline, radix 2, one value at a time | 146 | 162 | 195 | −139 dB |
| **Stockham, radix 4, 4 values at once** | **6.2** | **6.6** | **10.2** | −140 dB |
| FFTW, as a yardstick | 3.8 | 5.0 | 6.4 | |

**24 times faster.** E above needs it, and the notch, the noise reduction and the IQ balancer's estimate get it for free.

### Hotspots 2 and 4: shift and decimation

From the L3 cache at 10 MS/s to the input of WFM's resampler, in cycles per sample. Pieces of 4096 samples, as in the baseline.

| Variant | Cycles | Faster | |
|---|---|---|---|
| **A** Baseline: shift, 5 half-band stages | 12.0 | 1.00x | |
| **B** Both with more work at once, by 32 | 8.8 | 1.36x | 4 vectors of results, local pointers |
| **B** without the last stage, by 16 | 8.3 | 1.44x | The resampler gets shorter too, see below |
| **C** Shift, then one filter by 8 with 60 coefficients, then half-band | 5.2 | 2.33x | Sorting even and odd samples is gone |
| **C** one filter by 16 with 160 coefficients | 4.6 | 2.62x | |
| **F** C by 8 with free gaps, 36 coefficients | 4.5 | 2.66x | |
| **D** Shift inside the filter by 8, 60 coefficients | 8.9 | 1.35x | Turned each result by itself, which stalls |
| **E** D, turns all results at once | 4.3 | 2.83x | |
| **G** E by 4 with free gaps, 16 coefficients | 3.7 | 3.26x | |
| **G** **E by 8 with free gaps, 36 coefficients** | **3.0** | **4.01x** | **The winner** |
| **G** E by 16 with free gaps, 132 coefficients | 5.2 | 2.29x | |

- **Shift inside the filter:** the coefficients are turned instead of the samples, so only every eighth sample has to be turned at the end, and nothing is stored at the full rate.
- **Free gaps:** when the rate is divided by 8, only the narrow bands that fold onto the channel have to be suppressed. What lies between them is removed later. That saves 40 % of the coefficients: 36 instead of 60. What is folded is below −84 dB, as before, and the channel is flat within 0.01 dB.
- **Without the last half-band stage** the resampler has 40 coefficients instead of 56, as it may fall off more slowly. That stage is the most expensive one, because it is steep. The narrow modes keep it, as their resampler would get longer.

**Found on the way:** `std::ranges::copy` from a `std::span<const std::complex<float>>` isn't turned into a fast memory copy by GCC 13's library: it moves each number as two single floats. In one variant that was 62 % of the time. `Resampler` does it, so it uses `std::copy` now.

### Hotspot 3: resampler

Cycles per result:

| Variant | WFM, 56 coefficients | Slice of 8 MHz, 72 coefficients | Error |
|---|---|---|---|
| **A** Baseline | 110 | 130 | −143 dB |
| **B** Twice as many sums | 98 | 92 | −144 dB |
| **C** Interpolates the coefficients first, then multiplies once | 61 | 67 | −143 dB |
| **D** Real and imaginary parts apart, so nothing is shuffled | 59 | 65 | −144 dB |
| **E** D with a table half as large | 57 | 69 | −144 dB |
| **F** E with the position as an integer | 43 | 54 | −144 dB |
| **F** fetching the next coefficients ahead | 49 | 64 | −144 dB |
| **H** F, adds up four results together at the end | 52 | 48 | −144 dB |
| **H** the same with a table of differences | **36** | **42** | −144 dB |

**The choice is H with the table of differences**, 3 times faster at the same precision.

**Tables of other sizes**, in cycles per result. A smaller table fits into the L1 cache, but needs a better interpolation:

| Table | WFM | NFM | Slice | Audio | Error |
|---|---|---|---|---|---|
| **128 positions, linear** | **33** | **46** | **50** | **29** | −101 dB |
| 32, quadratic | 40 | 48 | 55 | 37 | −130 dB |
| 16, quadratic | 36 | 48 | 54 | 35 | −113 dB |
| 8, cubic | 39 | 52 | 61 | 43 | −132 dB |
| 4, cubic | 43 | 54 | 65 | 44 | −108 dB |

The large one stays: while it waits for the L2 cache, the CPU works on the results before.

### WFM's audio filter

It keeps 15 kHz and removes the pilot at 19 kHz, so it is steep, and it ran at 384 kHz. Cycles per sample of the multiplex:

| Variant | Cycles | Faster |
|---|---|---|
| **A** The new resampler alone | 23.8 | 1.00x |
| **B** Decimation by 2 first | 17.4 | 1.37x |
| **C** **Decimation by 4 first** | **12.1** | **1.97x** |

### Hotspots 5 and 7, and what else came up

| | Variant | Cycles | Faster | Difference |
|---|---|---|---|---|
| Stereo, per sample | **A** Baseline | 16.9 | 1.00x | |
| | **B** Single precision | 14.7 | 1.15x | |
| | **C** **8 samples at once** | **6.2** | **2.7x** | 5e-6, only while it blends |
| Tone squelch, per sample of 1200 Hz | **A** Baseline: a sine for each of 51 tones | 11,775 | 1.00x | |
| | **B** **8 tones at once, oscillators that turn by multiplication** | **158** | **75x** | 1e-7 of 0.1 |
| Magnitude, for the noise blanker, AM and the automatic gain | **A** `std::abs`, which looks out for overflows | 14.1 | 1.00x | |
| | **B** **The square root of the sum of squares** | **1.8** | **7.7x** | None |

The notch and the noise reduction together became 5.5 times faster, by the FFT and by the minimum of 8 bins at once.

### From the prototypes to `src/`

At first, some of the finished blocks were slower than their prototypes. The reasons are worth more than the variants:

| Found | Before | After |
|---|---|---|
| The distance between two results was a variable instead of a constant, which takes other instructions | 3.66 cycles per sample in the filter by 8 | 2.55 |
| The compiler didn't inline a function that is called at several places | 47.8 cycles per result in the resampler | 39.7 |
| **Loads that cross a page of 4 KB take 36 cycles.** Whether a filter met one depended on where its buffer lay in memory, so the same program took 28 or 38 cycles from run to run. | 20.3 in WFM's filter, 42 in the resampler for a slice | 14.8 and 35.6 |

So filters now keep their samples in a buffer of exactly one page, and work in pieces of a few hundred.

| Finished block | Baseline | Prototype | `src/` |
|---|---|---|---|
| Shift and decimation by 16, per sample | 12.0 | 3.2 | 3.3 |
| Resampler for WFM's channel, per result | 110 | 36 | 30 |
| Resampler for a slice, per result | 130 | 42 | 36 |
| Filter with 69 coefficients, per sample | 90 | 20.6 | 14.8 |
| Filter with 827 | 1131 | 56 | 45 |
| Filter with 2477 | 3353 | 84 | 67 |
| FFT of 1024, per value | 162 | 6.6 | 4.7 |

## Correctness

- **Against numpy:** every changed block is compared with its reference in `tests/reference/`, which has the new filter design, the steps of the decimation and the two steps of WFM's audio. All 573 of these comparisons pass, 161 of them with whole radios.
- **C++ tests:** all of the libraries that changed pass, also the check that no processing thread allocates.
- **Sanitizers:** all C++ tests with the address and the thread sanitizer, and all of these comparisons with the address sanitizer: no reports. Two tests of `test_modules` first ran out of their 5 s, as this PC is slow and the sanitizers make it slower. With 60 s they pass. The limits are 30 s now.
- **Real signals:** one second from the Airspy, given to the old and the new code. Both switch between stereo and mono at nearly the same moments. The audio comes 63 µs earlier than before and is otherwise the same, down to the noise of these weak stations: the old code differs more from itself, by 2 dB, if the same recording begins 13 samples later.
- **Two things that the tests found:**
  - A tone just outside a narrow channel was folded into the part of the 48 kHz that the band filter removes later. The noise blanker listens before that filter, so there the whole 48 kHz are now kept free of folded signals. That costs one half-band stage. WFM has no blanker and doesn't need it.
  - The test of the synchronous AM demodulator also measured the moment in which its loop finds the carrier. That moment depends on the noise, and the old code failed there by chance too. It measures from 0.4 s on now. From there, old and new give the same to 0.00 dB in 15 cases.

## Log

- Branch `radio-optim` created. Wrote the harness, and measured and profiled all modes offline, alone and with up to six radios, and four WFM radios live.
- Hotspots 1 to 4 and 6: 60 variants measured. The filters, the FFT, the channel and the resampler are 3 to 40 times faster in the prototypes.
- The winners went into `src/`, with new numpy references and tests. Two new shared blocks: `Decimator` and `FastConvolver`.
- Looked for why some finished blocks were slower than their prototypes, and found the loads across pages.
- Hotspots 5 and 7, WFM's audio filter, magnitudes and the notch: 2 to 75 times faster.
- Ran the sanitizers, compared both versions live and with the same recorded second, and wrote the summary.

## Summary

A radio takes **a quarter of the CPU time in WFM, and a fifth to a ninth in the other modes** at 10 MS/s, with the same audio. Live, with the threads' overhead, it is 2.6 to 4.7 times less. On this PC from 2014, four WFM radios together take 15 % of a core instead of 37 %.

**What brought the most:**

1. **Better algorithms.** Long filters multiply spectra (20 to 50 times faster), the FFT is of radix 4 with SIMD (over 30 times), and the tone squelch turns its oscillators by multiplication (75 times). NFM and CW gain the most from it.
2. **Less to calculate.** The first decimation filter divides by 8 at once, suppresses only what folds onto the channel, and has the frequency shift in its coefficients. This was the largest gain in WFM, AM and SSB: 12.0 to 3.3 cycles per sample.
3. **More instructions at once.** At least eight sums side by side instead of one or two, real and imaginary parts apart, and four results added up together. 2 to 4 times faster by itself.
4. **Memory.** The least expected one: loads across a page of 4 KB, which made the same filter a third slower, depending on where its buffer lay.

**General, as asked:** nearly all of it is in shared blocks of `dsp/`: `Decimator`, `DecimationFilter`, `FastConvolver`, `FirFilter`, `Fft`, `Resampler`, `FrequencyShifter`. So the front-end's decimation, the recorder's slices, the IQ balancer, RDS and the audio output became 2 to 4 times faster without work of their own.

**What didn't work:** smaller tables with better interpolation for the resampler, a decimation filter by 16 in one step, fetching memory ahead, and aligned copies of the samples, which gained too little for how complicated they are.

**What is left:** the first decimation filter is half of what a radio calculates, and close to what the CPU can do. Live, the wake-ups and the way of the samples from core to core cost as much as the DSP. The next step would be to cut out the channels of several radios together, or from one large FFT for all radios. That pays off only with many radios at once.
