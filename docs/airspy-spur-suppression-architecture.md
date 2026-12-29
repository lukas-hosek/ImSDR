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

What repeats every 6144 samples has a spectrum of 6144 lines at fixed places, 1.95 kHz apart at 12 MS/s. Each line is learned on its own, as a complex number. After each window of 8 periods:

1. **Find the lines** of the window: average its 8 periods, and transform the average with an FFT of 6144. Each half of the window is weighted with a triangle, so that a strong carrier leaks less onto the lines beside it. That leaves the lines of the pattern as they are.
2. **Measure how much each line is disturbed:** the same for the first half of the window. Where only the pattern is, both agree. The square of their difference is the variance V of the line in this window, by noise or by a signal. A single difference depends on chance, so V is the mean with two neighbours on each side. A narrow signal is on fewer lines than that, so V is at least the line's own difference, smoothed over a few windows.
3. **Check** whether the pattern is still there, see [Lost samples](#lost-samples).
4. **Learn:** move each line towards that of the window. The share of the window follows from V, as in a Kalman filter, so a window in which a signal is on the line hardly counts. The variance of the line that is learned is known too.
5. **Subtract** only the lines that are clear, whose power is 10 times their variance, and only if they aren't stronger than the Airspy's can be. An inverse FFT makes the table of 16-bit integers for the next window.

| Constant | Value | Why |
|---|---|---|
| Period | 6144 IQ samples | see above |
| Window | 8 periods: 4.1 ms at 12 MS/s, 4.9 at 10, 8.2 at 6 | Short enough that the lines are hardly seen after a start or a loss |
| Weights in the window | A triangle over each half | Without them, a carrier of −15 dBFS 2 to 10 Hz beside a line made weak signals 8 kHz away up to 20 dB worse than without the suppression. With them, it makes no difference |
| Time constant | 0.3 s where only noise is | With 1 s, the strongest line at a whole MHz was 2.6 dB higher in state B. With 0.1 s it is 1.4 dB lower, but more of the carriers beside a line are taken for it |
| Longest memory | 30 times that, 9 s, under a strong signal | In 1 s, a line drifts by −58 dB of itself, and by −43 dB in 3 s. With 0.3 s, a strong station hides a known line again after 5 s |
| Clearness | 10 times the variance | By chance, noise alone gives about 11 of the lines in the first windows, of at most −105 dBFS, and none later. With 5 it is ten times as many, and 18 stay |
| Highest power | −50 dBFS at the 12 multiples of 1/12 of the rate, −68 dBFS elsewhere | The Airspy's lines are at most −61 and −71 there, so a stronger one is a carrier. At the edge of the span there is no limit: the DC offset of the converter is there |
| Dither | ±½ unit, the raw numbers of `std::mt19937` | See below |

- **After the conversion to IQ,** a step of the ADC has 8 units. The pattern has to be more exact than a step: in whole steps of the ADC, a line of −78 dBFS would stay.
- **The table is rounded with a fixed dither.** Without one, the rounding left a line of −113 dBFS in the recording at 10 MS/s, and with it −122. In those at 12 and 6 MS/s it made no difference. The dither has to be random: evenly spread numbers made a line of their own.
- **The first window** goes through as it is. ImSDR throws away the first transfer of each run anyway, so the lines are there for 4 ms.
- **Few lines are subtracted:** 2 to 7 % of the 6144 at gains up to 14/12/9, and hardly any at the highest. The others are weaker than the noise.

### Signals

Until the trial, the pattern was the average itself, with everything that signals left in it. That was −31 dB of each signal, so a strong FM station had a stereo sound of 35 dB at best, and after a retune, a ghost stayed at its old place. Now only steady carriers can be taken for lines. Signal over error in dB, from the Airspy's own noise and lines with a synthetic signal on top, on the line at −2 MHz:

| Signal | Without suppression | If the lines were known exactly | Average, as before | Now |
|---|---|---|---|---|
| WFM stereo, −25 dBFS, comes when the lines are known | 49 | 62 | 35 | 62 |
| … −50 | 24 | 37 | 29 | 37 |
| … −65 | 4 | 22 | 21 | 22 |
| WFM stereo, −25 dBFS, there from the start | 49 | 61 | 35 | 49 |
| … −50 | 24 | 36 | 33 | 36 |
| QPSK, 18 kBd, −50 dBFS, comes when the lines are known | 16 | 42 | 24 | 42 |
| … −80 | −15 | 12 | 12 | 12 |
| QPSK, 200 kBd, −50 dBFS, comes when the lines are known | 16 | 32 | 25 | 32 |
| WFM stereo, −25 dBFS, far from the strong lines | 61 | 61 | 35 | 61 |

Narrow signals are harder, as they are on hardly more lines than the one below them. The first version that learned single lines gave it up under most of them. All of these come when the lines are known:

| Signal on the line at −2 MHz | Without suppression | First version | Now |
|---|---|---|---|
| QPSK, 1.2 kBd, −60 dBFS | 6 dB | 7 | 41 |
| QPSK, 2.4 kBd, −50 dBFS | 17 dB | 17 | 49 |
| QPSK, 2.4 kBd, −65 dBFS | 2 dB | 2 | 34 |
| QPSK, 4.8 kBd, −80 dBFS | −13 dB | 16 | 16 |
| 4FSK, 4800 Bd, −65 dBFS, wrong symbols | 34 % | 0 | 0 |

- **WFM, QPSK and FSK** were at no level from −15 to −80 dBFS worse than without the suppression by more than 0.2 dB. For signals that come when the lines are known, it is as good as if these were known exactly. Only a signal that is on a line from the start hides it, if it is about 30 dB stronger than the line.
- **Slow data:** from 600 Bd on, the line below them stayed known in all but 10 of 800 arrivals of QPSK at −45 to −65 dBFS. At 300 Bd, a line about as strong as the signal is given up in up to half of the cases, and at 100 Bd always. It is then received with the signal, as without the suppression.
- **Strong carriers** beside a line, steady or with AM, change nothing for others: from 2 to 200 Hz beside it, with weak signals 8 to 300 kHz away. Nor do 80 AM stations in the span. The first version began afresh again and again there, and made up to 29 of the 80 worse.
- **Real stations** in recordings around 94 MHz: with a line inside the channel, the noise beside the pilot tone fell by 2.3 to 3.1 dB in two clear ones, and by 0.4 to 1 dB in weak ones. For the others it stayed the same, within 0.5 dB. The average had raised it by up to 10 dB.
- **A retune** leaves nothing: while and after the dial is dragged, with five synthetic stations and 10 to 60 retunes per second, the strongest line beside them is at −92 dBFS, as without a drag. With the average, it was at −64 to −72. Bursts of −30 dBFS that end suddenly leave nothing either.

### Lost samples

If samples are lost in the device or on USB, nobody says so, and the pattern is suddenly at another place. Subtracting it would then make the lines stronger, by up to 6 dB.

- **How it is noticed:** each window votes on each clear line, by how much smaller the window gets when the line is subtracted from it, relative to V. The votes on the lines whose power is 30 times their variance are limited to ±3 and added up, so that the few strong lines don't outvote the many weak ones. If they are against the pattern, by more than 10 in sum, the learning begins afresh.
- **Single lines:** if the votes on a line are against it, by more than 20 in sum, it is given up: it was a steady carrier, no part of the pattern. It is then no longer subtracted, and has to become clear again. That takes at least two windows, as a single one can be wrong when a signal arrives. If much more is left without the line than a line at another place would leave, there is a signal on it, and the vote counts less.
- **Several lines missing:** more than 2 of the 12 strong places or more than 5 of all lines at about the same time are a loss after all. By chance, it befalls 3 in 100,000 lines per window, so 1 in 2000 of the clear lines is allowed for.
- **Carriers beside lines** look the same: they turn slowly against the line, all the time. So each time that single lines make it begin afresh, twice as many have to be missing the next time, and that falls again by 2 % per window. With 300 weak carriers in the span, it then began afresh 4 to 6 times in 0.8 s instead of 50 times.
- **With real losses:** at gains of 8/8/8, the program was stopped for 0.1 to 0.2 s, eight times, so that the device's buffer overflowed. libairspy reported nothing. All eight were noticed, there was no false alarm, and each time the lines were back for 1 or 2 windows.
- **With pieces cut out of six recordings,** 1 to 6000 samples, 36 times each: 189 of 216 were noticed. The others didn't matter: in 21 of them the gain was the highest and the noise hid the lines, and in the other 6 the lines weren't back for more than 3 windows either. At 12 and 10 MS/s, they were usually gone after 2 to 5 windows, at most 7. If the loss was a multiple of 12 samples, which leaves the strongest lines where they are, it took up to 15. At 6 MS/s in the noisy state it took 10 windows, and 48 at most, which is 0.4 s.
- **Losses in quick succession,** as while tuning with the released firmware: at 12 MS/s, in two recordings of such retunes, the lines are there for 2 to 3 % of the time with 10 retunes per second, 8 to 13 % with 30, 22 to 28 % with 60 and 46 to 55 % with 160. They are gone two windows after the last one, but with 100 or more per second it can take 16 windows, 0.07 s.
- **Without a loss,** the learning never began afresh in 21,000 windows of 17 recordings, with strong FM stations and without, at every gain. It can when several steady carriers on lines end within a short time. That only brings back the lines under strong stations, until these end.

**When libairspy reports a loss,** its length is known. The place in the pattern moves on by as much, and the pattern stays. The same goes for a transfer that isn't converted because there is no free block.

### What is lost

Only a steady carrier that is right on one of the lines, below −68 dBFS, or below −50 at the 12 strong places. At 12 MS/s the lines are at multiples of 1.95 kHz from the centre, and the strong places at whole MHz. At 10 MS/s that is 1.63 kHz and 0.83 MHz, and at 6, 0.98 kHz and 0.5 MHz:

| A steady carrier beside a line by | 0 Hz | 0.1 Hz | 0.3 Hz | 1 Hz or more |
|---|---|---|---|---|
| is weakened by | all of it | 10 to 12 dB | 2 to 4 dB | nothing |

- **What has such a carrier loses it too,** such as an AM station. With one of −60 dBFS, nothing happens at a weak place. Within 0.3 Hz of a strong one, its sound is hardly there any more, and at 0.5 Hz it has 3 dB more noise. Modulations without a steady carrier lose nothing.
- **How likely it is:** channels are often multiples of 25 kHz, and at 12 MS/s every multiple of 125 kHz from the centre is on a line. So it can happen if the transmitter and the Airspy agree to 0.5 Hz, which is 0.005 ppm at 100 MHz.
- **After a start or a loss,** carriers that are a little further away can't be told from a line yet: 20 Hz beside it for 5 windows, 5 Hz beside it for 0.3 s.
- **A transmitter that idles on a steady tone** right on a line loses the tone. When its data begin, they are disturbed for 1 or 2 windows, until the line is given up. With FSK at 9600 Bd and −75 dBFS in bursts of 0.25 s, that was 1 % of the bits. 3 Hz beside the line, or at −60 dBFS at a weak place, not one was wrong.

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
| What to learn | The average with all that is in it: simple and three times as fast, but it takes −31 dB of each signal. Not learning near signals: lines inside a weak station would stay, where they disturb most. Beginning afresh at each retune: helps only against ghosts | **Lines, each by how clear it is.** Decided after the trial |
| While it is switched off | Keep learning, so that it works at once when switched on | **Don't learn.** It costs nothing then, and needs 4 ms when switched on |

A new firmware that runs the processor from 24 MHz would remove the strongest lines at 12 MS/s at the source. It is on hold. The suppression doesn't depend on the firmware, and would do no harm there.

## Classes and interfaces

| Where | Change |
|---|---|
| `dsp::PatternSuppressor`, new | Learns and subtracts, for ci16 IQ in place. It knows nothing of the Airspy |
| `base/Simd.hpp` | `Shorts16` subtracts with saturation. For `Float8`, `Sqrt()`, `WhereHigher()` and `ComplexPowers()` |
| `dsp::Fft` | Also has the sizes 3 · 2ⁿ |
| `AirspySettings` | `bool suppressesSpurs = true`, and `CanSuppressAirspySpurs(sampleRate)`: not at 2.5 MS/s |
| `AirspySession` | Runs it on each piece, right after the conversion, while the piece is in the L1 cache |
| `AirspySource` | `DescribeSettings()` adds "spurs suppressed", which goes into the description of recordings |
| `AirspyPanel` | The row Spurs in `DrawSettings()` |

```cpp
// Removes a pattern that a receiver adds to its samples and that repeats exactly, as from its own clocks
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
- **Memory:** about 0.5 MB, allocated with the session. Nothing is allocated while it runs.
- **A setting that isn't locked** while Baseband records, like the gains: it doesn't interrupt the samples. Reset switches it on again.
- **The ADC meter** still measures the samples as they come from the converter.
- **Unchanged:** the front-end, the engine, the recorder and the other sources.
- **Firmware that can't pack** sends blocks of 8192 samples, whose pattern is twice as long. Half of the weakest lines would stay. That is only firmware older than 1.0.0-rc6, which has no 12 and 6 MS/s either.

## Cost

**0.52 % of a core** for a span of 10 MHz, on a Ryzen 9 9950X3D, so 0.62 % at 12 MS/s. The conversion to IQ takes 1.0 % at 10. Two thirds of it are the three FFTs and what is done with the lines, once per window.

## Interface

The row **Spurs** with the checkbox "Kalman filter", below PPM in the popover behind the cog, and an info mark that says what it does. At 2.5 MS/s the box is greyed out and keeps its state.

## Tests

| What | How |
|---|---|
| The algorithm | `suppressor.py` of the prototype moves to `tests/reference/`. The C++ code gets the same samples through `imsdr_dsp_tool`, and may differ by one unit of ci16 |
| `PatternSuppressor` | `test_dsp`: a known pattern disappears and the noise stays; blocks of any length give the same samples; lost samples, reported or not; strong, weak and many steady carriers on lines and beside them, and the data after one; stations stay as they are, on lines and beside them, and leave nothing behind; lines under a station and under narrow signals; drift; samples near full scale don't wrap around; no allocation. Every part of the algorithm was taken out once, and a test noticed it, except for two that only matter after a long time: that the sum of the votes falls by 2 per window, and that the number of missing lines that is allowed falls again |
| `AirspySession` | The fake Airspy adds a pattern. The DSP stream and the raw blocks are clean at 12, 10 and 6 MS/s, with and without decimation. Switching off and on while receiving. Nothing is changed at 2.5 MS/s or when it is off |
| `AirspyPanel` | The checkbox, greyed out at 2.5 MS/s, usable while Baseband records, and Reset |
| Speed | A line in `imsdr_benchmark` |
| The device | `imsdr_airspy_tool` at every rate: no lost samples, and the strongest line with and without the suppression. The app with the `gui-test` skill, and a recording of the full span that is clean when it is played |

`airspy-investigation.md` gets what is new here about the lines, the two states, USB and the wobble of the clock.

## Limits of the measurements

- One R2. The levels of the lines were measured with a terminator, and stations with an antenna in the FM band. The digital signals were synthetic.
- The released firmware, 1.0.0-rc10-6, has the same lines and the same two states as the development version. It loses samples when it retunes, see [Lost samples](#lost-samples).

## Decided with the user

- Everything that is recommended under [Options](#options), so also 10 and 6 MS/s.
- The images 4 MHz beside strong stations stay out of this feature.
- The released firmware is tried before the merge. As that means flashing the Airspy for a while, the user is asked again right before.
