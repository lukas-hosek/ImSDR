# Radio threads: optimization progress

The goal: less CPU time in the threads `radio 1`, `radio 2`, … in every mode, with the same audio. What helps a radio should help the recorder's slice, the front-end's decimation and the RDS decoder too, so the work goes into the shared blocks of `dsp/`.

**Now:** hotspot 1, the long FIR filters.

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

## Optimizations

## Log

- Branch `radio-optim` created. Wrote the harness, and measured and profiled all modes offline, alone and with up to six radios, and four WFM radios live.
