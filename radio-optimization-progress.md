# Radio threads: optimization progress

The goal: less CPU time in the threads `radio 1`, `radio 2`, … in every mode, with the same audio. What helps a radio should help the recorder's slice, the front-end's decimation and the RDS decoder too, so the work goes into the shared blocks of `dsp/`.

**Now:** the winners of hotspots 1 to 4 and 6 go from the prototypes into `src/`. Hotspots 5 and 7 are still to be measured.

## Test bed

- Core i7-5820K (Haswell-E, 6 cores at 3.1 to 3.6 GHz, AVX2 and FMA), governor `performance`, GCC 13.3, `-O3`
- **Offline:** [tests/prototypes/radio](tests/prototypes/radio) runs whole `RadioChain`s over a synthetic band of 0.1 s with nine FM stations in stereo with RDS, an AM carrier and noise, each radio pinned to a core of its own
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

Measured with [tests/prototypes/radio](tests/prototypes/radio), pinned to one core. The variants take turns for 30 to 200 rounds, and the median counts. All errors are against the exact result in double precision.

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

## Log

- Branch `radio-optim` created. Wrote the harness, and measured and profiled all modes offline, alone and with up to six radios, and four WFM radios live.
- Hotspots 1 to 4 and 6: 60 variants measured. The filters, the FFT, the channel and the resampler are 3 to 40 times faster in the prototypes.
