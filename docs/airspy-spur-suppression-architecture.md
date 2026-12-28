# Spur suppression for the Airspy R2: architecture

The Airspy R2 adds lines of its own to the spectrum, the strongest at 12 MS/s in the centre and 2 MHz beside it. They come from a pattern in the ADC's samples that repeats exactly. ImSDR learns this pattern while it receives and subtracts it, before anything sees, hears or records the samples.

The UI is on the canvas page "Airspy spur suppression · planned": one checkbox in the popover behind the cog.

## What the user gets

- **A clean span at 12 MS/s,** and at 10 and 6 MS/s too. Strongest line in the inner 95 % of the span, at the lowest gain:

  | Rate | State of the ADC's clock | Now | Then | Noise, per 122, 102 or 61 Hz |
  |---|---|---|---|---|
  | 12 MS/s | A | −66 dBFS | −99 | −112 |
  | 12 MS/s | B | −62 | −91 | −112 |
  | 10 MS/s | | −85 | −102 | −113 |
  | 6 MS/s | noisy | −64 | −85 | −105 |
  | 6 MS/s | quiet | −66 | −92 | −112 |

  The clock gets into one of two states each time the rate is set, so at each start.
- **It is on by default,** and a checkbox switches it off. The setting is kept for each Airspy, like the others.
- **Recordings are clean too,** also those of the full span "as received".
- **Nothing else changes:** no delay, the same noise, and the same signals. What it costs is under [What is lost](#what-is-lost).
- 2.5 MS/s stays as it is: its lines are of another kind.

## Where the lines come from

Measured on one R2 with a 50 Ω terminator, on 2026-12-28, with the firmware `devel` d26c6aa. The released firmware has the same strong lines and the same two states.

| Part of the pattern | Repeats every | Lines at 12 MS/s | Cause |
|---|---|---|---|
| Processor's clock of 20 MHz | 6 real samples | ±2 MHz, −61 to −72 dBFS | Its harmonics fold into the span, as the ADC samples at 24 MHz |
| A quarter of the ADC's rate | 4 | the centre, −65 or −87 | not known |
| Tuner's clock of 25 MHz | 24 | the other whole MHz, −82 and below | as with the processor's clock (assumed) |
| Sending a block over USB | 4096 | beside the strong lines, 5.86 kHz apart, −80 to −97 | The ADC reads up to 0.6 steps lower meanwhile |

- **All clocks come from one crystal,** so together the parts repeat after exactly 12,288 real samples, which are 6144 of IQ. That also holds at 10 MS/s, where the first three parts repeat every 4 samples, and at 6, where they do every 12.
- **The pattern doesn't depend on** the gain or the frequency. It was the same from 30 to 1700 MHz, within the spread from start to start.
- **It is another one after each start:** shifted, and in one of the two states. So it can't be stored.
- **It drifts slowly:** in 10 s, the strong lines changed by up to 0.3 dB and 1.3°. In state B, the one at +2 MHz needs about 0.6 s to settle.
- **USB, not packing, makes the last part.** The dip lasts as long as a block takes over USB, 130 µs packed and 370 µs unpacked, whatever the rate.

## How it works

```
libairspy's thread   real samples -> level -> IQ, ci16 -> learn and subtract -> raw block -> front-end, recorder
```

For each of the 6144 places in the pattern:

1. **Learn:** add up the samples as they arrive, over a window of 8 periods. Then move the pattern towards their average: by 1/n for the nth window, so that the first ones count equally, and later with a time constant of 0.3 s.
2. **Check:** do this window and the last one agree with each other, but not with the pattern? Then begin afresh, see [Lost samples](#lost-samples).
3. **Subtract** the pattern as a table of 16-bit integers, which is made anew after each window.

| Constant | Value | Why |
|---|---|---|
| Period | 6144 IQ samples | see above |
| Window | 8 periods: 4.1 ms at 12 MS/s, 4.9 at 10, 8.2 at 6 | Short enough that the lines are hardly seen after a start or a loss. It is just as long as a transfer with USB packing, but nothing relies on that |
| Time constant | 0.3 s | With 1 s, the strongest line at a whole MHz was 3.5 dB higher in state B. With 0.1 s it is 2 dB lower, but the notches are three times as wide |
| Dither | ±½ unit, the raw numbers of `std::mt19937` | See below |

- **After the conversion to IQ,** a step of the ADC has 8 units. The pattern has to be more exact than a step: in whole steps of the ADC, a line of −78 dBFS would stay.
- **The table is rounded with a fixed dither.** Without one, the rounding left a line of −113 dBFS in the recording at 10 MS/s, and with it −122. In those at 12 and 6 MS/s it made no difference. The dither has to be random: evenly spread numbers made a line of their own.
- **The first window** goes through as it is. ImSDR throws away the first transfer of each run anyway, so the lines are there for 4 ms.
- **It works at every place of the span by itself.** A strong station only disturbs the pattern where the station is. With synthetic FM stations of −16 to −24 dBFS on the lines and beside them, nothing was added elsewhere, neither lines nor noise.

### Lost samples

If samples are lost in the device or on USB, nobody says so, and the pattern is suddenly at another place. Subtracting it would then make the lines stronger, by up to 6 dB.

- **How it is noticed:** by the 12 lines on multiples of 1/12 of the rate, where the strongest are. For each line, the average of the window is compared with the pattern, and with the average of the window before. Both differences count relative to the variance of the average, which comes from how much the 8 periods of the window differ. Each is limited to 10, so that one line alone is never enough. What the first ones have in sum over the second ones is 0 on average, and smoothed over about 4 windows; above 14, the pattern no longer fits.
- **Why like this:** a first version compared the window only with the pattern, relative to what had been usual at each line before. The review found two faults in it, as such a memory is wrong right after a restart: losses less than 37 ms apart weren't noticed, so while the dial was dragged with the released firmware, the lines were there nearly all the time, and for up to 0.7 s after it. And a short transmission near a line made it learn afresh from the transmission, which left a false line of up to −51 dBFS.
- **What then happens:** the learning begins afresh with this window.
- **With real losses:** at gains of 8/8/8, the program was stopped for 0.1 to 0.2 s, eight times, so that the device's buffer overflowed. libairspy reported nothing. All eight were noticed, there was no false alarm, and each time the lines were back for 2 or 3 windows. By the place of the loss in the window, it takes 1.5 to 2.7 windows, 2 on average, which are 8 ms at 12 MS/s.
- **With pieces cut out of recordings,** 1 to 6000 samples: all that move the strong lines were found. At gains up to 14/12/9, the lines were gone after 8 ms, at most 12, and at the highest, 14/12/15, after 23 ms, at most 47.
- **Losses in quick succession,** as while tuning with the released firmware: at 12 MS/s, the lines are there for 3 % of the time with 10 retunes per second, 13 % with 30, 28 % with 60 and 55 % with 160, and gone at once after the last one.
- **A signal** doesn't start the learning afresh, even if it is on five of the lines: its periods differ, or else two windows do. The exception are carriers less than about 10 Hz beside two or more of the lines at once. Then the notches are about as wide as that.
- **Without a loss,** the pattern was learned afresh now and then at the lowest gain, up to four times per second in state B. There the noise is so low that the drift counts as a change. It does no harm: the lines were 6 dB weaker for it.

**When libairspy reports a loss,** its length is known. The place in the pattern moves on by as much, and the pattern stays. The same goes for a transfer that isn't converted because there is no free block.

### What is lost

The suppression is a set of very narrow notches, one at every multiple of 1.95 kHz from the centre at 12 MS/s (1.63 kHz at 10, 0.98 at 6).

| A steady carrier beside a notch by | 0 Hz | 0.1 Hz | 0.3 Hz | 1 Hz | 3 Hz or more |
|---|---|---|---|---|---|
| is weakened by | all of it | 15 dB | 6 dB | 1.2 dB | nothing |

- Anything with a modulation is wider than that and loses nothing that can be noticed, less than 0.1 % of its spectrum.
- Only a carrier that is exact to a fraction of a Hz can disappear, and only if it happens to be on a notch. The Airspy's own clock is off by more than that at most frequencies.
- Right after a start or a loss, the notches are wider, and narrow down within 0.3 s.
- **A strong signal that ends suddenly** leaves faint lines for some tenths of a second, as the pattern has learned a little of it. After bursts of −30 dBFS that lasted 10 to 50 ms, they were at −70 to −80 dBFS, and at −92 if the carrier wasn't keyed.

## What it doesn't remove

- **A few weak lines that don't belong to the pattern,** which are the strongest that are left: 5.5 and 5.6 MHz above the centre at 12 MS/s, −91 dBFS in state B, and 2.6 to 2.8 MHz above it at 6 MS/s, −85 in the noisy state. Their cause isn't known.
- **Harmonics of the crystal that the tuner receives,** such as at 100 MHz. They are real signals at their RF, and move with the tuning.
- **Images of strong stations 4 MHz beside them.** The ADC's clock seems to wobble with a period of 6 samples at 12 MS/s, but not at 10. By an estimate from the noise, a station gets images about 62 dB weaker than itself. Subtracting can't remove them, because they depend on the signal. They haven't been seen on a real station yet, and aren't part of this feature.

## Options

| Choice | Options | Recommended |
|---|---|---|
| Where to subtract | Before the conversion to IQ: only whole steps of the ADC, −78 dBFS stays. In the front-end: exact, but recordings of the full span would keep the lines | **After the conversion, on libairspy's thread** |
| Length of the pattern | 24 real samples: the lines beside the strong ones stay, −90 dBFS in state A and −81 in B | **12,288**, at nearly the same cost |
| After a loss | Look for the new place of the known pattern. That needs assumptions about what gets lost: blocks of 4096 samples would be 0, 4 or 8 places of 12, but 3 of the 8 real losses were others | **Learn afresh.** It takes 4 ms |
| Rates | 12 MS/s only | **12, 10 and 6:** it is the same code |
| While it is switched off | Keep learning, so that it works at once when switched on | **Don't learn.** It costs nothing then, and needs 4 ms when switched on |

A new firmware that runs the processor from 24 MHz would remove the strongest lines at 12 MS/s at the source. It is on hold. The suppression doesn't depend on the firmware, and would do no harm there.

## Classes and interfaces

| Where | Change |
|---|---|
| `dsp::PatternSuppressor`, new | Learns and subtracts, for ci16 IQ in place. It knows nothing of the Airspy |
| `base/Simd.hpp` | `Shorts16` subtracts with saturation, and `Ints8` adds up int16 |
| `AirspySettings` | `bool suppressesSpurs = true`, and `CanSuppressAirspySpurs(sampleRate)`: not at 2.5 MS/s |
| `AirspySession` | Runs it on each piece, right after the conversion, while the piece is in the L1 cache |
| `AirspySource` | `DescribeSettings()` adds "spurs suppressed", which goes into the description of recordings |
| `AirspyPanel` | The row Spurs in `DrawSettings()` |

```cpp
// Learns a pattern that repeats after a fixed number of samples, such as one that a receiver's clocks add, and
// subtracts it
class PatternSuppressor final
{
public:
	static constexpr size_t kPeriod = 6144; // samples

	PatternSuppressor();

	void Reset(double sampleRate); // forgets the pattern
	void Process(std::span<int16_t> components); // I and Q, any number of samples
	void Skip(uint64_t sampleCount); // samples that are missing or that nobody needs. The pattern goes on behind them.
};
```

- **Threads:** all of it runs on libairspy's thread. The setting gets there as a `std::atomic<bool>` that `ApplySettings()` writes on the control thread, and that is read once for each transfer. When it goes from off to on, the pattern is forgotten first.
- **Memory:** about 170 KB, allocated with the session. Nothing is allocated while it runs.
- **A setting that isn't locked** while Baseband records, like the gains: it doesn't interrupt the samples. Reset switches it on again.
- **The ADC meter** still measures the samples as they come from the converter.
- **Unchanged:** the front-end, the engine, the recorder and the other sources.
- **Firmware that can't pack** sends blocks of 8192 samples, whose pattern is twice as long. Half of the weakest lines would stay. That is only firmware older than 1.0.0-rc6, which has no 12 and 6 MS/s either.

## Cost

**0.16 % of a core** for a span of 10 MHz, on a Ryzen 9 9950X3D. The conversion to IQ takes 1.0 % there.

## Interface

The row **Spurs** with the checkbox "suppress", below PPM in the popover behind the cog, and an info mark that says what it does. At 2.5 MS/s the box is greyed out and keeps its state.

## Tests

| What | How |
|---|---|
| The algorithm | `suppressor.py` of the prototype moves to `tests/reference/`. The C++ code gets the same samples through `imsdr_dsp_tool`, and may differ by one unit of ci16 |
| `PatternSuppressor` | `test_dsp`: a known pattern disappears and the noise stays; blocks of any length give the same samples; lost samples, reported or not; carriers beside a notch; samples near full scale don't wrap around; no allocation |
| `AirspySession` | The fake Airspy adds a pattern. The DSP stream and the raw blocks are clean at 12, 10 and 6 MS/s, with and without decimation. Switching off and on while receiving. Nothing is changed at 2.5 MS/s or when it is off |
| `AirspyPanel` | The checkbox, greyed out at 2.5 MS/s, usable while Baseband records, and Reset |
| Speed | A line in `imsdr_benchmark` |
| The device | `imsdr_airspy_tool` at every rate: no lost samples, and the strongest line with and without the suppression. The app with the `gui-test` skill, and a recording of the full span that is clean when it is played |

`airspy-investigation.md` gets what is new here about the lines, the two states, USB and the wobble of the clock.

## Limits of the measurements

- One R2, with a terminator. The strong stations were synthetic, so an antenna is still to be tried.
- The released firmware, 1.0.0-rc10-6, has the same lines and the same two states as the development version. It loses samples when it retunes, see [Lost samples](#lost-samples).

## Decided with the user

- Everything that is recommended under [Options](#options), so also 10 and 6 MS/s.
- The images 4 MHz beside strong stations stay out of this feature.
- The released firmware is tried before the merge. As that means flashing the Airspy for a while, the user is asked again right before.
