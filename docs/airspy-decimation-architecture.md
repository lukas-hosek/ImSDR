# Narrower filter for the Airspy R2 with decimation: architecture

With decimation, the Airspy R2 is tuned lower than the frequency on the dial, so that what is kept of the span lies near its upper end. The tuner's filter counts from there and can then be much narrower, which keeps strong stations away from the converter. The front-end shifts the kept part back to the centre before it decimates.

There is no page on the canvas, as the feature adds no controls. What changes there is listed under [Interface](#interface).

## What the user gets

- **A narrower automatic filter** with decimation, and a slider that goes further down by hand.
- **The range begins at 26.7 MHz** instead of 24, at every rate and decimation. See [The lowest frequency](#the-lowest-frequency).
- Everything else is as before. The dial, the spectrum, bookmarks, radios and recordings show the same frequencies, and decimation adds as many effective bits as it does now. It is always on, without a setting.

| | Tuned lower by, MHz | Automatic filter, MHz, now → then | Narrowest filter by hand, MHz, now → then |
|---|---|---|---|
| 12 MS/s, 2× | 2.1 | 9.2 → 7.1 | 6.0 → 4.0 |
| 12 MS/s, 4× | 3.6 | 7.7 → 4.1 | 6.0 → 2.4 |
| 12 MS/s, 8× | 4.35 | 6.8 → 2.5 | 6.0 → 2.1 |
| 12 MS/s, 16× | 4.725 | 6.5 → 2.1 | 6.0 → 2.1 |
| 10 MS/s, 2× | 1.6 | 7.7 → 6.1 | 5.8 → 3.4 |
| 10 MS/s, 4× | 2.85 | 6.4 → 3.5 | 5.8 → 2.2 |
| 10 MS/s, 8× | 3.475 | 5.8 → 2.3 | 5.8 → 2.1 |
| 10 MS/s, 16× | 3.7875 | 5.8 → 2.1 | 5.8 → 2.1 |
| 6 MS/s, 2× | 0.6 | 5.8 → 4.1 | 3.0 → 2.4 |
| 6 MS/s, 4× | 1.35 | 4.0 → 2.5 | 3.0 → 2.1 |
| 6 MS/s, 8× | 1.725 | 3.5 → 2.1 | 3.0 → 2.1 |
| 6 MS/s, 16× | 1.9125 | 3.4 → 2.1 | 3.0 → 2.1 |
| 2.5 MS/s, 2× | 0 | 2.1 | 2.1 |
| 2.5 MS/s, 4× | 0.0375 | 2.1 | 2.1 |
| 2.5 MS/s, 8× | 0.19375 | 2.1 | 2.1 |
| 2.5 MS/s, 16× | 0.271875 | 2.1 | 2.1 |

Without decimation, only the range changes. 2.5 MS/s gains nothing, as it already has the tuner's narrowest filter, but it follows the same rule.

## Where the kept part lies

```
      lower edge                                                    upper edge = the tuner's oscillator
now       |                    [======= kept =======]                    |     10 MS/s, 2×
          |          <------------------ filter: 7.7 MHz --------------->|

then      |                           [======= kept =======]<- 0.9 MHz ->|
          |                 <-------------- filter: 6.1 MHz ------------>|
```

With the rate R, the decimation D, the width that is kept W = R / D, and the distance of 0.9 MHz:

- The kept part's centre is **R/2 − 0.9 MHz − W/2** above that of the span, and never below it. The Airspy is tuned lower by this. The one rule holds for every rate and decimation: without decimation, and at 2.5 MS/s with 2×, it gives 0.
- The filter has to reach from the upper edge to the lower end of what is kept, so mostly 0.9 MHz + W. Auto takes the narrowest step that reaches 0.1 MHz further, as it does now.

## Measurements

With an Airspy R2 (firmware 1.0.0-rc10-6) at 10 MS/s and an antenna, on 2026-12-23. The prototype drove it from Python through libairspy, with the Bias-T off. It is one device in one place.

### Signals just above the span

The mixer folds what lies above the oscillator back into the span, at the same distance below it. This is how much weaker 88.2 MHz was as such an image than when it was really there:

| Distance from the edge, MHz | 0.2 | 0.3 | 0.4 | 0.5 | 0.6 | 0.7 | 0.8 | 0.9 | 1.2 | 1.5 | 6 |
|---|---|---|---|---|---|---|---|---|---|---|---|
| Weaker by, dB | 13 | 21 | 29 | 38 | 49 | 64 | 60 | 62 | 61 | 61 | 58 |

- **From 0.7 MHz on it is about 60 dB,** which is as good as further away. With 0.5 MHz, stations above the span would have appeared at the upper end of what is kept.
- In other bands it was at least 50 dB from 0.6 MHz on with a DAB channel at 222 MHz, and at least 37 dB with a DVB-T channel at 642 MHz, which wasn't strong enough to show more.
- The tuner's high-pass filter weakens a station by 14 dB at 0.4 MHz from the edge, 4 dB at 0.5 and nothing from 0.6 MHz on.

So 0.9 MHz has 0.2 MHz to spare. With 1 MHz, 12 MS/s with 4× and 6 MS/s with 2× would need a filter between 4.1 and 5.8 MHz, which the tuner doesn't have.

### The noise floor

In what is kept, in dB in 5 kHz, at the same gain and so with equally strong stations. In brackets the highest value at the converter, which clips at 0.66:

| Sensitive | 85.5 MHz, 4×: now | Then | 100.2 MHz, 4×: now | Then | 94.5 MHz, 2×: now | Then |
|---|---|---|---|---|---|---|
| 8 | −93.5 (0.21) | −94.0 (0.01) | −95.1 (0.05) | −95.3 (0.02) | −94.5 (0.12) | −94.8 (0.10) |
| 10 | −87.7 (0.54) | −89.2 (0.01) | −91.2 (0.12) | −91.8 (0.05) | −89.8 (0.30) | −90.3 (0.24) |
| 11 | −76.3 (0.66) | **−85.7** (0.01) | −87.8 (0.19) | −88.9 (0.08) | −85.7 (0.49) | −86.4 (0.39) |
| 12 | −73.3 (0.66) | **−82.0** (0.02) | −83.2 (0.31) | −84.6 (0.14) | −80.2 (0.65) | −80.5 (0.60) |
| 13 | −69.1 (0.66) | −68.8 (0.17) | −74.7 (0.47) | **−78.0** (0.20) | −67.6 (0.66) | −70.3 (0.65) |
| 14 | −66.9 (0.67) | −65.1 (0.25) | −71.0 (0.65) | **−74.2** (0.31) | −60.4 (0.67) | −62.2 (0.66) |

- **With a strong station above what is kept,** here 88.2 MHz, the floor is 9 dB lower at levels 11 and 12. That is worth about two levels of gain. A false signal at 85.9 MHz is gone as well.
- **With the strong stations inside what is kept,** it is only about 1 dB, and 2 to 3 dB at the highest levels. No filter can help there.
- **From level 13 on,** 88.2 MHz overloads the stages in front of the filter, and nothing is gained.
- Distances of 0.5 and 1.4 MHz gave about the same floors.

### Harmonics

A station at a low intermediate frequency f can appear again at 2f. Now that falls outside of what is kept from 4× on. Then it can fall inside.

- The second harmonic of 88.2 MHz was **59 to 63 dB** below the station at levels 8 to 10, and too weak to be seen below that, at 0.9 to 2.2 MHz from the edge.
- That is as weak as the images that the tuner leaves anyway, so nothing is done about it.

### The chain

The same chain in numpy, real samples to IQ, shift and decimation, was applied to the Airspy's samples. At 12 MS/s with 4×, 10 with 2× and 4×, and 6 with 2×, it shows the same stations at the same frequencies as the chain of now, and the kept part is equally flat up to its edges, within 1 dB.

The shift takes 0.24% of a core at 12 MS/s, and decimating by 4 takes 1.6%.

## The lowest frequency

The tuner's oscillator is at the upper edge of the span. By the firmware's source it reaches down to 27.66 MHz. This device **lost its lock below 26.75 MHz**, without reporting an error.

- **The range begins at 26.7 MHz.** Among all rates and decimations, the oscillator is closest to the dial's frequency at 2.5 MS/s with 16×: 0.98 MHz above it. So it never goes below 27.68 MHz.
- **It is one number,** so the shift depends only on the rate and the decimation. There is no second way to tune near the bottom, and no new run.
- **It also fixes a bug:** at 2.5 MS/s, the tuner doesn't lock below a centre of 25.5 MHz, although the dial goes down to 24. It then receives something else, and ImSDR doesn't say so. At 6 MS/s it did lock down to 24 MHz here, but outside of what the firmware is made for.
- **What it costs:** centres from 24 to 26.7 MHz. Without decimation, 10 MS/s still shows signals down to 21.7 MHz. Below that, a converter is needed, as it already was below 24.

## Data flow

```
libairspy's thread   real samples -> IQ -> raw block, with the centre of what is kept
front-end thread     cf32, un-mirror -> DC block -> shift by the kept centre -> half-band cascade ÷D -> DSP stream
```

- **The shift is `dsp::FrequencyShifter`,** which the radios and the slice already use. It works in place, in the memory that the front-end has for decimation anyway. Its phase is a 64-bit integer.
- **It is fixed for a run,** as rate and decimation can't change within one.
- **The raw blocks get the centre of what is kept** as their `centerFrequency`, not that of the span. With decimation only the front-end reads them, so `SdrSession` stays as it is, and the front-end doesn't have to change the description of a block.
- **With a converter whose LO is above the RF,** the front-end turns the samples around first. The kept part is then as far below the centre as it was above, so the shift goes the other way.
- **The IQ balancer** needs images that are mirrored around the centre, and a shift moves them. The Airspy has no balancer. An `assert` makes sure that nobody combines the two.
- **The filters begin afresh after a retune,** as now. The phase of the shift just goes on.
- **The ADC meter** still shows what reaches the converter. It will often read lower, since that is the point of the feature.

### The clock's error

PPM corrects the frequency that the device is asked for. The shift is a part of the sample rate, so the error of the clock is already in it. For the dial's frequency f, the shift s and the error e, the device needs

**f / (1 + e) − s**, and not (f − s) / (1 + e).

At 100 ppm and 12 MS/s with 16×, the second one would be off by 470 Hz.

## Classes and interfaces

| Where | Change |
|---|---|
| `AirspySettings` | `AirspyKeptCenter(settings)`: how far the centre of what is kept is above that of the span. `AirspyFilterWidths()` gets the settings instead of the rate, and `AirspyFilterWidth()` calculates with the kept centre |
| `AirspySession` | `DescribeDevice()` subtracts the kept centre from the frequency, after the correction for the clock. `AirspyTypes::kTunerRange` begins at 26.7 MHz |
| `AirspySource` | Overrides `KeptCenter()` |
| `AirspyPanel` | Passes the settings to `AirspyFilterWidths()` |
| `SdrSource` | A virtual `KeptCenter()`, 0 for the other SDRs, which `BeginRun()` hands to the pipeline |
| `SourcePipeline`, `FrontEndProcessor` | `BeginRun()` and `PrepareRun()` get the kept centre in Hz. If it isn't 0, the front-end shifts before it decimates |

- The session and the source calculate the kept centre with the same function from the same request, so they always agree: another rate or decimation first ends the run.
- `dsp/`, the other sources, the engine and the recorder stay as they are. So do the stored settings: a filter that was set by hand stays, limited to what the rate and the decimation have.
- **Filter by hand:** the slider begins where the filter would cut off the centre of what is kept, as it does now, and goes up to the whole rate.

## Interface

No control is added or moved. The Filter row shows other widths, and its slider has more of them. The converter's popover still shows the frequency at the tuner's input that belongs to the dial, which is right in both cases.

At the wrap-up, the canvas needs these changes on its implemented pages:
- `AirspyWindow`, and through it the mock and the plates that show it: the widths with decimation
- `airspyFilterNote`: 6.1 instead of 7.7 MHz at 10 MS/s with 2×, where the slider begins, and why
- `airspyNote` and `bookmarksNote`: the range, 26.7 to 1800 MHz
- `samplePipeline`: the shift

## Tests

- **The numbers** (`AirspySourceTest`): the kept centre, the filter and the range of the slider at every rate and decimation. The oscillator stays above 27.66 MHz at the lowest frequency with all of them.
- **The device's calls:** frequency and filter at the start, after tuning, and with PPM.
- **From the antenna to the DSP stream:** the fake Airspy learns to deliver a carrier at a given RF, as the real one would for its frequency, rate and clock error. The carrier has to appear at the right frequency and level at every rate and decimation, with PPM, and through a converter that mirrors. This finds every mistake with a sign.
- **The front-end** (`FrontEndProcessorTest`): the shift in both directions, blocks of odd lengths, a retune, and no allocation.
- **Against numpy:** the prototype's chain goes into `tests/reference/front_end.py`. `test_front_end.py` runs the C++ routines in the same order through `imsdr_dsp_tool`, and compares the results.
- **The other SDRs:** their tests pass unchanged.
- **The benchmark:** the shift gets a line of its own in `imsdr_benchmark`.
- **With the device:** `imsdr_airspy_tool` at every rate with 2× to 16×, for lost samples. The app with stations of the FM band, now and then, at the same gain.

## Decisions

- **Always on, without a setting** (user). No measurement showed a disadvantage that anyone could want to avoid.
- **One lowest frequency for every rate and decimation** (user), rather than a second way to tune near the bottom of the range. That would have needed a new run where the two meet.
- **0.9 MHz from the edge** (user), see [Signals just above the span](#signals-just-above-the-span).
- **No page on the canvas** (user).
